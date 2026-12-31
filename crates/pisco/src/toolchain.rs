// SPDX-License-Identifier: GPL-2.0-or-later
// The toolchain (docs/images.md#the-toolchain): the tools a build runs, by packaging/toolchain.lock, fetched from
// their publishers into $PISCO_HOME/toolchain/ when a build first needs them, and checked by sha256 first (a
// download with another sha256 is refused and not kept). That is wasi-sdk: the installers a recipe's steps take
// apart are read inside pisco (crates/pisco/src/installers.rs), so no extractor is left to the person.
// A tool for WebAssembly (clang-wasm: clang and lld for the page's builder, docs/building-in-the-page.md) is one
// file for every machine (its key wasm32-wasip1), kept as it is in a folder of its own; a NuGet package under that
// key (mono) is unpacked.
// Environment: WASI_SDK (another one); PISCO_TOOLCHAIN_LOCK (another lock: tests).
// In a checkout, the places tools/setup-toolchain.sh puts them (~/tools, TOOLS) come first.
use crate::recipe::R;
use crate::{build::say, kit, store};
use std::io::Read;
use std::path::{Path, PathBuf};
use std::process::Command;

/// This machine, as the lock names it
pub fn host() -> &'static str {
    match (std::env::consts::OS, std::env::consts::ARCH) { ("macos", "aarch64") => "arm64-macos", ("macos", _) => "x86_64-macos", (_, "aarch64") => "arm64-linux", _ => "x86_64-linux" }
}
fn io<T>(r: std::io::Result<T>, what: &Path) -> R<T> { r.map_err(|e| format!("{}: {e}", what.display())) }

/// `module`: the lock's key was wasm32-wasip1, a WebAssembly module kept as it is, under its own name, in the folder
/// `dir`, not an archive to unpack. `size`: its bytes, when the lock says them
pub struct Archive { pub url: String, pub sha256: String, pub dir: String, pub module: bool, pub size: Option<u64> }
/// The key of a tool that runs on every machine: one WebAssembly module, not an archive
const WASM: &str = "wasm32-wasip1";
impl Archive {
    pub fn is_module(&self) -> bool { self.module }
    pub fn file_name(&self) -> &str { self.url.rsplit('/').next().unwrap_or("") }
}
/// A file the lock pins by url and sha256 (a tool's `license`): fetched beside a module, under its own name
pub struct Pinned { pub url: String, pub sha256: String }
impl Pinned { pub fn file_name(&self) -> &str { self.url.rsplit('/').next().unwrap_or("") } }
pub struct Tool { pub name: String, pub version: String, pub archive: Option<Archive>, pub license: Option<Pinned> }

fn lock_file(root: &Path) -> PathBuf { std::env::var_os("PISCO_TOOLCHAIN_LOCK").map(PathBuf::from).unwrap_or(root.join("packaging/toolchain.lock")) }
/// A tool of the lock, with its archive for this machine if its publisher has one
pub fn tool(root: &Path, name: &str) -> R<Tool> {
    let f = lock_file(root);
    let t: toml::Table = toml::from_str(&io(std::fs::read_to_string(&f), &f)?).map_err(|e| format!("{}: {e}", f.display()))?;
    if t.get("schema").and_then(|v| v.as_integer()) != Some(1) { return Err(format!("{}: schema = 1 expected", f.display())); }
    let e = t.get(name).and_then(|v| v.as_table()).ok_or(format!("{}: no [{name}]", f.display()))?;
    let s = |t: &toml::Table, k: &str| t.get(k).and_then(|v| v.as_str()).map(String::from);
    let (key, a) = match e.get(host()).and_then(|v| v.as_table()) { Some(a) => (host(), Some(a)), None => (WASM, e.get(WASM).and_then(|v| v.as_table())) };
    let archive = match a {
        Some(a) => Some(Archive { url: s(a, "url").ok_or(format!("{}: {name}.{key}: no url", f.display()))?, sha256: s(a, "sha256").ok_or(format!("{}: {name}.{key}: no sha256", f.display()))?,
            dir: s(a, "dir").ok_or(format!("{}: {name}.{key}: no dir", f.display()))?, module: key == WASM && !s(a, "url").is_some_and(|u| u.ends_with(".nupkg")),
            size: match a.get("size") { None => None, Some(v) => Some(v.as_integer().and_then(|n| u64::try_from(n).ok()).ok_or(format!("{}: {name}.{key}: size is not a number of bytes", f.display()))?) } }),
        None => None,
    };
    let license = match e.get("license").and_then(|v| v.as_table()) {
        Some(l) => Some(Pinned { url: s(l, "url").ok_or(format!("{}: {name}.license: no url", f.display()))?, sha256: s(l, "sha256").ok_or(format!("{}: {name}.license: no sha256", f.display()))? }),
        None => None,
    };
    Ok(Tool { name: name.into(), version: s(e, "version").unwrap_or_default(), archive, license })
}
pub fn folder() -> PathBuf { store::home().join("toolchain") }

