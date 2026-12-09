// SPDX-License-Identifier: GPL-2.0-or-later
// The runner of this machine (runner.rs): each job a process, as `pisco build` always ran them; and the 32-bit
// import libraries' tables of llvm-mingw, read with llvm-nm (gen.rs reads them through `api_table`).
use crate::recipe::R;
use crate::runner::{Job, Out, Runner};
use std::path::{Path, PathBuf};
use std::process::Command;

pub struct Native;
fn command(job: &Job) -> Command {
    let mut c = Command::new(&job.argv[0]);
    c.args(&job.argv[1..]);
    if let Some(d) = &job.cwd { c.current_dir(d); }
    for (k, v) in &job.env { match v { Some(v) => { c.env(k, v); } None => { c.env_remove(k); } } }
    c
}
/// A job's output kept as runner.rs says: its log, then (on success) its `then` steps
fn ended(job: &Job, o: std::process::Output) -> R<Out> {
    if let Some(l) = &job.log { std::fs::write(l, [&o.stdout[..], &o.stderr[..]].concat()).map_err(|e| format!("{}: {e}", l.display()))?; }
    if o.status.success() { job.finish()?; }
    Ok(Out { ok: o.status.success(), code: o.status.code(), stdout: o.stdout, stderr: o.stderr, deferred: false })
}
impl Runner for Native {
    fn run(&self, job: Job) -> R<Out> {
        let o = command(&job).output().map_err(|e| format!("{}: {e}", job.argv[0]))?;
        ended(&job, o)
    }
    fn run_all(&self, jobs: Vec<Job>, step: Option<(&crate::events::Step, usize)>) -> R<()> {
        let (already, of) = (step.map(|s| s.1).unwrap_or(0), step.map(|s| s.1).unwrap_or(0) + jobs.len());
        let finished = std::sync::atomic::AtomicUsize::new(already);
        if let Some((s, _)) = step { if of > 0 { s.progress_parts(already, of); } }
        let n = std::thread::available_parallelism().map(|n| n.get()).unwrap_or(2);
        let n = std::env::var("JOBS").ok().and_then(|j| j.parse().ok()).unwrap_or(n).max(1);
        let queue = std::sync::Mutex::new(jobs);
        let errors = std::sync::Mutex::new(Vec::<String>::new());
        std::thread::scope(|s| {
            for _ in 0..n {
                s.spawn(|| loop {
                    let job = queue.lock().unwrap().pop();
                    let Some(job) = job else { break };
                    match command(&job).output().map_err(|e| e.to_string()).and_then(|o| ended(&job, o)) {
                        Ok(o) if o.ok => {}
                        Ok(o) => errors.lock().unwrap().push(format!("{}: {}", job.what, String::from_utf8_lossy(&o.stderr).lines().take(8).collect::<Vec<_>>().join("\n  "))),
                        Err(e) => errors.lock().unwrap().push(format!("{}: {e}", job.what)),
                    }
                    let k = finished.fetch_add(1, std::sync::atomic::Ordering::SeqCst) + 1;
                    if let Some((s, _)) = step { s.progress_parts(k, of); }
                });
            }
        });
        let e = errors.into_inner().unwrap();
        if e.is_empty() { Ok(()) } else { Err(e.join("\n")) }
    }
    fn fetch(&self, job: Job, step: &crate::events::Step, dst: &Path, total: Option<u64>) -> R<Out> {
        let st = crate::events::curl_to(step, &mut command(&job), dst, total).map_err(|e| format!("{}: {e}", job.tool))?;
        if st.success() { job.finish()?; }
        Ok(Out { ok: st.success(), code: st.code(), stdout: Vec::new(), stderr: Vec::new(), deferred: false })
    }
    fn api_table(&self, root: &Path, dll: &str) -> R<Option<String>> { api_table(root, dll) }
}

/// llvm-mingw (MINGW): its 32-bit import libraries say what each import removes from the stack
fn mingw() -> PathBuf { std::env::var_os("MINGW").map(PathBuf::from).unwrap_or(crate::build::home().join("tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64")) }
fn nm_table(lib: &Path) -> String {
    let o = Command::new(mingw().join("bin/llvm-nm")).arg(lib).stderr(std::process::Stdio::null()).output();
    crate::gen::exports_table(&o.map(|o| String::from_utf8_lossy(&o.stdout).into_owned()).unwrap_or_default())
}
/// A DLL's table (gen.rs): a kit's apis/i686/<dll>; in a checkout out/apis/i686/<dll>, made from llvm-mingw's import
/// library when it is not there yet (or was left empty by a build before llvm-mingw was there). Without llvm-mingw
/// this stops: a table left empty would build an app that does not know what its imports remove from the stack, and
/// stops at its first call (the hello32 image published with pisco 0.2.0 was built so)
pub fn api_table(root: &Path, dll: &str) -> R<Option<String>> {
    let kit = root.join("apis/i686");
    if kit.is_dir() { return crate::gen::kit_table(&kit, dll); }
    let cache = root.join("out/apis/i686");
    std::fs::create_dir_all(&cache).map_err(|e| format!("{}: {e}", cache.display()))?;
    let (f, libs) = (cache.join(dll), mingw().join("i686-w64-mingw32/lib"));
    let lib = libs.join(format!("lib{}.a", dll.strip_suffix(".dll").unwrap_or(dll)));
    let empty = std::fs::metadata(&f).map(|m| m.len() == 0).unwrap_or(false);
    if !f.is_file() || (empty && lib.is_file()) {
        if !libs.is_dir() { return Err(format!("no llvm-mingw in MINGW={} (tools/setup-toolchain.sh mingw): a 32-bit app's imports need its import libraries, to know what each removes from the stack", mingw().display())); }
        let t = if lib.is_file() { nm_table(&lib) } else { String::new() };
        let tmp = cache.join(format!("{dll}.tmp{}", std::process::id()));
        std::fs::write(&tmp, t).map_err(|e| format!("{}: {e}", tmp.display()))?;
        std::fs::rename(&tmp, &f).map_err(|e| format!("{}: {e}", f.display()))?;
    }
    crate::gen::kit_table(&cache, dll)
}
/// Every import library's table, into `out` (a kit's apis/i686): one file a DLL, none for a library that exports nothing
pub fn api_tables(out: &Path) -> R<()> {
    let libs = mingw().join("i686-w64-mingw32/lib");
    if !libs.is_dir() { return Err(format!("no llvm-mingw in MINGW={} (tools/setup-toolchain.sh mingw)", mingw().display())); }
    std::fs::create_dir_all(out).map_err(|e| format!("{}: {e}", out.display()))?;
    for e in std::fs::read_dir(&libs).map_err(|e| format!("{}: {e}", libs.display()))?.filter_map(|e| e.ok()) {
        let n = e.file_name().to_string_lossy().into_owned();
        let Some(dll) = n.strip_prefix("lib").and_then(|n| n.strip_suffix(".a")) else { continue };
        let t = nm_table(&e.path());
        if !t.is_empty() { std::fs::write(out.join(format!("{dll}.dll")), t).map_err(|e| format!("{}: {e}", out.display()))?; }
    }
    Ok(())
}
