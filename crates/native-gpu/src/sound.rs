// SPDX-License-Identifier: GPL-2.0-or-later
//! The native host's sound: the app's mixer ring (rt/mixer.c has its header: 16 words, then stereo float frames) on
//! this machine's sound output. `Reader` is web/browser/audio-worklet.js in Rust, which says why: the same numbers, and
//! the same test for both (tests/audio/ring.mjs). The sound system calls it on its own thread: no JavaScript is in
//! the way of a sound.
use napi::bindgen_prelude::*;
use napi_derive::napi;
use std::sync::atomic::{AtomicU32, Ordering};

const LEAD: i64 = 2400;        // frames between the two (50 ms), as rt/mixer.c
const SETTLE: f64 = 10.0;      // seconds in which a difference would be made up at the speed it starts with
const FASTEST: f64 = 0.002;    // at most so much more or less than the clock: 96 frames a second
const KEPT: f64 = 7200.0;      // frames at most kept between the two after the mixer was late (150 ms)
const STEP: usize = 128;       // frames at a time, as a worklet is asked for them

/// SAFETY of what is behind `at`: the app's memory, which is as long as the process and never moves; what the mixer
/// writes and this reads is read as atomic words
pub struct Reader { at: *const AtomicU32, cap: i64, rate: f64, pub read: i64, goal: f64, mean: f64, seen: i64, stood: f64, after: f64, more: f64 }
unsafe impl Send for Reader {}
impl Reader {
    pub fn new(ring: &[u8]) -> Reader {
        let mut r = Reader { at: ring.as_ptr().cast(), cap: 0, rate: 0.0, read: -1, goal: LEAD as f64, mean: LEAD as f64, seen: -1, stood: 0.0, after: 0.0, more: 0.0 };
        r.cap = r.word(2).load(Ordering::Relaxed) as i64; r.rate = r.word(3).load(Ordering::Relaxed) as f64;
        r.more = r.word(8).load(Ordering::Relaxed) as i32 as f64;   // (not 0 when another reader had the ring before)
        r
    }
    fn word(&self, i: usize) -> &AtomicU32 { unsafe { &*self.at.add(i) } }
    // before `n` frames are read, with `level` frames between the two
    fn hold(&mut self, w: i64, level: i64, n: usize) {
        if self.word(5).load(Ordering::Relaxed) != 0 { return; }   // a virtual clock: the app says what is mixed
        let (level, n) = (level as f64, n as f64);
        if w != self.seen { self.seen = w; self.stood = 0.0; } else { self.stood += n; if self.stood > self.rate / 5.0 { return; } }   // the mixer stands
        if level < n { self.after = self.rate / 10.0; }
        else if self.after > 0.0 { self.after -= n; self.goal = self.goal.max(level.min(KEPT)); }
        self.mean += (level - self.mean) * n / self.rate;
        self.more += n * ((self.goal - self.mean) / (SETTLE * self.rate)).clamp(-FASTEST, FASTEST);
        self.word(8).store((self.more + 0.5).floor() as i32 as u32, Ordering::SeqCst);
    }
    /// The next frames, left and right by turns; silence where there are none. Returns how many were there
    pub fn pull(&mut self, out: &mut [f32]) -> usize {
        let mut had = 0;
        for part in out.chunks_mut(2 * STEP) {
            let n = part.len() / 2; let w = self.word(0).load(Ordering::SeqCst) as i64;
            if self.read < 0 || w - self.read > self.cap / 2 || self.read > w { self.read = (w - LEAD).max(0); self.goal = LEAD as f64; self.mean = LEAD as f64; }
            self.hold(w, w - self.read, n);
            for f in part.chunks_mut(2) {
                if self.read >= w { f.fill(0.0); continue; }
                let at = 16 + 2 * (self.read % self.cap) as usize;
                for (k, s) in f.iter_mut().enumerate() { *s = f32::from_bits(self.word(at + k).load(Ordering::Relaxed)); }
                self.read += 1; had += 1;
            }
            self.word(1).store(self.read as u32, Ordering::SeqCst);
        }
        had
    }
}

