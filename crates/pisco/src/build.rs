// SPDX-License-Identifier: GPL-2.0-or-later
// pisco build: a recipe and the user's own installer -> an app image (docs/images.md).
//   1. the installer, checked by its sha256, is extracted (crates/pisco/src/installers.rs) into the cache, once per installer
//   2. the app's images are lifted and the lifted C compiled, once per lift key: the digest of the images' bytes,
//      the lifter (its version and the hash of its sources), rt/cpu.h and rt/modules.h, the lifter's options,
//      clang's version and the flags
//   3. the runtime's sources (the base's core and the recipe's libraries) are compiled, once per source and flags
//   4. the module is linked (once per set of objects), the file layers written as tars, the config and the manifest
// The cache is out/pisco-cache (--cache): what is in it only saves time, an image never depends on it.
// The build goes in phases (runner.rs Phase): prepare (the recipe, the inputs, the extraction, [files], the tree and
// its lock, the lift's arguments), lift, compile (the lifted C and the runtime), link, pack. Every program it starts
// is a job for a Runner: natively a process (native.rs); for `pisco page` (page.rs) a job written down, which the
// tab runs before it asks for the next phase. Each part of the build is kept in the cache once whole, so a phase
// asked for again finds what the earlier ones made and goes on from there. Nothing here starts a process or a thread
// itself (clippy's disallowed-methods: crates/pisco/clippy.toml).
#![deny(clippy::disallowed_methods)]
use crate::census::Census;
use crate::oci::{self, Layout, Tree, LAYER, LOCAL, MODULE, ROLE, TITLE};
use crate::recipe::{self, Base, Pin, RegData, Recipe, R};
use crate::runner::{Job, Phase, Runner, Then};
use serde_json::json;
use std::collections::{BTreeMap, BTreeSet};
use std::path::{Path, PathBuf};
use std::time::Instant;

pub struct Opts { pub recipe: PathBuf, pub source: Option<PathBuf>, pub out: Option<PathBuf>, pub cache: Option<PathBuf>, pub compare: Option<PathBuf>,
    /// --lock: write the recipe's lock (recipe.lock) from this build
    pub lock: bool,
    /// --files-only: the app's files only, extracted and checked against the lock; nothing is compiled
    pub files_only: bool,
    /// keep a pinned file input in the store's inputs (pisco install), so that the next install finds it
    pub keep_inputs: bool,
    /// --yes: an input may be fetched from its url without asking
    pub yes: bool,
    /// inputs named on the command line: --input <id>=<path> (and --with <ID>=<folder>), matched without regard to case
    pub with: Vec<(String, PathBuf)> }
/// What a file of the builder's machine is on a drive with modes and links (`modes`: a Linux drive) or without:
/// its target if it is a link, else a file and whether it is executable (its bytes are read when they are needed,
/// a MiB at a time: oci::file_sha256, the layer's tar)
pub enum Found { Link(String), File(bool) }
pub fn found(p: &Path, modes: bool) -> R<Found> {
    let m = io(std::fs::symlink_metadata(p), p)?;
    if modes && m.file_type().is_symlink() { return Ok(Found::Link(io(std::fs::read_link(p), p)?.to_string_lossy().into_owned())); }
    let exec = modes && executable(&io(std::fs::metadata(p), p)?);
    Ok(Found::File(exec))
}
/// Whether the owner may run a file (WASI's files have no modes: none is)
#[cfg(unix)]
fn executable(m: &std::fs::Metadata) -> bool { use std::os::unix::fs::PermissionsExt; m.permissions().mode() & 0o100 != 0 }
#[cfg(not(unix))]
fn executable(_: &std::fs::Metadata) -> bool { false }
#[cfg(unix)]
pub fn symlink(target: &str, at: &Path) -> std::io::Result<()> { std::os::unix::fs::symlink(target, at) }
/// (on Windows a symlink needs a right most accounts have not; a junction, a link to a folder by its whole path, does
/// not: the store's link to its blobs is one)
#[cfg(windows)]
pub fn symlink(target: &str, at: &Path) -> std::io::Result<()> {
    let to = at.parent().unwrap_or(Path::new(".")).join(target);
    if !to.is_dir() { return Err(std::io::ErrorKind::Unsupported.into()); }
    let o = std::process::Command::new("cmd").args(["/C", "mklink", "/J"]).arg(std::path::absolute(at)?).arg(crate::kit::named(to.canonicalize()?)).output()?;
    if o.status.success() { Ok(()) } else { Err(std::io::Error::other(String::from_utf8_lossy(&o.stderr).trim().to_string())) }
}
/// (a link is a Linux drive's: a page does not build one)
#[cfg(not(any(unix, windows)))]
pub fn symlink(_: &str, _: &Path) -> std::io::Result<()> { Err(std::io::ErrorKind::Unsupported.into()) }
/// This process's id in the names of what it makes half way. Under WASI there is none: a page builds one app at a
/// time, and its phases, each a process of its own, take up the same half-made parts
pub fn pid() -> u32 { if cfg!(target_os = "wasi") { 1 } else { std::process::id() } }
/// Whether the process `pid` has ended (kill(pid, 0) fails with ESRCH); under WASI none is known to have
#[cfg(unix)]
pub fn ended(p: i32) -> bool { p as u32 != pid() && unsafe { libc::kill(p, 0) } != 0 && std::io::Error::last_os_error().raw_os_error() == Some(libc::ESRCH) }
#[cfg(not(unix))]
pub fn ended(_: i32) -> bool { false }
fn digest_line(rel: &str, p: &Path, modes: bool) -> R<(String, char, String)> {
    Ok(match found(p, modes)? { Found::Link(t) => (rel.to_string(), 'l', t), Found::File(x) => (rel.to_string(), if x { 'x' } else { 'f' }, oci::file_sha256(p)?) })
}
/// The files of a folder (`fs`: walk_as) that `names` say, in their order: found by the same name, else without regard
/// to case. Each with the name it was asked by, the one it is hashed and placed under: a copy of the app whose names
/// differ only in case is the same input. A name that ends in "/" is a folder: every file below it, by the folder's
/// name in `names` and the file's own path below it, in the order of those
fn selected<'a>(dir: &Path, names: &[String], fs: &'a [(String, PathBuf)]) -> R<Vec<(String, &'a (String, PathBuf))>> {
    let mut out = Vec::new();
    for n in names {
        if n.ends_with('/') {
            let mut below: Vec<_> = fs.iter().filter(|(r, _)| r.get(..n.len()).is_some_and(|p| p.eq_ignore_ascii_case(n))).map(|f| (format!("{n}{}", &f.0[n.len()..]), f)).collect();
            if below.is_empty() { return Err(format!("{}: has no file in {n}", dir.display())); }
            below.sort_by(|a, b| a.0.cmp(&b.0));
            let mut seen = BTreeMap::new();   // (a disk that tells case apart may hold both; Windows' has one of them)
            for (r, _) in &below { if let Some(o) = seen.insert(r.to_ascii_lowercase(), r) { return Err(format!("{}: {o} and {r} are one name on Windows", dir.display())); } }
            out.extend(below);
        } else { out.push((n.clone(), fs.iter().find(|(r, _)| r == n).or_else(|| fs.iter().find(|(r, _)| r.eq_ignore_ascii_case(n))).ok_or(format!("{}: has no {n}", dir.display()))?)); }
    }
    Ok(out)
}
/// A folder's tree digest (docs/spec/image.md#the-tree-digest), over `only` of its files when they are named; with
/// `modes`, its links and executable bits count (a Linux drive)
pub fn folder_digest(dir: &Path, only: Option<&[String]>, modes: bool) -> R<String> {
    let (mut fs, mut ds) = (Vec::new(), Vec::new()); walk_as(dir, "", &mut fs, &mut ds, modes)?;
    let mut e: Vec<(String, char, String)> = Vec::new();
    match only {
        Some(names) => for (n, (_, p)) in selected(dir, names, &fs)? { e.push(digest_line(&n, p, modes)?); },
        None => { for d in ds { e.push((d, 'd', "-".into())); } for (rel, p) in fs { e.push(digest_line(&rel, &p, modes)?); } }
    }
    Ok(oci::tree_digest(&e))
}
/// A folder input's sha256: its tree digest, or the one with its files under the folder's own names for them, when that
/// is the one the recipe pins
fn folder_sha(dir: &Path, only: Option<&[String]>, modes: bool, pin: &Pin) -> R<String> {
    let sha = folder_digest(dir, only, modes)?;
    let (Some(names), Pin::Sha256(l)) = (only, pin) else { return Ok(sha) };
    if l.contains(&sha) { return Ok(sha); }
    let (mut fs, mut ds) = (Vec::new(), Vec::new()); walk_as(dir, "", &mut fs, &mut ds, modes)?;
    let own: Vec<String> = selected(dir, names, &fs)?.into_iter().map(|(_, (rel, _))| rel.clone()).collect();
    let own = folder_digest(dir, Some(&own), modes)?;
    Ok(if l.contains(&own) { own } else { sha })
}
/// Whether an input's sha256 is one the recipe accepts; what to say if it is not pinned
fn check_pin(pin: &Pin, sha: &str, what: &str) -> R<()> {
    match pin {
        Pin::Sha256(l) if !l.iter().any(|w| w == sha) => Err(format!("{what}: sha256 {sha}, the recipe wants {}: not the input the recipe is for", l.join(" or "))),
        Pin::Sha256(_) => { say(&format!("input: {what} has the recipe's sha256")); Ok(()) }
        Pin::BuiltBy(b) => { say(&format!("input: {what} is built here by {b} (it has {sha}): not pinned")); Ok(()) }
        Pin::Unpinned(why) => { say(&format!("input: {what} is not pinned ({why}); it has {sha}")); Ok(()) }
    }
}
/// The store's inputs: a file input by its sha256 (docs/images.md#the-store)
fn input_cache() -> PathBuf { crate::store::home().join("inputs/sha256") }
/// Where an input is when the command line does not say: beside the recipe (`file`), in the store's inputs (by one of
/// its sha256s), in the person's Steam libraries ([input.steam]), or fetched from its `url` into the store's inputs.
/// The input is checked by its caller
fn locate(r: &Recipe, i: &recipe::Input, yes: bool, run: &dyn Runner) -> R<PathBuf> {
    let beside = r.dir.join(&i.file);
    if beside.exists() { return Ok(beside); }
    let shas: &[String] = match &i.pin { Pin::Sha256(l) => l, _ => &[] };
    if !i.folder { if let Some(p) = shas.iter().map(|h| input_cache().join(h)).find(|p| p.is_file()) { say(&format!("input: {} from the store's inputs ({})", i.id, p.display())); return Ok(p); } }
    if let Some(s) = &i.steam { if let Some(p) = from_steam(i, s)? { return Ok(p); } }
    if !i.urls.is_empty() { return fetch_input(r, i, shas, yes, run); }
    // a folder the recipe names that is not there yet: its own message, from the build (a built_by input)
    if i.folder && matches!(i.pin, Pin::BuiltBy(_)) { return Ok(beside); }
    let pin = match &i.pin { Pin::Sha256(l) => format!("sha256 {}", l.join(" or ")), Pin::BuiltBy(b) => format!("made by {b}"), Pin::Unpinned(w) => format!("any version: {w}") };
    Err(format!("input {id}: {file} is not beside the recipe{store}. Give it: --input {id}=<path to {file}> ({pin}{wh}){steam}",
        id = i.id, file = i.file, store = if i.folder { "" } else { ", nor in the store's inputs" }, wh = i.where_.as_ref().map(|w| format!("; where: {w}")).unwrap_or_default(), steam = steam_text(i)))
}
/// For the message of an input that is not here: what Steam has in its place, and how to get the recipe's from Steam
fn steam_text(i: &recipe::Input) -> String {
    let Some(s) = &i.steam else { return String::new() };
    let why = match (crate::steam::others_text(s), crate::steam::libraries().len()) {
        (Some(o), _) => format!("but {o}. Get the recipe's"),
        (None, 0) => "and none of Steam's libraries on this computer has it (no Steam found: PISCO_STEAM names its folder): get it".into(),
        (None, n) => format!("and none of Steam's libraries on this computer has it ({n} looked in: pisco steam lists them): get it"),
    };
    format!("\n  it is Steam's app {}, {why} {}", s.app, crate::steam::how_to_get(s))
}
/// An input in the person's Steam libraries: the best place Steam has it (crates/pisco/src/steam.rs), said, with what
/// Steam says of its version; None when no library has it
fn from_steam(i: &recipe::Input, s: &recipe::SteamRef) -> R<Option<PathBuf>> {
    let Some(f) = crate::steam::best(s) else { return Ok(None) };
    if i.folder != f.path.is_dir() { return Err(format!("input {}: Steam's app {} has {} at {}: a {}, the recipe wants a {}", i.id, s.app, s.path, f.path.display(), if f.path.is_dir() { "folder" } else { "file" }, if i.folder { "folder" } else { "file" })); }
    if f.how == "installed" && !f.complete { say(&format!("warning: Steam has not finished installing or updating app {} (its StateFlags): its files may not all be there", s.app)); }
    let build = f.build.as_ref().map(|b| format!(", Steam's build {b}")).unwrap_or_default();
    say(&format!("input: {} from Steam ({} app {}{build}): {} ({})", i.id, if f.how == "depot" { "the downloaded depot of" } else { "installed" }, s.app, f.path.display(), crate::steam::why(s, &f)));
    if let (Some(want), Some(has)) = (&s.manifest, &f.manifest) { if want != has { say(&format!("input: {}: Steam has manifest {has} of depot {}, the recipe was checked with {want}: another version of the game, checked as any input is", i.id, s.depot.unwrap_or(0))); } }
    Ok(Some(f.path))
}
/// An input fetched from its publisher (its `url`s, in order: docs/spec/recipe.md#inputs), as the AUR's sources are:
/// first the user is asked (--yes answers; with no terminal to ask on, it is refused); a server that says another
/// size than the recipe's is not downloaded from; what is downloaded is kept only if its sha256 is the recipe's
fn fetch_input(r: &Recipe, i: &recipe::Input, shas: &[String], yes: bool, run: &dyn Runner) -> R<PathBuf> {
    let size = i.size.map(|n| format!("{n} bytes ({:.1} MB)", n as f64 / 1e6)).unwrap_or("its size is not said".into());
    let wh = i.where_.as_ref().map(|w| format!("\npisco:   where: {w}")).unwrap_or_default();
    let urls = i.urls.iter().enumerate().map(|(n, u)| format!("\npisco:   {} {u}", if n == 0 { "from" } else { "  or" })).collect::<String>();
    let text = format!("{}: input {} ({}) is not on this machine: its recipe says where it can be fetched, {size}{urls}{wh}", r.name, i.id, i.file);
    if crate::events::json() { say(&text.replace("\npisco: ", "\n")); } else { eprintln!("pisco: {text}"); }
    if !yes {
        use std::io::IsTerminal;
        if !std::io::stdin().is_terminal() { return Err(format!("{}: input {} is fetched only when you say so, and there is no terminal to ask on: run again with --yes, or give the file (--input {}=<path>)", r.name, i.id, i.id)); }
        eprint!("pisco: fetch it? [y/N] ");
        let mut a = String::new(); let _ = std::io::stdin().read_line(&mut a);
        if !matches!(a.trim(), "y" | "Y" | "yes") { return Err(format!("{}: input {} not fetched (--input {}=<path> gives the file)", r.name, i.id, i.id)); }
    }
    let dir = input_cache(); io(std::fs::create_dir_all(&dir), &dir)?;
    let tmp = dir.join(format!(".fetch{}", pid()));
    let mut why = Vec::new();
    for url in &i.urls {
        let _ = std::fs::remove_file(&tmp);
        // the size first, from the headers alone (the last answer after redirects): another size is not downloaded
        if let Some(want) = i.size {
            let h = run.run(Job::new("curl", Path::new("curl"), url.clone()).args(["-sSIL", "--proto", "=https,http", "--max-time", "60", url]))?;
            let text = String::from_utf8_lossy(&h.stdout);
            let last = text.split("\r\n\r\n").filter(|b| b.trim_start().starts_with("HTTP/")).last().unwrap_or("");
            let status = last.split_whitespace().nth(1).and_then(|c| c.parse::<u32>().ok()).unwrap_or(0);
            let len = last.lines().find_map(|l| l.split_once(':').filter(|(k, _)| k.trim().eq_ignore_ascii_case("content-length")).and_then(|(_, v)| v.trim().parse::<u64>().ok()));
            if !h.ok && status == 0 { why.push(format!("{url}: does not answer ({})", String::from_utf8_lossy(&h.stderr).trim())); continue; }
            if status == 404 || status == 410 { why.push(format!("{url}: {status}, a dead link")); continue; }
            if status == 200 { if let Some(n) = len.filter(|n| *n != want) { why.push(format!("{url}: the server says {n} bytes, the recipe {want}: not downloaded")); continue; } }
        }
        say(&format!("input: {} fetched from {url}", i.id));
        let step = crate::events::step("fetch", json!({ "from": "publisher", "input": i.id, "url": url, "host": url.split("://").nth(1).and_then(|h| h.split('/').next()).unwrap_or(""), "total": i.size }));
        let progress = !crate::events::json() && std::io::IsTerminal::is_terminal(&std::io::stderr());
        let mut c = Job::new("curl", Path::new("curl"), url.clone()).args(["-fL", "--proto", "=https,http", if progress { "--progress-bar" } else { "-sS" }]);
        if let Some(n) = i.size { c = c.args(["--max-filesize", &n.to_string()]); }
        let st = run.fetch(c.arg("-o").arg(&tmp).arg(url).output(&tmp), &step, &tmp, i.size)?;
        if !st.ok { why.push(format!("{url}: could not be fetched (curl: {})", st.code.unwrap_or(-1))); continue; }
        step.done();
        let sha = crate::toolchain::sha256_file(&tmp)?;
        if !shas.contains(&sha) { let _ = std::fs::remove_file(&tmp); why.push(format!("{url} gave sha256 {sha}, the recipe wants {}: not kept", shas.join(" or "))); continue; }
        let dst = dir.join(&sha); io(std::fs::rename(&tmp, &dst), &dst)?;
        return Ok(dst);
    }
    let _ = std::fs::remove_file(&tmp);
    Err(format!("input {}: not fetched:\n  {}\n  give it with --input {}=<path to {}>{}", i.id, why.join("\n  "), i.id, i.file, i.where_.as_ref().map(|w| format!(" (where: {w})")).unwrap_or_default()))
}
/// A pinned file input kept in the store's inputs: a hard link when it can be, else a copy
fn keep_input(src: &Path, sha: &str) -> R<()> {
    let dir = input_cache(); io(std::fs::create_dir_all(&dir), &dir)?;
    let dst = dir.join(sha);
    if dst.exists() || src.starts_with(&dir) { return Ok(()); }
    let tmp = dir.join(format!(".keep{}", pid()));
    let _ = std::fs::remove_file(&tmp);
    if std::fs::hard_link(src, &tmp).is_err() { io(std::fs::copy(src, &tmp), &tmp)?; }
    io(std::fs::rename(&tmp, &dst), &dst)
}
/// [[input.beside]]: the files an input reads beside it (an installer's .bin slices: docs/spec/recipe.md#files-beside-an-input),
/// each found in the input's folder by its name (without regard to case), else in the store's inputs by its sha256; its
/// size checked, then its sha256 (and kept in the store's inputs with `keep`). Each one's name (the recipe's) and place
fn beside_files(i: &recipe::Input, src: &Path, keep: bool) -> R<Vec<(String, PathBuf)>> {
    if i.beside.is_empty() { return Ok(Vec::new()); }
    let dir = src.parent().filter(|d| !d.as_os_str().is_empty()).unwrap_or(Path::new("."));
    let here: Vec<std::fs::DirEntry> = io(std::fs::read_dir(dir), dir)?.filter_map(|e| e.ok()).collect();
    let names = i.beside.iter().map(|b| b.file.as_str()).collect::<Vec<_>>().join(", ");
    let mut out = Vec::new();
    for b in &i.beside {
        let p = here.iter().find(|e| e.file_name().to_string_lossy().eq_ignore_ascii_case(&b.file)).map(|e| e.path())
            .or_else(|| Some(input_cache().join(&b.sha256)).filter(|p| p.is_file()))
            .ok_or(format!("input {}: {} is not beside {} (in {}), nor in the store's inputs: it reads its data from the files beside it ({names}); put them in its folder",
                i.id, b.file, src.display(), dir.display()))?;
        let size = io(std::fs::metadata(&p), &p)?.len();
        if size != b.size { return Err(format!("input {}: {}: {size} bytes, the recipe says {}: {}", i.id, p.display(), b.size, if size < b.size { "cut short (a download that did not finish?)" } else { "not the file the recipe is for" })); }
        let sha = crate::toolchain::sha256_file(&p)?;
        if sha != b.sha256 { return Err(format!("input {}: {}: sha256 {sha}, the recipe wants {}: not the file the recipe is for", i.id, p.display(), b.sha256)); }
        if keep { keep_input(&p, &sha)?; }
        out.push((b.file.clone(), p));
    }
    say(&format!("input {}: the files beside it ({names}) have the recipe's sizes and sha256s", i.id));
    Ok(out)
}
/// Whether the app's drive has modes and links (a Linux drive: docs/spec/image.md#files)
fn modes(r: &Recipe) -> bool { matches!(r.platform.as_str(), "linux-x64" | "ps5") }
fn bound<'a>(with: &'a [(String, PathBuf)], id: &str) -> Option<&'a PathBuf> { with.iter().find(|(n, _)| n.eq_ignore_ascii_case(id)).map(|x| &x.1) }

