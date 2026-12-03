// SPDX-License-Identifier: GPL-2.0-or-later
// Where pisco's own files are (docs/images.md#the-kit): a checkout of this repository, or a kit.
//   A checkout: the repository, found from this program's place (target/release/pisco) or the current folder, or
//   SW_ROOT. The lifter is built from its sources (cargo) and hashed from them.
//   A kit: what packaging/kit.toml lists, copied from a checkout by `pisco kit <folder>`, with the two programs in
//   bin/ and kit.json (pisco's version, the lifter's hash). A release's archive is one kit; packaging/install.sh
//   unpacks it into $PISCO_HOME/kit/<version>. Outside a checkout pisco looks for the kit around itself
//   (<kit>/bin/pisco), then in $PISCO_HOME/kit/<its version>. No cargo there: the lifter's hash is kit.json's.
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
    let exe = std::env::current_exe().ok().and_then(|e| e.canonicalize().ok());
    let checkout = |s: Option<PathBuf>| s.and_then(|s| s.ancestors().find(|a| is_checkout(a)).map(Path::to_path_buf));
    if let Some(r) = checkout(exe.clone()) { return r; }
    // a kit's own program uses its kit, wherever it is run; another (a copy) the checkout it is run in, if any
    if let Some(k) = exe.as_ref().and_then(|e| e.parent()?.parent().map(Path::to_path_buf)).filter(|k| is_kit(k) && info(k).is_ok_and(|i| i.version == VERSION)) { return k; }
    if let Some(r) = checkout(std::env::current_dir().ok()) { return r; }
    store::home().join("kit").join(VERSION)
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

/// The lifter's hash: its version and the hash of its sources and Cargo.lock (part of every lift key, and of the
/// config's build.lifter). A kit records it when it is made, from the same files
pub fn lifter_hash(root: &Path) -> R<String> {
    let mut h = String::new();
    let mut files = vec![root.join("crates/lifter/Cargo.toml"), root.join("Cargo.lock")];
    let srcd = root.join("crates/lifter/src");
    let mut src: Vec<PathBuf> = io(std::fs::read_dir(&srcd), &srcd)?.filter_map(|e| e.ok()).map(|e| e.path()).collect();
    src.sort(); files.extend(src);
    for f in files { h.push_str(&format!("{} {}\n", f.strip_prefix(root).unwrap().display(), oci::sha256(&io(std::fs::read(&f), &f)?))); }
    Ok(oci::sha256(h.as_bytes()))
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
    let beside = std::env::current_exe().ok().and_then(|e| Some(e.parent()?.join("lifter")));
    let l = [Some(root.join("bin/lifter")), beside].into_iter().flatten().find(|p| p.is_file()).ok_or(format!("{}: the kit has no bin/lifter", root.display()))?;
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

fn copy_tree(src: &Path, dst: &Path) -> R<usize> {
    use std::os::unix::fs::PermissionsExt;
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
    let x = m.permissions().mode() & 0o111 != 0;
    io(std::fs::set_permissions(dst, std::fs::Permissions::from_mode(if x { 0o755 } else { 0o644 })), dst)?;
    Ok(1)
}

/// `pisco kit <folder> [--bin <folder>]`: a kit made from this checkout: packaging/kit.toml's files, the two
/// programs (from --bin, default target/release), the 32-bit import libraries' stdcall sizes (apis/i686, from
/// llvm-mingw: MINGW) and kit.json. The folder must not exist, or be empty
pub fn make(root: &Path, out: &Path, bin: Option<&Path>) -> R<()> {
    if !is_checkout(root) { return Err(format!("{}: not a checkout of the repository: a kit is made from one", root.display())); }
    if out.exists() && io(std::fs::read_dir(out), out)?.next().is_some() { return Err(format!("{}: not empty", out.display())); }
    let l = list(root)?;
    let mut n = 0;
    for p in &l.files { n += copy_tree(&root.join(p), &out.join(p))?; }
    let bin = bin.map(Path::to_path_buf).unwrap_or(root.join("target/release"));
    for (want, name) in [("bin/pisco", "pisco"), ("bin/lifter", "lifter")] {
        if !l.made.iter().any(|m| m == want) { return Err(format!("packaging/kit.toml: made has no {want}")); }
        n += copy_tree(&bin.join(name), &out.join(want))?;
    }
    if l.made.iter().any(|m| m == "apis/i686") {
        let st = Command::new(root.join("tools/stdcall-sizes.sh")).arg("--all").arg(out.join("apis/i686")).status().map_err(|e| format!("tools/stdcall-sizes.sh: {e}"))?;
        if !st.success() { return Err("tools/stdcall-sizes.sh --all failed (it needs llvm-mingw: tools/setup-toolchain.sh mingw, or MINGW)".into()); }
    }
    let commit = Command::new("git").args(["rev-parse", "HEAD"]).current_dir(root).output().ok().filter(|o| o.status.success()).map(|o| String::from_utf8_lossy(&o.stdout).trim().to_string());
    let j = json!({ "schema": 1, "pisco": VERSION, "lifter": lifter_hash(root)?, "commit": commit, "abi": oci::ABI });
    io(std::fs::write(out.join("kit.json"), serde_json::to_string_pretty(&j).unwrap() + "\n"), out)?;
    for m in &l.made { if !out.join(m).exists() { return Err(format!("packaging/kit.toml: {m} is in made, and was not made")); } }
    println!("{}: a kit for pisco {VERSION}, {n} files", out.display());
    Ok(())
}

/// packaging/registry.toml (the kit carries it): where the official images are (PISCO_REGISTRY says another place)
/// and the official source, read at the tag of this pisco's release outside a checkout (PISCO_OFFICIAL_SOURCE)
pub struct Official { pub images: String, pub source: String, pub tag: String, pub catalogue: String,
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
        unpublished: t.get("unpublished").and_then(|v| v.as_table()).into_iter().flatten().map(|(k, v)| (k.clone(), v.as_str().unwrap_or("").to_string())).collect() })
}