/// The ring's frames at another rate than its own: each a point on the line between the two around it
pub struct Rate { reader: Reader, step: f64, at: f64, two: [[f32; 2]; 2] }
impl Rate {
    pub fn new(reader: Reader, rate: f64) -> Rate { Rate { step: reader.rate / rate, reader, at: 2.0, two: [[0.0; 2]; 2] } }
    pub fn pull(&mut self, out: &mut [f32]) {
        if self.step == 1.0 {
            let (n, had) = (out.len() / 2, self.reader.pull(out)); if self.reader.read > 0 { GIVEN.fetch_add(n as u32, Ordering::Relaxed); SILENT.fetch_add((n - had) as u32, Ordering::Relaxed); }
            return;
        }
        for f in out.chunks_mut(2) {
            while self.at >= 1.0 { self.at -= 1.0; self.two[0] = self.two[1]; let mut n = [0.0; 2]; self.reader.pull(&mut n); self.two[1] = n; }
            for (k, s) in f.iter_mut().enumerate() { *s = self.two[0][k] + (self.two[1][k] - self.two[0][k]) * self.at as f32; }
            self.at += self.step;
        }
    }
}

/// Frames the output was given, and those of them that were silence because the ring had none (after its first sound)
static GIVEN: AtomicU32 = AtomicU32::new(0);
static SILENT: AtomicU32 = AtomicU32::new(0);
#[napi]
pub fn sound_told() -> Vec<u32> { vec![GIVEN.load(Ordering::Relaxed), SILENT.load(Ordering::Relaxed)] }

thread_local! { static TRIED: std::cell::RefCell<Option<Reader>> = const { std::cell::RefCell::new(None) }; }
/// For tests/audio/ring.mjs: a reader of `ring`, and what it gives. Returns the frame it is at
#[napi]
pub fn sound_try(ring: Uint8Array) { TRIED.with(|t| *t.borrow_mut() = Some(Reader::new(&ring))); }
#[napi]
pub fn sound_pull(mut out: Float32Array) -> f64 { TRIED.with(|t| t.borrow_mut().as_mut().map_or(-1.0, |r| { r.pull(unsafe { out.as_mut() }); r.read as f64 })) }

/// Plays `ring` (its bytes: header and frames) until the process ends, on the system's output, and on the new one when
/// that changes. What it plays on, or why it does not, is an event: `{ what: "sound", text }`
#[napi]
pub fn sound_open(ring: Uint8Array) -> Result<()> {
    let reader = Reader::new(&ring);
    std::thread::Builder::new().name("sound".into()).spawn(move || play(reader)).map_err(|e| Error::from_reason(e.to_string()))?;
    Ok(())
}
fn say(text: String) { if let Some(ev) = crate::EVENTS.get() { ev.say(serde_json::json!({ "what": "sound", "text": text })); } }
#[cfg(not(any(windows, target_os = "macos")))]
fn play(_: Reader) { say("none on this system yet (docs/native-host.md)".into()); }
#[cfg(any(windows, target_os = "macos"))]
fn play(reader: Reader) {
    use cpal::traits::{DeviceTrait, HostTrait, StreamTrait};
    use std::sync::{mpsc, Arc, Mutex};
    let at = reader.at as usize; let mut first = Some(reader); let mut said = String::new();
    loop {
        // (the output is asked for again after an error: one that was unplugged, or the system's choice of another)
        let (ended, end) = mpsc::channel::<String>();
        let stream = (|| -> std::result::Result<_, String> {
            let d = cpal::default_host().default_output_device().ok_or("no sound output")?; let c = d.default_output_config().map_err(|e| e.to_string())?;
            let (rate, channels) = (c.sample_rate(), c.channels() as usize);
            let r = first.take().unwrap_or_else(|| Reader::new(unsafe { std::slice::from_raw_parts(at as *const u8, 64) }));
            let from = Arc::new(Mutex::new((Rate::new(r, rate as f64), Vec::<f32>::new())));
            // (the system's mixer on Windows and macOS takes floats)
            let s = d.build_output_stream::<f32, _, _>(c.config(), move |out, _| {
                let (from, two) = &mut *from.lock().unwrap(); let n = out.len() / channels; two.resize(2 * n, 0.0); from.pull(two);
                for (o, f) in out.chunks_mut(channels).zip(two.chunks(2)) { if channels == 1 { o[0] = (f[0] + f[1]) / 2.0; } else { o[..2].copy_from_slice(f); o[2..].fill(0.0); } }
            }, move |e| { let _ = ended.send(e.to_string()); }, None).map_err(|e| e.to_string())?;
            s.play().map_err(|e| e.to_string())?;
            Ok((s, format!("{}, {rate} Hz, {channels} channels", d.description().map(|d| d.name().to_string()).unwrap_or_default())))
        })();
        let text = match &stream { Ok((_, t)) => t.clone(), Err(e) => format!("none: {e}") };
        if text != said { say(text.clone()); said = text; }
        match stream { Ok(s) => { let why = end.recv(); drop(s); if let Ok(w) = why { say(format!("the output ended: {w}")); said.clear(); } } Err(_) => {} }
        std::thread::sleep(std::time::Duration::from_millis(500));
    }
}