pub fn say(s: &str) { if crate::events::json() { crate::events::emit(json!({ "event": "log", "text": s })); } else { eprintln!("pisco: {s}"); } }
fn io<T>(r: std::io::Result<T>, what: &Path) -> R<T> { r.map_err(|e| format!("{}: {e}", what.display())) }
const TARGET: &[&str] = &["--target=wasm32-wasip1-threads", "-matomics", "-mbulk-memory", "-msimd128", "-mnontrapping-fptoint", "-msign-ext"];
/// clang's target: wasm32, or with `wasm64` (the folder of tools/setup-toolchain.sh wasm64's C library) wasm64
fn target(t: &Tools) -> Vec<String> {
    let mut f: Vec<String> = TARGET.iter().map(|s| s.to_string()).collect();
    if let Some(w) = &t.wasm64 { f[0] = "--target=wasm64-wasip1-threads".into(); f.insert(1, format!("--sysroot={}", w.join("sysroot").display())); f.insert(2, format!("-resource-dir={}", w.join("resource").display())); }
    f
}

/// `wasm64`: a recipe's [hints.pisco] width = "wasm64" (docs/memory.md): what is compiled and linked is for a 64-bit memory
pub struct Tools { pub root: PathBuf, pub clang: PathBuf, pub clang_version: String, pub lifter: PathBuf, pub lifter_hash: String, pub wasm64: Option<PathBuf> }
pub fn tools(root: &Path, run: &dyn Runner) -> R<Tools> {
    // the wasi-sdk of this machine (Linux or macOS, x86-64 or arm64): packaging/toolchain.lock's, fetched when a build first needs it
    let wasi = crate::toolchain::wasi_sdk(root)?;
    let clang = wasi.join("bin/clang");
    let clang_version = clang_version(&clang, run).map_err(|e| format!("{e} (WASI_SDK says another wasi-sdk)"))?;
    let (lifter, lifter_hash) = crate::kit::lifter(root)?;
    Ok(Tools { root: root.to_path_buf(), clang, clang_version, lifter, lifter_hash, wasm64: None })
}
/// The first line of `clang --version` (in every lift key and compile key, and in the config)
pub fn clang_version(clang: &Path, run: &dyn Runner) -> R<String> {
    let v = run.run(Job::new("clang", clang, "clang --version").arg("--version"))?;
    Ok(String::from_utf8_lossy(&v.stdout).lines().next().unwrap_or("").to_string())
}
pub fn home() -> PathBuf { PathBuf::from(std::env::var("HOME").unwrap_or_else(|_| "/".into())) }

/// A finished cache entry is renamed into place, so a build that stops leaves nothing half made
fn publish(tmp: &Path, dst: &Path) -> R<()> {
    if dst.exists() { let _ = std::fs::remove_dir_all(tmp); let _ = std::fs::remove_file(tmp); return Ok(()); }
    io(std::fs::rename(tmp, dst), dst)
}
fn tmp_name(p: &Path) -> PathBuf { let mut s = p.as_os_str().to_owned(); s.push(format!(".tmp{}", pid())); PathBuf::from(s) }
/// A stopped build's lifted C, kept to be taken up again (serve::sweep makes it of the build's <key>.tmp<pid>)
pub fn partial_name(p: &Path) -> PathBuf { let mut s = p.as_os_str().to_owned(); s.push(".partial"); PathBuf::from(s) }

// ---- 1. the source ----
/// `times`: a zip step's files' modification times (seconds since 1970), by their path here; any other file has none.
/// `dir`: the extraction's folder in the cache; `cabinets`: a cab step read a cabinet (not a zip)
/// (`read`: the inputs `cab` steps read, their sha256 by their ids)
pub struct Extracted { pub cabinets: bool, pub files: BTreeMap<String, PathBuf>, pub dirs: Vec<String>, pub app_guest: String, pub added: Vec<String>, pub times: BTreeMap<PathBuf, u64>, pub dir: PathBuf, pub read: BTreeMap<String, String> }
fn walk(dir: &Path, rel: &str, files: &mut Vec<(String, PathBuf)>, dirs: &mut Vec<String>) -> R<()> { walk_as(dir, rel, files, dirs, false) }
/// With `links`, a symbolic link is an entry of its own (a Linux drive's), not what it points to
fn walk_as(dir: &Path, rel: &str, files: &mut Vec<(String, PathBuf)>, dirs: &mut Vec<String>, links: bool) -> R<()> {
    let mut es: Vec<_> = io(std::fs::read_dir(dir), dir)?.filter_map(|e| e.ok()).collect();
    es.sort_by_key(|e| e.file_name());
    for e in es {
        let name = e.file_name().to_string_lossy().into_owned();
        let r = if rel.is_empty() { name.clone() } else { format!("{rel}/{name}") };
        let link = links && e.file_type().map(|t| t.is_symlink()).unwrap_or(false);
        if !link && e.path().is_dir() { dirs.push(r.clone()); walk_as(&e.path(), &r, files, dirs, links)?; } else { files.push((r, e.path())); }
    }
    Ok(())
}
/// A zip entry's modification time in seconds since 1970, from its central directory record at `o` (docs/spec/image.md#files):
/// the NTFS extra field's (0x000a, tag 1: a FILETIME), else the extended timestamp's (0x5455), else the DOS date and
/// time read as UTC. 0 when there is none (or it is before 1970)
fn zip_time(z: &[u8], o: usize) -> u64 {
    let u16at = |a: usize| z.get(a..a + 2).map(|b| u16::from_le_bytes([b[0], b[1]]) as usize).unwrap_or(0);
    let (nlen, xlen) = (u16at(o + 28), u16at(o + 30));
    let extra = z.get(o + 46 + nlen..o + 46 + nlen + xlen).unwrap_or(&[]);
    let field = |id: u16| -> Option<&[u8]> {
        let mut k = 0;
        while k + 4 <= extra.len() {
            let (fid, len) = (u16::from_le_bytes([extra[k], extra[k + 1]]), u16::from_le_bytes([extra[k + 2], extra[k + 3]]) as usize);
            let body = extra.get(k + 4..k + 4 + len)?;
            if fid == id { return Some(body); }
            k += 4 + len;
        }
        None
    };
    if let Some(b) = field(0x000a) {   // 4 reserved bytes, then attributes: tag, size, value
        let mut k = 4;
        while k + 4 <= b.len() {
            let (tag, len) = (u16::from_le_bytes([b[k], b[k + 1]]), u16::from_le_bytes([b[k + 2], b[k + 3]]) as usize);
            if tag == 1 && len >= 24 && k + 12 <= b.len() {
                let ft = u64::from_le_bytes(b[k + 4..k + 12].try_into().unwrap());
                return (ft / 10_000_000).saturating_sub(11_644_473_600);
            }
            k += 4 + len;
        }
    }
    if let Some(b) = field(0x5455) { if b.len() >= 5 && b[0] & 1 != 0 { return i32::from_le_bytes([b[1], b[2], b[3], b[4]]).max(0) as u64; } }
    let (t, d) = (u16at(o + 12) as u64, u16at(o + 14) as u64);
    if d == 0 { return 0; }
    let (y, m, day) = (1980 + (d >> 9) as i64, ((d >> 5) & 15).clamp(1, 12) as i64, (d & 31).max(1) as i64);
    // days since 1970 of a civil date (Howard Hinnant's days_from_civil)
    let yy = if m <= 2 { y - 1 } else { y };
    let (era, yoe) = (yy.div_euclid(400), yy.rem_euclid(400));
    let doy = (153 * (if m > 2 { m - 3 } else { m + 9 }) + 2) / 5 + day - 1;
    let days = era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
    (days as u64) * 86400 + (t >> 11) * 3600 + ((t >> 5) & 63) * 60 + (t & 31) * 2
}
/// extract = "zip": the archive's files (stored or deflated) into `to`; with `root`, only those under that folder of
/// the archive, without it; with `only`, only those files and folders (paths below `root`: a folder takes everything
/// below it), each where the archive has it. A name that leaves the folder (absolute, or with ..) is refused.
/// Returns each file's modification time (zip_time), by its path below `to`. The archive is read where it is: its
/// central directory, then each entry (one file's bytes in memory at a time, not the archive's). Zip64 (an archive or
/// an entry of 4 GiB and more) is refused.
pub fn unzip(src: &Path, root: Option<&str>, only: &[String], to: &Path) -> R<Vec<(String, u64)>> { unzip_as(src, root, only, false, to) }
/// With `files`, `only` are files alone, found without regard to case (a cab step's, as in a cabinet)
fn unzip_as(src: &Path, root: Option<&str>, only: &[String], files: bool, to: &Path) -> R<Vec<(String, u64)>> {
    use std::io::{Read, Seek, SeekFrom};
    let mut file = io(std::fs::File::open(src), src)?;
    let len = io(file.metadata(), src)?.len();
    let mut read_at = |at: u64, n: usize| -> R<Vec<u8>> {
        let mut b = vec![0u8; n];
        io(file.seek(SeekFrom::Start(at)), src)?;
        file.read_exact(&mut b).map_err(|_| format!("{}: not a zip archive (cut short)", src.display()))?;
        Ok(b)
    };
    // the end of central directory record: in the last 64 KiB + 22 bytes
    let lo = len.saturating_sub(65557);
    let tail = read_at(lo, (len - lo) as usize)?;
    let e = (0..tail.len().saturating_sub(21)).rev().find(|&o| tail[o..o + 4] == [0x50, 0x4b, 5, 6]).ok_or(format!("{}: not a zip archive", src.display()))?;
    let t16 = |o: usize| u16::from_le_bytes([tail[o], tail[o + 1]]) as usize;
    let t32 = |o: usize| u32::from_le_bytes([tail[o], tail[o + 1], tail[o + 2], tail[o + 3]]) as u64;
    let (count, cd_size, cd_at) = (t16(e + 10), t32(e + 12), t32(e + 16));
    if count == 0xffff || cd_size == 0xffff_ffff || cd_at == 0xffff_ffff { return Err(format!("{}: a zip64 archive (4 GiB or more, or 65,535 entries or more): not read", src.display())); }
    // the central directory, whole (its records only: a few hundred bytes a file)
    let z = read_at(cd_at, cd_size as usize)?;
    let u16at = |o: usize| -> R<usize> { z.get(o..o + 2).map(|b| u16::from_le_bytes([b[0], b[1]]) as usize).ok_or(format!("{}: not a zip archive (cut short)", src.display())) };
    let u32at = |o: usize| -> R<usize> { z.get(o..o + 4).map(|b| u32::from_le_bytes([b[0], b[1], b[2], b[3]]) as usize).ok_or(format!("{}: not a zip archive (cut short)", src.display())) };
    let mut o = 0;
    let mut n = 0; let mut times = Vec::new();
    for _ in 0..count {
        let rec = o;
        if u32at(o)? != 0x02014b50 { return Err(format!("{}: a broken central directory", src.display())); }
        let (flags, method, csize, size) = (u16at(o + 8)?, u16at(o + 10)?, u32at(o + 20)?, u32at(o + 24)?);
        let (nlen, xlen, clen, local) = (u16at(o + 28)?, u16at(o + 30)?, u16at(o + 32)?, u32at(o + 42)?);
        let name = String::from_utf8_lossy(z.get(o + 46..o + 46 + nlen).ok_or("zip: cut short")?).replace('\\', "/");
        o += 46 + nlen + xlen + clen;
        if flags & 1 != 0 { return Err(format!("{}: {name} is encrypted", src.display())); }
        if csize == 0xffff_ffff || size == 0xffff_ffff || local == 0xffff_ffff { return Err(format!("{}: {name}: a zip64 entry (4 GiB or more): not read", src.display())); }
        let rel = match root { Some(r) => match name.strip_prefix(r).and_then(|x| x.strip_prefix('/')) { Some(x) => x.to_string(), None => continue }, None => name.clone() };
        if rel.is_empty() { continue; }
        let takes = |o: &String| if files { rel.eq_ignore_ascii_case(o) } else { rel.trim_end_matches('/') == o || rel.starts_with(&format!("{o}/")) };
        if !only.is_empty() && !only.iter().any(takes) { continue; }
        if rel.starts_with('/') || rel.split('/').any(|p| p == ".." || p.contains(':')) { return Err(format!("{}: {name} leaves the folder", src.display())); }
        let dst = to.join(rel.trim_end_matches('/'));
        if name.ends_with('/') { io(std::fs::create_dir_all(&dst), &dst)?; continue; }
        let lh = read_at(local as u64, 30).map_err(|_| format!("{}: {name} cut short", src.display()))?;
        let data_at = local as u64 + 30 + u16::from_le_bytes([lh[26], lh[27]]) as u64 + u16::from_le_bytes([lh[28], lh[29]]) as u64;
        if data_at + csize as u64 > len { return Err(format!("{}: {name} cut short", src.display())); }
        let raw = read_at(data_at, csize)?;
        let data = match method {
            0 => raw,
            8 => miniz_oxide::inflate::decompress_to_vec(&raw).map_err(|e| format!("{}: {name}: {e:?}", src.display()))?,
            m => return Err(format!("{}: {name}: compression method {m} (only stored and deflate are read)", src.display())),
        };
        if data.len() != size { return Err(format!("{}: {name}: {} bytes, the archive says {size}", src.display(), data.len())); }
        if let Some(p) = dst.parent() { io(std::fs::create_dir_all(p), p)?; }
        io(std::fs::write(&dst, data), &dst)?;
        times.push((rel.clone(), zip_time(&z, rec)));
        n += 1;
    }
    if let Some(o) = only.iter().find(|o| if files { !times.iter().any(|(t, _)| t.eq_ignore_ascii_case(o)) } else { !to.join(o).exists() }) { return Err(format!("{}: files: {o} is not {} the archive", src.display(), if files { "a file of" } else { "in" })); }
    if n == 0 { return Err(format!("{}: no files{}", src.display(), root.map(|r| format!(" under {r}/")).unwrap_or_default())); }
    Ok(times)
}
/// extract = "wise": a Wise installer (or a zip around one: its one .exe), its files to the app's folder;
/// extract = "installshield-setup": an InstallShield setup program, its files to the app's folder, those of its Disk1
/// folder without it. With [[extract]] installshield, the InstallShield setup among them is read instead and its file
/// groups go where the recipe says
fn unwise(r: &Recipe, src: &Path, tmp: &Path) -> R<()> {
    let mut exe = io(std::fs::read(src), src)?;
    if r.source.extract == "installshield-setup" {
        let files = crate::installers::installshield_setup(&exe).map_err(|e| format!("{}: {e}", src.display()))?;
        // (where they are in the program: hundreds of MB, held once)
        let files: Vec<(String, &[u8])> = files.into_iter().map(|(rel, at)| (if rel.get(..6).is_some_and(|d| d.eq_ignore_ascii_case("Disk1/")) { rel[6..].to_string() } else { rel }, &exe[at])).collect();
        return place_setup(r, src, tmp, &files);
    }
    if exe.starts_with(b"PK\x03\x04") {
        let z = tmp.join("zip");
        unzip(src, None, &[], &z)?;
        let (mut fs, mut ds) = (Vec::new(), Vec::new()); walk(&z, "", &mut fs, &mut ds)?;
        let exes: Vec<_> = fs.iter().filter(|(n, _)| n.to_ascii_lowercase().ends_with(".exe")).collect();
        if exes.len() != 1 { return Err(format!("{}: [[extract]] wise wants a zip with one .exe in it ({} found)", src.display(), exes.len())); }
        exe = io(std::fs::read(&exes[0].1), &exes[0].1)?;
        io(std::fs::remove_dir_all(&z), &z)?;
    }
    let files = crate::installers::wise(&exe).map_err(|e| format!("{}: {e}", src.display()))?;
    drop(exe);
    place_setup(r, src, tmp, &files.iter().map(|(rel, d)| (rel.clone(), d.as_slice())).collect::<Vec<_>>())
}
/// An installer's files (wise, installshield-setup) to the app's folder, or, with [[extract]] installshield, the
/// file groups of the InstallShield setup among them
fn place_setup<'a>(r: &Recipe, src: &Path, tmp: &Path, files: &[(String, &'a [u8])]) -> R<()> {
    let app = tmp.join("app");
    let create = |rel: &str| -> R<std::fs::File> {
        let dst = app.join(rel);
        if let Some(p) = dst.parent() { io(std::fs::create_dir_all(p), p)?; }
        io(std::fs::File::create(&dst), &dst)
    };
    let Some(groups) = &r.source.installshield else {
        for (rel, data) in files { io(std::io::Write::write_all(&mut create(rel)?, data), &app.join(rel))?; }
        return Ok(());
    };
    let find = |n: &str| files.iter().find(|(rel, _)| rel.eq_ignore_ascii_case(n)).map(|(_, d)| *d);
    let hdr = find("data1.hdr").ok_or(format!("{}: [[extract]] installshield, but the installer has no data1.hdr", src.display()))?;
    let vol = |n: u16| -> R<&'a [u8]> { find(&format!("data{n}.cab")).ok_or(format!("the installer has no data{n}.cab")) };
    let loose = |n: &str, size: usize| -> R<&'a [u8]> {
        // by name: the size the file table gives such a file is not always the size of the file the setup finds
        let m: Vec<_> = files.iter().filter(|(rel, _)| rel.rsplit('/').next().unwrap().eq_ignore_ascii_case(n)).collect();
        let exact: Vec<_> = m.iter().filter(|(_, d)| d.len() == size).collect();
        match (m.as_slice(), exact.as_slice()) {
            (_, [(_, d)]) | ([(_, d)], _) => Ok(d),
            ([], _) => Err(format!("{n}: a file the setup copies from beside itself, and the installer has none of that name")),
            _ => Err(format!("{n}: the installer has {} files of that name", m.len())),
        }
    };
    let mut unknown = BTreeSet::new();
    crate::installers::installshield(hdr, &vol, &loose, &mut |f| {
        let Some(to) = groups.get(&f.group) else { unknown.insert(f.group.clone()); return Ok(None) };
        if to == "-" { return Ok(None); }
        let mut rel = to.replace('\\', "/");
        for part in [f.dir.as_str(), f.name.as_str()] { if part.is_empty() { continue; } if !rel.is_empty() { rel.push('/'); } rel.push_str(part); }
        let rel = rel.replace('\\', "/");
        if rel.split('/').any(|p| p.is_empty() || p == ".." || p == "." || p.contains(':')) { return Err(format!("{}: a path that leaves the app's folder", f.name)); }
        create(&rel).map(Some)
    }).map_err(|e| format!("{}: InstallShield: {e}", src.display()))?;
    if !unknown.is_empty() { return Err(format!("{}: InstallShield file groups the recipe does not place: {} (say where each goes in the installshield step's groups, \"-\" for none)", src.display(), unknown.into_iter().map(|g| format!("\"{g}\"")).collect::<Vec<_>>().join(", "))); }
    Ok(())
}
/// [[extract]] copy: each file from its folder input (--input <id>=<folder>, or $<ID>), found without regard to case;
/// returns (where it goes on C:, its path here) and the material of the cache key (names and sha256s)
fn added(r: &Recipe, with: &[(String, PathBuf)]) -> R<(Vec<(String, PathBuf)>, String)> {
    let (mut out, mut key) = (Vec::new(), String::new());
    for a in &r.source.adds {
        let var = a.from.to_ascii_uppercase().replace('-', "_");
        let its = r.inputs.iter().find(|i| i.id == a.from);
        let mut dir = bound(with, &a.from).cloned().or_else(|| std::env::var_os(&var).map(PathBuf::from)).or_else(|| its.map(|i| r.dir.join(&i.file)).filter(|p| p.is_dir()));
        if let (None, Some(i)) = (&dir, its) { if let Some(s) = &i.steam { dir = from_steam(i, s)?; } }
        let dir = dir.ok_or_else(|| format!("input {0}: say where its folder is: pisco build --input {0}=<folder> (or the environment variable {var}{1}){2}", a.from,
            its.and_then(|i| i.where_.as_ref()).map(|w| format!("; where: {w}")).unwrap_or_default(), its.map(steam_text).unwrap_or_default()))?;
        check_pin(&a.pin, &folder_sha(&dir, Some(&a.files), modes(r), &a.pin)?, &format!("{} ({})", dir.display(), a.from))?;
        let to = recipe::drive_path(&a.to)?;
        let list: Vec<_> = io(std::fs::read_dir(&dir), &dir)?.filter_map(|e| e.ok()).collect();
        for f in &a.files {
            let p = list.iter().find(|e| e.file_name().to_string_lossy().eq_ignore_ascii_case(f)).map(|e| e.path()).ok_or(format!("[[extract]] copy {f}: not in {} (input {})", dir.display(), a.from))?;
            key.push_str(&format!("{to}/{f} {}\n", oci::file_sha256(&p)?));
            out.push((format!("{to}/{f}"), p));
        }
    }
    Ok((out, key))
}
fn extract(r: &Recipe, src: &Path, beside: &[(String, PathBuf)], sha: &str, cache: &Path, with: &[(String, PathBuf)]) -> R<Extracted> {
    let exe_guest = recipe::drive_path(&r.exe)?;
    let app_guest = match &r.source.app { Some(a) => recipe::drive_path(a)?, None => exe_guest.rsplit_once('/').map(|x| x.0.to_string()).unwrap_or_default() };
    // added files go into the extraction (the lifter takes the DLLs it finds beside the exe): its key says which
    let (adds, add_key) = added(r, with)?;
    let suffix = if adds.is_empty() { String::new() } else { format!("-add-{}", &oci::sha256(add_key.as_bytes())[..16]) };
    // A file selection is in the cache key too. Folder selections used to be checked but not applied: never
    // reuse those extractions, which can hold a user's settings or key alongside the selected game files.
    let only = if r.source.extract == "folder" {
        r.primary.files.as_ref().map(|f| format!("-only-{}", &oci::sha256(f.join("\n").as_bytes())[..16])).unwrap_or_default()
    } else if r.source.only.is_empty() { String::new() } else { format!("-only-{}", &oci::sha256(format!("{:?}\n{}", r.source.root, r.source.only.join("\n")).as_bytes())[..16]) };
    // so are an installshield step's groups: they choose which of the setup's files are placed, and where
    let groups = r.source.installshield.as_ref().map(|g| format!("-groups-{}", &oci::sha256(format!("{g:?}").as_bytes())[..16])).unwrap_or_default();
    // an innosetup step's language chooses a GOG Galaxy installer's files: it is in the folder's name too
    let language = r.source.language.as_deref().unwrap_or(crate::installers::LANGUAGE);
    let lang = if r.source.extract == "innosetup" { format!("-{language}") } else { String::new() };
    let dir = cache.join("extract").join(format!("{sha}-{}{lang}{only}{groups}{suffix}", r.source.extract));
    let t = Instant::now();
    let step = crate::events::step("unpack", json!({ "kind": r.source.extract }));
    // a zip's files' times are kept beside them, in TIMES ("<seconds>\t<path>" a line); an extraction made before
    // pisco kept them is made again
    let zip = r.source.extract == "zip";
    if dir.is_dir() && zip && !dir.join(TIMES).is_file() { io(std::fs::remove_dir_all(&dir), &dir)?; }
    // an extraction a build took into a layer (a large app's: KEEP_EXTRACTION) is made again; so is a folder's whose
    // links are no longer the folder's files
    if dir.join(CONSUMED).exists() || (dir.is_dir() && r.source.extract == "folder" && !links_current(&dir.join("app"), src)) { io(std::fs::remove_dir_all(&dir), &dir)?; }
    if dir.is_dir() { say(&format!("extract: cached ({})", dir.display())); step.cached(); } else {
        let tmp = tmp_name(&dir); let _ = std::fs::remove_dir_all(&tmp); io(std::fs::create_dir_all(&tmp), &tmp)?;
        let mut times = Vec::new();
        match r.source.extract.as_str() {
            // read inside pisco, as innoextract 1.9 gives it (crates/pisco/src/installers.rs): no outside tool
            "innosetup" => { crate::installers::innosetup(src, &r.primary.file, beside, &tmp, language).map_err(|e| format!("{}: {e}", src.display()))?; }
            "file" => {
                let name = exe_guest.rsplit('/').next().unwrap();
                io(std::fs::create_dir_all(tmp.join("app")), &tmp)?;
                io(std::fs::copy(src, tmp.join("app").join(name)), src)?;
            }
            "folder" => { // the folder's files go to the exe's folder ({app}), as they are
                if !src.is_dir() { return Err(format!("{}: [[extract]] folder wants a folder", src.display())); }
                let (mut fs, mut ds) = (Vec::new(), Vec::new()); walk_as(src, "", &mut fs, &mut ds, modes(r))?;
                if let Some(names) = &r.primary.files {
                    fs = selected(src, names, &fs)?.into_iter().map(|(n, (_, p))| (n, p.clone())).collect();
                    let mut parents = BTreeSet::new();
                    for (rel, _) in &fs {
                        let mut parent = rel.as_str();
                        while let Some((p, _)) = parent.rsplit_once('/') { parents.insert(p.to_string()); parent = p; }
                    }
                    ds = parents.into_iter().collect();
                }
                for d in ds { io(std::fs::create_dir_all(tmp.join("app").join(&d)), &tmp)?; }
                io(std::fs::create_dir_all(tmp.join("app")), &tmp)?;
                let mut copied = 0;
                for (rel, p) in fs {
                    let dst = tmp.join("app").join(&rel);
                    // a link stays a link on a Linux drive (its target as written); a file is linked where the cache is on
                    // the folder's disk (no second copy of an app of gigabytes: links_current), else copied with its mode
                    match found(&p, modes(r))? { Found::Link(t) => io(symlink(&t, &dst), &dst)?, Found::File(..) => { if std::fs::hard_link(&p, &dst).is_err() {
                        // (a file there already, as where two names that differ in case are one, is a link to the
                        // user's own: replaced, never written through)
                        let _ = std::fs::remove_file(&dst);
                        io(std::fs::copy(&p, &dst), &p)?; copied += 1;
                    } } }
                }
                if copied > 0 { say(&format!("extract: {copied} files copied (the cache is not on the folder's disk, so they could not be linked)")); }
            }
            "zip" => { times = unzip(src, r.source.root.as_deref(), &r.source.only, &tmp.join("app"))?; }
            "wise" | "installshield-setup" => unwise(r, src, &tmp)?,
            x => return Err(format!("[[extract]] {x}: not a first step")),
        }
        for (guest, host) in &adds {
            let rel = if guest.eq_ignore_ascii_case(&app_guest) { "" } else { match guest.get(..app_guest.len() + 1) { Some(p) if p.eq_ignore_ascii_case(&format!("{app_guest}/")) => &guest[app_guest.len() + 1..], _ => return Err(format!("[[source.add]] {guest}: files are added in the app's folder ({app_guest}) or under it")) } };
            let dst = tmp.join("app").join(rel);
            if let Some(p) = dst.parent() { io(std::fs::create_dir_all(p), p)?; }
            // (a folder's file there is a link to the user's own: replaced, never written through)
            let _ = std::fs::remove_file(&dst);
            io(std::fs::copy(host, &dst), host)?;
            times.retain(|(t, _)| t != rel);   // a file the user adds has no time of its own
        }
        if zip { let t: String = times.iter().map(|(p, s)| format!("{s}\tapp/{p}\n")).collect(); io(std::fs::write(tmp.join(TIMES), t), &tmp)?; }
        publish(&tmp, &dir)?;
        say(&format!("extract: {} with {} ({:.1} s)", src.display(), r.source.extract, t.elapsed().as_secs_f64()));
        step.done();
    }
    // innoextract's folders are the installer's constants ({app} -> app): each goes where the recipe says
    let (mut files, mut dirs) = (BTreeMap::new(), Vec::new());
    let mut times = BTreeMap::new();
    if zip {
        let t = io(std::fs::read_to_string(dir.join(TIMES)), &dir.join(TIMES))?;
        for l in t.lines() { if let Some((s, p)) = l.split_once('\t') { times.insert(dir.join(p), s.parse().unwrap_or(0)); } }
    }
    for e in io(std::fs::read_dir(&dir), &dir)?.filter_map(|e| e.ok()) {
        let top = e.file_name().to_string_lossy().into_owned();
        if top == TIMES || top == CONSUMED { continue; }
        let guest = if top == "app" { app_guest.clone() } else {
            match r.source.map.get(&top) { Some(p) if p == "-" => continue, Some(p) => recipe::drive_path(p)?, None => return Err(format!("the installer has files in {{{top}}}: say where they go in the first step's map = {{ {top} = 'C:\\...' }}")) }
        };
        let (mut fs, mut ds) = (Vec::new(), Vec::new());
        walk_as(&e.path(), "", &mut fs, &mut ds, modes(r))?;
        let join = |rel: &str| if guest.is_empty() { rel.to_string() } else if rel.is_empty() { guest.clone() } else { format!("{guest}/{rel}") };
        dirs.push(join("")); for d in ds { dirs.push(join(&d)); }
        for (rel, host) in fs { files.insert(join(&rel), host); }
    }
    let (mut cabinets, mut read) = (false, BTreeMap::new());
    for c in &r.source.cabs {
        cabinets |= uncab(c, with, &mut files, &mut dirs, &dir, crate::condition::Pc::of(&r.platform))?;
        if let Some(id) = &c.input { if let Some(p) = bound(with, id) { read.insert(id.clone(), crate::toolchain::sha256_file(p)?); } }
    }
    Ok(Extracted { cabinets, files, dirs, app_guest, added: add_key.lines().map(String::from).collect(), times, dir, read })
}
/// The file beside a zip's extraction that keeps its files' times
const TIMES: &str = ".times";
/// A large app's extraction (more files than this, in bytes) does not stay in the cache: its files are removed as its
/// layer's tar is written, so that the disk holds one copy of the app and not two (docs/images.md#large-apps). A
/// build then extracts it again; a folder's extraction is links, made again at once
pub const KEEP_EXTRACTION: u64 = 2 << 30;
/// In an extraction a build has begun to take into a layer: another build extracts again rather than find it short
const CONSUMED: &str = ".consumed";
/// The bytes of the files that are the extraction's own (not [files]' nor a cabinet's, kept beside it)
fn extraction_bytes(ex: &Extracted) -> u64 {
    ex.files.values().filter(|h| h.starts_with(&ex.dir)).filter_map(|h| std::fs::symlink_metadata(h).ok()).filter(|m| m.is_file()).map(|m| m.len()).sum()
}
/// Whether a folder's extraction made of links (extract = "folder") is still the folder's: each file that is a link
/// there is the same file as the folder's (its device and inode), which may spell its name in another case (selected).
/// A copy (the cache on another disk) is not checked
#[cfg(unix)]
fn links_current(app: &Path, src: &Path) -> bool {
    use std::os::unix::fs::MetadataExt;
    let (mut fs, mut ds) = (Vec::new(), Vec::new());
    if walk_as(app, "", &mut fs, &mut ds, true).is_err() { return false; }
    fs.iter().all(|(rel, p)| match std::fs::symlink_metadata(p) {
        Ok(m) if m.is_file() && m.nlink() > 1 => [Some(src.join(rel)), find_ci(src, rel)].into_iter().flatten().any(|p| std::fs::symlink_metadata(p).is_ok_and(|o| o.dev() == m.dev() && o.ino() == m.ino())),
        Ok(_) => true,
        Err(_) => false,
    })
}
#[cfg(not(unix))]
fn links_current(_: &Path, _: &Path) -> bool { true }
/// What read this recipe's installers (the config's build.tools: provenance, not identity): the readers inside pisco
fn tool_versions(r: &Recipe, ex: &Extracted) -> serde_json::Value {
    let mut m = serde_json::Map::new();
    if r.source.extract == "innosetup" { m.insert("innosetup".into(), json!(format!("pisco {} (the inno crate {})", crate::kit::VERSION, crate::installers::INNO))); }
    if ex.cabinets { m.insert("cab".into(), json!(format!("pisco {} (the cab crate {})", crate::kit::VERSION, crate::installers::CAB))); }
    serde_json::Value::Object(m)
}
/// recipe.lock (docs/spec/recipe.md#the-lock): checked when it is there; written with --lock, for a recipe whose
/// inputs are all pinned
fn lock(r: &Recipe, tree: &str, files: usize, write: bool) -> R<()> {
    let path = r.dir.join("recipe.lock");
    let want = format!("sha256:{tree}");
    if write {
        if let Some(i) = r.inputs.iter().find(|i| !matches!(i.pin, Pin::Sha256(_))) { return Err(format!("--lock: input {} is not pinned by a sha256, so the app's files are this machine's: a lock would not hold elsewhere", i.id)); }
        let text = format!("# recipe.lock: the tree digest of the app's files that this recipe's inputs gave (docs/spec/recipe.md#the-lock).\n# Written by `pisco build --lock`; any conforming builder must give the same.\nschema = 1\ntree = \"{want}\"\nfiles = {files}\n");
        io(std::fs::write(&path, text), &path)?;
        say(&format!("lock: {} written: tree {want}, {files} files", path.display()));
        return Ok(());
    }
    if !path.is_file() { return Ok(()); }
    let t: toml::Table = io(std::fs::read_to_string(&path), &path)?.parse().map_err(|e| format!("{}: {e}", path.display()))?;
    if t.get("schema").and_then(|v| v.as_integer()) != Some(1) { return Err(format!("{}: schema = 1 expected", path.display())); }
    let got = t.get("tree").and_then(|v| v.as_str()).ok_or(format!("{}: no tree", path.display()))?;
    if got != want { return Err(format!("{}: the app's files have tree digest {want} ({files} files), the lock says {got} ({}): not the files the recipe gave when it was locked", path.display(), t.get("files").and_then(|v| v.as_integer()).map(|n| format!("{n} files")).unwrap_or_default())); }
    say(&format!("lock: the app's files are the lock's ({want})"));
    Ok(())
}
/// [[extract]] cab: files taken out of a cabinet the installer carries (read inside pisco: installers::cab), or out of
/// a zip archive it carries (an id Tech pack), once per archive and list, into a folder of their own beside the
/// extraction's. Whether it was a cabinet
fn uncab(c: &recipe::Cab, with: &[(String, PathBuf)], files: &mut BTreeMap<String, PathBuf>, dirs: &mut Vec<String>, extracted: &Path, pc: Option<crate::condition::Pc>) -> R<bool> {
    // (an input's: what names it in the cache is its sha256, which its bytes were checked by before: cab_inputs)
    let (cab, cab_guest) = match &c.input {
        Some(id) => { let p = bound(with, id).cloned().ok_or(format!("input {id}: not given"))?; let sha = crate::toolchain::sha256_file(&p)?; (Some(p), format!("input {sha}")) }
        None => (None, recipe::drive_path(&c.cab)?),
    };
    let to = recipe::drive_path(&c.to)?;
    let cab = if let Some(p) = cab { p } else { files.iter().find(|(g, _)| g.eq_ignore_ascii_case(&cab_guest)).map(|x| x.1.clone()).ok_or(format!("[[extract]] cab {}: not among the installer's files", c.cab))? };
    // (the PC too: which of a bundle's packages are read depends on it)
    let key = oci::sha256(format!("{cab_guest}\n{}\n\n{pc:?}\n", c.files.join("\n")).as_bytes());
    let mut name = extracted.as_os_str().to_owned(); name.push(format!("-cab-{}", &key[..16]));
    let dir = PathBuf::from(name);
    let wanted: Vec<String> = c.files.iter().map(|f| f.replace('\\', "/")).collect();
    // a zip archive placed by an earlier step (an id Tech pack, .pk3 / .pk4) is read as the zip step reads one
    let mut head = [0u8; 4];
    let zip = std::fs::File::open(&cab).and_then(|mut f| std::io::Read::read_exact(&mut f, &mut head)).is_ok() && head == *b"PK\x03\x04";
    if !dir.is_dir() {
        let step = crate::events::step("unpack", json!({ "kind": "cab" }));
        let tmp = tmp_name(&dir); let _ = std::fs::remove_dir_all(&tmp); io(std::fs::create_dir_all(&tmp), &tmp)?;
        if zip { unzip_as(&cab, None, &wanted, true, &tmp).map_err(|e| format!("[[extract]] cab {}: {e}", c.cab))?; }
        else { crate::installers::cab(&cab, &wanted, &tmp, pc).map_err(|e| format!("[[extract]] cab {}: {e}", c.cab))?; }
        publish(&tmp, &dir)?;
        say(&format!("extract: {} from {}", c.files.join(" "), c.cab));
        step.done();
    }
    for f in &wanted {
        // by the archive's name for it, in the archive's folders
        let host = find_ci(&dir, f).filter(|p| p.is_file()).ok_or(format!("[[extract]] cab {f}: not a file of {}", c.cab))?;
        let n = host.strip_prefix(&dir).unwrap().to_string_lossy().into_owned();
        files.insert(if to.is_empty() { n } else { format!("{to}/{n}") }, host);
    }
    if !dirs.contains(&to) { dirs.push(to); }
    Ok(!zip)
}
/// The inputs `cab` steps read ([[extract]] cab, input = "<id>"), each found as the first input is and checked by its
/// pin, added to what the command line gave (uncab reads them there)
fn cab_inputs(r: &Recipe, o: &Opts, run: &dyn Runner) -> R<Vec<(String, PathBuf)>> {
    let mut with = o.with.clone();
    for id in r.source.cabs.iter().filter_map(|c| c.input.as_ref()) {
        if *id == r.primary.id { return Err(format!("[[extract]] cab: input {id} is the one the first step unpacks")); }
        let i = r.inputs.iter().find(|i| i.id == *id).ok_or(format!("input {id}: not one of the recipe's"))?;
        let p = match bound(&with, id) { Some(p) => p.clone(), None => locate(r, i, o.yes, run)? };
        let sha = crate::toolchain::sha256_file(&p)?;
        check_pin(&i.pin, &sha, &format!("{} ({id})", p.display()))?;
        if o.keep_inputs && matches!(i.pin, Pin::Sha256(_)) { keep_input(&p, &sha)?; }
        with.retain(|(k, _)| !k.eq_ignore_ascii_case(id)); with.push((id.clone(), p));
    }
    Ok(with)
}
/// The extracted files of {app} against another copy of the same installation (a Wine prefix's)
fn compare(ex: &Extracted, other: &Path) -> R<()> {
    let (mut theirs, mut d) = (Vec::new(), Vec::new());
    walk(other, "", &mut theirs, &mut d)?;
    let ours: BTreeMap<String, &PathBuf> = ex.files.iter().filter_map(|(g, h)| g.strip_prefix(&format!("{}/", ex.app_guest)).map(|r| (r.to_string(), h))).collect();
    let (mut same, mut lines) = (0, Vec::new());
    for (rel, h) in &ours {
        match theirs.iter().find(|(r, _)| r == rel) {
            None => lines.push(format!("only in the installer: {rel}")),
            Some((_, p)) => { if oci::file_sha256(h)? == oci::file_sha256(p)? { same += 1 } else { lines.push(format!("differs: {rel} ({} bytes here, {} there)", h.metadata().map(|m| m.len()).unwrap_or(0), p.metadata().map(|m| m.len()).unwrap_or(0))) } }
        }
    }
    for (rel, _) in &theirs { if !ours.contains_key(rel) { lines.push(format!("only in {}: {rel}", other.display())); } }
    say(&format!("compare: {same} files equal to {}'s{}", other.display(), if lines.is_empty() { String::new() } else { format!("; {}", lines.len()) }));
    for l in lines { say(&format!("compare:   {l}")); }
    Ok(())
}