/// A file's sha256, read in pieces (an archive is hundreds of MB)
pub fn sha256_file(p: &Path) -> R<String> {
    use sha2::{Digest, Sha256};
    let mut f = io(std::fs::File::open(p), p)?;
    let mut h = Sha256::new(); let mut buf = vec![0u8; 1 << 20];
    loop { let n = io(f.read(&mut buf), p)?; if n == 0 { break; } h.update(&buf[..n]); }
    Ok(crate::oci::hex(&h.finalize()))
}
/// What a module's folder must hold: the module, and its licence when the lock pins one
fn module_files(t: &Tool, a: &Archive) -> Vec<String> {
    let mut v = vec![a.file_name().to_string()];
    if let Some(l) = &t.license { v.push(l.file_name().to_string()); }
    v
}
/// The waits before a download is tried again, in seconds: four tries in all
const WAITS: [u64; 3] = [1, 3, 9];
/// Whether a second try can mend a failed download: no answer or half of one (curl's exit codes: no name, no
/// connection, cut short, timed out, TLS, empty, send, receive, HTTP/2's streams), or a server that says "not now".
/// 403 is one: GitHub's downloads answered it for a file they gave a minute later. 404 is not: the link is dead
fn mendable(exit: Option<i32>, http: u16) -> bool {
    match exit { Some(22) => matches!(http, 403 | 408 | 429 | 500..=599), Some(c) => matches!(c, 5 | 6 | 7 | 16 | 18 | 28 | 35 | 52 | 55 | 56 | 92), None => false }
}
/// `url` into `file` (curl's `args` besides), tried again after a wait when that can mend it. `run` runs curl.
/// Err: why the last try failed
fn download(url: &str, file: &Path, args: &[&str], mut run: impl FnMut(&mut Command) -> std::io::Result<std::process::ExitStatus>) -> R<()> {
    let code = file.with_extension("http");
    let mut waits = WAITS.iter();
    loop {
        // (curl writes the answer's status to its standard output, a file here)
        let out = io(std::fs::File::create(&code), &code)?;
        let st = run(Command::new("curl").args(args).args(["--proto", "=https,http", "--connect-timeout", "30", "-w", "%{http_code}", "-o"]).arg(file).arg(url).stdout(out)).map_err(|e| format!("curl: {e}"))?;
        let http = std::fs::read_to_string(&code).ok().and_then(|s| s.trim().parse().ok()).unwrap_or(0);
        let _ = std::fs::remove_file(&code);
        if st.success() { return Ok(()); }
        let why = match st.code() { Some(22) => format!("HTTP {http}"), Some(c) => format!("curl's exit code {c}"), None => "curl was stopped".into() };
        match waits.next() {
            Some(s) if mendable(st.code(), http) => { say(&format!("toolchain: {url}: {why}: trying again in {s} s")); std::thread::sleep(std::time::Duration::from_secs(*s)); }
            _ => return Err(why),
        }
    }
}
/// The tool's folder in $PISCO_HOME/toolchain: fetched, checked and unpacked when it is not there yet. A module's
/// folder counts only with its files in it (a folder left part way is removed and fetched again)
pub fn fetch(t: &Tool) -> R<PathBuf> {
    let a = t.archive.as_ref().ok_or(format!("{}: its publisher has no binary for {}", t.name, host()))?;
    let dst = folder().join(&a.dir);
    if a.is_module() {
        if module_files(t, a).iter().all(|f| dst.join(f).is_file()) { return Ok(dst); }
        if dst.exists() { io(std::fs::remove_dir_all(&dst), &dst)?; }
    } else if dst.is_dir() { return Ok(dst); }
    io(std::fs::create_dir_all(folder()), &folder())?;
    let tmp = folder().join(format!(".fetch-{}-{}", t.name, std::process::id()));
    let _ = std::fs::remove_dir_all(&tmp); io(std::fs::create_dir_all(&tmp), &tmp)?;
    let file = tmp.join(if a.is_module() { a.file_name() } else { "archive" });
    say(&format!("toolchain: {} {} is not on this machine: fetching it from {}", t.name, t.version, a.url));
    let step = crate::events::step(if t.name == "wasi-sdk" { "compiler" } else { "tool" }, serde_json::json!({ "tool": t.name, "version": t.version, "url": a.url }));
    let progress = !crate::events::json() && std::io::IsTerminal::is_terminal(&std::io::stderr());
    if let Err(e) = download(&a.url, &file, &["-fL", if progress { "--progress-bar" } else { "-sS" }], |c| crate::events::curl_to(&step, c, &file, a.size)) { let _ = std::fs::remove_dir_all(&tmp); return Err(format!("{}: could not fetch {}: {e}", t.name, a.url)); }
    if let Some(n) = a.size {
        let got = io(std::fs::metadata(&file), &file)?.len();
        if got != n { let _ = std::fs::remove_dir_all(&tmp); return Err(format!("{}: {} gave {got} bytes, packaging/toolchain.lock says {n}: refused, and not kept", t.name, a.url)); }
    }
    let got = sha256_file(&file)?;
    if got != a.sha256 { let _ = std::fs::remove_dir_all(&tmp); return Err(format!("{}: {} gave sha256 {got}, packaging/toolchain.lock says {}: refused, and not kept", t.name, a.url, a.sha256)); }
    if a.is_module() {
        // (one file: its folder is the fetch's own)
        let keep = folder().join(format!(".fetch-{}-module-{}", t.name, std::process::id()));
        let _ = std::fs::remove_dir_all(&keep); io(std::fs::create_dir_all(&keep), &keep)?;
        io(std::fs::rename(&file, keep.join(a.file_name())), &keep)?;
        // its licence, beside it
        if let Some(l) = &t.license {
            let lf = keep.join(l.file_name());
            if let Err(e) = download(&l.url, &lf, &["-fsSL"], |c| c.status()) { let _ = std::fs::remove_dir_all(&tmp); let _ = std::fs::remove_dir_all(&keep); return Err(format!("{}: could not fetch its licence {}: {e}", t.name, l.url)); }
            let got = sha256_file(&lf)?;
            if got != l.sha256 { let _ = std::fs::remove_dir_all(&tmp); let _ = std::fs::remove_dir_all(&keep); return Err(format!("{}: {} gave sha256 {got}, packaging/toolchain.lock says {}: refused, and not kept", t.name, l.url, l.sha256)); }
        }
        io(std::fs::rename(&keep, &dst), &dst)?;
    } else if a.url.ends_with(".nupkg") {
        // (a NuGet package is a zip with no folder of its own at the top)
        let into = tmp.join(&a.dir); io(std::fs::create_dir_all(&into), &into)?;
        crate::build::unzip(&file, None, &[], &into)?;
        io(std::fs::rename(&into, &dst), &dst)?;
    } else {
        let o = Command::new("tar").arg("-xf").arg(&file).arg("-C").arg(&tmp).output().map_err(|e| format!("tar: {e}"))?;
        if !o.status.success() { let _ = std::fs::remove_dir_all(&tmp); return Err(format!("{}: tar could not unpack {}: {}", t.name, a.url, String::from_utf8_lossy(&o.stderr).trim())); }
        if !tmp.join(&a.dir).is_dir() { let _ = std::fs::remove_dir_all(&tmp); return Err(format!("{}: {} has no folder {}", t.name, a.url, a.dir)); }
        io(std::fs::rename(tmp.join(&a.dir), &dst), &dst)?;
    }
    let _ = std::fs::remove_dir_all(&tmp);
    say(&format!("toolchain: {} {} checked and {} {}", t.name, t.version, if a.is_module() { "kept in" } else { "unpacked into" }, dst.display()));
    step.done();
    Ok(dst)
}

