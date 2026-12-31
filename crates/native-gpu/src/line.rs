// SPDX-License-Identifier: GPL-2.0-or-later
//! What the GPU is given, in order, on a thread of its own ("gpu line"), and the threads that encode for it.
//!
//! wgpu does a list's work when its encoder is finished: the checks, the barriers, the calls into the driver. That was most of the
//! thread "gpu"'s time (lib.rs), and Unreal Engine's frame has lists that take it 8 ms, with the GPU idle meanwhile. So
//! "gpu" only records now. Each encoder is finished by one of a few threads, several at once, and the line waits for
//! each in turn and submits. All else that has a place among the submissions goes through the line too: writes, maps, unmaps,
//! destroys, the frame shown.
//!
//! The line sends the lists of several submits together while the GPU has work: every submission costs this thread a tenth of a
//! millisecond, and the GPU stands still for 0.02 to 0.1 ms between two. An Unreal Engine frame has 90, most of them small. So
//! what comes is held until the GPU has no more than AHEAD submissions left, and what was asked to follow it (a map, "is it
//! done") follows it still. What was held goes in submissions of PART lists: the app hears of a fence when the submission it is
//! in is over, and an engine that waits for one in the middle of a frame let the GPU run dry once all of it was one. On Metal more are let queue first (AHEAD_METAL). A write of a buffer is a copy at its place among the lists, out of a mapped buffer of the line's.
use crate::order::Order;
use crate::{load, raw::{Raw, Region}, wrong, Done, Wait};
use std::sync::{atomic::{AtomicU64, AtomicUsize, Ordering::*}, mpsc, Arc, Mutex};

pub type Work = Box<dyn FnOnce(&mut Line) -> napi::Result<()> + Send>;
type After = Box<dyn FnOnce(&wgpu::Queue) + Send>;
pub struct Line { pub device: wgpu::Device, pub queue: wgpu::Queue, pub scopes: Vec<wgpu::ErrorScopeGuard>, waits: mpsc::Sender<Wait>, done: Option<Done>, submitted: bool, sent: u64, over: Arc<AtomicU64>,
    ends: Vec<Ends>, encodes: Encodes, held: Vec<Encoded>, after: Vec<(usize, After)>, copies: Option<wgpu::CommandEncoder>, writes: Writes, raw: Option<Raw>, regions: Vec<Region>,
    /// The submissions the GPU has when more is held back
    ahead: u64 }
