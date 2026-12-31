// SPDX-License-Identifier: GPL-2.0-or-later
// Where pisco's own files are (docs/images.md#the-kit): a checkout of this repository, or a kit.
//   A checkout: the repository, found from this program's place (target/release/pisco) or the current folder, or
//   SW_ROOT. The lifter is built from its sources (cargo) and hashed from them.
//   A kit: what packaging/kit.toml lists, copied from a checkout by `pisco kit <folder>`, with the three programs in
//   bin/ and kit.json (pisco's version, the lifter's hash). A release's archive is one kit; packaging/install.sh
//   unpacks it into $PISCO_HOME/kit/<version>. Outside a checkout pisco looks for the kit around itself
//   (<kit>/bin/pisco), then in $PISCO_HOME/kit/<its version>. No cargo there: the lifter's hash is kit.json's.
//   A kit made with --host has bin/pisco-host, the experimental Bun host (tools/build-host.sh), which runs images
//   without Node (host, below).
use crate::recipe::R;
use crate::{oci, store};
use serde_json::json;
use std::path::{Path, PathBuf};
use std::process::Command;

pub const VERSION: &str = env!("CARGO_PKG_VERSION");

fn io<T>(r: std::io::Result<T>, what: &Path) -> R<T> { r.map_err(|e| format!("{}: {e}", what.display())) }

pub fn is_checkout(root: &Path) -> bool { root.join("bases").is_dir() && root.join("rt").is_dir() && root.join("crates/pisco").is_dir() }
fn is_kit(root: &Path) -> bool { root.join("kit.json").is_file() && root.join("bases").is_dir() && root.join("rt").is_dir() }