/// The folder of wasi-sdk: WASI_SDK; in a checkout, where tools/setup-toolchain.sh puts it; $PISCO_HOME/toolchain,
/// fetched there when it is not
pub fn wasi_sdk(root: &Path) -> R<PathBuf> {
    if let Some(w) = std::env::var_os("WASI_SDK") { return Ok(w.into()); }
    let t = tool(root, "wasi-sdk")?;
    let a = t.archive.as_ref().ok_or(format!("wasi-sdk: packaging/toolchain.lock has no archive for {}: say where it is (WASI_SDK)", host()))?;
    if kit::is_checkout(root) {
        let p = tools_dir().join(&a.dir);
        if p.join("bin/clang").is_file() { return Ok(p); }
    }
    fetch(&t)
}
/// Hermes, JSI and Yoga for the React Native runtime (base/react-native, docs/react-native.md): PISCO_HERMES; or
/// where tools/setup-toolchain.sh hermes builds them from their sources (Meta publishes no WebAssembly build of them)
pub fn hermes(root: &Path) -> R<PathBuf> {
    if let Some(h) = std::env::var_os("PISCO_HERMES") { return Ok(h.into()); }
    let t = tool(root, "hermes")?;
    let p = tools_dir().join(format!("hermes-{}", t.version));
    if p.join("lib/libhermesvmlean_a.a").is_file() && p.join("bin/hermesc").is_file() { return Ok(p); }
    Err(format!("Hermes {} is not built on this machine ({}): `tools/setup-toolchain.sh hermes` builds it from its source (about 20 minutes), or PISCO_HERMES says where it is", t.version, p.display()))
}
/// Mono for WASI and the framework's assemblies, for the .NET runtime (base/dotnet, docs/dotnet.md): PISCO_MONO; or
/// Microsoft's NuGet package, the same for every machine, fetched when it is not there
pub fn mono(root: &Path) -> R<PathBuf> {
    if let Some(m) = std::env::var_os("PISCO_MONO") { return Ok(m.into()); }
    fetch(&tool(root, "mono")?)
}
/// The same release's System.Security.Cryptography for Linux, the one assembly the base takes from there: its folder
pub fn mono_linux(root: &Path) -> R<PathBuf> { Ok(fetch(&tool(root, "mono-linux")?)?.join("runtimes/linux-x64/lib/net8.0")) }
/// The C library and compiler-rt's builtins for wasm64 (a recipe's [hints.pisco] width = "wasm64", docs/memory.md):
/// WASM64_SYSROOT; or where tools/setup-toolchain.sh wasm64 builds them from their sources (wasi-sdk ships wasm32's only)
pub fn wasm64_sysroot() -> R<PathBuf> {
    let p = std::env::var_os("WASM64_SYSROOT").map(PathBuf::from).unwrap_or(tools_dir().join("wasm64-sysroot-34.1"));
    if p.join("sysroot/lib/wasm64-wasip1-threads/libc.a").is_file() { return Ok(p); }
    Err(format!("no C library for wasm64 in {}: `tools/setup-toolchain.sh wasm64` builds it (about two minutes), or WASM64_SYSROOT says where it is", p.display()))
}
/// tools/setup-toolchain.sh's folder: TOOLS, or ~/tools
fn tools_dir() -> PathBuf { std::env::var_os("TOOLS").map(PathBuf::from).unwrap_or(crate::build::home().join("tools")) }