// ---- 2. lifting ----
pub struct Lifted { pub dir: PathBuf, pub bits: u32, pub low: u64, pub high: u64, pub linux: bool, pub os: String, pub imports: Vec<String>, pub key: String, pub objects: Vec<PathBuf> }
fn cflags(t: &Tools, cache: &Path, opt: &str, bits: u32, os: &str) -> Vec<String> {
    let linux = os == "linux";
    let mut f: Vec<String> = target(t);
    f.extend(["-mllvm", "-wasm-enable-sjlj"].map(String::from));
    // (a recipe's opt was checked when it was read; a base's is one word)
    f.extend(crate::recipe::opt_words(opt).unwrap_or_else(|_| vec![opt.to_string()]));
    f.extend(["-fno-strict-aliasing", "-Wno-everything"].map(String::from));
    // the compiler's memory analysis looks further than its defaults (tools/build-app.sh says why)
    for limit in ["-memdep-block-scan-limit=2000", "-memdep-block-number-limit=5000", "-dse-memoryssa-scanlimit=2000", "-dse-memoryssa-walklimit=1000", "-dse-memoryssa-defs-per-block-limit=50000", "-earlycse-mssa-optimization-cap=5000"] { f.extend(["-mllvm".to_string(), limit.to_string()]); }
    f.push(format!("-I{}", t.root.join("rt").display()));
    f.push(format!("-DGUEST_BITS={bits}"));
    if linux { f.push("-DGUEST_LINUX=1".into()); }
    // a DOS program (rt/dos): its interrupts, ports and segment registers are the runtime's calls (rt/cpu.h GUEST_DOS);
    // its memory starts at 0 (the interrupt table), so an access there is not undefined
    if os == "dos" { f.push("-DGUEST_DOS=1".into()); f.push("-fno-delete-null-pointer-checks".into()); }
    // no path of this machine in what is built: two checkouts give the same bytes
    f.push(format!("-ffile-prefix-map={}=/pisco-cache", cache.display()));
    f.push(format!("-ffile-prefix-map={}=/pisco", t.root.display()));
    f
}
/// What the lifter puts in the import table of the lifted C ("dll!name")
pub fn lifted_imports(title_c: &Path) -> R<Vec<String>> {
    let text = io(std::fs::read_to_string(title_c), title_c)?;
    let line = text.lines().find(|l| l.starts_with("const char*const import_names[]={")).ok_or("app.c has no import_names")?;
    let mut v: Vec<String> = line.split('"').skip(1).step_by(2).map(|s| s.to_string()).collect();
    v.sort(); v.dedup();
    Ok(v)
}
/// A path below `dir` ("main/gamex86.dll"), each part found without regard to case
fn find_ci(dir: &Path, rel: &str) -> Option<PathBuf> {
    let mut p = dir.to_path_buf();
    for part in rel.split('/').filter(|x| !x.is_empty()) {
        if part == ".." { return None; }
        let e = std::fs::read_dir(&p).ok()?.filter_map(|e| e.ok()).find(|e| e.file_name().to_string_lossy().eq_ignore_ascii_case(part))?;
        p = e.path();
    }
    Some(p)
}
/// The runtime's headers a platform's lifted C reads, for the lift key: the ones the lifter's C includes
/// (crates/lifter: main.rs for x86, atari2600.rs, rv64.rs, a64.rs), and every `#include "..."` they make, looked for
/// beside the including file and then in rt/ (clang's -I rt). Sorted by path below the checkout: (rt/<file>, path).
pub fn lift_headers(root: &Path, platform: &str) -> R<Vec<(String, PathBuf)>> {
    let start: &[&str] = match platform {
        "atari-2600" => &["atari-2600/atari.h", "modules.h"],
        "atari-800xl" => &["atari-800xl/a8.h", "modules.h"],
        "linux-rv64" => &["linux-rv64/rv64.h"],
        "linux-a64" => &["linux-a64/a64.h"],
        "dos" => &["cpu.h", "modules.h", "dos/real.h"],   // (a real-mode program's C reads the last: crates/lifter/src/dos16.rs)
        _ => &["cpu.h", "modules.h"],
    };
    let rt = std::path::absolute(root.join("rt")).map(|r| normal(&r)).map_err(|e| format!("{}: {e}", root.display()))?;
    let mut seen: BTreeMap<String, PathBuf> = BTreeMap::new();
    let mut todo: Vec<PathBuf> = start.iter().map(|h| rt.join(h)).collect();
    while let Some(p) = todo.pop() {
        let rel = format!("rt/{}", p.strip_prefix(&rt).map_err(|_| format!("{}: not under rt/", p.display()))?.to_string_lossy().replace('\\', "/"));
        if seen.contains_key(&rel) { continue; }
        let text = io(std::fs::read_to_string(&p), &p)?;
        seen.insert(rel, p.clone());
        for line in text.lines() {
            let Some(d) = line.trim_start().strip_prefix('#') else { continue };
            let Some(d) = d.trim_start().strip_prefix("include") else { continue };
            let Some(name) = d.trim_start().strip_prefix('"').and_then(|n| n.split('"').next()) else { continue };
            // (a quoted include found in neither place is a system header's: clang finds it, it is not ours)
            let near = p.parent().map(|d| d.join(name)).filter(|c| c.is_file());
            if let Some(c) = near.or_else(|| Some(rt.join(name)).filter(|c| c.is_file())) {
                todo.push(std::path::absolute(&c).map(|c| normal(&c)).unwrap_or(c));
            }
        }
    }
    Ok(seen.into_iter().collect())
}
/// a path without its `.` and `..` parts (an include of "../cpu.h" names the same file as "cpu.h")
fn normal(p: &Path) -> PathBuf {
    let mut out = PathBuf::new();
    for c in p.components() { match c { std::path::Component::ParentDir => { out.pop(); } std::path::Component::CurDir => {} c => out.push(c) } }
    out
}

