// SPDX-License-Identifier: GPL-2.0-or-later
// A build a page can follow (docs/spec/local.md#events): with --json, `pisco install` and `pisco build` print one
// JSON object a line on stdout, for each step as a person would name it, with the seconds each took. Without it,
// nothing here prints but what `say` always printed (on stderr).
//   {"event":"step","step":"compile","text":"Compiling it"}            a step begins
//   {"event":"progress","step":"compile","done":3,"of":16}             pieces of it, or bytes of a download:
//   {"event":"progress","step":"fetch","bytes":1048576,"total":26853453}
//   {"event":"step-done","step":"compile","seconds":408.5}             ("cached": true when nothing was done again)
//   {"event":"log","text":"..."}                                       what pisco says to a person in a terminal
//   {"event":"done", ...} / {"event":"error","message":"..."}          the end, one of the two
use serde_json::{json, Value};
use std::io::Write;
use std::sync::atomic::{AtomicBool, Ordering};
use std::time::Instant;

static JSON: AtomicBool = AtomicBool::new(false);
pub fn set_json(on: bool) { JSON.store(on, Ordering::SeqCst); }
pub fn json() -> bool { JSON.load(Ordering::SeqCst) }

/// Every event, the build's and the server's (docs/spec/local.md#events; tests/spec.sh checks the list)
pub const EVENTS: &[&str] = &["start", "step", "progress", "step-done", "log", "built", "done", "error", "job", "cancelled", "wait"];
/// The steps, by their id, and what a person reads for each (docs/spec/local.md#steps)
pub const STEPS: &[(&str, &str)] = &[
    ("compiler", "Getting the compiler"),
    ("tool", "Getting a tool the build needs"),
    ("fetch", "Downloading"),
    ("check", "Checking it is the right file"),
    ("unpack", "Unpacking the installer"),
    ("read", "Reading its code"),
    ("compile", "Compiling it"),
    ("system", "Adding the system it expects"),
    ("shaders", "Preparing its shaders"),
    ("pack", "Putting it together"),
];

/// One event, a line of stdout (only with --json)
pub fn emit(mut v: Value) {
    if !json() { return; }
    if let Value::Object(m) = &mut v { m.insert("t".into(), json!(now())); }
    let mut out = std::io::stdout().lock();
    let _ = writeln!(out, "{v}");
    let _ = out.flush();
}
/// Seconds since this program started (every event has it, as "t")
fn now() -> f64 {
    static START: std::sync::OnceLock<Instant> = std::sync::OnceLock::new();
    (START.get_or_init(Instant::now).elapsed().as_secs_f64() * 1000.0).round() / 1000.0
}

/// A step under way: `done` (or `cached`) ends it with its seconds; dropped without either (an error), it ends with
/// "failed": true
pub struct Step { id: &'static str, start: Instant, ended: bool }
pub fn step(id: &'static str, extra: Value) -> Step {
    now();
    let text = STEPS.iter().find(|(s, _)| *s == id).map(|x| x.1).unwrap_or(id);
    let mut v = json!({ "event": "step", "step": id, "text": text });
    if let (Value::Object(m), Value::Object(e)) = (&mut v, extra) { m.extend(e); }
    emit(v);
    Step { id, start: Instant::now(), ended: false }
}
impl Step {
    pub fn id(&self) -> &'static str { self.id }
    pub fn progress_parts(&self, done: usize, of: usize) { emit(json!({ "event": "progress", "step": self.id, "done": done, "of": of })); }
    pub fn progress_bytes(&self, bytes: u64, total: Option<u64>) { emit(json!({ "event": "progress", "step": self.id, "bytes": bytes, "total": total })); }
    fn end(&mut self, extra: Value) {
        if self.ended { return; }
        self.ended = true;
        let mut v = json!({ "event": "step-done", "step": self.id, "seconds": (self.start.elapsed().as_secs_f64() * 10.0).round() / 10.0 });
        if let (Value::Object(m), Value::Object(e)) = (&mut v, extra) { m.extend(e); }
        emit(v);
    }
    pub fn done(mut self) { self.end(json!({})); }
    pub fn cached(mut self) { self.end(json!({ "cached": true })); }
}
impl Drop for Step { fn drop(&mut self) { self.end(json!({ "failed": true })); } }

/// A file fetched by curl to `dst`, its bytes said as they arrive (the file's size, read every quarter second)
pub fn curl_to(step: &Step, cmd: &mut std::process::Command, dst: &std::path::Path, total: Option<u64>) -> std::io::Result<std::process::ExitStatus> {
    let mut child = cmd.spawn()?;
    loop {
        if let Some(st) = child.try_wait()? {
            if let Ok(m) = std::fs::metadata(dst) { step.progress_bytes(m.len(), total); }
            return Ok(st);
        }
        if json() { step.progress_bytes(std::fs::metadata(dst).map(|m| m.len()).unwrap_or(0), total); }
        std::thread::sleep(std::time::Duration::from_millis(250));
    }
}
