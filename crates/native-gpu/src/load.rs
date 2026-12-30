// SPDX-License-Identifier: GPL-2.0-or-later
//! How busy the add-on's thread and the GPU are (SW_GPU_LOAD, web/gpu/native-host.mjs). Off, it costs a clock's read a job.
//!
//! The GPU's own time comes from timestamps: at a submission's start and end, and with level 2 at each pipeline set in a pass too,
//! so that a pipeline has the time up to the next mark. A timestamp is written when all before it is done.
use std::{collections::BTreeMap, sync::{atomic::{AtomicBool, AtomicU64, Ordering::Relaxed}, Arc, Mutex}, time::Instant};

/// ("gpu", and what it does itself: groups, make; the threads that encode; "gpu line", and what it does: submit, writes, destroy, and its waits for a list)
pub const KINDS: [&str; 9] = ["gpu", "encode", "submit", "destroy", "groups", "writes", "make", "line", "waited"];
static SPENT: [AtomicU64; KINDS.len()] = [const { AtomicU64::new(0) }; KINDS.len()];
pub fn spent<T>(kind: usize, f: impl FnOnce() -> T) -> T { let t = Instant::now(); let r = f(); SPENT[kind].fetch_add(t.elapsed().as_nanos() as u64, Relaxed); r }

const MARKS: u32 = 4096;
/// What a mark's time belongs to that is no pipeline: between passes (copies, clears), and the submission's end
pub const BETWEEN: u32 = 0; const END: u32 = !0;
#[derive(Default)]
struct Seen { busy: u64, submissions: u64, by: BTreeMap<u32, (u64, u64)> }
static SEEN: Mutex<Option<Seen>> = Mutex::new(None);

struct Slot { set: wgpu::QuerySet, own: wgpu::Buffer, read: wgpu::Buffer, free: Arc<AtomicBool> }
pub struct Meter { level: u32, slots: Vec<Slot>, now: Option<usize>, keys: Vec<u32>, tick: f64 }
impl Meter {
    pub fn new(device: &wgpu::Device, queue: &wgpu::Queue, level: u32) -> Self {
        let f = device.features(); let has = f.contains(wgpu::Features::TIMESTAMP_QUERY | wgpu::Features::TIMESTAMP_QUERY_INSIDE_ENCODERS);
        let level = if !has { 0 } else if f.contains(wgpu::Features::TIMESTAMP_QUERY_INSIDE_PASSES) { level } else { level.min(1) };
        if level > 0 { *SEEN.lock().unwrap() = Some(Seen::default()); }
        Meter { level, slots: vec![], now: None, keys: vec![], tick: queue.get_timestamp_period() as f64 }
    }
    /// A submission's first list of commands, when it is measured
    pub fn begin(&mut self, device: &wgpu::Device) -> Option<wgpu::CommandBuffer> {
        if self.level == 0 { return None; }
        let at = match self.slots.iter().position(|s| s.free.swap(false, Relaxed)) {
            Some(i) => i,
            None if self.slots.len() < 256 => {
                let size = 8 * MARKS as u64; let make = |usage| device.create_buffer(&wgpu::BufferDescriptor { label: None, size, usage, mapped_at_creation: false });
                self.slots.push(Slot { set: device.create_query_set(&wgpu::QuerySetDescriptor { label: None, ty: wgpu::QueryType::Timestamp, count: MARKS }), own: make(wgpu::BufferUsages::QUERY_RESOLVE | wgpu::BufferUsages::COPY_SRC),
                    read: make(wgpu::BufferUsages::MAP_READ | wgpu::BufferUsages::COPY_DST), free: Arc::new(AtomicBool::new(false)) }); self.slots.len() - 1
            }
            None => return None,
        };
        self.now = Some(at); self.keys.clear(); let mut e = device.create_command_encoder(&Default::default()); if let Some((s, i)) = self.mark(BETWEEN, 1) { e.write_timestamp(s, i); } Some(e.finish())
    }
    /// The query for a mark: from here on the time is `key`'s
    pub fn mark(&mut self, key: u32, level: u32) -> Option<(&wgpu::QuerySet, u32)> {
        if level > self.level { return None; } let slot = &self.slots[self.now?]; let i = self.keys.len() as u32;
        if i >= MARKS - (key != END) as u32 { return None; } self.keys.push(key); Some((&slot.set, i))
    }
    pub fn end(&mut self, device: &wgpu::Device) -> Option<wgpu::CommandBuffer> {
        self.now?; let mut e = device.create_command_encoder(&Default::default()); if let Some((s, i)) = self.mark(END, 1) { e.write_timestamp(s, i); }
        let (s, n) = (&self.slots[self.now?], self.keys.len() as u32); e.resolve_query_set(&s.set, 0..n, &s.own, 0); e.copy_buffer_to_buffer(&s.own, 0, &s.read, 0, 8 * n as u64); Some(e.finish())
    }
    /// What is to be called once it is submitted
    pub fn sent(&mut self) -> Option<impl FnOnce() + Send + 'static> {
        let at = self.now.take()?; let s = &self.slots[at]; let (keys, read, free, tick) = (std::mem::take(&mut self.keys), s.read.clone(), s.free.clone(), self.tick); let n = 8 * keys.len() as u64;
        Some(move || { let from = read.clone(); from.slice(0..n).map_async(wgpu::MapMode::Read, move |r| {
            if let (Ok(()), Ok(v), Some(seen)) = (r, read.slice(0..n).get_mapped_range(), SEEN.lock().unwrap().as_mut()) {
                let t: Vec<u64> = v.chunks_exact(8).map(|b| u64::from_le_bytes(b.try_into().unwrap())).collect(); let ns = |a: u64, b: u64| (b.saturating_sub(a) as f64 * tick) as u64;
                if crate::trace::ON.load(Relaxed) { crate::trace::span(2, format!("gpu {} {}", n / 8, crate::trace::now()), t[0] as f64 * tick / 1e6, t[t.len() - 1] as f64 * tick / 1e6); }
                seen.busy += ns(t[0], t[t.len() - 1]); seen.submissions += 1;
                for (k, w) in keys.iter().zip(t.windows(2)) { if keys.len() > 2 && crate::trace::ON.load(Relaxed) { crate::trace::span(4, format!("k{k}"), w[0] as f64 * tick / 1e6, w[1] as f64 * tick / 1e6); } let e = seen.by.entry(*k).or_default(); e.0 += 1; e.1 += ns(w[0], w[1]); }
            }
            read.unmap(); free.store(true, Relaxed);
        }) })
    }
}
/// All of it so far, in ms: { thread: { gpu, encode, ... }, gpu: { busy, submissions, by: [[pipeline, times, ms]] } }
pub fn told() -> serde_json::Value {
    let ms = |n: u64| n as f64 / 1e6; let thread: serde_json::Map<_, _> = KINDS.iter().zip(&SPENT).map(|(k, v)| (k.to_string(), ms(v.load(Relaxed)).into())).collect();
    let gpu = SEEN.lock().unwrap().as_ref().map(|s| serde_json::json!({ "busy": ms(s.busy), "submissions": s.submissions, "by": s.by.iter().map(|(k, (n, t))| serde_json::json!([k, n, ms(*t)])).collect::<Vec<_>>() }));
    serde_json::json!({ "thread": thread, "gpu": gpu })
}