/// The variables of the environment the lifter reads that change the C it writes (docs/speed.md; the RV64 and
/// AArch64 front ends' own): each one set is a line of the lift key, so a build with it is another lift. The first
/// four were the key's before the others were added, in this order; one unset adds nothing, so the key of a build
/// without them is what it was. All of them on every platform: the lifter picks its front end by the program's
/// machine (main.rs: `is_aarch64_elf`, `is_riscv64_elf`), not by the recipe, so a variable another front end reads
/// costs a lift again, never a wrong cache.
const LIFT_ENV: [&str; 28] = ["LIFTER_SKIP", "LIFTER_AGAIN", "LIFTER_AGAIN_ALL", "LIFTER_MUSTTAIL", "LIFTER_PART_BYTES", "LIFTER_LOCAL_REGS",
    "RV2C_CHUNK", "RV2C_LEAF", "RV2C_INLINE", "RV2C_BUDGET", "RV2C_EXPERIMENT_NORET", "RV2C_CALLX", "LIFTER_RV2C_NAMES",
    "A2C_NO_PFUNCS", "LIFTER_A2C_NAMES", "LIFTER_A64_JIT", "LIFTER_A64_ONLY", "LIFTER_A64_TARGETS", "LIFTER_A64_HLE", "LIFTER_A64_FLAGS",
    "LIFTER_A64_XREGS", "LIFTER_A64_IC", "LIFTER_A64_ICPROF", "LIFTER_A64_ICIN", "LIFTER_A64_NORET", "LIFTER_A64_LOCALS",
    "LIFTER_A64_MAXT", "LIFTER_A64_NOSEGS"];
/// The ones of LIFT_ENV whose value names a file the lifter reads (a JIT's profile, the routines the host does): its
/// line in the key has the file's sha256 too, so another file at the same path is another lift
const LIFT_ENV_FILES: [&str; 4] = ["LIFTER_A64_ONLY", "LIFTER_A64_TARGETS", "LIFTER_A64_HLE", "LIFTER_A64_IC"];
/// The ones it reads that change only what it says on stderr, write a file of their own, or change where (and how
/// often, LIFTER_A64_SERVE) it writes the same C: not in the key. A unit
/// test reads the lifter's sources and fails on a variable it reads that is in neither list (which list is a reading
/// of the lifter's code: the test cannot tell).
#[cfg_attr(not(test), allow(dead_code))]
const LIFT_ENV_NOT: [&str; 8] = ["LIFTER_DEBUG", "LIFTER_DEBUG_JMP", "LIFTER_LIST_JMP", "LIFTER_LIST_CHUNKS", "LIFTER_LIST_FLAGS", "PISCO_DOS_SPANS",
    "LIFTER_A64_SERVE", "LIFTER_A64_OUT"];
/// The lift key's lines for LIFT_ENV, `var` reading the environment (std::env::var_os)
fn lift_env_key(var: impl Fn(&str) -> Option<std::ffi::OsString>) -> String {
    LIFT_ENV.iter().filter_map(|v| var(v).map(|x| {
        let file = if LIFT_ENV_FILES.contains(v) && !x.is_empty() {
            match std::fs::read(&x) { Ok(d) => format!(" sha256 {}", oci::sha256(&d)), Err(_) => " unreadable".into() }
        } else { String::new() };
        format!("env {v}={}{file}\n", x.to_string_lossy())
    })).collect()
}

/// A program, or an exe and its DLLs, lifted and compiled. None: the lifter's job is written down (a page's build), and
/// nothing of the lift is there yet
fn lift(t: &Tools, r: &Recipe, exe: &Path, ex: &Extracted, cache: &Path, run: &dyn Runner) -> R<Option<Lifted>> {
    let dir = exe.parent().unwrap();
    // the images the lifter reads: the exe and every DLL beside it that is not builtin, and the DLLs the image puts in
    // C:\WINDOWS\system32 (a [[extract]] cab's), which it may import too: the lifter looks in their folders
    let mut images: Vec<(String, PathBuf)> = io(std::fs::read_dir(dir), dir)?.filter_map(|e| e.ok()).map(|e| (e.file_name().to_string_lossy().to_ascii_lowercase(), e.path()))
        .filter(|(n, p)| p == exe || (n.ends_with(".dll") && !r.dll.contains_key(n))
            // a DOS program's HMI sound drivers, which the lifter lifts with it (crates/lifter/src/dos.rs hmi_drivers)
            || (r.platform == "dos" && n.starts_with("hmi") && n.ends_with(".386") && n != "hmidet.386")).collect();
    let mut sys_dirs: Vec<PathBuf> = Vec::new();
    for (g, h) in &ex.files {
        let Some((folder, name)) = g.rsplit_once('/') else { continue };
        if folder.eq_ignore_ascii_case("WINDOWS/system32") && name.to_ascii_lowercase().ends_with(".dll") {
            images.push((format!("c:/windows/system32/{}", name.to_ascii_lowercase()), h.clone()));
            if let Some(p) = h.parent() { if !sys_dirs.iter().any(|d| d == p) { sys_dirs.push(p.to_path_buf()); } }
        }
    }
    // [code] load: DLLs the app loads itself, by their path below the exe's folder or their whole path
    let mut loads: Vec<String> = Vec::new();
    for l in &r.load {
        // by its path on the drive first: a file a cab step placed is kept beside the extraction, not in the exe's folder
        let (guest, rel) = recipe::loaded(&r.exe, l)?;
        let placed = ex.files.iter().find(|(g, _)| g.eq_ignore_ascii_case(&guest)).map(|(_, h)| h.clone());
        let host = placed.or_else(|| find_ci(dir, &rel)).ok_or(if l.contains(':') { format!("[code] load: {l}: not on the app's drive") } else { format!("[code] load: {l}: not in the app's folder (a DLL in another one is given by its whole path)") })?;
        loads.extend(["--load".into(), format!("{}={rel}", host.display())]);
        images.push((rel.to_ascii_lowercase(), host));
    }
    images.sort(); images.dedup_by(|a, b| a.0 == b.0);
    let mut key = format!("lifter {}\n", t.lifter_hash);
    for (n, p) in &images { key.push_str(&format!("image {n} {}\n", oci::file_sha256(p)?)); }
    let mut args: Vec<String> = vec!["--split".into(), r.split.to_string()];
    // a cartridge has no header to know it by: the platform says what it is (crates/lifter/src/atari2600.rs)
    if r.platform == "atari-2600" || r.platform == "atari-800xl" { args.extend(["--platform".into(), r.platform.clone()]); }
    for e in &r.entries { args.extend(["--entry".into(), format!("{e:x}")]); }
    if t.wasm64.is_some() { key.push_str("wasm64\n"); }
    if let Some(b) = r.base_address { args.extend(["--base".into(), format!("{b:x}")]); }
    for d in r.dll.keys() { args.extend(["--builtin".into(), d.clone()]); }
    if r.ordered { args.push("--ordered".into()); }
    if std::env::var_os("PISCO_TRACE_PC").is_some() { args.push("--trace-pc".into()); }   // each block notes its address (debugging a trap)
    let mut dll_dirs: Vec<String> = Vec::new();   // not in the key: where the files are differs between machines
    for d in &sys_dirs { dll_dirs.extend(["--dll-dir".into(), format!("{}=c:/WINDOWS/system32", d.display())]); }
    key.push_str(&format!("options {}\n", args.join(" ")));
    for l in &r.load { key.push_str(&format!("load {l}\n")); }
    for (h, p) in lift_headers(&t.root, &r.platform)? { key.push_str(&format!("{h} {}\n", oci::sha256(&io(std::fs::read(&p), &p)?))); }
    key.push_str(&format!("clang {}\nopt {}\n", t.clang_version, r.opt));
    // the lifter's own switches that change the C it writes (docs/speed.md): a build with one set is another lift
    key.push_str(&lift_env_key(|v| std::env::var_os(v)));
    let key = oci::sha256(key.as_bytes());
    let out = cache.join("lift").join(&key);
    let time = Instant::now();
    let program = json!({ "program": exe.file_name().unwrap_or_default().to_string_lossy() });
    // (no switch becomes a table of its answers: guest addresses in one are 0 after the link, tools/build-app.sh says why)
    let flags_of = |bits: u32, os: &str| { let mut f = cflags(t, cache, &r.opt, bits, os); f.extend(["-mllvm", "-switch-to-lookup=false"].map(String::from)); f };
    let tmp = tmp_name(&out);
    if out.join("ok").is_file() {
        // the objects were compiled with these flags: when they change (they are not in the key), compiled again, as
        // a stopped build's lifted C is (below)
        let (bits, _, _, os) = env_of(&out)?;
        if std::fs::read_to_string(out.join("cflags")).unwrap_or_default() == flags_of(bits, &os).join(" ") {
            say(&format!("lift: cached, lift key {}: not lifted or compiled again", &key[..16]));
            crate::events::step("read", program.clone()).cached();
            crate::events::step("compile", program.clone()).cached();
            return lifted_of(&out, key, true).map(Some);
        }
        say("lift: compiled with other flags than these: the lifted C compiled again");
        let _ = std::fs::remove_dir_all(&tmp);
        io(std::fs::rename(&out, &tmp), &out)?;
        for c in c_files(&tmp)? { let _ = std::fs::remove_file(tmp.join(format!("{c}.o"))); }
        for f in ["ok", "cflags"] { let _ = std::fs::remove_file(tmp.join(f)); }
        io(std::fs::write(tmp.join("lifted"), b""), &tmp)?;
    }
    let read = crate::events::step("read", program.clone());
    // this build's own lifted C (a page's build, phase after phase), or a stopped build's of the same key, taken over
    // (a rename: one build at a time) to compile what is missing: <key>.partial (kept by serve::sweep), or a
    // <key>.tmp<pid> whose build is no longer running
    let own = tmp.join("lifted").is_file() && tmp.join("app.env").is_file();
    if !own { let _ = std::fs::remove_dir_all(&tmp); }
    let mut left = vec![partial_name(&out)];
    let stem = format!("{key}.tmp");
    for e in std::fs::read_dir(cache.join("lift")).into_iter().flatten().filter_map(|e| e.ok()) {
        let n = e.file_name().to_string_lossy().into_owned();
        if let Some(p) = n.strip_prefix(&stem).and_then(|p| p.parse::<i32>().ok()) { if ended(p) { left.push(e.path()); } }
    }
    let resumed = own || (left.iter().any(|l| l.join("lifted").is_file() && std::fs::rename(l, &tmp).is_ok()) && tmp.join("app.env").is_file());
    if resumed {
        // (clang writes an object under another name and renames it when it is whole: what a stopped clang left goes)
        for e in io(std::fs::read_dir(&tmp), &tmp)?.filter_map(|e| e.ok()) { if e.file_name().to_string_lossy().ends_with(".o.tmp") { let _ = std::fs::remove_file(e.path()); } }
        if !own {
            let (all, done) = (c_files(&tmp)?.len(), c_files(&tmp)?.iter().filter(|c| tmp.join(format!("{c}.o")).is_file()).count());
            say(&format!("lift: a stopped build's lifted C taken up again: {done} of its {all} files of C compiled already"));
        }
    } else {
        let _ = std::fs::remove_dir_all(&tmp); io(std::fs::create_dir_all(&tmp), &tmp)?;
        run.phase(Phase::Lift);
        let job = Job::new("lifter", &t.lifter, exe.file_name().unwrap_or_default().to_string_lossy()).arg(exe).arg("app.c").args(&args).args(&dll_dirs).args(&loads).cwd(&tmp)
            .output(&tmp).log(&tmp.join("lifter.log")).then(Then::Touch(tmp.join("lifted")));
        let job = images.iter().fold(job, |j, (_, p)| j.input(p));
        let o = run.run(job)?;
        if o.deferred { std::mem::forget(read); return Ok(None); }
        if !o.ok { return Err(format!("the lifter failed: see {}", tmp.join("lifter.log").display())); }
    }
    let lifted_at = time.elapsed().as_secs_f64();
    read.done();
    let (bits, _, _, os) = env_of(&tmp)?;
    let flags = flags_of(bits, &os);
    // (a stopped build's objects were made with the flags it wrote down; with other flags they are made again)
    if resumed && std::fs::read_to_string(tmp.join("cflags.part")).unwrap_or_default() != flags.join(" ") { for c in c_files(&tmp)? { let _ = std::fs::remove_file(tmp.join(format!("{c}.o"))); } }
    io(std::fs::write(tmp.join("cflags.part"), flags.join(" ")), &tmp)?;
    let mut jobs = Vec::new();
    for c in c_files(&tmp)? {
        if tmp.join(format!("{c}.o")).is_file() { continue; }
        jobs.push(Job::new("clang", &t.clang, c.clone()).args(&flags).arg("-ffreestanding").arg("-c").arg(&c).arg("-o").arg(format!("{c}.o")).cwd(&tmp).input(&tmp.join(&c)).output(&tmp.join(format!("{c}.o"))));
    }
    let n = jobs.len();
    let compile = crate::events::step("compile", program.clone());
    run.phase(Phase::Compile);
    let before = run.pending();
    run.run_all(jobs, Some((&compile, 0)))?;
    // compiled by the tab: the next phase finds the objects
    if run.pending() > before { std::mem::forget(compile); return lifted_of(&tmp, key, false).map(Some); }
    compile.done();
    let _ = std::fs::remove_file(tmp.join("cflags.part"));
    io(std::fs::write(tmp.join("cflags"), flags.join(" ")), &tmp)?;
    io(std::fs::write(tmp.join("ok"), b""), &tmp)?;
    publish(&tmp, &out)?;
    if n > 0 { say(&format!("lift: lifted in {lifted_at:.1} s, {n} files of C compiled in {:.1} s (lift key {})", time.elapsed().as_secs_f64() - lifted_at, &key[..16])); }
    lifted_of(&out, key, true).map(Some)
}
/// What was lifted into `dir`; `ready`: its objects are all compiled (else it is the lifted C alone, in the folder of
/// a build under way)
fn lifted_of(dir: &Path, key: String, ready: bool) -> R<Lifted> {
    let (bits, low, high, os) = env_of(dir)?;
    let objects = if ready { c_files(dir)?.into_iter().map(|c| dir.join(format!("{c}.o"))).collect() } else { Vec::new() };
    let imports = lifted_imports(&dir.join("app.c"))?;
    Ok(Lifted { imports, dir: dir.to_path_buf(), bits, low, high, linux: os == "linux", os, key, objects })
}
fn c_files(dir: &Path) -> R<Vec<String>> {
    let mut v: Vec<String> = io(std::fs::read_dir(dir), dir)?.filter_map(|e| e.ok()).map(|e| e.file_name().to_string_lossy().into_owned()).filter(|n| n.starts_with("app") && n.ends_with(".c")).collect();
    v.sort(); Ok(v)
}
fn env_of(dir: &Path) -> R<(u32, u64, u64, String)> {
    let text = io(std::fs::read_to_string(dir.join("app.env")), &dir.join("app.env"))?;
    let get = |k: &str| text.lines().find_map(|l| l.strip_prefix(&format!("{k}="))).map(|v| v.to_string()).unwrap_or_default();
    let hexv = |v: String| u64::from_str_radix(v.trim_start_matches("0x"), 16).unwrap_or(0);
    Ok((get("GUEST_BITS").parse().unwrap_or(64), hexv(get("IMAGE_LOW")), hexv(get("IMAGE_HIGH")), get("OS")))
}

// ---- 3. the runtime ----
fn rt_deps(root: &Path) -> R<String> {
    // everything under rt/ that is not a compilation unit of its own: headers, generated tables, included sources, fonts
    let (mut fs, mut ds) = (Vec::new(), Vec::new());
    walk(&root.join("rt"), "rt", &mut fs, &mut ds)?;
    let mut h = String::new();
    for (rel, p) in fs {
        let unit = rel.ends_with(".c") && rel.matches('/').count() <= 2; // a file of rt/ or of one runtime folder: a unit a base can list
        if !unit { h.push_str(&format!("{rel} {}\n", oci::sha256(&io(std::fs::read(&p), &p)?))); }
    }
    Ok(oci::sha256(h.as_bytes()))
}
fn compile_cached(t: &Tools, cache: &Path, kind: &str, items: Vec<(String, PathBuf, String)>, flags: &[String], step: Option<&crate::events::Step>, run: &dyn Runner) -> R<(Vec<PathBuf>, usize)> {
    // (what, source, key material) -> cache/<kind>/<key>.o
    io(std::fs::create_dir_all(cache.join(kind)), cache)?;
    let (mut objs, mut jobs) = (Vec::new(), Vec::new());
    for (what, src, material) in items {
        let key = oci::sha256(format!("{material}\nclang {}\nflags {}\n", t.clang_version, flags.join(" ")).as_bytes());
        let o = cache.join(kind).join(format!("{key}.o"));
        if !o.is_file() {
            // (written under another name, then renamed into place when whole)
            let tmp = tmp_name(&o);
            jobs.push(Job::new("clang", &t.clang, what).args(flags).arg("-c").arg(&src).arg("-o").arg(&tmp).input(&src).output(&tmp).then(Then::Rename(tmp.clone(), o.clone())));
        }
        objs.push(o);
    }
    let n = jobs.len();
    run.run_all(jobs, step.map(|s| (s, objs.len() - n)))?;
    Ok((objs, n))
}

