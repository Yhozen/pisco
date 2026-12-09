// SPDX-License-Identifier: GPL-2.0-or-later
// What runs a build's tools (docs/folded.md#bp1-pisco-in-phases): every program `pisco build` starts (the lifter, clang
// for a compile, a link or its `--version`, wasm-ld, curl, node, hermesc, pisco run) is a Job handed to a Runner.
// natively (native.rs) the Runner starts processes, as pisco always did; in a page (`pisco page`, page.rs) it runs
// nothing: it writes the jobs down for the tab's JavaScript to run, and the build goes on from what they left.
#![deny(clippy::disallowed_methods)]
use crate::recipe::R;
use serde_json::{json, Value};
use std::path::{Path, PathBuf};
use std::sync::Mutex;

/// One program to run: `argv[0]` is the program (its path on this machine), `tool` what it is ("lifter", "clang",
/// "wasm-ld", "curl", "node", "hermesc", "pisco"). `log`: where its stdout then its stderr are written; `then`: what
/// is done after it succeeds, in order (a file renamed into place, an empty file that says it is done)
#[derive(Clone, Debug)]
pub struct Job { pub tool: &'static str, pub what: String, pub argv: Vec<String>, pub cwd: Option<PathBuf>, pub env: Vec<(String, Option<String>)>,
    pub inputs: Vec<PathBuf>, pub outputs: Vec<PathBuf>, pub log: Option<PathBuf>, pub then: Vec<Then> }
#[derive(Clone, Debug)]
pub enum Then { Rename(PathBuf, PathBuf), Touch(PathBuf) }
impl Job {
    pub fn new(tool: &'static str, program: &Path, what: impl Into<String>) -> Job {
        Job { tool, what: what.into(), argv: vec![program.to_string_lossy().into_owned()], cwd: None, env: Vec::new(), inputs: Vec::new(), outputs: Vec::new(), log: None, then: Vec::new() }
    }
    pub fn arg(mut self, a: impl AsRef<std::ffi::OsStr>) -> Job { self.argv.push(a.as_ref().to_string_lossy().into_owned()); self }
    pub fn args<I: IntoIterator<Item = S>, S: AsRef<std::ffi::OsStr>>(mut self, a: I) -> Job { for x in a { self = self.arg(x); } self }
    pub fn cwd(mut self, d: &Path) -> Job { self.cwd = Some(d.to_path_buf()); self }
    pub fn env(mut self, k: &str, v: impl Into<String>) -> Job { self.env.push((k.into(), Some(v.into()))); self }
    /// a variable of pisco's own environment the program does not get
    pub fn env_remove(mut self, k: &str) -> Job { self.env.push((k.into(), None)); self }
    pub fn input(mut self, p: &Path) -> Job { self.inputs.push(p.to_path_buf()); self }
    pub fn output(mut self, p: &Path) -> Job { self.outputs.push(p.to_path_buf()); self }
    pub fn log(mut self, p: &Path) -> Job { self.log = Some(p.to_path_buf()); self }
    pub fn then(mut self, t: Then) -> Job { self.then.push(t); self }
    /// As JSON for a caller that runs it (docs/building-in-the-page.md#the-jobs)
    pub fn to_json(&self, id: usize, phase: &str) -> Value {
        let p = |v: &[PathBuf]| v.iter().map(|x| x.to_string_lossy().into_owned()).collect::<Vec<_>>();
        json!({ "id": id, "phase": phase, "tool": self.tool, "what": self.what, "argv": self.argv, "cwd": self.cwd, "env": self.env.iter().cloned().collect::<std::collections::BTreeMap<_, _>>(),
            "inputs": p(&self.inputs), "outputs": p(&self.outputs), "log": self.log,
            "then": self.then.iter().map(|t| match t { Then::Rename(a, b) => json!({ "rename": [a, b] }), Then::Touch(a) => json!({ "touch": a }) }).collect::<Vec<_>>() })
    }
    /// The `then` steps, done by whoever ran the job (the native runner here)
    pub fn finish(&self) -> R<()> {
        for t in &self.then {
            match t {
                Then::Rename(a, b) => std::fs::rename(a, b).map_err(|e| format!("{}: {e}", b.display()))?,
                Then::Touch(a) => std::fs::write(a, b"").map_err(|e| format!("{}: {e}", a.display()))?,
            }
        }
        Ok(())
    }
}
/// What a job did: its exit status (None: killed, or not run yet) and what it printed. `deferred`: written down for
/// another to run (a page's runner); nothing of it is there yet
pub struct Out { pub ok: bool, pub code: Option<i32>, pub stdout: Vec<u8>, pub stderr: Vec<u8>, pub deferred: bool }

