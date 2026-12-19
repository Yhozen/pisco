// SPDX-License-Identifier: GPL-2.0-or-later
// `pisco page <phase> <request.json>` (not in the usage: the tab's builder runs it, docs/building-in-the-page.md#the-jobs):
// one phase of `pisco build` (prepare, lift, compile, link, pack) with a runner that runs nothing. What the phase
// needs run (the lifter, clang, the link) is written as jobs on stdout, as JSON; the caller runs them, then asks for
// the next phase, which goes on from what they left in the cache. pisco itself runs no process and no thread here
// (it is built for wasm32-wasip1 and runs on the tab's WASI).
#![deny(clippy::disallowed_methods)]
use crate::build::{self, Opts, Tools};
use crate::recipe::{self, R};
use crate::runner::{PageRunner, Phase};
use serde_json::{json, Value};
use std::path::{Path, PathBuf};

/// What a page may build (docs/building-in-the-page.md#what-is-decided): pinned, dropped files on a base the bundle
/// has; no [warmup], no [shaders] translate or pipelines, no wasm64, no copy steps, no folder input
fn check(root: &Path, r: &recipe::Recipe) -> R<()> {
    let base = recipe::load_base(root, &r.from)?;
    let no = |why: &str| Err(format!("{}: {why}: not built in a page", r.name));
    if r.shaders.is_some() { return no("[warmup] runs the app"); }
    if !r.translate.is_empty() { return no("[shaders] translate runs node"); }
    if r.pipelines.is_some() { return no("[shaders] pipelines is not tried in a page"); }
    if r.width != "wasm32" { return no("width = \"wasm64\""); }
    if !r.source.adds.is_empty() { return no("a copy step takes a folder"); }
    if r.inputs.iter().any(|i| i.folder) { return no("a folder input"); }
    if matches!(base.os.as_str(), "microvm" | "react-native") { return no(&format!("{} is not a base the page builds", base.reference())); }
    // (a Linux drive has links, and WASI's symlink is not there in a page's file system: refused before it fails)
    if cfg!(target_os = "wasi") && base.os == "linux" { return no(&format!("{}'s drive has links, which this file system does not make", base.reference())); }
    Ok(())
}

pub fn cmd(root: &Path, args: &[String]) -> R<()> {
    let usage = || format!("usage: pisco page <{}> <request.json>", Phase::ALL.map(|p| p.name()).join(" | "));
    let (Some(phase), Some(req)) = (args.first(), args.get(1)) else { return Err(usage()) };
    let stop = Phase::from_name(phase).ok_or_else(usage)?;
    let req: Value = serde_json::from_slice(&std::fs::read(req).map_err(|e| format!("{req}: {e}"))?).map_err(|e| format!("{req}: {e}"))?;
    let s = |k: &str| req[k].as_str().map(PathBuf::from);
    let root = s("root").unwrap_or(root.to_path_buf());
    crate::kit::require(&root)?;
    let dir = s("recipe").ok_or("the request names no recipe (a folder)")?;
    let r = recipe::load_recipe(&dir)?;
    check(&root, &r)?;
    let with: Vec<(String, PathBuf)> = req["inputs"].as_object().into_iter().flatten().filter_map(|(k, v)| Some((k.clone(), PathBuf::from(v.as_str()?)))).collect();
    if let Some(i) = r.inputs.iter().find(|i| !with.iter().any(|(k, _)| k.eq_ignore_ascii_case(&i.id))) { return Err(format!("input {}: the request does not give it (inputs: {{ \"{}\": <path> }})", i.id, i.id)); }
    let tools = &req["tools"];
    let tool = |k: &str, d: &str| PathBuf::from(tools[k].as_str().unwrap_or(d));
    let run = PageRunner::new(tools["clang_version"].as_str().map(String::from));
    let clang = tool("clang", "clang");
    let t = Tools { root: root.clone(), clang_version: build::clang_version(&clang, &run)?, clang, lifter: tool("lifter", "lifter"), lifter_hash: crate::kit::lifter_hash_of(&root)?, wasm64: None };
    let o = Opts { recipe: dir, source: None, out: s("out"), cache: s("cache"), compare: None, lock: false, files_only: false, keep_inputs: false, yes: false, with };
    let manifest = build::build_with(&root, &o, &run, Some(t), stop)?;
    let jobs = run.jobs.into_inner().unwrap();
    let progress: Vec<Value> = run.progress.into_inner().unwrap().into_iter().map(|(s, done, of)| json!({ "step": s, "done": done, "of": of })).collect();
    let next = Phase::ALL.into_iter().find(|p| *p > stop).filter(|_| manifest.is_none());
    let out = json!({ "phase": stop.name(), "next": next.map(|p| p.name()), "app": r.name,
        "jobs": jobs.iter().enumerate().map(|(i, (p, j))| j.to_json(i, p.name())).collect::<Vec<_>>(),
        "progress": progress, "manifest": manifest.map(|d| format!("sha256:{d}")) });
    println!("{out}");
    Ok(())
}