/// `pisco toolchain [fetch <tool>...]`: where each tool a build may run is on this machine; fetch: fetched now
pub fn cmd(root: &Path, words: &[String]) -> R<()> {
    match words.first().map(|s| s.as_str()) {
        Some("fetch") => {
            for n in &words[1..] {
                let t = tool(root, n)?; let d = fetch(&t)?;
                let d = match &t.archive { Some(a) if a.is_module() => d.join(a.file_name()), _ => d };
                println!("{n} {}: {}", t.version, d.display());
            }
            Ok(())
        }
        None => {
            // (asking for wasi-sdk would fetch it: here only what is there is said)
            let t = tool(root, "wasi-sdk")?;
            let have = if let Some(p) = std::env::var_os("WASI_SDK") { Ok(PathBuf::from(p)) }
                else if let Some(a) = &t.archive {
                    let (c, d) = (tools_dir().join(&a.dir), folder().join(&a.dir));
                    if kit::is_checkout(root) && c.exists() { Ok(c) } else if d.is_dir() { Ok(d) } else { Err(format!("not fetched yet ({}: a build fetches it)", a.url)) }
                } else { Err(format!("packaging/toolchain.lock has no archive for {}", host())) };
            println!("{:12} {:10} {}", "wasi-sdk", t.version, have.map(|p| p.display().to_string()).unwrap_or_else(|e| format!("missing: {e}")));
            // clang and lld for WebAssembly: for the page's builder, not for a build here
            if let Ok(t) = tool(root, "clang-wasm") { if let Some(a) = &t.archive {
                let (c, d) = (tools_dir().join(&a.dir).join(a.file_name()), folder().join(&a.dir).join(a.file_name()));
                let have = if kit::is_checkout(root) && c.is_file() { c.display().to_string() } else if d.is_file() { d.display().to_string() } else { format!("not fetched (`pisco toolchain fetch clang-wasm`: {})", a.url) };
                println!("{:12} {:10} {have}", "clang-wasm", t.version);
            } }
            println!("{:12} {:10} read inside pisco (Inno Setup, cabinets, Wise, InstallShield, zip): nothing to fetch", "installers", "");
            Ok(())
        }
        _ => Err("pisco toolchain [fetch <tool>...]".into()),
    }
}

#[cfg(test)]
mod tests {
    use super::mendable;
    #[test]
    fn a_second_try_only_for_what_it_can_mend() {
        for http in [403, 408, 429, 500, 502, 503, 504] { assert!(mendable(Some(22), http), "{http}"); }
        for http in [0, 400, 401, 404, 410, 451] { assert!(!mendable(Some(22), http), "{http}"); }
        for exit in [6, 7, 18, 28, 35, 52, 56, 92] { assert!(mendable(Some(exit), 0), "{exit}"); }
        // a url curl cannot read or a scheme it may not use, a disk that is full, a certificate; curl stopped by a signal
        for exit in [1, 3, 23, 60] { assert!(!mendable(Some(exit), 200), "{exit}"); }
        assert!(!mendable(None, 0));
    }
}