// ---- the build ----
pub fn build(root: &Path, o: &Opts) -> R<()> {
    // (said before an input is fetched or a file read; a recipe's files alone need no lifter)
    if !o.files_only && !crate::kit::builds(root) { return Err(crate::kit::no_build(&o.recipe.file_name().unwrap_or_default().to_string_lossy())); }
    build_with(root, o, &crate::native::Native, None, Phase::Pack).map(|_| ())
}
/// The end of a phase: with jobs of it or of an earlier one written down and not run (a page's runner), the build
/// stops: here, when the page asked for this phase; else they should have been run before it asked
fn end_of(run: &dyn Runner, p: Phase, stop: Phase) -> R<bool> {
    if p == stop { return Ok(true); }
    let n = run.pending_upto(p);
    if n > 0 { return Err(format!("{n} jobs of the phases up to {} are not run yet: run them first", p.name())); }
    Ok(false)
}
/// The build, up to the end of phase `stop` (pisco page; Pack: all of it): the manifest's digest, or None when it
/// stopped before the image. `tools`: the page's (else this machine's)
pub fn build_with(root: &Path, o: &Opts, run: &dyn Runner, tools_given: Option<Tools>, stop: Phase) -> R<Option<String>> {
    let start = Instant::now();
    // (a page's build says its image's digest in its answer, not on stdout)
    let page = tools_given.is_some();
    run.phase(Phase::Prepare);
    crate::kit::require(root)?;
    let r = recipe::load_recipe(&o.recipe)?;
    let base = recipe::load_base(root, &r.from)?;
    for l in &r.libraries { if !base.libraries.contains_key(l) { return Err(format!("library {l} is not one of {}'s ({})", base.reference(), base.libraries.keys().cloned().collect::<Vec<_>>().join(", "))); } }
    let cache = o.cache.clone().unwrap_or(crate::kit::cache(root));
    io(std::fs::create_dir_all(&cache), &cache)?;
    // (WASI has no canonical paths: a page names its folders from the root)
    let cache = match cache.canonicalize() { Err(_) if cfg!(target_os = "wasi") && cache.is_absolute() => cache, c => io(c, &cache)? };
    let out = o.out.clone().unwrap_or(crate::kit::images(root).join(&r.name));
    if out.exists() && !oci::is_image(&out) && io(std::fs::read_dir(&out), &out)?.next().is_some() { return Err(format!("{}: not an image, and not empty: not replaced", out.display())); }
    if base.stability == "experimental" { say(&format!("{} is experimental: what its platform page says may change in any pull request (docs/spec/README.md#stability)", base.reference())); }
    say(&format!("{}: FROM {}{}", r.name, base.reference(), if r.libraries.is_empty() { String::new() } else { format!(", libraries {}", r.libraries.join(" ")) }));

    // 1. the source, then its files
    let src = match o.source.clone().or_else(|| bound(&o.with, &r.primary.id).cloned()) { Some(p) => p, None => locate(&r, &r.primary, o.yes, run)? };
    // a folder input (an app the user built or copied) is known by its tree digest
    let check = crate::events::step("check", json!({ "input": r.primary.id }));
    let sha = if r.primary.folder {
        if !src.is_dir() { return Err(format!("{}: input {} is a folder", src.display(), r.primary.id)); }
        folder_sha(&src, r.primary.files.as_deref(), modes(&r), &r.primary.pin)?
    } else { crate::toolchain::sha256_file(&src)? };
    check_pin(&r.primary.pin, &sha, &format!("{} ({})", src.display(), r.primary.id))?;
    let beside = beside_files(&r.primary, &src, o.keep_inputs)?;
    check.done();
    if o.keep_inputs && !r.primary.folder && matches!(r.primary.pin, Pin::Sha256(_)) { keep_input(&src, &sha)?; }
    let with = cab_inputs(&r, o, run)?;
    let mut ex = extract(&r, &src, &beside, &sha, &cache, &with)?;
    if let Some(c) = &o.compare { compare(&ex, c)?; }
    // [files]: settings a setup step would write, put in the app's files (a file the installer has is replaced)
    for (place, text) in &r.files {
        let guest = recipe::drive_path(place)?;
        let host = cache.join("files").join(oci::sha256(text.as_bytes()));
        if !host.is_file() { if let Some(p) = host.parent() { io(std::fs::create_dir_all(p), p)?; } io(std::fs::write(&host, text.replace('\n', "\r\n")), &host)?; }
        if let Some(k) = ex.files.keys().find(|k| k.eq_ignore_ascii_case(&guest)).cloned() { ex.files.remove(&k); }
        ex.files.insert(guest, host);
    }
    // the app's files: its layer, and their tree digest against the recipe's lock (docs/spec/recipe.md#the-lock)
    let mut game = Tree::default();
    for d in &ex.dirs { if !d.is_empty() { game.dir(d); } }
    // (its files are read when they are hashed and when the layer is written, a MiB at a time: never held whole)
    for (g, h) in &ex.files { match found(h, modes(&r))? { Found::Link(t) => game.link(g, &t), Found::File(x) => game.host_file(g, h, x, ex.times.get(h).copied().unwrap_or(0))? } }
    if base.os != "linux" {   // a Windows drive: names are one without regard to case
        let mut seen: BTreeMap<String, &String> = BTreeMap::new();
        for p in game.entries.keys() { if let Some(o) = seen.insert(p.to_ascii_lowercase(), p) { say(&format!("warning: the app's files have {o} and {p}, one name on a drive that does not tell case apart: the host finds one of them")); } }
    }
    let (tree, tree_files) = game.digest()?;
    lock(&r, &tree, tree_files, o.lock)?;
    // a large app's extraction does not stay in the cache once its layer is written (KEEP_EXTRACTION)
    let take = (extraction_bytes(&ex) > KEEP_EXTRACTION).then(|| ex.dir.clone());
    // [shaders]: the app's own shader bytecode, translated (a layer with the warm-up's, below)
    let translated = translate_shaders(root, &r, &ex, &cache, run)?;
    if o.files_only {
        if let Some(d) = &take { io(std::fs::remove_dir_all(d), d)?; say(&format!("extract: {} removed from the cache (more than {} GiB of files: docs/images.md#large-apps)", d.display(), KEEP_EXTRACTION >> 30)); }
        say(&format!("{}: its files, {tree_files}, tree sha256:{tree}{} (--files-only: nothing compiled{})", r.name, if r.dir.join("recipe.lock").is_file() { ", the lock's" } else { "" }, if translated.is_some() { ", its shaders translated" } else { "" }));
        if crate::events::json() { crate::events::emit(json!({ "event": "built", "app": r.name, "tree": format!("sha256:{tree}"), "files": tree_files, "seconds": (start.elapsed().as_secs_f64() * 10.0).round() / 10.0 })); }
        else { println!("sha256:{tree}"); }
        return Ok(None);
    }
    let mut t = match tools_given { Some(t) => t, None => tools(root, run)? };
    if r.width == "wasm64" { t.wasm64 = Some(crate::toolchain::wasm64_sysroot()?); }
    // PISCO_HIGH_HEAP=1, with width = "wasm64": the runtime's data and heap above 4 GiB (docs/memory.md#wasm64-images-and-the-high-heap-mem3-2026-12-06)
    let high_heap = std::env::var_os("PISCO_HIGH_HEAP").is_some_and(|v| !v.is_empty() && v != "0");
    if high_heap && t.wasm64.is_none() { return Err("PISCO_HIGH_HEAP: for a recipe whose [hints.pisco] width is \"wasm64\"".into()); }
    let exe_guest = recipe::drive_path(&r.exe)?;
    let exe = ex.files.iter().find(|(g, _)| g.eq_ignore_ascii_case(&exe_guest)).map(|x| x.1.clone()).ok_or(format!("{}: not among the installer's files", r.exe))?;
    if base.os == "react-native" { return react_native(root, &r, &base, &t, &cache, &out, &ex, &game, &tree, tree_files, &sha, &exe, start, run).map(Some); }
    if base.os == "dotnet" { return dotnet(root, &r, &base, &t, &cache, &out, &ex, &game, &tree, tree_files, &sha, &exe, start, run).map(Some); }
    if end_of(run, Phase::Prepare, stop)? { return Ok(None); }

    // 2. lifted: the exe, or every program of a Linux app (each ELF among its files: execve starts them; the same
    // program under two names is lifted once). A Linux app's exe may be a script: its first process starts in
    // any program's module and runs it (rt/linux-x64/start.c)
    let is_elf = |p: &Path| std::fs::File::open(p).ok().and_then(|mut f| { let mut b = [0u8; 4]; std::io::Read::read_exact(&mut f, &mut b).ok().map(|_| b == *b"\x7fELF") }).unwrap_or(false);
    let programs: Vec<(String, PathBuf)> = if base.os == "linux" { ex.files.iter().filter(|(_, h)| !h.is_symlink() && is_elf(h)).map(|(g, h)| (g.clone(), h.clone())).collect() } else { vec![(exe_guest.clone(), exe.clone())] };
    if programs.is_empty() { return Err(format!("{}: no program among the app's files", r.exe)); }
    let mut lifts: Vec<Option<Lifted>> = Vec::new(); let mut lift_of: BTreeMap<String, usize> = BTreeMap::new(); let mut by_sha: BTreeMap<String, usize> = BTreeMap::new();
    for (g, h) in &programs {
        let sha = oci::file_sha256(h)?;
        let k = match by_sha.get(&sha) { Some(&k) => k, None => { if programs.len() > 1 { say(&format!("program /{g}")); } lifts.push(lift(&t, &r, h, &ex, &cache, run)?); by_sha.insert(sha, lifts.len() - 1); lifts.len() - 1 } };
        lift_of.insert(g.clone(), k);
    }
    if end_of(run, Phase::Lift, stop)? { return Ok(None); }
    // (past the lift's end every lifter has run)
    let lifts: Vec<Lifted> = lifts.into_iter().map(|l| l.unwrap()).collect();
    let main_lift = lift_of.get(&exe_guest).copied().unwrap_or(0);
    let lifted = &lifts[main_lift];
    // the imports against what the base and the libraries answer for
    let shipped: Vec<String> = ex.files.keys().filter(|g| g.rsplit_once('/').map(|x| x.0).unwrap_or("").eq_ignore_ascii_case(exe_guest.rsplit_once('/').map(|x| x.0).unwrap_or("")))
        .map(|g| g.rsplit('/').next().unwrap().to_ascii_lowercase()).filter(|n| n.ends_with(".dll") && !r.dll.contains_key(n)).collect();
    let cen = Census::new(root, &base, &r.libraries, &shipped)?;
    let report = cen.check(&lifted.imports);
    say(&format!("imports: {}", report.summary));
    if !report.needs.is_empty() { return Err(format!("the app imports from DLLs of libraries the recipe does not name: add {} to `libraries`", report.needs.join(", "))); }
    for l in &r.libraries { if !report.used.contains(l) { say(&format!("imports: library {l} is not used by the app's imports (it may still be loaded at run time)")); } }

    // 3. the runtime: the base's core and the libraries
    let t3 = Instant::now();
    let system = crate::events::step("system", json!({ "base": base.reference(), "libraries": r.libraries }));
    let mut sources = base.sources.clone();
    for l in &r.libraries { sources.extend(base.libraries[l].sources.iter().cloned()); }
    sources.sort(); sources.dedup();   // (two libraries may share a file: the decoders of FMOD 3 and FMOD Ex)
    let deps = rt_deps(root)?;
    if lifted.linux != (base.os == "linux") || (lifted.os == "dos") != (base.os == "dos") {
        return Err(format!("{}: {} image, but {} is for {}", r.exe, match lifted.os.as_str() { "linux" => "a Linux program's", "dos" => "a DOS program's", _ => "a Windows" }, base.reference(), base.os));
    }
    if t.wasm64.is_some() && (lifted.bits != 64 || lifted.os != "windows") { return Err(format!("{}: [hints.pisco] width = \"wasm64\" is for a 64-bit Windows program", r.exe)); }
    let rt_flags = cflags(&t, &cache, &base.opt, lifted.bits, &lifted.os);
    let items = sources.iter().map(|s| { let p = root.join(s); let c = std::fs::read(&p).map(|d| oci::sha256(&d)).unwrap_or_default(); (s.clone(), p, format!("source {s} {c}\ndeps {deps}")) }).collect();
    run.phase(Phase::Compile);
    let (rt_objs, rt_new) = compile_cached(&t, &cache, "rt", items, &rt_flags, Some(&system), run)?;
    // the import table and the recipe's CPU (registry values are not built in: they reach the runtime from the config)
    // (crates/pisco/src/gen.rs; a 32-bit app's stdcall sizes from the import libraries' tables, the runner's)
    let source_paths: Vec<PathBuf> = sources.iter().map(|s| root.join(s)).collect();
    let (_, imports_c) = crate::gen::imports_of(root, lifted.bits, &lifted.dir, &source_paths, &|dll| run.api_table(root, dll))?;
    let features = r.cpu.clone().unwrap_or(base.cpu.clone());
    // (the registry is not built in: it reaches the runtime from the config)
    let cpu_json = json!({ "cpu": { "features": features, "processors": r.processors }, "quirks": r.quirks_json(), "run": { "display": r.display }, "registry": [] });
    let gen_files = vec![("imports.gen.c", imports_c), ("recipe.gen.c", crate::gen::recipe_c(Some(&cpu_json), Some("recipe.json"))?)];
    let mut gen_items = Vec::new();
    for (f, c) in gen_files {
        // the file is compiled where it is kept: its name in the cache does not depend on this build's folder
        let kept = cache.join("gen").join(format!("{}.c", oci::sha256(c.as_bytes())));
        io(std::fs::create_dir_all(cache.join("gen")), &cache)?;
        if !kept.is_file() { io(std::fs::write(&kept, &c), &kept)?; }
        gen_items.push((f.to_string(), kept, format!("generated {}", oci::sha256(c.as_bytes()))));
    }
    let (gen_objs, _) = compile_cached(&t, &cache, "gen", gen_items, &rt_flags, None, run)?;
    say(&format!("runtime: {} sources, {rt_new} compiled, {} cached ({:.1} s)", sources.len(), sources.len() - rt_new, t3.elapsed().as_secs_f64()));
    if rt_new == 0 { system.cached(); } else if run.pending() > 0 { std::mem::forget(system); } else { system.done(); }
    if end_of(run, Phase::Compile, stop)? { return Ok(None); }

    // 4. the modules
    run.phase(Phase::Link);
    let pack = crate::events::step("pack", json!({}));
    let link_module = |lifted: &Lifted| -> R<PathBuf> {
    let mut layout_flags = String::from("--stack-first,-z,stack-size=8388608");
    // (a Linux program that is not position-independent loads low too: 0x400000 unless its link said otherwise)
    if lifted.bits == 32 || (lifted.linux && lifted.low < 0x1000_0000) {
        if lifted.low < 0x100000 { return Err(format!("an image at 0x{:x} leaves no room for the runtime's stack below it", lifted.low)); }
        let stack = lifted.low.min(0x800000) & !0xFFFF;
        layout_flags = format!("--stack-first,-z,stack-size={stack},--global-base={}", (lifted.high + 0xFFFFF) & !0xFFFFF);
    }
    // a DOS program owns the first megabyte too (the interrupt table, the BIOS's data, DOS memory, the VGA at 0xA0000):
    // the runtime's stack goes after its data instead of below the image
    if lifted.os == "dos" { layout_flags = format!("-z,stack-size=8388608,--no-stack-first,--global-base={}", (lifted.high + 0xFFFFF) & !0xFFFFF); }
    // a 64-bit memory's maximum: 16 GiB, what the JS API allows. The high heap: the runtime's data at 4 GiB and its heap
    // after it, the images in the gap below (a 32-bit app's layout); the memory starts 64 MiB past 4 GiB
    let (mut initial, max): (u64, u64) = (64 << 20, if t.wasm64.is_some() { 16 << 30 } else { 4 << 30 });
    // images that end high (BioShock Remastered's exe is linked at 0x10900000): the memory starts with room for the
    // runtime's data above them. Below 48 MiB the 64 MiB every app starts with holds it
    if lifted.bits == 32 || (lifted.linux && lifted.low < 0x1000_0000) {
        let global_base = (lifted.high + 0xFFFFF) & !0xFFFFF;
        if global_base + (16 << 20) > initial { initial = global_base + (64 << 20); }
    }
    if high_heap { layout_flags = "--stack-first,-z,stack-size=8388608,--global-base=4294967296".into(); initial = (4 << 30) + (64 << 20); }
    let mut link: Vec<String> = target(&t);
    link.push("-pthread".into());
    let objects: Vec<&PathBuf> = lifted.objects.iter().chain(&rt_objs).chain(&gen_objs).collect();
    let tail = ["-mllvm".to_string(), "-wasm-enable-sjlj".into(), "-lsetjmp".into(),
        format!("-Wl,--import-memory,--shared-memory,--initial-memory={initial},--max-memory={max},--export=wasi_thread_start,--export=rt_last_pc,{layout_flags}"), "-Wl,--export=__heap_base".into(),
        ];
    let mut key = format!("link 2 (as app.wasm)\nclang {}\nflags {} {}\n", t.clang_version, link.join(" "), tail.join(" "));
    // (wasm64's C library is built on this machine: its bytes, not only its folder)
    if let Some(w) = &t.wasm64 { for f in ["sysroot/lib/wasm64-wasip1-threads/libc.a", "resource/lib/wasm64-unknown-wasip1-threads/libclang_rt.builtins.a"] { key.push_str(&format!("{f} {}\n", crate::toolchain::sha256_file(&w.join(f))?)); } }
    for o in &objects { key.push_str(&format!("{}\n", oci::sha256(&io(std::fs::read(o), o)?))); }
    let key = oci::sha256(key.as_bytes());
    let wasm = cache.join("link").join(format!("{key}.wasm"));
    let t4 = Instant::now();
    // linked as "app.wasm" in a folder of its own: wasm-ld names the module after its output file (the name section)
    let tmp = tmp_name(&wasm);
    if wasm.is_file() { say(&format!("link: cached ({})", &key[..16])); let _ = std::fs::remove_dir_all(&tmp); } else {
        io(std::fs::create_dir_all(cache.join("link")), &cache)?;
        let _ = std::fs::remove_dir_all(&tmp); io(std::fs::create_dir_all(&tmp), &tmp)?;
        let job = Job::new("clang", &t.clang, "app.wasm").args(&link).args(&objects).arg("-o").arg(tmp.join("app.wasm")).args(&tail).output(&tmp.join("app.wasm")).then(Then::Rename(tmp.join("app.wasm"), wasm.clone()));
        let o = run.run(objects.iter().fold(job, |j, p| j.input(p)))?;
        if o.deferred { return Ok(wasm); }
        if !o.ok { return Err(format!("link failed: {}", String::from_utf8_lossy(&o.stderr).lines().take(12).collect::<Vec<_>>().join("\n"))); }
        let _ = std::fs::remove_dir_all(&tmp);
        say(&format!("link: {} objects ({:.1} s)", objects.len(), t4.elapsed().as_secs_f64()));
    }
    Ok(wasm)
    };
    let wasms: Vec<PathBuf> = lifts.iter().map(link_module).collect::<R<_>>()?;
    let wasm = wasms[main_lift].clone();
    if end_of(run, Phase::Link, stop)? { std::mem::forget(pack); return Ok(None); }
    run.phase(Phase::Pack);

    // 5. the image; with [warmup], written twice: once to run it and collect the shaders it compiles, then with them
    let local = !r.inputs.iter().all(|i| matches!(i.pin, Pin::BuiltBy(_)));
    let write = |extra: Option<&Tree>| -> R<String> {
    let tmp_out = tmp_name(&out);
    let lay = Layout::create(&tmp_out)?;
    let mut layers = Vec::new();
    let base_tree = base_layer(root, &base, &cen)?;
    layers.push(file_layer(&lay, &base_tree, &cache, &out, &[(ROLE, "base"), (TITLE, &base.reference())], None)?);
    for l in &r.libraries {
        let mut tree = Tree::default();
        placeholders(&mut tree, &base, &cen.dlls_of(l), &format!("library {l} of {}", base.reference()));
        layers.push(file_layer(&lay, &tree, &cache, &out, &[(ROLE, "library"), (TITLE, &format!("{}/{l}", base.reference()))], None)?);
    }
    // what is made of the user's files is theirs alone (docs/spec/distribution.md#what-may-be-published): every layer
    // of the app, unless each of its inputs is made here from this repository's sources (built_by)
    let own = |role: &'static str, title: String| -> Vec<(&'static str, String)> { let mut a = vec![(ROLE, role.to_string()), (TITLE, title)]; if local { a.push((LOCAL, "true".into())); } a };
    let put = |media: &str, data: &[u8], a: Vec<(&'static str, String)>| { let v: Vec<(&str, &str)> = a.iter().map(|(k, v)| (*k, v.as_str())).collect(); lay.put(media, data, &v) };
    let put_tree = |tree: &Tree, a: Vec<(&'static str, String)>, take: Option<&Path>| { let v: Vec<(&str, &str)> = a.iter().map(|(k, v)| (*k, v.as_str())).collect(); file_layer(&lay, tree, &cache, &out, &v, take) };
    layers.push(put_tree(&game, own("app", r.name.clone()), take.as_deref())?);
    if let Some(t) = extra { layers.push(put_tree(t, own("shaders", format!("{} shaders", r.name)), None)?); }
    let module = put(MODULE, &io(std::fs::read(&wasm), &wasm)?, own("module", "app.wasm".into()))?;
    // a Linux app's other programs: a module each (the first module above is the one its first process starts in)
    let mut program_layers = Vec::new(); let mut digest_of: BTreeMap<usize, String> = BTreeMap::new();
    digest_of.insert(main_lift, format!("sha256:{}", module.digest));
    for (k, w) in wasms.iter().enumerate() {
        if k == main_lift { continue; }
        let name = lift_of.iter().find(|(_, &v)| v == k).map(|(g, _)| format!("/{g}")).unwrap_or_default();
        let b = put(MODULE, &io(std::fs::read(w), w)?, own("program", name.clone()))?;
        digest_of.insert(k, format!("sha256:{}", b.digest)); program_layers.push(b);
    }
    let program_map: BTreeMap<String, String> = if base.os == "linux" { lift_of.iter().map(|(g, k)| (format!("/{g}"), digest_of[k].clone())).collect() } else { BTreeMap::new() };
    let registry = recipe::merge_registry(&base.registry, &r.registry);
    let mut config = json!({
        "schema": 1, "name": r.name, "platform": r.platform, "abi": oci::ABI,
        "about": { "display_name": r.display_name, "version": r.version, "revision": r.revision },
        "architecture": base.architecture, "os": base.os, "base": base.reference(),
        "tree": { "digest": format!("sha256:{tree}"), "files": tree_files },
        "run": { "exe": r.exe, "display": r.display, "args": r.args, "pipeline_wait": r.pipeline_wait },
        "guest": { "bits": lifted.bits, "image": [format!("0x{:x}", lifted.low), format!("0x{:x}", lifted.high)] },
        "cpu": { "features": features },
        "dll": r.dll, "libraries": r.libraries,
        "registry": registry.iter().map(|v| match &v.data {
            RegData::Dword(n) => json!({ "key": v.key, "name": v.name, "type": "dword", "value": n }),
            RegData::Sz(s) => json!({ "key": v.key, "name": v.name, "type": "sz", "value": s }) }).collect::<Vec<_>>(),
        "imports": lifted.imports,
        "permissions": if r.network { json!({ "network": true }) } else { serde_json::Value::Null },
        "programs": if program_map.is_empty() { serde_json::Value::Null } else { json!(program_map) },
        "source": made_from(&r, &sha, &ex),
        "build": { "lift": lifted.key, "lifter": t.lifter_hash, "clang": t.clang_version, "opt": r.opt, "runtime_opt": base.opt, "tools": tool_versions(&r, &ex),
        },
    });
    if !r.env.is_empty() { config["run"]["env"] = json!(r.env); }   // (a DOS app's; said only when there are some)
    // (a 64-bit memory: said only for such an image, as above. The high heap is this builder's own)
    if t.wasm64.is_some() { config["guest"]["memory64"] = json!(true); config["build"]["width"] = json!("wasm64"); }
    if high_heap { config["build"]["high_heap"] = json!(true); }
    // (the library `steam`: the app the host asks the local Steam client about; said only for such an image)
    if let Some(d) = &r.cwd { config["run"]["cwd"] = json!(d); }
    if let Some(a) = r.steam_app { config["run"]["steam_app"] = json!(a); }
    // (a DOS app's sound card: said only where the recipe says it, so that no other image's digest changes)
    if let Some(b) = &r.blaster { config["run"]["blaster"] = json!(b); }
    if let Some(n) = &r.native { config["run"]["native"] = json!(n); }
    if !r.starts.is_empty() { config["run"]["starts"] = r.starts.iter().map(|s| s.json()).collect(); }
    let cfg = lay.put_json(oci::CONFIG, &config, &[])?;
    let mut descs: Vec<_> = layers.iter().map(|b| b.descriptor()).collect();
    descs.push(module.descriptor());
    for b in &program_layers { descs.push(b.descriptor()); }
    let manifest = json!({ "schemaVersion": 2, "mediaType": oci::MANIFEST, "artifactType": oci::ARTIFACT, "config": cfg.descriptor(), "layers": descs,
        "annotations": { TITLE: r.name, "org.pisco.base": base.reference() } });
    let man = lay.put_json(oci::MANIFEST, &manifest, &[])?;
    lay.finish(&man, &r.name)?;
    if out.exists() { io(std::fs::remove_dir_all(&out), &out)?; }
    if let Some(p) = out.parent() { io(std::fs::create_dir_all(p), p)?; }
    io(std::fs::rename(&tmp_out, &out), &out)?;
    for (b, what) in layers.iter().zip(std::iter::repeat("layer")).chain([(&module, "module")]).chain(program_layers.iter().zip(std::iter::repeat("module"))).chain([(&cfg, "config")]) {
        say(&format!("  {what:6} {:8} sha256:{} {:>10} bytes  {}", b.annotations.get(ROLE).map(|s| s.as_str()).unwrap_or(""), b.digest, b.size, b.annotations.get(TITLE).map(|s| s.as_str()).unwrap_or("")));
    }
    Ok(man.digest.clone())
    };
    let folder = exe_guest.rsplit_once('/').map(|x| x.0.to_string()).unwrap_or_default();
    let mut translated = translated.map(|d| shader_tree(&d, &folder)).transpose()?;
    // [shaders] pipelines: the record shipped beside the translations, `shaders/pipelines.txt` (web/gpu/pipelines.js)
    if let Some(p) = &r.pipelines {
        let t = translated.get_or_insert_with(|| shader_tree(Path::new(""), &folder).unwrap_or_default());
        t.host_file(&if folder.is_empty() { "shaders/pipelines.txt".to_string() } else { format!("{folder}/shaders/pipelines.txt") }, &r.dir.join(p), false, 0)?;
    }
    let digest = match &r.shaders {
        None => { let d = write(translated.as_ref())?; pack.done(); d }
        Some(sh) => {
            let first = write(translated.as_ref())?;
            pack.done();
            let s = crate::events::step("shaders", json!({}));
            let mut tree = shaders_layer(root, &r, sh, &out, &first, &folder, &cache, run)?;
            if let Some(t) = translated { for (k, v) in t.entries { tree.entries.entry(k).or_insert(v); } }
            s.done();
            let pack = crate::events::step("pack", json!({}));
            let d = write(Some(&tree))?;
            pack.done();
            d
        }
    };
    if let Some(d) = &take { io(std::fs::remove_dir_all(d), d)?; say(&format!("extract: {} removed from the cache, its files in the app's layer (more than {} GiB of files: docs/images.md#large-apps)", d.display(), KEEP_EXTRACTION >> 30)); }
    say(&format!("image {}: manifest sha256:{} ({:.1} s)", out.display(), digest, start.elapsed().as_secs_f64()));
    if crate::events::json() { crate::events::emit(json!({ "event": "built", "app": r.name, "image": out, "manifest": format!("sha256:{digest}"), "seconds": (start.elapsed().as_secs_f64() * 10.0).round() / 10.0 })); }
    else if !page { println!("sha256:{digest}"); }
    Ok(Some(digest))
}

/// A file layer: the blob a build of the same tree made before (Tree::layer_key's record) when the image being
/// replaced at `out`, or the store, has it: linked, nothing written (a 22 GB app built again after a change to its
/// runtime). Else its tar is written to its blob as it is made, and the build keeps where each file is in it, for
/// `pisco open` (oci::save_layer_record). `take`: a large app's extraction, whose files are removed as they go in
fn file_layer(lay: &Layout, tree: &Tree, cache: &Path, out: &Path, annotations: &[(&str, &str)], take: Option<&Path>) -> R<oci::Blob> {
    let key = tree.layer_key()?;
    let rec = oci::tree_record(cache, &key);
    let was = std::fs::read(&rec).ok().and_then(|b| serde_json::from_slice::<serde_json::Value>(&b).ok()).and_then(|v| Some((v["digest"].as_str()?.to_string(), v["size"].as_u64()?)));
    if let Some((d, size)) = was {
        let places = [out.join("blobs/sha256").join(&d), crate::store::home().join("blobs/sha256").join(&d)];
        if let Some(p) = places.iter().find(|p| std::fs::metadata(p).is_ok_and(|m| m.is_file() && m.len() == size)) {
            if size > 64 << 20 { say(&format!("layer: the same files as {}: that blob taken, sha256:{}", p.display(), &d[..16])); }
            return lay.put_file(LAYER, p, &d, size, annotations);
        }
    }
    // a large layer written anew: the image it replaces goes first, so that the disk holds one more copy of the app
    // (this one), not two (the old image's too). Its other layers this build took are links, and stay
    if tree.bytes() > KEEP_EXTRACTION && out.join("index.json").is_file() {
        say(&format!("{}: the image there removed before the new one's app layer is written ({} GiB: docs/images.md#large-apps)", out.display(), tree.bytes() >> 30));
        io(std::fs::remove_dir_all(out), out)?;
    }
    if let Some(dir) = take { io(std::fs::write(dir.join(CONSUMED), b""), dir)?; }
    let mut done = |p: &Path| { if let Some(dir) = take { if p.starts_with(dir) { let _ = std::fs::remove_file(p); } } };
    let (b, files) = lay.put_tree(LAYER, tree, annotations, &mut done)?;
    oci::save_layer_record(cache, &b.digest, &files)?;
    oci::write_atomic(&rec, json!({ "digest": b.digest, "size": b.size }).to_string().as_bytes())?;
    Ok(b)
}

/// A React Native app (base/react-native, docs/react-native.md): nothing of it is lifted. Its module is the base's
/// runtime, the same for every app of the base: Hermes's VM, Yoga, rt/react-native (React Native's native side, the
/// drawing, the host's calls) and env.js as Hermes's bytecode. The app is its files: the bundle (`run.exe`, Hermes's
/// bytecode) that the runtime runs.
#[allow(clippy::too_many_arguments)]
fn react_native(root: &Path, r: &Recipe, base: &Base, t: &Tools, cache: &Path, out: &Path, ex: &Extracted, game: &Tree, tree: &str, tree_files: usize,
                sha: &str, exe: &Path, start: Instant, run: &dyn Runner) -> R<String> {
    // the bundle: named as in an APK's assets/ (the runtime finds it there, app.config beside it), Hermes's bytecode of
    // the version the VM runs (a bundle of plain JavaScript would need the compiler)
    if !r.exe.ends_with("/index.android.bundle") { return Err(format!("[run] exe = \"{}\": a React Native app's is its index.android.bundle (docs/spec/platforms/react-native.md)", r.exe)); }
    let mut head = [0u8; 12];
    std::io::Read::read_exact(&mut io(std::fs::File::open(exe), exe)?, &mut head).map_err(|_| format!("{}: not a Hermes bundle", r.exe))?;
    if head[..8] != [0xc6, 0x1f, 0xbc, 0x03, 0xc1, 0x03, 0x19, 0x1f] { return Err(format!("{}: not Hermes bytecode (export the app with Hermes: `expo export --platform android`)", r.exe)); }
    let v = u32::from_le_bytes(head[8..12].try_into().unwrap());
    if v != 99 { return Err(format!("{}: Hermes bytecode version {v}; base/react-native:1 runs version 99 (React Native 0.88, Hermes 1.0.0)", r.exe)); }
    let hermes = crate::toolchain::hermes(root)?;
    let system = crate::events::step("system", json!({ "base": base.reference(), "libraries": [] }));
    let t3 = Instant::now();
    let deps = rt_deps(root)?;
    // WebAssembly's exception instructions of now (try_table) for setjmp and C++ alike, as wasi-sdk's libc++ and
    // Hermes (tools/hermes/build.sh) are built: Chrome refuses a module that mixes them with the legacy ones
    let mut c_flags = cflags(t, cache, &base.opt, 32, &base.os);
    c_flags.extend(["-std=gnu23".into(), "-mllvm".into(), "-wasm-use-legacy-eh=false".into()]);
    let hermes_id = format!("hermes {}", oci::sha256(&io(std::fs::read(hermes.join("lib/libhermesvmlean_a.a")), &hermes)?));
    let mut cxx_flags = cflags(t, cache, &base.opt, 32, &base.os);
    cxx_flags.extend(["-std=c++20".into(), "-fwasm-exceptions".into(), "-mllvm".into(), "-wasm-use-legacy-eh=false".into(), format!("-I{}", hermes.join("include").display()), format!("-ffile-prefix-map={}=/hermes", hermes.display())]);
    let (cs, cxxs): (Vec<&String>, Vec<&String>) = base.sources.iter().partition(|s| s.ends_with(".c"));
    let item = |s: &String, extra: &str| { let p = root.join(s); let c = std::fs::read(&p).map(|d| oci::sha256(&d)).unwrap_or_default(); (s.clone(), p, format!("source {s} {c}\ndeps {deps}{extra}")) };
    let (mut objs, n1) = compile_cached(t, cache, "rt", cs.iter().map(|s| item(s, "")).collect(), &c_flags, Some(&system), run)?;
    let (o2, n2) = compile_cached(t, cache, "rt", cxxs.iter().map(|s| item(s, &format!("\n{hermes_id}"))).collect(), &cxx_flags, Some(&system), run)?;
    objs.extend(o2);
    // env.js: React Native's native modules and Fabric's UI manager in JavaScript, as Hermes's bytecode in a C array
    let env = root.join("rt/react-native/env.js");
    let env_src = io(std::fs::read(&env), &env)?;
    let key = oci::sha256(format!("env {}\n{hermes_id}\n", oci::sha256(&env_src)).as_bytes());
    let gen = cache.join("gen").join(format!("env-{}.c", &key[..32]));
    if !gen.is_file() {
        io(std::fs::create_dir_all(cache.join("gen")), cache)?;
        let hbc = tmp_name(&gen.with_extension("hbc"));
        let o = run.run(Job::new("hermesc", &hermes.join("bin/hermesc"), "env.js").args(["-O", "-emit-binary", "-out"]).arg(&hbc).arg(&env))?;
        if !o.ok { return Err(format!("hermesc rt/react-native/env.js: {}", String::from_utf8_lossy(&o.stderr).lines().take(8).collect::<Vec<_>>().join("\n"))); }
        let b = io(std::fs::read(&hbc), &hbc)?; let _ = std::fs::remove_file(&hbc);
        let mut c = String::from("const unsigned char rn_env_hbc[] __attribute__((aligned(16))) = {");
        for (i, x) in b.iter().enumerate() { if i % 32 == 0 { c.push('\n'); } c.push_str(&x.to_string()); c.push(','); }
        c.push_str(&format!("\n}};\nconst unsigned rn_env_hbc_size = {};\n", b.len()));
        let tmp = tmp_name(&gen); io(std::fs::write(&tmp, c), &tmp)?; io(std::fs::rename(&tmp, &gen), &gen)?;
    }
    let (o3, n3) = compile_cached(t, cache, "gen", vec![("env.c".into(), gen.clone(), format!("generated {key}"))], &c_flags, None, run)?;
    objs.extend(o3);
    let n = n1 + n2 + n3;
    say(&format!("runtime: {} sources and env.js, {n} compiled ({:.1} s)", base.sources.len(), t3.elapsed().as_secs_f64()));
    if n == 0 { system.cached(); } else { system.done(); }

    // the module: linked with C++'s libraries for WebAssembly's exceptions (JSI throws)
    let pack = crate::events::step("pack", json!({}));
    let libs: Vec<PathBuf> = ["libhermesvmlean_a.a", "libjsi.a", "libyoga.a"].iter().map(|l| hermes.join("lib").join(l)).collect();
    let mut link: Vec<String> = TARGET.iter().map(|s| s.to_string()).collect();
    link.extend(["-pthread".into(), "-fwasm-exceptions".into()]);
    // (clang links wasi-sdk's libc++ built for them with -fwasm-exceptions, but not its unwinder). Without DWARF:
    // wasi-sdk's libc++ brings 3.8 MB of it, more than the code (2 MB); the names section stays, for stack traces
    let tail: Vec<String> = ["-mllvm", "-wasm-enable-sjlj", "-mllvm", "-wasm-use-legacy-eh=false", "-lsetjmp", "-lunwind", "-lwasi-emulated-mman", "-lwasi-emulated-signal", "-lwasi-emulated-process-clocks", "-lwasi-emulated-getpid",
        "-Wl,--strip-debug", "-Wl,--import-memory,--shared-memory,--initial-memory=67108864,--max-memory=4294967296,--export=wasi_thread_start,--export=rt_last_pc,--stack-first,-z,stack-size=8388608", "-Wl,--export=__heap_base"]
        .iter().map(|s| s.to_string()).collect();
    let mut key = format!("link react-native 1 (as app.wasm)\nclang {}\nflags {} {}\n", t.clang_version, link.join(" "), tail.join(" "));
    for o in objs.iter().chain(&libs) { key.push_str(&format!("{}\n", oci::sha256(&io(std::fs::read(o), o)?))); }
    let key = oci::sha256(key.as_bytes());
    let wasm = cache.join("link").join(format!("{key}.wasm"));
    if wasm.is_file() { say(&format!("link: cached ({})", &key[..16])); } else {
        io(std::fs::create_dir_all(cache.join("link")), cache)?;
        let tmp = tmp_name(&wasm); let _ = std::fs::remove_dir_all(&tmp); io(std::fs::create_dir_all(&tmp), &tmp)?;
        let o = run.run(Job::new("clang", &t.clang.with_file_name("clang++"), "app.wasm").args(&link).args(&objs).args(&libs).arg("-o").arg(tmp.join("app.wasm")).args(&tail))?;
        if !o.ok { return Err(format!("link failed: {}", String::from_utf8_lossy(&o.stderr).lines().take(12).collect::<Vec<_>>().join("\n"))); }
        io(std::fs::rename(tmp.join("app.wasm"), &wasm), &wasm)?;
        let _ = std::fs::remove_dir_all(&tmp);
        say(&format!("link: {} objects and Hermes", objs.len()));
    }

    let base_tree = base_layer(root, base, &Census::new(root, base, &[], &[])?)?;
    unlifted_image(r, base, &base_tree, cache, out, game, tree, tree_files, sha, ex, &wasm, pack,
        json!({ "hermes": hermes_id.trim_start_matches("hermes "), "clang": t.clang_version, "runtime_opt": base.opt }), start)
}

/// An image's `source`, whether its app is lifted or not: which bytes it was made from (docs/spec/image.md#the-config)
fn made_from(r: &Recipe, sha: &str, ex: &Extracted) -> serde_json::Value {
    let mut source = json!({ "sha256": sha, "extract": r.source.extract, "added": ex.added });
    if !ex.read.is_empty() { source["inputs"] = json!(ex.read); }
    source
}
/// The image of an app none of which is lifted (React Native's, .NET's): the base's layer, the app's files, the module
#[allow(clippy::too_many_arguments)]
fn unlifted_image(r: &Recipe, base: &Base, base_tree: &Tree, cache: &Path, out: &Path, game: &Tree, tree: &str, tree_files: usize, sha: &str, ex: &Extracted,
                  wasm: &Path, pack: crate::events::Step, build: serde_json::Value, start: Instant) -> R<String> {
    let local = !r.inputs.iter().all(|i| matches!(i.pin, Pin::BuiltBy(_)));
    let tmp_out = tmp_name(out);
    let lay = Layout::create(&tmp_out)?;
    let base_blob = file_layer(&lay, base_tree, cache, out, &[(ROLE, "base"), (TITLE, &base.reference())], None)?;
    let own = |role: &'static str, title: String| -> Vec<(&'static str, String)> { let mut a = vec![(ROLE, role.to_string()), (TITLE, title)]; if local { a.push((LOCAL, "true".into())); } a };
    let put = |media: &str, data: &[u8], a: Vec<(&'static str, String)>| { let v: Vec<(&str, &str)> = a.iter().map(|(k, v)| (*k, v.as_str())).collect(); lay.put(media, data, &v) };
    let app = { let a = own("app", r.name.clone()); let v: Vec<(&str, &str)> = a.iter().map(|(k, v)| (*k, v.as_str())).collect(); file_layer(&lay, game, cache, out, &v, None)? };
    let module = put(MODULE, &io(std::fs::read(wasm), wasm)?, own("module", "app.wasm".into()))?;
    let mut run = json!({ "exe": r.exe, "args": r.args });
    if let Some(d) = &r.display { run["display"] = json!(d); }
    let config = json!({
        "schema": 1, "name": r.name, "platform": r.platform, "abi": oci::ABI,
        "about": { "display_name": r.display_name, "version": r.version, "revision": r.revision },
        "architecture": base.architecture, "os": base.os, "base": base.reference(),
        "tree": { "digest": format!("sha256:{tree}"), "files": tree_files },
        "run": run,
        "guest": null, "cpu": { "features": [] }, "dll": {}, "libraries": [], "registry": [], "imports": [],
        "permissions": if r.network { json!({ "network": true }) } else { serde_json::Value::Null },
        "source": made_from(r, sha, ex),
        "build": build,
    });
    let cfg = lay.put_json(oci::CONFIG, &config, &[])?;
    let manifest = json!({ "schemaVersion": 2, "mediaType": oci::MANIFEST, "artifactType": oci::ARTIFACT, "config": cfg.descriptor(),
        "layers": [base_blob.descriptor(), app.descriptor(), module.descriptor()], "annotations": { TITLE: r.name, "org.pisco.base": base.reference() } });
    let man = lay.put_json(oci::MANIFEST, &manifest, &[])?;
    lay.finish(&man, &r.name)?;
    if out.exists() { io(std::fs::remove_dir_all(out), out)?; }
    if let Some(p) = out.parent() { io(std::fs::create_dir_all(p), p)?; }
    io(std::fs::rename(&tmp_out, out), out)?;
    for (b, what) in [(&base_blob, "layer"), (&app, "layer"), (&module, "module"), (&cfg, "config")] {
        say(&format!("  {what:6} {:8} sha256:{} {:>10} bytes  {}", b.annotations.get(ROLE).map(|s| s.as_str()).unwrap_or(""), b.digest, b.size, b.annotations.get(TITLE).map(|s| s.as_str()).unwrap_or("")));
    }
    pack.done();
    let digest = man.digest.clone();
    say(&format!("image {}: manifest sha256:{} ({:.1} s)", out.display(), digest, start.elapsed().as_secs_f64()));
    if crate::events::json() { crate::events::emit(json!({ "event": "built", "app": r.name, "image": out, "manifest": format!("sha256:{digest}"), "seconds": (start.elapsed().as_secs_f64() * 10.0).round() / 10.0 })); }
    else { println!("sha256:{digest}"); }
    Ok(digest)
}

/// A .NET Framework app (base/dotnet, docs/dotnet.md): nothing of it is lifted. Its module is the base's runtime, the
/// same for every app of the base: Mono's interpreter as Microsoft builds it for WASI, and rt/dotnet (what .NET's own
/// libraries and the app P/Invoke). The app is its files, assemblies among them; the framework's own are in the base's
/// layer, in C:\\dotnet.
#[allow(clippy::too_many_arguments)]
fn dotnet(root: &Path, r: &Recipe, base: &Base, t: &Tools, cache: &Path, out: &Path, ex: &Extracted, game: &Tree, tree: &str, tree_files: usize,
          sha: &str, exe: &Path, start: Instant, run: &dyn Runner) -> R<String> {
    if !is_assembly(&io(std::fs::read(exe), exe)?) { return Err(format!("[run] exe = \"{}\": not a .NET assembly of IL only (docs/spec/platforms/dotnet.md)", r.exe)); }
    let pkg = crate::toolchain::mono(root)?;
    let (native, managed) = (pkg.join("runtimes/wasi-wasm/native"), pkg.join("runtimes/wasi-wasm/lib/net8.0"));
    let system = crate::events::step("system", json!({ "base": base.reference(), "libraries": [] }));
    let t3 = Instant::now();
    let deps = rt_deps(root)?;
    // One thread: Mono's build for WASI is for wasm32-wasip1, whose errno is a plain variable. The objects are for that
    // C library; atomics stay, for the rings the host's threads read
    let mut target: Vec<String> = TARGET.iter().map(|s| s.to_string()).collect(); target[0] = "--target=wasm32-wasip1".into();
    let mut c_flags = target.clone();
    c_flags.extend(cflags(t, cache, &base.opt, 32, &base.os).into_iter().skip(TARGET.len()));
    c_flags.extend(["-std=gnu23", "-mllvm", "-wasm-use-legacy-eh=false", "-D_Thread_local=", "-D__thread=", "-D_WASI_EMULATED_PROCESS_CLOCKS", "-D_WASI_EMULATED_SIGNAL", "-D_WASI_EMULATED_MMAN"].map(String::from));
    c_flags.extend([format!("-I{}", native.join("include/mono-2.0").display()), format!("-ffile-prefix-map={}=/mono", pkg.display())]);
    let libs: Vec<PathBuf> = ["component-debugger-stub-static", "component-diagnostics_tracing-stub-static", "component-hot_reload-stub-static", "component-marshal-ilgen-static", "ee-interp", "icall-table", "sgen-2.0", "wasm-simd"]
        .iter().map(|l| native.join(if *l == "sgen-2.0" { "libmonosgen-2.0.a".to_string() } else { format!("libmono-{l}.a") })).collect();
    let mono_id = format!("mono {}", crate::toolchain::tool(root, "mono")?.version);
    let items = base.sources.iter().map(|s| { let p = root.join(s); let c = std::fs::read(&p).map(|d| oci::sha256(&d)).unwrap_or_default(); (s.clone(), p, format!("source {s} {c}\ndeps {deps}\n{mono_id}")) }).collect();
    let (objs, n) = compile_cached(t, cache, "rt", items, &c_flags, Some(&system), run)?;
    say(&format!("runtime: {} sources, {n} compiled ({:.1} s)", base.sources.len(), t3.elapsed().as_secs_f64()));
    if n == 0 { system.cached(); } else { system.done(); }

    // the module. Mono's objects do not say they have atomics, and the memory is shared with the host's threads:
    // --no-check-features; no thread of the module's own runs them. Mono finds its stack between the data's end and
    // the heap's start: --no-stack-first
    let pack = crate::events::step("pack", json!({}));
    let tail: Vec<String> = ["-lsetjmp", "-lwasi-emulated-mman", "-lwasi-emulated-signal", "-lwasi-emulated-process-clocks", "-lwasi-emulated-getpid",
        "-Wl,--strip-debug,--no-check-features", "-Wl,--import-memory,--shared-memory,--initial-memory=134217728,--max-memory=4294967296,--export=rt_last_pc,--no-stack-first,-z,stack-size=8388608", "-Wl,--export=__heap_base"]
        .iter().map(|s| s.to_string()).collect();
    let mut key = format!("link dotnet 1 (as app.wasm)\nclang {}\nflags {} {}\n", t.clang_version, target.join(" "), tail.join(" "));
    for o in objs.iter().chain(&libs) { key.push_str(&format!("{}\n", oci::sha256(&io(std::fs::read(o), o)?))); }
    let wasm = cache.join("link").join(format!("{}.wasm", oci::sha256(key.as_bytes())));
    if wasm.is_file() { say("link: cached"); } else {
        io(std::fs::create_dir_all(cache.join("link")), cache)?;
        let tmp = tmp_name(&wasm); let _ = std::fs::remove_dir_all(&tmp); io(std::fs::create_dir_all(&tmp), &tmp)?;
        let o = run.run(Job::new("clang", &t.clang.with_file_name("clang++"), "app.wasm").args(&target).args(&objs).args(&libs).arg("-o").arg(tmp.join("app.wasm")).args(&tail))?;
        if !o.ok { return Err(format!("link failed: {}", String::from_utf8_lossy(&o.stderr).lines().take(12).collect::<Vec<_>>().join("\n"))); }
        io(std::fs::rename(tmp.join("app.wasm"), &wasm), &wasm)?;
        let _ = std::fs::remove_dir_all(&tmp);
        say(&format!("link: {} objects and Mono", objs.len()));
    }
    let mut base_tree = base_layer(root, base, &Census::new(root, base, &[], &[])?)?;
    base_tree.dir("dotnet");
    let (mut fs, mut ds) = (Vec::new(), Vec::new()); walk(&managed, "", &mut fs, &mut ds)?;
    fs.push(("System.Private.CoreLib.dll".into(), native.join("System.Private.CoreLib.dll")));
    let hashing = "System.Security.Cryptography.dll"; fs.retain(|(n, _)| n != hashing); fs.push((hashing.into(), crate::toolchain::mono_linux(root)?.join(hashing)));
    for (f, note) in [("LICENSE.TXT", "LICENSE.TXT"), ("THIRD-PARTY-NOTICES.TXT", "THIRD-PARTY-NOTICES.TXT")] { fs.push((f.into(), pkg.join(note))); }
    fs.sort();
    for (n, h) in fs { if n.ends_with(".dll") || n.ends_with(".TXT") { base_tree.file(&format!("dotnet/{n}"), io(std::fs::read(&h), &h)?); } }
    unlifted_image(r, base, &base_tree, cache, out, game, tree, tree_files, sha, ex, &wasm, pack,
        json!({ "mono": mono_id.trim_start_matches("mono "), "clang": t.clang_version, "runtime_opt": base.opt }), start)
}
/// Whether a PE file is a .NET assembly with no machine code: it has a CLI header, whose flags say ILONLY
fn is_assembly(b: &[u8]) -> bool {
    let u32at = |at: usize| b.get(at..at + 4).map(|x| u32::from_le_bytes(x.try_into().unwrap()) as usize);
    let u16at = |at: usize| b.get(at..at + 2).map(|x| u16::from_le_bytes(x.try_into().unwrap()) as usize);
    (|| {
        let pe = u32at(0x3C)?; if b.get(pe..pe + 4)? != b"PE\0\0" { return None; }
        let (sections, opt) = (u16at(pe + 6)?, pe + 24);
        let dirs = opt + if u16at(opt)? == 0x20B { 112 } else { 96 };
        let cli = u32at(dirs + 14 * 8)?; if cli == 0 { return None; }
        let table = opt + u16at(pe + 20)?;
        let at = (0..sections).find_map(|i| { let s = table + 40 * i; let (size, rva, raw) = (u32at(s + 16)?, u32at(s + 12)?, u32at(s + 20)?); (cli >= rva && cli < rva + size).then_some(raw + cli - rva) })?;
        Some(u32at(at + 16)? & 1 != 0)
    })().unwrap_or(false)
}

/// [shaders] translate: the app's files below each place it names (an engine's shader cache), every shader container
/// in them translated by tools/shader-prep.mjs (DXBC by web/gpu/dxbc2wgsl.js, DXIL by dxil2spv and naga) into
/// <cache>/shaders/files-<key>/shaders, once per set of files and version of the tools: that folder, or None
fn translate_shaders(root: &Path, r: &Recipe, ex: &Extracted, cache: &Path, run: &dyn Runner) -> R<Option<PathBuf>> {
    if r.translate.is_empty() { return Ok(None); }
    let mut files: Vec<(&String, &PathBuf)> = Vec::new();
    for p in &r.translate {
        let g = recipe::drive_path(p)?.to_ascii_lowercase();
        let below: Vec<_> = ex.files.iter().filter(|(f, _)| { let f = f.to_ascii_lowercase(); f == g || f.starts_with(&format!("{g}/")) }).collect();
        if below.is_empty() { return Err(format!("[shaders] translate: {p} is not among the app's files")); }
        files.extend(below);
    }
    files.sort(); files.dedup();
    let mut key = String::from("shaders.translate\n");
    for f in ["tools/shader-prep.mjs", "tools/dxbc-wgsl/dxbc2wgsl.mjs", "web/gpu/dxbc2wgsl.js", "target/dxil2spv", "web/gpu/spirv.js", "web/gpu/spirv-prep.js", "web/sha256.mjs", "packaging/toolchain.lock"] { if let Ok(d) = std::fs::read(root.join(f)) { key.push_str(&format!("{f} {}\n", oci::sha256(&d))); } }
    for (g, h) in &files { key.push_str(&format!("{g} {}\n", oci::file_sha256(h)?)); }
    for d in &r.without { key.push_str(&format!("without {d}\n")); }
    let key = oci::sha256(key.as_bytes());
    let dir = cache.join("shaders").join(format!("files-{}", &key[..32]));
    let t = Instant::now();
    if dir.is_dir() { say(&format!("shaders: {} files' shaders, cached ({})", files.len(), &key[..16])); return Ok(Some(dir.join("shaders"))); }
    let tmp = tmp_name(&dir); let _ = std::fs::remove_dir_all(&tmp); io(std::fs::create_dir_all(&tmp), &tmp)?;
    let log = tmp.join("prep.log");
    let o = run.run(Job::new("node", Path::new("node"), "tools/shader-prep.mjs").arg(root.join("tools/shader-prep.mjs")).args(files.iter().map(|(_, h)| h.as_os_str())).arg("--out").arg(tmp.join("shaders")).args(r.without.iter().flat_map(|d| ["--without", d.as_str()])).log(&log))?;
    if !o.ok { return Err(format!("[shaders] translate: tools/shader-prep.mjs failed: see {}", log.display())); }
    let line = String::from_utf8_lossy(&o.stdout).lines().last().unwrap_or("").split(" -> ").next().unwrap_or("").trim_start_matches("shader-prep: ").to_string();
    publish(&tmp, &dir)?;
    say(&format!("shaders: {line} ({:.1} s)", t.elapsed().as_secs_f64()));
    Ok(Some(dir.join("shaders")))
}
/// The translated shaders as a layer's files: `shaders/` in the folder of the app's exe, where the GPU back end looks
fn shader_tree(dir: &Path, folder: &str) -> R<Tree> {
    let (mut fs, mut ds) = (Vec::new(), Vec::new());
    if dir.is_dir() { walk(dir, "", &mut fs, &mut ds)?; }
    let mut tree = Tree::default();
    let at = |rel: &str| if folder.is_empty() { format!("shaders/{rel}") } else { format!("{folder}/shaders/{rel}") };
    tree.dir(&at("").trim_end_matches('/').to_string());
    for (rel, h) in fs { tree.host_file(&at(&rel), &h, false, 0)?; }
    Ok(tree)
}

/// [warmup]: the image run once in Node (SW_HLSL_CAPTURE: D3DCompile logs each source it has no shader for and
/// answers with a placeholder; SW_SPIRV_CAPTURE: vkCreateShaderModule logs each SPIR-V module; SW_EXIT_FRAMES: the run ends after that many presents), the logged sources compiled
/// by tools/hlsl-prep.mjs (dxc, then tools/shader-prep.mjs: dxil2spv and naga) into <cache>/shaders/<key>, once per
/// image and session; returned as a layer: the files under the folder of the app's exe, `shaders/`
#[allow(clippy::too_many_arguments)]
fn shaders_layer(root: &Path, r: &Recipe, sh: &recipe::Shaders, image: &Path, image_digest: &str, app_guest: &str, cache: &Path, run: &dyn Runner) -> R<Tree> {
    let session = sh.session.as_ref().map(|s| r.dir.join(s));
    let mut key = format!("image {image_digest}\nframes {}\n", sh.frames);
    if let Some(s) = &session { key.push_str(&format!("session {}\n", oci::sha256(&io(std::fs::read(s), s)?))); }
    for f in ["tools/hlsl-prep.mjs", "tools/shader-prep.mjs", "target/dxil2spv"] { let p = root.join(f); if let Ok(d) = std::fs::read(&p) { key.push_str(&format!("{f} {}\n", oci::sha256(&d))); } }
    let key = oci::sha256(key.as_bytes());
    let dir = cache.join("shaders").join(&key[..32]);
    let t = Instant::now();
    if dir.is_dir() { say(&format!("shaders: cached ({})", &key[..16])); } else {
        let tmp = tmp_name(&dir); let _ = std::fs::remove_dir_all(&tmp); io(std::fs::create_dir_all(&tmp), &tmp)?;
        let exe = std::env::current_exe().map_err(|e| e.to_string())?;
        let log = tmp.join("capture.log");
        let mut cmd = Job::new("pisco", &exe, "[warmup]").arg("run").arg(image).env("SW_HLSL_CAPTURE", "1").env("SW_SPIRV_CAPTURE", "1").env("SW_EXIT_FRAMES", sh.frames.to_string()).env("SW_PACE", "off").env_remove("SW_STRICT").log(&log);
        if let Some(s) = &session { cmd = cmd.arg("--session").arg(s); }
        let o = run.run(cmd)?;
        let sources = String::from_utf8_lossy(&std::fs::read(&log).unwrap_or_default()).matches("d3dcompile-source ").count() + String::from_utf8_lossy(&std::fs::read(&log).unwrap_or_default()).matches("vulkan-spirv ").count();
        if !o.ok && sources == 0 { return Err(format!("[warmup]: the run ended with {} and compiled nothing: see {}", o.code.map(|c| format!("exit status {c}")).unwrap_or("a signal".into()), log.display())); }
        let app = tmp.join("app");
        let o = run.run(Job::new("node", Path::new("node"), "tools/hlsl-prep.mjs").arg(root.join("tools/hlsl-prep.mjs")).arg(&log).arg("--app").arg(&app).log(&tmp.join("prep.log")))?;
        if !o.ok { return Err(format!("[warmup]: tools/hlsl-prep.mjs failed: see {}", tmp.join("prep.log").display())); }
        publish(&tmp, &dir)?;
        say(&format!("shaders: {sources} sources compiled and translated ({:.1} s)", t.elapsed().as_secs_f64()));
    }
    let (mut fs, mut ds) = (Vec::new(), Vec::new());
    let src = dir.join("app");
    if src.is_dir() { walk(&src, "", &mut fs, &mut ds)?; }
    let mut tree = Tree::default();
    let join = |rel: &str| if app_guest.is_empty() { rel.to_string() } else { format!("{app_guest}/{rel}") };
    for d in ds { tree.dir(&join(&d)); }
    for (rel, h) in fs { tree.host_file(&join(&rel), &h, false, 0)?; }
    Ok(tree)
}

/// The base's layer: its folder, the folders it names, its fonts, a placeholder for each DLL of the core
fn base_layer(root: &Path, base: &Base, cen: &Census) -> R<Tree> {
    let mut tree = Tree::default();
    let (mut fs, mut ds) = (Vec::new(), Vec::new());
    if base.files_dir.is_dir() { walk(&base.files_dir, "", &mut fs, &mut ds)?; }
    for d in ds { tree.dir(&d); }
    for (g, h) in fs { tree.file(&g, io(std::fs::read(&h), &h)?); }
    for d in &base.dirs { tree.dir(&recipe::drive_path(&format!("C:\\{d}"))?); }
    for (g, src) in &base.fonts { let p = root.join(src); tree.file(&recipe::drive_path(&format!("C:\\{g}"))?, io(std::fs::read(&p), &p)?); }
    placeholders(&mut tree, base, &cen.dlls_of("base"), &base.reference());
    Ok(tree)
}
fn placeholders(tree: &mut Tree, base: &Base, dlls: &[String], from: &str) {
    let dir = recipe::drive_path(&format!("C:\\{}", base.system32)).unwrap_or_default();
    for d in dlls { tree.file(&format!("{dir}/{d}"), format!("pisco: {d} is built into the runtime ({from}); there is no code in this file.\r\n").into_bytes()); }
}

#[cfg(test)]
mod tests {
    use super::unzip;
    /// a recipe of `d` whose input is a folder of it, `source`, with `files`
    fn folder_recipe(d: &std::path::Path, files: &str) -> super::R<super::Recipe> {
        std::fs::write(d.join("recipe.toml"), format!(r#"
schema = 1
name = "folder-selection"
from = "base/windows-x86:1"
[[input]]
id = "game"
kind = "folder"
file = "source"
files = {files}
unpinned = "synthetic files made by this test"
[[extract]]
kind = "folder"
input = "game"
app = 'C:\Game'
[run]
exe = 'C:\Game\Game.exe'
"#)).unwrap();
        crate::recipe::load_recipe(d)
    }
    #[test]
    fn folder_selection_leaves_personal_files_out() {
        use std::os::unix::fs::MetadataExt;
        let d = tmp("folder-selection");
        let src = d.join("source"); let cache = d.join("cache");
        std::fs::create_dir_all(src.join("Base")).unwrap();
        std::fs::create_dir_all(src.join("saves/empty")).unwrap();
        for (name, bytes) in [("Game.exe", "program"), ("Base/Pak.dat", "game data"), ("Base/game.key", "personal"), ("saves/one.sav", "save")] {
            std::fs::write(src.join(name), bytes).unwrap();
        }
        let r = folder_recipe(&d, r#"["game.exe", 'base\pak.dat']"#).unwrap();
        let files = r.primary.files.as_deref();
        let sha = super::folder_digest(&src, files, false).unwrap();
        // The old builder cached the whole folder under the selected files' digest. The new extraction must
        // ignore that cache, match names without regard to case, and keep only the selected files' parents.
        let old = cache.join("extract").join(format!("{sha}-folder"));
        std::fs::create_dir_all(old.join("app")).unwrap();
        std::fs::write(old.join("app/game.key"), "personal").unwrap();
        let ex = super::extract(&r, &src, &[], &sha, &cache, &[]).unwrap();
        assert_ne!(ex.dir, old);
        // by the recipe's names: the folder's may be in another case
        assert_eq!(ex.files.keys().map(String::as_str).collect::<Vec<_>>(), ["Game/base/pak.dat", "Game/game.exe"]);
        assert_eq!(ex.dirs, ["Game", "Game/base"]);
        assert_eq!(std::fs::read(&ex.files["Game/base/pak.dat"]).unwrap(), b"game data");
        std::fs::write(src.join("Base/game.key"), "changed personal value").unwrap();
        assert_eq!(sha, super::folder_digest(&src, files, false).unwrap());
        // a folder by its name: every file below it, under the recipe's name for the folder; a file that comes or goes there
        // is another input
        let whole = ["game.exe".to_string(), "base/".to_string()];
        let (mut fs, mut ds) = (Vec::new(), Vec::new()); super::walk_as(&src, "", &mut fs, &mut ds, false).unwrap();
        assert_eq!(super::selected(&src, &whole, &fs).unwrap().into_iter().map(|(n, _)| n).collect::<Vec<_>>(), ["game.exe", "base/Pak.dat", "base/game.key"]);
        let was = super::folder_digest(&src, Some(&whole), false).unwrap();
        std::fs::write(src.join("Base/new.dat"), "new").unwrap(); assert_ne!(was, super::folder_digest(&src, Some(&whole), false).unwrap());
        std::fs::remove_file(src.join("Base/new.dat")).unwrap(); assert_eq!(was, super::folder_digest(&src, Some(&whole), false).unwrap());
        assert!(folder_recipe(&d, r#"["Base/", 'base\pak.dat']"#).err().unwrap().contains("is below Base/, which is named too"));
        assert!(folder_recipe(&d, r#"["Base/", "baser/x.dat"]"#).is_ok());
        // two files whose names differ in case only (made up here: this disk may not hold both)
        let mut two = fs.clone(); two.push(("BASE/pak.DAT".into(), src.join("Base/Pak.dat")));
        assert!(super::selected(&src, &whole, &two).unwrap_err().contains("are one name on Windows"));
        assert!(super::folder_digest(&src, Some(&["maps/".to_string()]), false).unwrap_err().contains("has no file in maps/"));
        // the extraction's links are still the folder's files: it is not made again
        let made = std::fs::metadata(&ex.dir).unwrap().ino();
        let again = super::extract(&r, &src, &[], &sha, &cache, &[]).unwrap();
        assert_eq!(again.files.keys().collect::<Vec<_>>(), ex.files.keys().collect::<Vec<_>>());
        assert_eq!(std::fs::metadata(&again.dir).unwrap().ino(), made);
        // a copy with the names in another case is the same input; a pin over the folder's own names still holds
        let other = d.join("other"); std::fs::create_dir_all(other.join("BASE")).unwrap();
        std::fs::write(other.join("GAME.EXE"), "program").unwrap(); std::fs::write(other.join("BASE/PAK.DAT"), "game data").unwrap();
        assert_eq!(sha, super::folder_digest(&other, files, false).unwrap());
        let own = super::folder_digest(&other, None, false).unwrap();
        let line = |n: &str, s: &str| (n.to_string(), 'f', super::oci::sha256(s.as_bytes()));
        let by_disk = super::oci::tree_digest(&[line("BASE/PAK.DAT", "game data"), line("GAME.EXE", "program")]);
        let pin = |s: &str| super::Pin::Sha256(vec![s.to_string()]);
        assert_eq!(super::folder_sha(&other, files, false, &pin(&by_disk)).unwrap(), by_disk);
        for p in [pin(&sha), pin(&own)] { assert_eq!(super::folder_sha(&other, files, false, &p).unwrap(), sha); }
        std::fs::remove_dir_all(&d).unwrap();
    }
    #[test]
    fn a_folders_file_is_never_written_through() {
        let d = tmp("folder-twice");
        let src = d.join("source"); std::fs::create_dir_all(&src).unwrap();
        std::fs::write(src.join("Game.exe"), "the user's own").unwrap();
        for (files, why) in [(r#"["Game.exe", "game.exe"]"#, "named twice"), (r#"["../x"]"#, "not a path below"), (r#"["/x"]"#, "not a path below")] {
            assert!(folder_recipe(&d, files).err().unwrap().contains(why), "{files}");
        }
        // two files of one name in the extraction (as on a Mac, where Base and base are one folder)
        let mut r = folder_recipe(&d, r#"["Game.exe"]"#).unwrap();
        r.primary.files = Some(vec!["Game.exe".into(), "Game.exe".into()]);
        let ex = super::extract(&r, &src, &[], "0", &d.join("cache"), &[]).unwrap();
        assert_eq!(std::fs::read(src.join("Game.exe")).unwrap(), b"the user's own");
        assert_eq!(std::fs::read(&ex.files["Game/Game.exe"]).unwrap(), b"the user's own");
        std::fs::remove_dir_all(&d).unwrap();
    }
    // an InstallShield setup program made here: its file groups go where the recipe says, and other groups are another
    // extraction, not the one in the cache
    #[test]
    fn installshield_groups_choose_the_extraction() {
        use crate::installers::tests::{cabinet_set, setup_program};
        let d = tmp("installshield");
        let pak: Vec<u8> = (0..100_000u32).map(|i| (i.wrapping_mul(2654435761) >> 13) as u8).collect();   // four chunks
        let (hdr, cab) = cabinet_set(&[("Program", "game.exe", b"MZ"), ("Data", "pak.dat", &pak)]);
        let mut setup = setup_program(&[("data1.hdr", &hdr), ("data1.cab", &cab)]);
        let at = setup.windows(15).position(|w| w == b"Disk1\\data1.cab").unwrap(); setup[at..at + 5].copy_from_slice(b"DISK1");
        std::fs::write(d.join("setup.exe"), setup).unwrap();
        let unpack = |groups: &str| {
            std::fs::write(d.join("recipe.toml"), format!(r#"
schema = 1
name = "installshield"
from = "base/windows-x86:1"
[[input]]
id = "installer"
file = "setup.exe"
unpinned = "made by this test"
[[extract]]
kind = "installshield-setup"
input = "installer"
app = 'C:\Game'
{groups}
[run]
exe = 'C:\Game\game.exe'
"#)).unwrap();
            let r = crate::recipe::load_recipe(&d).unwrap();
            super::extract(&r, &d.join("setup.exe"), &[], "0", &d.join("cache"), &[]).map(|ex| ex.files.into_iter().map(|(n, p)| (n, std::fs::read(p).unwrap())).collect::<Vec<_>>())
        };
        let step = |groups: &str| format!("[[extract]]\nkind = \"installshield\"\ngroups = {groups}");
        let game = ("Game/game.exe".to_string(), b"MZ".to_vec());
        assert_eq!(unpack(&step("{ Program = '', Data = 'base' }")).unwrap(), [("Game/base/pak.dat".to_string(), pak), game.clone()]);
        assert_eq!(unpack(&step("{ Program = '', Data = '-' }")).unwrap(), [game]);
        assert_eq!(unpack("").unwrap(), [("Game/data1.cab".to_string(), cab), ("Game/data1.hdr".to_string(), hdr)]);
        assert!(unpack(&step("{ Program = '' }")).unwrap_err().contains("does not place: \"Data\""));
        std::fs::remove_dir_all(&d).unwrap();
    }
    #[test]
    fn cab_step_reads_a_pack() {
        let d = tmp("cabzip");
        std::fs::write(d.join("g.pk4"), zip(&[("Game.dll", b"MZ", true), ("maps/", b"", false), ("maps/One.map", b"one", false), ("maps/two.map", b"two", false)])).unwrap();
        let take = |f: &str| {
            let mut files = std::collections::BTreeMap::from([("Game/g.pk4".to_string(), d.join("g.pk4"))]);
            let c = crate::recipe::Cab { cab: r"C:\game\G.pk4".into(), input: None, files: vec![f.into()], to: r"C:\Game".into() };
            let cabinet = super::uncab(&c, &[], &mut files, &mut vec![], &d.join("ex"), None)?;
            assert!(!cabinet);
            files.remove("Game/g.pk4");
            Ok::<_, String>(files.into_iter().map(|(n, p)| (n, std::fs::read(p).unwrap())).collect::<Vec<_>>())
        };
        // found without regard to case, as in a cabinet, and placed as the archive has them
        assert_eq!(take("game.dll").unwrap(), [("Game/Game.dll".to_string(), b"MZ".to_vec())]);
        assert_eq!(take(r"maps\one.map").unwrap(), [("Game/maps/One.map".to_string(), b"one".to_vec())]);
        for f in ["no.dll", "maps", "one.map"] { let e = take(f).unwrap_err(); assert!(e.contains(&format!("{f} is not a file of the archive")), "{e}"); }
        std::fs::remove_dir_all(&d).unwrap();
    }
    // a zip of (name, data, deflate?) built here: local headers, the central directory, its end record
    fn zip(entries: &[(&str, &[u8], bool)]) -> Vec<u8> {
        zip_timed(&entries.iter().map(|&(n, d, z)| (n, d, z, 0u16, 0u16, Vec::new())).collect::<Vec<_>>())
    }
    // with each entry's DOS time and date, and its central record's extra fields
    fn zip_timed(entries: &[(&str, &[u8], bool, u16, u16, Vec<u8>)]) -> Vec<u8> {
        let (mut out, mut dir) = (Vec::new(), Vec::new());
        for (name, data, deflate, time, date, extra) in entries {
            let body = if *deflate { miniz_oxide::deflate::compress_to_vec(data, 6) } else { data.to_vec() };
            let at = out.len() as u32;
            let h = |sig: u32, central: bool| { let mut v = sig.to_le_bytes().to_vec();
                if central { v.extend(20u16.to_le_bytes()); }
                v.extend(20u16.to_le_bytes()); v.extend(0u16.to_le_bytes()); v.extend((if *deflate { 8u16 } else { 0 }).to_le_bytes());
                v.extend(time.to_le_bytes()); v.extend(date.to_le_bytes()); v.extend([0u8; 4]); v.extend((body.len() as u32).to_le_bytes()); v.extend((data.len() as u32).to_le_bytes());
                v.extend((name.len() as u16).to_le_bytes()); v.extend((if central { extra.len() as u16 } else { 0 }).to_le_bytes());
                if central { v.extend([0u8; 10]); v.extend(at.to_le_bytes()); }
                v.extend(name.as_bytes()); if central { v.extend(extra); } v };
            out.extend(h(0x04034b50, false)); out.extend(&body);
            dir.extend(h(0x02014b50, true));
        }
        let (at, n) = (out.len() as u32, entries.len() as u16);
        out.extend(&dir);
        out.extend(0x06054b50u32.to_le_bytes()); out.extend([0u8; 4]); out.extend(n.to_le_bytes()); out.extend(n.to_le_bytes());
        out.extend((dir.len() as u32).to_le_bytes()); out.extend(at.to_le_bytes()); out.extend(0u16.to_le_bytes());
        out
    }
    // the lift key's environment: nothing when no variable is set (the key of such a build is what it was before
    // LIFTER_LOCAL_REGS and the front ends' were added, so no cache goes stale), one line for each that is set, the
    // first four as they were written before
    #[test]
    fn lift_env_key_unset_adds_nothing() {
        use std::ffi::OsString;
        assert_eq!(super::lift_env_key(|_| None), "");
        assert_eq!(super::lift_env_key(|v| (v == "LIFTER_AGAIN").then(|| OsString::from("0"))), "env LIFTER_AGAIN=0\n");
        assert_eq!(super::lift_env_key(|v| (v == "LIFTER_LOCAL_REGS").then(|| OsString::from("1"))), "env LIFTER_LOCAL_REGS=1\n");
        assert_eq!(super::lift_env_key(|v| (v == "RV2C_CALLX").then(OsString::new)), "env RV2C_CALLX=\n");   // set but empty: RV2C_CALLX's loads change
        // a profile's line has its file's sha256 (of "1000 2000\n" here), so a new profile at the same path is a new lift
        let f = std::env::temp_dir().join(format!("pisco-lift-env-{}.txt", std::process::id()));
        std::fs::write(&f, "1000 2000\n").unwrap();
        let k = super::lift_env_key(|v| (v == "LIFTER_A64_TARGETS").then(|| f.clone().into_os_string()));
        std::fs::remove_file(&f).unwrap();
        assert_eq!(k, format!("env LIFTER_A64_TARGETS={} sha256 {}\n", f.display(), super::oci::sha256(b"1000 2000\n")));
        let both = |v: &str| matches!(v, "LIFTER_MUSTTAIL" | "LIFTER_AGAIN").then(|| OsString::from("2"));
        assert_eq!(super::lift_env_key(both), "env LIFTER_AGAIN=2\nenv LIFTER_MUSTTAIL=2\n");
    }
    // every variable the lifter's sources read is in LIFT_ENV or in LIFT_ENV_NOT, and every name there is still read.
    // A name is found two ways: a literal "LIFTER_...", "RV2C_...", "A2C_..." or "PISCO_..." anywhere, however it is
    // read; and the literal a call of `var`, `var_os` or a function with "env" in its name starts with (spaces
    // allowed: `std::env::var( "X")`, `use std::env::var; var("X")`, rv64.rs's `env_num("X", ..)`). Not found: a name
    // without those prefixes read through a helper without "env" in its name. Which list a name belongs in, the test
    // cannot tell: that is a reading of what the lifter does with it.
    #[test]
    fn lift_env_lists_what_the_lifter_reads() {
        fn sources(dir: &std::path::Path, out: &mut Vec<String>) {
            for e in std::fs::read_dir(dir).unwrap() {
                let p = e.unwrap().path();
                if p.is_dir() { sources(&p, out); } else if p.extension().is_some_and(|x| x == "rs") { out.push(std::fs::read_to_string(&p).unwrap()); }
            }
        }
        let mut texts = Vec::new();
        sources(&std::path::Path::new(env!("CARGO_MANIFEST_DIR")).join("../lifter/src"), &mut texts);
        let word = |c: char| c.is_ascii_alphanumeric() || c == '_';
        let mut read = std::collections::BTreeSet::new();
        for text in &texts {
            for (at, _) in text.match_indices('"') {
                let rest = &text[at + 1..];
                let n = rest.find(|c: char| !(c.is_ascii_uppercase() || c.is_ascii_digit() || c == '_')).unwrap_or(rest.len());
                if rest[n..].starts_with('"') && ["LIFTER_", "RV2C_", "A2C_", "PISCO_"].iter().any(|p| rest[..n].starts_with(p)) { read.insert(rest[..n].to_string()); }
            }
            for (at, _) in text.match_indices('(') {
                let before = text[..at].trim_end();
                let f = &before[before.rfind(|c: char| !word(c)).map_or(0, |i| i + 1)..];
                if !(f == "var" || f == "var_os" || f.contains("env")) { continue; }
                let Some(rest) = text[at + 1..].trim_start().strip_prefix('"') else { continue };
                if let Some(end) = rest.find('"') { read.insert(rest[..end].to_string()); }
            }
        }
        assert!(read.contains("LIFTER_LOCAL_REGS") && read.contains("RV2C_CHUNK") && read.contains("A2C_NO_PFUNCS"), "the scan found {read:?}");
        for v in &read { assert!(super::LIFT_ENV.contains(&v.as_str()) || super::LIFT_ENV_NOT.contains(&v.as_str()), "the lifter reads {v}: in LIFT_ENV (it changes the C) or LIFT_ENV_NOT (build.rs)"); }
        for v in super::LIFT_ENV.iter().chain(&super::LIFT_ENV_NOT) { assert!(read.contains(*v), "{v} is listed but the lifter no longer reads it"); }
    }
    // the lift key's headers: what the lifted C of each platform reads (rt/cpu.h includes rt/avx.h), and an include
    // followed beside the including file and through ".."
    #[test]
    fn lift_headers_follow_includes() {
        let root = std::path::Path::new(env!("CARGO_MANIFEST_DIR")).join("../..");
        let names = |p: &str| super::lift_headers(&root, p).unwrap().into_iter().map(|(n, _)| n).collect::<Vec<_>>();
        let x86 = names("windows-x64");
        for h in ["rt/cpu.h", "rt/modules.h", "rt/avx.h"] { assert!(x86.contains(&h.to_string()), "{h} not in {x86:?}"); }
        assert!(names("atari-2600").contains(&"rt/atari-2600/atari.h".to_string()));
        assert!(names("atari-800xl").contains(&"rt/atari-800xl/a8.h".to_string()));
        assert!(names("linux-rv64").contains(&"rt/linux-rv64/rv64.h".to_string()));
        assert!(names("linux-a64").contains(&"rt/linux-a64/a64.h".to_string()));
        let d = tmp("lift-headers");
        std::fs::create_dir_all(d.join("rt/sub")).unwrap();
        std::fs::write(d.join("rt/cpu.h"), "#include \"sub/a.h\"\n#include <stdint.h>\n#include \"stddef.h\"\n").unwrap();
        std::fs::write(d.join("rt/sub/a.h"), "  #  include \"b.h\"\n#include \"../modules.h\"\n").unwrap();
        std::fs::write(d.join("rt/sub/b.h"), "").unwrap();
        std::fs::write(d.join("rt/modules.h"), "#include \"cpu.h\"\n").unwrap();
        assert_eq!(super::lift_headers(&d, "linux-x64").unwrap().into_iter().map(|(n, _)| n).collect::<Vec<_>>(),
                   ["rt/cpu.h", "rt/modules.h", "rt/sub/a.h", "rt/sub/b.h"]);
        std::fs::remove_dir_all(&d).unwrap();
    }
    fn tmp(name: &str) -> std::path::PathBuf { let d = std::env::temp_dir().join(format!("pisco-test-{name}-{}", std::process::id())); let _ = std::fs::remove_dir_all(&d); std::fs::create_dir_all(&d).unwrap(); d }
    #[test]
    fn zip_stored_deflated_and_root() {
        let d = tmp("zip");
        let text = b"maze maze maze maze maze maze".repeat(20);
        std::fs::write(d.join("a.zip"), zip(&[("Game/", b"", false), ("Game/Game.exe", b"MZ", false), ("Game/Assets/map.txt", &text, true), ("other.txt", b"x", false)])).unwrap();
        unzip(&d.join("a.zip"), Some("Game"), &[], &d.join("app")).unwrap();
        assert_eq!(std::fs::read(d.join("app/Game.exe")).unwrap(), b"MZ");
        assert_eq!(std::fs::read(d.join("app/Assets/map.txt")).unwrap(), text);
        assert!(!d.join("app/other.txt").exists());
        std::fs::remove_dir_all(&d).unwrap();
    }
    #[test]
    fn zip_times_into_the_tar() {
        let d = tmp("ziptime");
        // 2026-01-02 03:04:05.5 UTC as the NTFS field's FILETIME (its DOS time says otherwise: the field wins), and
        // 2025-06-15 12:34:56 as a DOS time only
        let mut ntfs = vec![0x0a, 0, 32, 0, 0, 0, 0, 0, 1, 0, 24, 0];
        for _ in 0..3 { ntfs.extend(134117966455000000u64.to_le_bytes()); }
        std::fs::write(d.join("a.zip"), zip_timed(&[("ntfs.txt", b"n", false, 0, 0x21, ntfs), ("dos.txt", b"d", false, (12 << 11) | (34 << 5) | 28, ((2025 - 1980) << 9) | (6 << 5) | 15, Vec::new()),
            ("none.txt", b"0", false, 0, 0, Vec::new())])).unwrap();
        let times: std::collections::BTreeMap<_, _> = unzip(&d.join("a.zip"), None, &[], &d.join("app")).unwrap().into_iter().collect();
        assert_eq!((times["ntfs.txt"], times["dos.txt"], times["none.txt"]), (1767323045, 1749990896, 0));
        let mut t = crate::oci::Tree::default();
        for (n, s) in &times { t.file_time(n, b"x".to_vec(), false, *s); }
        let before = t.digest();
        let tar = t.tar();
        let mtimes: Vec<u64> = crate::oci::tar_list(&tar).iter().map(|e| u64::from_str_radix(std::str::from_utf8(&tar[e.1 - 512 + 136..e.1 - 512 + 147]).unwrap(), 8).unwrap()).collect();
        assert_eq!(mtimes, [1749990896, 0, 1767323045]);   // dos, none, ntfs: sorted by name
        // the time is not in the tree digest
        let mut u = crate::oci::Tree::default();
        for n in times.keys() { u.file(n, b"x".to_vec()); }
        assert_eq!(u.digest(), before);
        std::fs::remove_dir_all(&d).unwrap();
    }
    #[test]
    fn zip_only_some_files() {
        let d = tmp("ziponly");
        std::fs::write(d.join("a.zip"), zip(&[("R/Bin/game.exe", b"MZ", false), ("R/Bin/editor.dll", b"MZ", false), ("R/Data/Base/a.txt", b"a", false),
            ("R/Data/Base/sub/b.txt", b"b", true), ("R/Data/Basement/c.txt", b"c", false), ("R/Code/x.cpp", b"x", false)])).unwrap();
        let only = ["Bin/game.exe".to_string(), "Data/Base".to_string()];
        unzip(&d.join("a.zip"), Some("R"), &only, &d.join("app")).unwrap();
        assert!(d.join("app/Bin/game.exe").exists() && d.join("app/Data/Base/sub/b.txt").exists());
        assert!(!d.join("app/Bin/editor.dll").exists() && !d.join("app/Data/Basement").exists() && !d.join("app/Code").exists());
        let missing = unzip(&d.join("a.zip"), Some("R"), &["Data/Nope".to_string()], &d.join("app2")).unwrap_err();
        assert!(missing.contains("Data/Nope is not in the archive"), "{missing}");
        std::fs::remove_dir_all(&d).unwrap();
    }
    #[test]
    fn a_layer_of_files_on_disk_is_the_layer_of_their_bytes() {
        use crate::oci::{Layout, Tree, LAYER};
        let d = tmp("hostlayer");
        // a file over LARGE_FILE (its pieces), a small one, and a name too long for ustar (a pax record)
        let big: Vec<u8> = (0..(65u32 << 20) + 12345).map(|i| (i.wrapping_mul(2654435761) >> 13) as u8).collect();
        std::fs::write(d.join("big.bin"), &big).unwrap(); std::fs::write(d.join("s.txt"), b"small").unwrap();
        let long = "a/".repeat(60) + "name.txt";
        let (mut held, mut host) = (Tree::default(), Tree::default());
        held.file("Game/big.bin", big.clone()); held.file_time("Game/s.txt", b"small".to_vec(), true, 7); held.file(&long, b"small".to_vec());
        host.host_file("Game/big.bin", &d.join("big.bin"), false, 0).unwrap(); host.host_file("Game/s.txt", &d.join("s.txt"), true, 7).unwrap(); host.host_file(&long, &d.join("s.txt"), false, 0).unwrap();
        assert_eq!(held.digest(), host.digest());
        assert_eq!(held.layer_key(), host.layer_key());
        let tar = held.tar();
        let lay = Layout::create(&d.join("img")).unwrap();
        let mut done = Vec::new();
        let (b, files) = lay.put_tree(LAYER, &host, &[], &mut |p| done.push(p.to_path_buf())).unwrap();
        assert!(std::fs::read(lay.dir.join("blobs/sha256").join(&b.digest)).unwrap() == tar && b.digest == crate::oci::sha256(&tar) && b.size == tar.len());
        assert_eq!(done, [d.join("big.bin"), d.join("s.txt"), d.join("s.txt")]);
        // where each file is, as a reader of the tar finds it (from memory and from the file), with its hashes
        let listed: Vec<_> = crate::web::parse_tar(&tar).into_iter().filter(|e| !e.dir).collect();
        let from_file: Vec<_> = crate::web::parse_tar_file(&lay.dir.join("blobs/sha256").join(&b.digest)).unwrap().into_iter().filter(|e| !e.dir).collect();
        assert_eq!(listed.iter().map(|e| (&e.name, e.offset, e.size)).collect::<Vec<_>>(), from_file.iter().map(|e| (&e.name, e.offset, e.size)).collect::<Vec<_>>());
        assert_eq!(files.len(), 3);
        for (f, e) in files.iter().zip(&listed) {
            let bytes = &tar[f.offset as usize..(f.offset + f.size) as usize];
            assert!(f.offset == e.offset && f.size == e.size && f.sha256 == crate::oci::sha256(bytes));
            assert_eq!(f.pieces.as_ref().map(|p| p.len()), (f.size > crate::oci::LARGE_FILE).then(|| bytes.chunks(crate::oci::PIECE).count()));
        }
        assert_eq!(files[0].pieces.as_ref().unwrap()[65], crate::oci::sha256(&big[65 << 20..]));
        // a file changed after it was added is refused, not written as it is now
        std::fs::write(d.join("s.txt"), b"smaller").unwrap();
        assert!(lay.put_tree(LAYER, &host, &[], &mut |_| {}).err().unwrap().contains("changed while the build ran"));
        std::fs::remove_dir_all(&d).unwrap();
    }
    #[test]
    fn zip_refuses_leaving_the_folder() {
        let d = tmp("zipslip");
        std::fs::write(d.join("b.zip"), zip(&[("../evil.txt", b"x", false)])).unwrap();
        assert!(unzip(&d.join("b.zip"), None, &[], &d.join("app")).unwrap_err().contains("leaves the folder"));
        assert!(!d.join("evil.txt").exists());
        std::fs::remove_dir_all(&d).unwrap();
    }
}