/// What WebGPU's destroy() is asked of
pub enum Ends { Buffer(wgpu::Buffer), Texture(wgpu::Texture), Queries(wgpu::QuerySet) }
/// Bytes for a buffer: where to, where from among the bytes given, how many
pub struct Copy { pub to: wgpu::Buffer, pub at: u64, pub from: u64, pub size: u64 }
/// Destroys kept back at most; the submissions the GPU has when more is held back; the lists held at most; the lists of a submission at most
const KEPT: usize = 512; const AHEAD: u64 = 1; const HELD: usize = 256; const PART: usize = 48;
/// On Metal more: holding back pays there only once many are queued. An M1, frames a second with 1, 24 and no end of them ahead:
/// Horizon's forest (12 submissions a frame) 352, 457, 443; made-up frames of 90 small submissions 177, 174, 157
const AHEAD_METAL: u64 = 24;
fn ahead_on(b: wgpu::Backend) -> u64 { if b == wgpu::Backend::Metal { AHEAD_METAL } else { AHEAD } }
impl Line {
    /// Lists of commands, sent with what is sent next
    pub fn lists(&mut self, l: Vec<Encoded>) { self.copied(); self.held.extend(l); }
    /// Bytes into buffers, for the lists after this
    pub fn write(&mut self, to: Vec<Copy>, bytes: &[u8]) {
        if bytes.is_empty() { return; }
        let Some((from, start)) = self.writes.take(&self.device, bytes) else { return wrong("no staging buffer".into()) };
        let e = self.copies.get_or_insert_with(|| self.device.create_command_encoder(&Default::default()));
        for c in to {
            if c.size == 0 { continue; }
            // (wgpu's own copy says itself what is wrong with it)
            if self.raw.is_none() || c.at + c.size > c.to.size() || c.from + c.size > bytes.len() as u64 { e.copy_buffer_to_buffer(&from, start + c.from, &c.to, c.at, c.size); continue; }
            self.regions.push(Region { from: from.clone(), start: start + c.from, to: c.to, at: c.at, size: c.size });
        }
    }
    /// A buffer was made that will be written: raw.rs says why it is cleared
    pub fn made(&mut self, b: &wgpu::Buffer) {
        if self.raw.is_some() { self.copies.get_or_insert_with(|| self.device.create_command_encoder(&Default::default())).clear_buffer(b, 0, None); }
    }
    /// A volume was made that passes will draw into as layers: twins.rs says why it is cleared
    pub fn cleared(&mut self, t: &wgpu::Texture) { self.copies.get_or_insert_with(|| self.device.create_command_encoder(&Default::default())).clear_texture(t, &Default::default()); }
    /// A texture of twins.rs `wide` was made: zeros in it, as wgpu's own have
    pub fn zeros(&mut self, t: &wgpu::Texture) {
        self.copied(); let here = !self.scopes.is_empty();
        if let Some(raw) = &self.raw { for e in raw.zeros(&self.device, t) { self.held.push(self.encodes.finish((e, Order::default()), here)); } }
    }
    fn copied(&mut self) {
        let Some(e) = self.copies.take() else { return }; let here = !self.scopes.is_empty();
        match self.raw.as_ref().filter(|_| !self.regions.is_empty()) {
            Some(raw) => for e in raw.copies(&self.device, &self.regions, e) { self.held.push(self.encodes.finish((e, Order::default()), here)); }
            None => self.held.push(self.encodes.finish((e, Order::default()), here)),
        }
        self.regions.clear();
    }
    /// f once what was given so far is sent
    pub fn then(&mut self, f: impl FnOnce(&wgpu::Queue) + Send + 'static) { if self.held.is_empty() && self.copies.is_none() { f(&self.queue); } else { self.after.push((self.held.len() + if self.copies.is_none() { 0 } else if self.regions.is_empty() { 1 } else { 2 }, Box::new(f))); } }
    /// The waits' thread looks what is done
    pub fn look(&mut self) { let w = self.waits.clone(); self.then(move |_| { let _ = w.send(Wait::Look); }); }
    /// Sends all that is held, and `with` after it
    pub fn send(&mut self, with: Option<wgpu::CommandBuffer>) {
        self.copied(); if self.held.is_empty() && with.is_none() { return; }
        let n = self.held.len(); let mut held = std::mem::take(&mut self.held).into_iter(); let mut after = std::mem::take(&mut self.after).into_iter().peekable(); let (mut with, mut at, mut lost) = (with, 0, 0);
        self.writes.close();
        while at < n || with.is_some() {
            let k = (n - at).min(PART); let mut lists: Vec<_> = load::spent(8, || held.by_ref().take(k).filter_map(Encoded::there).collect()); lost += k - lists.len(); at += k;
            if at == n { lists.extend(with.take()); }
            self.submit(lists);
            while let Some((_, f)) = after.next_if(|(from, _)| *from <= at) { f(&self.queue); }
        }
        self.writes.again();
        if lost > 0 { wrong(format!("{lost} lists of commands could not be encoded")); }
    }
    fn submit(&mut self, lists: Vec<wgpu::CommandBuffer>) {
        self.submitted = true; self.sent += 1; let (n, sent) = (self.sent, &self.queue);
        let i = load::spent(2, || { if let Some(d) = &self.done { d.signal(sent, n); } sent.submit(lists) });
        let _ = self.waits.send(i.map_or(Wait::Look, |i| Wait::For(i, n)));
    }
    /// (wgpu never says that work is done before the first submission: an empty one)
    pub fn some(&mut self) { if !self.submitted && self.held.is_empty() && self.copies.is_none() { self.submit(vec![]); } }
    pub fn end(&mut self, e: Ends) { self.ends.push(e); }
    fn turn(&mut self) {
        let waits = !self.held.is_empty() || self.copies.is_some();
        if waits && (self.sent - self.over.load(Acquire).min(self.sent) <= self.ahead || self.held.len() >= HELD || !self.scopes.is_empty()) { self.send(None); }
        // (a destroy() waits until no list is being encoded, wgpu's lock, and holds back those that would begin: so they are
        // done when none is, and none is held that may use what ends)
        if self.ends.is_empty() || ((self.encodes.open.load(Acquire) > 0 || !self.held.is_empty()) && self.ends.len() < KEPT) { return; }
        self.send(None);
        load::spent(3, || for e in self.ends.drain(..) { match e { Ends::Buffer(b) => b.destroy(), Ends::Texture(t) => t.destroy(), Ends::Queries(q) => q.destroy() } });
    }
}

/// Mapped buffers for the bytes of writes: one is filled by many, goes to the GPU with them, and comes back mapped again
struct Writes { free: Vec<wgpu::Buffer>, used: Vec<wgpu::Buffer>, at: u64, open: bool, back: (mpsc::Sender<wgpu::Buffer>, mpsc::Receiver<wgpu::Buffer>) }
const CHUNK: u64 = 4 << 20;
impl Writes {
    fn new() -> Self { Writes { free: vec![], used: vec![], at: 0, open: false, back: mpsc::channel() } }
    fn take(&mut self, device: &wgpu::Device, bytes: &[u8]) -> Option<(wgpu::Buffer, u64)> {
        let n = bytes.len() as u64; let make = |size| device.create_buffer(&wgpu::BufferDescriptor { label: Some("writes"), size, usage: wgpu::BufferUsages::MAP_WRITE | wgpu::BufferUsages::COPY_SRC, mapped_at_creation: true });
        let fill = |b: &wgpu::Buffer, at: u64| -> Option<()> { b.slice(at..at + n).get_mapped_range_mut().ok()?.copy_from_slice(bytes); Some(()) };
        if n > CHUNK { let b = make(n.next_multiple_of(4)); fill(&b, 0)?; b.unmap(); return Some((b, 0)); }
        if !self.open || self.at + n > CHUNK { while let Ok(b) = self.back.1.try_recv() { self.free.push(b); } self.used.push(self.free.pop().unwrap_or_else(|| make(CHUNK))); self.at = 0; self.open = true; }
        let (b, at) = (self.used.last()?.clone(), self.at); fill(&b, at)?; self.at = (at + n).next_multiple_of(8); Some((b, at))   // (what is mapped begins at multiples of 8)
    }
    fn close(&mut self) { for b in &self.used { b.unmap(); } self.open = false; }
    fn again(&mut self) { for b in self.used.drain(..) { let (own, back) = (b.clone(), self.back.0.clone()); b.slice(..).map_async(wgpu::MapMode::Write, move |r| if r.is_ok() { let _ = back.send(own); }); } }
}

/// A list being encoded
pub struct Encoded(mpsc::Receiver<Option<wgpu::CommandBuffer>>);
impl Encoded {
    pub fn is(c: wgpu::CommandBuffer) -> Self { let (tell, told) = mpsc::channel(); let _ = tell.send(Some(c)); Encoded(told) }
    fn there(self) -> Option<wgpu::CommandBuffer> { self.0.recv().ok().flatten() }
}
type Task = (wgpu::CommandEncoder, Order, mpsc::Sender<Option<wgpu::CommandBuffer>>);
#[derive(Clone)]
struct Encodes { tasks: mpsc::Sender<Task>, open: Arc<AtomicUsize> }
fn caught<T>(f: impl FnOnce() -> T) -> Option<T> {
    match std::panic::catch_unwind(std::panic::AssertUnwindSafe(f)) {
        Ok(r) => Some(r), Err(p) => { wrong(format!("wgpu panicked: {}", p.downcast_ref::<String>().map(String::as_str).or(p.downcast_ref::<&str>().copied()).unwrap_or("?"))); None }
    }
}
impl Encodes {
    fn new() -> std::io::Result<Self> {
        let (tasks, todo) = mpsc::channel::<Task>(); let todo = Arc::new(Mutex::new(todo)); let open = Arc::new(AtomicUsize::new(0));
        let many = std::thread::available_parallelism().map_or(2, |n| (n.get() / 4).clamp(1, 4));
        for _ in 0..many {
            let (todo, open) = (todo.clone(), open.clone());
            std::thread::Builder::new().name("gpu encodes".into()).stack_size(16 << 20).spawn(move || loop {
                let Ok((e, order, tell)) = todo.lock().unwrap().recv() else { return }; let c = load::spent(1, || caught(|| order.over(|| e.finish()))); open.fetch_sub(1, AcqRel); let _ = tell.send(c);
            })?;
        }
        Ok(Encodes { tasks, open })
    }
    // here: on this thread (an error scope is open, which takes only what goes wrong on its own thread)
    fn finish(&self, (e, order): (wgpu::CommandEncoder, Order), here: bool) -> Encoded {
        if here { return Encoded::is(order.over(|| e.finish())); }
        let (tell, told) = mpsc::channel(); self.open.fetch_add(1, AcqRel); let _ = self.tasks.send((e, order, tell)); Encoded(told)
    }
}
/// The other threads' side of it
pub struct Ahead { encodes: Encodes, line: mpsc::Sender<Work> }
impl Ahead {
    /// waits: where what is sent is waited for: that thread sets `over` to the number of the last submission that is over, and gives the line a job then
    pub fn new(device: wgpu::Device, queue: wgpu::Queue, waits: mpsc::Sender<Wait>, done: Option<Done>, over: Arc<AtomicU64>, (line, works): (mpsc::Sender<Work>, mpsc::Receiver<Work>)) -> std::io::Result<Self> {
        let encodes = Encodes::new()?; let own = encodes.clone(); let raw = Raw::of(&device);
        std::thread::Builder::new().name("gpu line".into()).stack_size(16 << 20).spawn(move || {
            let ahead = ahead_on(device.adapter_info().backend);
            let mut l = Line { ahead, device, queue, waits, scopes: vec![], submitted: false, done, sent: 0, over, ends: vec![], encodes: own, held: vec![], after: vec![], copies: None, writes: Writes::new(), raw, regions: vec![] };
            for w in works { load::spent(7, || { if let Some(Err(e)) = caught(|| w(&mut l)) { wrong(e.reason.to_string()); } caught(|| l.turn()); }); }
        })?;
        Ok(Ahead { encodes, line })
    }
    pub fn finish(&self, e: (wgpu::CommandEncoder, Order), here: bool) -> Encoded { self.encodes.finish(e, here) }
    pub fn then(&self, f: impl FnOnce(&mut Line) -> napi::Result<()> + Send + 'static) -> napi::Result<()> { self.line.send(Box::new(f)).map_err(|_| napi::Error::from_reason("the GPU's line ended")) }
}

#[cfg(test)]
mod tests {
    #[test]
    fn more_is_queued_on_metal_alone() { use wgpu::Backend::*; assert_eq!([Metal, Vulkan, Dx12].map(super::ahead_on), [24, 1, 1]); }
}