/// Where pisco's files are: SW_ROOT, a checkout around this program or the current folder, the kit this program
/// is in, or $PISCO_HOME/kit/<version>. When there is none, the last (which `require` says is missing)
pub fn root() -> PathBuf {
    if let Ok(r) = std::env::var("SW_ROOT") { return r.into(); }
    // a kit's own program uses its kit, wherever it is run; another (a copy) the checkout it is run in, if any
    if let Some(r) = own_root() { return r; }
    if let Some(r) = std::env::current_dir().ok().and_then(|d| d.ancestors().find(|a| is_checkout(a)).map(Path::to_path_buf)) { return r; }
    store::home().join("kit").join(VERSION)
}
/// A whole path as other programs take it: Windows' own form of one begins with `\\?\`, which Node and cmd do not read
pub fn named(p: PathBuf) -> PathBuf { if cfg!(windows) { p.to_str().and_then(|s| s.strip_prefix(r"\\?\")).filter(|s| !s.starts_with("UNC")).map(PathBuf::from).unwrap_or(p) } else { p } }
/// The files this program came with, by its own place alone: the checkout around it, or the kit it is in
fn own_root() -> Option<PathBuf> {
    let exe = named(std::env::current_exe().ok()?.canonicalize().ok()?);
    if let Some(r) = exe.ancestors().find(|a| is_checkout(a)) { return Some(r.to_path_buf()); }
    exe.parent()?.parent().filter(|k| is_kit(k) && info(k).is_ok_and(|i| i.version == VERSION)).map(Path::to_path_buf)
}
/// Whether an image's app asks Steam at its start (docs/spec/host.md#steam)
pub fn asks_steam(config: &serde_json::Value) -> bool { !config["run"]["steam_app"].is_null() }
/// Such an app runs with the hosts and pages this program came with, and no others: it is they who tell the app what
/// Steam said. So the files SW_ROOT or the current folder names, and a host PISCO_HOST names, do not run it
pub fn only_own(root: &Path) -> R<()> {
    let refuse = |what: &str| Err(format!("{OWN}: {what}"));
    let Some(own) = own_root() else { return refuse("this program is in no checkout and no kit (run the one packaging/install.sh installs)") };
    if real(&own) != real(root) { return refuse(&format!("they are in {}, not in {} (SW_ROOT)", own.display(), root.display())); }
    match std::env::var_os("PISCO_HOST").filter(|v| !v.is_empty() && v != "node") {
        Some(h) if real(Path::new(&h)).is_none() || real(Path::new(&h)) != real(&own.join(HOST)) => refuse(&format!("PISCO_HOST names another host, {}", Path::new(&h).display())),
        _ => Ok(()),
    }
}
const OWN: &str = "this app asks Steam at its start, so it runs only with the files this pisco came with";
fn real(p: &Path) -> Option<PathBuf> { p.canonicalize().ok() }
/// The same for a server of such an app: every page of its address may read the image and stand in for the player, so
/// it has no pages of another's, which PISCO_LAUNCHER and PISCO_STORE_PAGES may name
pub fn only_own_pages(root: &Path) -> R<()> {
    only_own(root)?;
    for (k, own) in [("PISCO_LAUNCHER", own_launcher(root)), ("PISCO_STORE_PAGES", own_store_pages(root))] {
        let Some(d) = std::env::var_os(k).map(PathBuf::from) else { continue };
        if real(&d).is_none() || real(&d) != real(&own) { return Err(format!("{OWN}: {k} names other pages, {}", d.display())); }
    }
    Ok(())
}
/// And its host (web/run-node.mjs) gets the variables it reads and what any program needs, no others: many put code into
/// a program (LD_PRELOAD, NODE_OPTIONS, OPENSSL_CONF, PISCO_NPM), and a list of those would never be whole
pub fn plain(cmd: &mut Command) {
    for (k, _) in std::env::vars_os() { if !k.to_str().is_some_and(is_plain) { cmd.env_remove(&k); } }
    // (Windows' own folder, which node does not start without: the system's word for it, not the caller's)
    #[cfg(windows)] cmd.env("SystemRoot", crate::winreg::windows());
}
fn is_plain(k: &str) -> bool {
    // (SW_*: the runtime's and the host's, docs/spec/host.md; none names code. BUN_BE_BUN is host()'s own)
    k.starts_with("SW_") || k.starts_with("LC_") || ["HOME", "PATH", "PWD", "TMPDIR", "TERM", "LANG", "TZ", "NO_COLOR", "FORCE_COLOR", "PISCO_STACK_MB", "BUN_BE_BUN"].contains(&k)
        // (a name's case says nothing on Windows: its PATH is Path)
        || cfg!(windows) && ["PATH", "USERPROFILE", "TEMP", "TMP"].iter().any(|n| n.eq_ignore_ascii_case(k))
}
/// What a command that builds or runs needs: a checkout or a kit at `root`
pub fn require(root: &Path) -> R<()> {
    if is_checkout(root) || is_kit(root) { return Ok(()); }
    Err(format!("no kit for pisco {VERSION} in {} and no checkout around this program: packaging/install.sh puts one there (docs/images.md#installing-pisco)", root.display()))
}

pub struct Info { pub version: String, pub lifter: String }
/// kit.json: the version of pisco the kit is for, and the lifter's hash (made when the kit was)
pub fn info(root: &Path) -> R<Info> {
    let f = root.join("kit.json");
    let j: serde_json::Value = serde_json::from_slice(&io(std::fs::read(&f), &f)?).map_err(|e| format!("{}: {e}", f.display()))?;
    if j["schema"] != 1 { return Err(format!("{}: schema 1 expected", f.display())); }
    let s = |k: &str| j[k].as_str().map(String::from).ok_or(format!("{}: no {k}", f.display()));
    Ok(Info { version: s("pisco")?, lifter: s("lifter")? })
}

/// Whether this pisco builds apps, or only plays them: a kit for Windows has no lifter
pub fn builds(root: &Path) -> bool { if is_checkout(root) { !cfg!(windows) } else { lifter_in(root).is_some() } }
/// What a pisco that builds none says of an app that has to be built
pub fn no_build(app: &str) -> String {
    format!("{app}: it has to be built, and this pisco only plays apps (its kit has no lifter). Install it with pisco on Linux, in WSL or on a Mac, then give this one the folder it is in there: pisco install <that home>/.pisco/apps/{app}")
}

/// Only the active installation belongs to install.ps1: this program, in the kit that bin\pisco.cmd starts
#[cfg(windows)]
pub fn upgrade() -> R<()> {
    let home = store::home();
    let cmd = home.join("bin").join("pisco.cmd");
    let exe = std::env::current_exe().and_then(|p| p.canonicalize()).map_err(|e| format!("this pisco: {e}"))?;
    let active = std::fs::read_to_string(&cmd).is_ok_and(|s| s.contains(&format!("\\kit\\{VERSION}\\bin\\pisco.exe")));
    if !active || real(&home.join("kit").join(VERSION).join("bin").join("pisco.exe")).as_ref() != Some(&exe) {
        return Err(format!("upgrade the copy installed by install.ps1 at {}. In a checkout rebuild with Cargo.", cmd.display()));
    }
    // This release's installer, as a file of its own while it runs. Nothing downloaded is run to install the upgrade.
    let tmp = home.join("tmp");
    io(std::fs::create_dir_all(&tmp), &tmp)?;
    let script = tmp.join(format!("upgrade-{}.ps1", std::process::id()));
    io(std::fs::write(&script, include_str!("../../../packaging/install.ps1")), &script)?;
    let shell = crate::winreg::windows().join(r"System32\WindowsPowerShell\v1.0\powershell.exe");
    let st = Command::new(&shell).args(["-NoProfile", "-ExecutionPolicy", "Bypass", "-File"]).arg(&script).args(["-Upgrade", VERSION]).env("PISCO_HOME", home).status();
    let _ = std::fs::remove_file(&script);
    if !st.map_err(|e| format!("{}: {e}", shell.display()))?.success() { return Err("upgrade failed".into()); }
    Ok(())
}
/// Only the active installation belongs to install.sh. A checkout, Homebrew or the launcher's own kit might
/// share its store. Check the program itself, independent of SW_ROOT and the current folder.
#[cfg(not(windows))]
pub fn upgrade() -> R<()> {
    if !cfg!(any(target_os = "linux", target_os = "macos")) {
        return Err("pisco upgrade needs a release for Linux, macOS or Windows".into());
    }
    let home = store::home();
    let link = home.join("bin/pisco");
    let installed = home.join("kit").join(VERSION).join("bin/pisco");
    let exe = std::env::current_exe().and_then(|p| p.canonicalize()).map_err(|e| format!("this pisco: {e}"))?;
    if !link.is_symlink() || real(&link).as_ref() != Some(&exe) || real(&installed).as_ref() != Some(&exe) {
        return Err(format!("upgrade the copy installed by install.sh at {}. For Homebrew use `brew upgrade pisco`. In a checkout rebuild with Cargo.", link.display()));
    }
    // Use this release's installer, even outside a checkout. Nothing downloaded is run to install the upgrade.
    let st = Command::new("sh").args(["-c", include_str!("../../../packaging/install.sh"), "install.sh", "--upgrade", VERSION])
        .env("PISCO_HOME", home).status().map_err(|e| format!("sh: {e}"))?;
    if !st.success() { return Err("upgrade failed".into()); }
    Ok(())
}

/// The lifter's hash: its version and the hash of its sources, its build.rs and Cargo.lock (part of every lift key, and of the
/// config's build.lifter). A kit records it when it is made, from the same files
pub fn lifter_hash(root: &Path) -> R<String> {
    let mut h = String::new();
    let mut files = vec![root.join("crates/lifter/Cargo.toml"), root.join("crates/lifter/build.rs"), root.join("Cargo.lock")];
    let srcd = root.join("crates/lifter/src");
    let mut src: Vec<PathBuf> = io(std::fs::read_dir(&srcd), &srcd)?.filter_map(|e| e.ok()).map(|e| e.path()).collect();
    src.sort(); files.extend(src);
    for f in files { h.push_str(&format!("{} {}\n", f.strip_prefix(root).unwrap().display(), oci::sha256(&io(std::fs::read(&f), &f)?))); }
    Ok(oci::sha256(h.as_bytes()))
}

/// The lifter's hash without the lifter: a checkout's sources', or kit.json's (a page's build, pisco page)
pub fn lifter_hash_of(root: &Path) -> R<String> { if is_checkout(root) { lifter_hash(root) } else { Ok(info(root)?.lifter) } }

/// A kit's lifter, or one beside this program
fn lifter_in(root: &Path) -> Option<PathBuf> {
    let beside = std::env::current_exe().ok().and_then(|e| Some(e.parent()?.join("lifter")));
    [Some(root.join("bin/lifter")), beside].into_iter().flatten().find(|p| p.is_file())
}
/// The lifter and its hash: in a checkout built first (unless SW_NO_CARGO), so that the hash of the sources is the
/// lifter's; in a kit, the kit's (or one beside this program) and kit.json's hash
pub fn lifter(root: &Path) -> R<(PathBuf, String)> {
    if is_checkout(root) {
        if std::env::var_os("SW_NO_CARGO").is_none() {
            let st = Command::new("cargo").args(["build", "-q", "--release", "-p", "pisco-lifter"]).current_dir(root).status().map_err(|e| format!("cargo: {e}"))?;
            if !st.success() { return Err("cargo build -p pisco-lifter failed".into()); }
        }
        let l = root.join("target/release/lifter");
        if !l.is_file() { return Err(format!("{}: not built (cargo build --release -p pisco-lifter)", l.display())); }
        return Ok((l, lifter_hash(root)?));
    }
    let i = info(root)?;
    if i.version != VERSION { return Err(format!("{}: a kit for pisco {}, and this is pisco {VERSION}", root.display(), i.version)); }
    let l = lifter_in(root).ok_or(format!("{}: the kit has no bin/lifter", root.display()))?;
    Ok((l, i.lifter))
}

/// Where a build keeps what saves time: out/pisco-cache in a checkout, $PISCO_HOME/cache elsewhere
pub fn cache(root: &Path) -> PathBuf { if is_checkout(root) { root.join("out/pisco-cache") } else { store::home().join("cache") } }
/// Where `pisco build` writes an image when --out does not say: out/images/<name> of the checkout, or of the current folder
pub fn images(root: &Path) -> PathBuf { if is_checkout(root) { root.join("out/images") } else { PathBuf::from("out/images") } }

/// packaging/kit.toml: the repository's files a kit holds, and what is made for it
pub struct List { pub files: Vec<String>, pub made: Vec<String> }
pub fn list(root: &Path) -> R<List> {
    let f = root.join("packaging/kit.toml");
    let t: toml::Table = toml::from_str(&io(std::fs::read_to_string(&f), &f)?).map_err(|e| format!("{}: {e}", f.display()))?;
    if t.get("schema").and_then(|v| v.as_integer()) != Some(1) { return Err(format!("{}: schema = 1 expected", f.display())); }
    for k in t.keys() { if !["schema", "files", "made"].contains(&k.as_str()) { return Err(format!("{}: {k} is not a key (schema, files, made)", f.display())); } }
    let strs = |k: &str| -> R<Vec<String>> { t.get(k).and_then(|v| v.as_array()).ok_or(format!("{}: {k}: a list", f.display()))?.iter().map(|v| v.as_str().map(String::from).ok_or(format!("{}: {k}: strings", f.display()))).collect() };
    let files = strs("files")?;
    for p in &files { if p.starts_with('/') || p.split('/').any(|c| c == ".." || c.is_empty()) { return Err(format!("{}: {p}: a path of the repository", f.display())); } }
    Ok(List { files, made: strs("made")? })
}

/// A folder copied with what is in it (a link as what it leads to): how many files
pub fn copy_tree(src: &Path, dst: &Path) -> R<usize> {
    let m = io(std::fs::symlink_metadata(src), src)?;
    if m.is_dir() {
        io(std::fs::create_dir_all(dst), dst)?;
        let mut n = 0;
        let mut es: Vec<_> = io(std::fs::read_dir(src), src)?.filter_map(|e| e.ok()).collect();
        es.sort_by_key(|e| e.file_name());
        for e in es { n += copy_tree(&e.path(), &dst.join(e.file_name()))?; }
        return Ok(n);
    }
    if let Some(p) = dst.parent() { io(std::fs::create_dir_all(p), p)?; }
    io(std::fs::copy(src, dst), src)?;
    // the mode is the repository's: executable or not, nothing else
    #[cfg(unix)] {
        use std::os::unix::fs::PermissionsExt;
        let x = m.permissions().mode() & 0o111 != 0;
        io(std::fs::set_permissions(dst, std::fs::Permissions::from_mode(if x { 0o755 } else { 0o644 })), dst)?;
    }
    Ok(1)
}

/// `pisco kit <folder> [--bin <folder>] [--host <file>] [--native <folder>] [--launcher <folder>] [--store <folder>]`: a kit made from this checkout: packaging/kit.toml's files,
/// the three programs (from --bin, default target/release), the 32-bit import libraries' stdcall sizes (apis/i686,
/// from llvm-mingw: MINGW) and kit.json; with --host, the experimental run host as bin/pisco-host, and Bun's licence
/// notice beside it (<file>.LICENSE.md, which tools/build-host.sh writes); with --native, the native host's add-on
/// (target/native-gpu) as native/; with --launcher, the launcher's built pages
/// as launcher/; with --store, the store's built pages as store/. The folder must not exist, or be empty
pub fn make(root: &Path, out: &Path, bin: Option<&Path>, host: Option<&Path>, native: Option<&Path>, launcher: Option<&Path>, store_pages: Option<&Path>) -> R<()> {
    if !is_checkout(root) { return Err(format!("{}: not a checkout of the repository: a kit is made from one", root.display())); }
    if out.exists() && io(std::fs::read_dir(out), out)?.next().is_some() { return Err(format!("{}: not empty", out.display())); }
    // the store's pages are checked before anything is copied
    if let Some(d) = store_pages {
        if !d.join("index.html").is_file() || !d.join("404.html").is_file() { return Err(format!("{}: not the store's built pages (no index.html or 404.html: pnpm --filter @pisco-cloud/store build in cloud/)", d.display())); }
    }
    let l = list(root)?;
    let mut n = 0;
    for p in &l.files { n += copy_tree(&root.join(p), &out.join(p))?; }
    let bin = bin.map(Path::to_path_buf).unwrap_or(root.join("target/release"));
    let mut plays = false;
    for (want, name) in [("bin/pisco", "pisco"), ("bin/lifter", "lifter"), ("bin/pisco-steam", "pisco-steam")] {
        if !l.made.iter().any(|m| m == want) { return Err(format!("packaging/kit.toml: made has no {want}")); }
        // (a kit for Windows is made with --bin <the folder of its programs>: they end in .exe)
        let exe = if bin.join(name).is_file() { "" } else { ".exe" };
        // (the lifter is not built for Windows: such a kit plays what is installed or pulled, and builds nothing)
        if name == "lifter" && bin.join("pisco.exe").is_file() && !bin.join("lifter.exe").is_file() { plays = true; continue; }
        n += copy_tree(&bin.join(format!("{name}{exe}")), &out.join(format!("{want}{exe}")))?;
    }
    if plays {
        // PISCO Play in the Start menu (packaging/install.ps1): the program, and the logo as its icon (an .ico of one PNG)
        n += copy_tree(&bin.join("pisco-play.exe"), &out.join("bin/pisco-play.exe"))?;
        let logo = root.join("docs/img/pisco.png");
        let png = io(std::fs::read(&logo), &logo)?;
        let mut ico = vec![0, 0, 1, 0, 1, 0, 0, 0, 0, 0, 1, 0, 32, 0];   // one picture; 0 by 0 says 256 by 256
        ico.extend((png.len() as u32).to_le_bytes()); ico.extend(22u32.to_le_bytes()); ico.extend(&png);
        io(std::fs::write(out.join(PLAY_ICON), ico), out)?; n += 1;
    }
    if let Some(d) = native {
        if !l.made.iter().any(|m| m == NATIVE) { return Err(format!("packaging/kit.toml: made has no {NATIVE}")); }
        // the add-on of each system built there, and what is beside it (Direct3D 12's compiler), not the build's folders
        let mut some = false;
        for e in io(std::fs::read_dir(d), d)?.filter_map(|e| e.ok()).filter(|e| e.path().is_file()) { some |= e.file_name().to_string_lossy().ends_with(".node"); n += copy_tree(&e.path(), &out.join(NATIVE).join(e.file_name()))?; }
        if !some { return Err(format!("{}: no add-on there (tools/build-native-gpu.sh)", d.display())); }
    }
    if let Some(h) = host {
        if !l.made.iter().any(|m| m == HOST) { return Err(format!("packaging/kit.toml: made has no {HOST}")); }
        let notice = PathBuf::from(format!("{}.LICENSE.md", h.display()));
        if !notice.is_file() { return Err(format!("{}: no Bun licence notice beside the host (tools/build-host.sh writes it)", notice.display())); }
        n += copy_tree(h, &out.join(HOST))? + copy_tree(&notice, &out.join(format!("{HOST}.LICENSE.md")))?;
    }
    if let Some(d) = launcher {
        if !l.made.iter().any(|m| m == LAUNCHER) { return Err(format!("packaging/kit.toml: made has no {LAUNCHER}")); }
        if !d.join("index.html").is_file() { return Err(format!("{}: not the launcher's built pages (no index.html: pnpm --filter @pisco-cloud/launcher build in cloud/)", d.display())); }
        n += copy_tree(d, &out.join(LAUNCHER))?;
    }
    if let Some(d) = store_pages {
        if !l.made.iter().any(|m| m == STORE) { return Err(format!("packaging/kit.toml: made has no {STORE}")); }
        n += copy_tree(d, &out.join(STORE))?;
    }
    if l.made.iter().any(|m| m == "apis/i686") { crate::native::api_tables(&out.join("apis/i686"))?; }
    let commit = Command::new("git").args(["rev-parse", "HEAD"]).current_dir(root).output().ok().filter(|o| o.status.success()).map(|o| String::from_utf8_lossy(&o.stdout).trim().to_string());
    let j = json!({ "schema": 1, "pisco": VERSION, "lifter": lifter_hash(root)?, "commit": commit, "abi": oci::ABI });
    io(std::fs::write(out.join("kit.json"), serde_json::to_string_pretty(&j).unwrap() + "\n"), out)?;
    for m in &l.made { if !out.join(m).exists() && !out.join(format!("{m}.exe")).exists() && !(m.starts_with(HOST) && host.is_none()) && !(m == "bin/lifter" && plays) && !(m.starts_with("bin/pisco-play") && !plays) && !(m == NATIVE && native.is_none()) && !(m == LAUNCHER && launcher.is_none()) && !(m == STORE && store_pages.is_none()) { return Err(format!("packaging/kit.toml: {m} is in made, and was not made")); } }
    println!("{}: a kit for pisco {VERSION}{}, {n} files{}", out.display(), if host.is_some() { " with the Bun host" } else { "" }, if plays { "; it has no lifter: it plays apps, and builds none" } else { "" });
    Ok(())
}

/// PISCO Play's icon in a kit for Windows
const PLAY_ICON: &str = "bin/pisco-play.ico";
/// The launcher's built pages in a kit (made with pisco kit --launcher), served at /launcher/ (launcher/README.md)
pub const LAUNCHER: &str = "launcher";
/// Where the launcher's pages are: PISCO_LAUNCHER (a folder, as the launcher's app gives its own), else a kit's
/// launcher/, else in a checkout cloud/apps/launcher/dist (pnpm --filter @pisco-cloud/launcher build in cloud/)
pub fn launcher(root: &Path) -> Option<PathBuf> {
    let d = std::env::var_os("PISCO_LAUNCHER").map(PathBuf::from).unwrap_or_else(|| own_launcher(root));
    d.join("index.html").is_file().then_some(d)
}
fn own_launcher(root: &Path) -> PathBuf { root.join(if is_checkout(root) { "cloud/apps/launcher/dist" } else { LAUNCHER }) }
/// The store's built pages in a kit (made with pisco kit --store), served at the addresses that are not pisco's own
/// roots (docs/spec/local.md)
pub const STORE: &str = "store";
/// Where the store's pages are: PISCO_STORE_PAGES (a folder; PISCO_STORE is the store's origin on the web), else in a
/// checkout cloud/apps/store/dist (pnpm --filter @pisco-cloud/store build in cloud/), else a kit's store/. None when
/// that folder has no index.html
pub fn store_pages(root: &Path) -> Option<PathBuf> {
    let d = std::env::var_os("PISCO_STORE_PAGES").map(PathBuf::from).unwrap_or_else(|| own_store_pages(root));
    d.join("index.html").is_file().then_some(d)
}
fn own_store_pages(root: &Path) -> PathBuf { root.join(if is_checkout(root) { "cloud/apps/store/dist" } else { STORE }) }
/// The experimental run host in a kit (made with pisco kit --host)
pub const HOST: &str = "bin/pisco-host";
/// The program that runs one of the kit's Node scripts (web/run-node.mjs: an image; tools/run-chrome.mjs, ...), and
/// its name for messages (docs/images.md#the-experimental-bun-host). PISCO_HOST says which (`node`, or a host's
/// file); otherwise the kit's bin/pisco-host when it has one, else node. The Bun host is web/run-node.mjs compiled,
/// and runs another script as `bun <script>` (BUN_BE_BUN). The caller adds the script's arguments
pub fn host(root: &Path, script: &str) -> R<(Command, String)> {
    let bun = match std::env::var("PISCO_HOST").ok().filter(|v| !v.is_empty()) {
        Some(v) if v == "node" => None,
        Some(v) => Some(PathBuf::from(v)),
        None => Some(root.join(HOST)).filter(|h| h.is_file()),
    };
    let Some(bun) = bun else { let mut c = Command::new("node"); c.arg(root.join(script)); return Ok((c, "node".into())); };
    let mut c = Command::new(&bun);
    if script == "web/run-node.mjs" {
        c.env_remove("BUN_BE_BUN");
    } else { c.env("BUN_BE_BUN", "1").arg(root.join(script)); }
    Ok((c, bun.display().to_string()))
}

/// One of the kit's Node scripts in node itself: the native host is an add-on of Node's, so its window is not the Bun host's
pub fn node(root: &Path, script: &str) -> (Command, String) { let mut c = Command::new("node"); c.arg(root.join(script)); (c, "node".into()) }

/// The native host's add-on in a kit (made with pisco kit --native)
pub const NATIVE: &str = "native";
pub const NO_NATIVE: &str = "the native host is not here for this system: tools/build-native-gpu.sh builds it (docs/native-host.md), and a kit carries it when made with --native";
/// The native host's add-on for this system (docs/native-host.md), where web/gpu/native.mjs looks: PISCO_NATIVE_GPU, a
/// kit's native/, a checkout's target/native-gpu/
pub fn native(root: &Path) -> Option<PathBuf> {
    let (os, cpu) = (match std::env::consts::OS { "windows" => "win32", "linux" => "linux", "macos" => "darwin", _ => return None }, match std::env::consts::ARCH { "x86_64" => "x64", "aarch64" => "arm64", a => a });
    let given = std::env::var_os("PISCO_NATIVE_GPU").filter(|v| !v.is_empty()).map(PathBuf::from);
    given.into_iter().chain([NATIVE, "target/native-gpu"].iter().map(|d| root.join(d).join(format!("pisco-native-gpu-{os}-{cpu}.node")))).find(|p| p.is_file())
}

/// packaging/registry.toml (the kit carries it): where the official images are (PISCO_REGISTRY says another place)
/// and the official source, read at the tag of this pisco's release outside a checkout (PISCO_OFFICIAL_SOURCE)
pub struct Official { pub images: String, pub source: String, pub tag: String, pub catalogue: String,
    /// the store's origin on the web, which may ask PISCO on this computer whether it is there (docs/spec/local.md)
    pub store: Option<String>,
    /// official apps made only from this repository's sources that are not published, and why
    pub unpublished: std::collections::BTreeMap<String, String> }
pub fn official(root: &Path) -> R<Official> {
    let f = root.join("packaging/registry.toml");
    let t: toml::Table = toml::from_str(&io(std::fs::read_to_string(&f), &f)?).map_err(|e| format!("{}: {e}", f.display()))?;
    let s = |k: &str| t.get(k).and_then(|v| v.as_str()).map(String::from).ok_or(format!("{}: no {k}", f.display()));
    let env = |k: &str| std::env::var(k).ok().filter(|v| !v.is_empty());
    Ok(Official { images: env("PISCO_REGISTRY").map(Ok).unwrap_or_else(|| s("images"))?.trim_end_matches('/').to_string(),
        source: env("PISCO_OFFICIAL_SOURCE").map(Ok).unwrap_or_else(|| s("source"))?, tag: format!("v{VERSION}"),
        catalogue: env("PISCO_CATALOGUE").map(Ok).unwrap_or_else(|| s("catalogue"))?,
        store: env("PISCO_STORE").or_else(|| s("store").ok()),
        unpublished: t.get("unpublished").and_then(|v| v.as_table()).into_iter().flatten().map(|(k, v)| (k.clone(), v.as_str().unwrap_or("").to_string())).collect() })
}