pub trait Runner: Sync {
    /// One job, waited for, with what it printed
    fn run(&self, job: Job) -> R<Out>;
    /// Jobs that may run side by side; with a step, each one finished is a piece of it (`already` pieces needed no
    /// job). The first failures are the error
    fn run_all(&self, jobs: Vec<Job>, step: Option<(&crate::events::Step, usize)>) -> R<()>;
    /// A download (curl) whose file is followed as it grows
    fn fetch(&self, job: Job, step: &crate::events::Step, dst: &Path, total: Option<u64>) -> R<Out>;
    /// Jobs written down and not run (a page's runner): the build stops at the end of its phase
    fn pending(&self) -> usize { 0 }
    /// Of those, the ones of phases up to `p`
    fn pending_upto(&self, _p: Phase) -> usize { 0 }
    /// The phase the build is in: a page's runner says which phase each job is for
    fn phase(&self, _p: Phase) {}
    /// What the 32-bit import library of a DLL exports (gen.rs): a kit's table, or natively one made with llvm-nm
    fn api_table(&self, root: &Path, dll: &str) -> R<Option<String>>;
}

/// The phases of a build, in order (build.rs; `pisco page <phase>`)
#[derive(Clone, Copy, PartialEq, Eq, PartialOrd, Ord, Debug)]
pub enum Phase { Prepare, Lift, Compile, Link, Pack }
impl Phase {
    pub const ALL: [Phase; 5] = [Phase::Prepare, Phase::Lift, Phase::Compile, Phase::Link, Phase::Pack];
    pub fn name(self) -> &'static str { match self { Phase::Prepare => "prepare", Phase::Lift => "lift", Phase::Compile => "compile", Phase::Link => "link", Phase::Pack => "pack" } }
    pub fn from_name(s: &str) -> Option<Phase> { Phase::ALL.into_iter().find(|p| p.name() == s) }
}

/// The page's runner: runs nothing. A job of a tool the tab runs (the lifter, clang, wasm-ld) is written down with
/// its phase; `clang --version` is answered from the request; any other tool is refused (the tab fetches nothing and
/// runs no node). `progress`: for each batch of a step, the pieces already done (kept) and of how many, as the
/// step's first progress says natively
pub struct PageRunner { pub clang_version: Option<String>, pub jobs: Mutex<Vec<(Phase, Job)>>, pub now: Mutex<Phase>, pub progress: Mutex<Vec<(&'static str, usize, usize)>> }
impl PageRunner {
    pub fn new(clang_version: Option<String>) -> PageRunner { PageRunner { clang_version, jobs: Mutex::new(Vec::new()), now: Mutex::new(Phase::Prepare), progress: Mutex::new(Vec::new()) } }
    fn keep(&self, job: Job) -> R<()> {
        if !matches!(job.tool, "lifter" | "clang" | "wasm-ld") { return Err(format!("{} ({}): not run in a page", job.tool, job.what)); }
        let p = *self.now.lock().unwrap();
        self.jobs.lock().unwrap().push((p, job));
        Ok(())
    }
}
impl Runner for PageRunner {
    fn run(&self, job: Job) -> R<Out> {
        if job.tool == "clang" && job.argv.get(1).map(String::as_str) == Some("--version") {
            let v = self.clang_version.clone().ok_or("the request has no clang_version: run `clang --version` and give its first line")?;
            return Ok(Out { ok: true, code: Some(0), stdout: format!("{v}\n").into_bytes(), stderr: Vec::new(), deferred: false });
        }
        self.keep(job)?;
        Ok(Out { ok: false, code: None, stdout: Vec::new(), stderr: Vec::new(), deferred: true })
    }
    fn run_all(&self, jobs: Vec<Job>, step: Option<(&crate::events::Step, usize)>) -> R<()> {
        if let Some((s, already)) = step { self.progress.lock().unwrap().push((s.id(), already, already + jobs.len())); }
        for j in jobs { self.keep(j)?; }
        Ok(())
    }
    fn fetch(&self, job: Job, _step: &crate::events::Step, _dst: &Path, _total: Option<u64>) -> R<Out> { Err(format!("{}: a page fetches no input: give the file", job.what)) }
    fn pending(&self) -> usize { self.jobs.lock().unwrap().len() }
    fn pending_upto(&self, p: Phase) -> usize { self.jobs.lock().unwrap().iter().filter(|(q, _)| *q <= p).count() }
    fn phase(&self, p: Phase) { *self.now.lock().unwrap() = p; }
    /// A kit's tables (apis/i686), or in a checkout the ones a native build made (out/apis/i686): llvm-nm is not run here
    fn api_table(&self, root: &Path, dll: &str) -> R<Option<String>> {
        let kit = root.join("apis/i686");
        if kit.is_dir() { return crate::gen::kit_table(&kit, dll); }
        crate::gen::kit_table(&root.join("out/apis/i686"), dll)?.map(Some).ok_or(format!("{dll}: no table of its 32-bit import library in {} (a native build makes it; a kit has every one)", root.join("out/apis/i686").display()))
    }
}
