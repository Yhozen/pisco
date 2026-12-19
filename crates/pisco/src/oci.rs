// SPDX-License-Identifier: GPL-2.0-or-later
// The image format (docs/images.md): an OCI image layout (oci-layout, index.json, blobs/sha256/<digest>) holding one
// manifest whose config and layers have PISCO's own media types. File layers are plain tar files written
// here so that the same files always give the same bytes: entries sorted, owner 0, fixed modes, every time 0 but a
// zip's files' (their times are part of the input: docs/spec/image.md#files).
// A layer's files are read from the build machine's disk as its tar is written, a MiB at a time, and the tar goes
// straight to its blob, hashed on the way: an app of 22 GB is never held in memory (docs/images.md#large-apps).
#![deny(clippy::disallowed_methods)]
use serde_json::{json, Value};
use sha2::{Digest, Sha256};
use std::collections::{BTreeMap, HashMap};
use std::io::{Read, Write};
use std::path::{Path, PathBuf};
use std::sync::Mutex;

pub const MANIFEST: &str = "application/vnd.oci.image.manifest.v1+json";
pub const INDEX: &str = "application/vnd.oci.image.index.v1+json";
pub const ARTIFACT: &str = "application/vnd.pisco.app.v1";
pub const CONFIG: &str = "application/vnd.pisco.app.config.v1+json";
pub const LAYER: &str = "application/vnd.pisco.layer.v1.tar";
pub const MODULE: &str = "application/vnd.pisco.module.v1.wasm";
pub const ROLE: &str = "org.pisco.layer.role";
pub const TITLE: &str = "org.opencontainers.image.title";
pub const REF: &str = "org.opencontainers.image.ref.name";
pub const LOCAL: &str = "org.pisco.local-only";
/// The host interface the modules are built for (docs/spec/host.md)
pub const ABI: &str = "pisco.host/0";

pub fn sha256(data: &[u8]) -> String { hex(&Sha256::digest(data)) }
pub fn hex(b: &[u8]) -> String { b.iter().map(|x| format!("{x:02x}")).collect() }
/// A file tree's digest (docs/spec/image.md#the-tree-digest), in hex: one line per entry, `<type>\t<data>\t<path>\n`
/// (`d` a folder and `-`; `f`, or `x` executable, a file and its sha256; `l` a symbolic link and its target), sorted
/// by path, hashed together. Entries are (path, type, data)
pub fn tree_digest(entries: &[(String, char, String)]) -> String {
    let mut lines: Vec<(&str, String)> = entries.iter().map(|(p, t, d)| (p.as_str(), format!("{t}\t{d}\t{p}\n"))).collect();
    lines.sort_by(|a, b| a.0.as_bytes().cmp(b.0.as_bytes()));
    sha256(lines.into_iter().map(|l| l.1).collect::<String>().as_bytes())
}

// ---- files of the build machine ----
/// How much is read at a time; also a large file's piece (web/image.mjs PIECE, drive.json's `pieces`)
pub const PIECE: usize = 1 << 20;
/// A file larger than this has its pieces' hashes in drive.json (web/image.mjs LARGE_FILE)
pub const LARGE_FILE: u64 = 64 << 20;
/// What a file on this machine is known by while a build runs: the same file reached twice (a folder input, and its
/// extraction's links to it) is hashed once. Its device and inode where there are such, else its path; its size and time
type FileKey = (String, u64, u64, u128);
fn file_key(p: &Path, m: &std::fs::Metadata) -> FileKey {
    let t = m.modified().ok().and_then(|t| t.duration_since(std::time::UNIX_EPOCH).ok()).map(|d| d.as_nanos()).unwrap_or(0);
    #[cfg(unix)]
    { use std::os::unix::fs::MetadataExt; let _ = p; (format!("{}:{}", m.dev(), m.ino()), 0, m.len(), t) }
    #[cfg(not(unix))]
    { (p.to_string_lossy().into_owned(), 0, m.len(), t) }
}
static HASHED: Mutex<Option<HashMap<FileKey, String>>> = Mutex::new(None);
/// A file's sha256 in hex, read a MiB at a time (remembered: FileKey)
pub fn file_sha256(p: &Path) -> Result<String, String> {
    let m = std::fs::metadata(p).map_err(|e| format!("{}: {e}", p.display()))?;
    let key = file_key(p, &m);
    if let Some(h) = HASHED.lock().unwrap().as_ref().and_then(|t| t.get(&key)) { return Ok(h.clone()); }
    let mut f = std::fs::File::open(p).map_err(|e| format!("{}: {e}", p.display()))?;
    let mut h = Sha256::new(); let mut buf = vec![0u8; PIECE];
    loop { let n = f.read(&mut buf).map_err(|e| format!("{}: {e}", p.display()))?; if n == 0 { break; } h.update(&buf[..n]); }
    let hex = hex(&h.finalize());
    HASHED.lock().unwrap().get_or_insert_with(HashMap::new).insert(key, hex.clone());
    Ok(hex)
}
fn known_sha256(p: &Path, m: &std::fs::Metadata) -> Option<String> { HASHED.lock().unwrap().as_ref().and_then(|t| t.get(&file_key(p, m)).cloned()) }

// ---- tar ----
/// A file's bytes: held (what the builder makes itself: placeholders, settings, small files), or a file of the build
/// machine with its size and time when it was added, read when the layer is written (and refused if it changed since)
pub enum Body { Bytes(Vec<u8>), Host { path: PathBuf, size: u64, modified: Option<std::time::SystemTime> } }
impl Body {
    pub fn size(&self) -> u64 { match self { Body::Bytes(d) => d.len() as u64, Body::Host { size, .. } => *size } }
    /// Its sha256 in hex (a file of the machine: read, or remembered)
    pub fn sha256(&self) -> Result<String, String> { match self { Body::Bytes(d) => Ok(sha256(d)), Body::Host { path, .. } => file_sha256(path) } }
}
/// A folder; a file (whether it is executable: only on a platform with modes; its modification time, seconds since
/// 1970, 0 for none); a symbolic link and its target
pub enum Entry { Dir, File(Body, bool, u64), Link(String) }
/// A layer's files: paths relative to C:\ with '/' separators, as the app's file system shows them (case kept).
#[derive(Default)]
pub struct Tree { pub entries: BTreeMap<String, Entry> }
/// Where a file is in a layer's tar, and its hashes: the record `pisco open` serves its drive.json from
/// (docs/images.md#large-apps), so that it does not read the layer through. `pieces`: for a file over LARGE_FILE
pub struct InLayer { pub offset: u64, pub size: u64, pub sha256: String, pub pieces: Option<Vec<String>> }
impl Tree {
    pub fn dir(&mut self, path: &str) {
        let mut p = String::new();
        for part in path.split('/').filter(|s| !s.is_empty()) {
            if !p.is_empty() { p.push('/'); }
            p.push_str(part);
            self.entries.entry(p.clone()).or_insert(Entry::Dir);
        }
    }
    pub fn file(&mut self, path: &str, data: Vec<u8>) {
        if let Some((d, _)) = path.rsplit_once('/') { self.dir(d); }
        self.entries.insert(path.to_string(), Entry::File(Body::Bytes(data), false, 0));
    }
    /// A file with its mode (a Linux drive's) and its modification time (a zip's entry's: seconds since 1970, or 0)
    #[cfg_attr(not(test), allow(dead_code))]
    pub fn file_time(&mut self, path: &str, data: Vec<u8>, exec: bool, mtime: u64) {
        if let Some((d, _)) = path.rsplit_once('/') { self.dir(d); }
        self.entries.insert(path.to_string(), Entry::File(Body::Bytes(data), exec, mtime));
    }
    /// A file of the build machine (`host`), read only when the layer is written; as file_time otherwise
    pub fn host_file(&mut self, path: &str, host: &Path, exec: bool, mtime: u64) -> Result<(), String> {
        let m = std::fs::metadata(host).map_err(|e| format!("{}: {e}", host.display()))?;
        if let Some((d, _)) = path.rsplit_once('/') { self.dir(d); }
        self.entries.insert(path.to_string(), Entry::File(Body::Host { path: host.to_path_buf(), size: m.len(), modified: m.modified().ok() }, exec, mtime));
        Ok(())
    }
    /// A symbolic link
    pub fn link(&mut self, path: &str, target: &str) {
        if let Some((d, _)) = path.rsplit_once('/') { self.dir(d); }
        self.entries.insert(path.to_string(), Entry::Link(target.to_string()));
    }
    /// How many bytes its files hold
    pub fn bytes(&self) -> u64 { self.entries.values().map(|e| if let Entry::File(b, _, _) = e { b.size() } else { 0 }).sum() }
    /// The tree digest of these entries (docs/spec/image.md#the-tree-digest), in hex, and how many files they hold
    pub fn digest(&self) -> Result<(String, usize), String> {
        let mut e: Vec<(String, char, String)> = Vec::with_capacity(self.entries.len());
        for (p, x) in &self.entries { e.push(match x { Entry::Dir => (p.clone(), 'd', "-".into()), Entry::File(b, x, _) => (p.clone(), if *x { 'x' } else { 'f' }, b.sha256()?), Entry::Link(t) => (p.clone(), 'l', t.clone()) }); }
        Ok((tree_digest(&e), e.iter().filter(|x| x.1 != 'd').count()))
    }
    /// What the tar's bytes depend on, hashed: every entry's path, kind, mode, time and bytes (by their sha256) or
    /// target, and the version of this writer. The same key is the same tar: a build that finds the blob a key gave
    /// before takes it, and writes nothing (docs/images.md#large-apps)
    pub fn layer_key(&self) -> Result<String, String> {
        let mut s = String::from("pisco.tar 1\n");
        for (p, x) in &self.entries {
            match x {
                Entry::Dir => s.push_str(&format!("d\t-\t{p}\n")),
                Entry::File(b, x, t) => s.push_str(&format!("f\t{x} {t} {}\t{p}\n", b.sha256()?)),
                Entry::Link(t) => s.push_str(&format!("l\t{t}\t{p}\n")),
            }
        }
        Ok(sha256(s.as_bytes()))
    }
    /// The tar, in memory (tests)
    #[cfg_attr(not(test), allow(dead_code))]
    pub fn tar(&self) -> Vec<u8> {
        let mut out = Vec::new();
        self.write_tar(&mut out, &mut |_| {}).expect("a tar in memory");
        out
    }
    /// The tar: ustar headers (a pax header first when a name or a link's target does not fit), directories "name/"
    /// mode 0755, files mode 0644 (0755 executable), links mode 0777, uid and gid 0, mtime 0 but a file's own time (a
    /// zip's entry's), two zero blocks at the end. The time is not in the tree digest. A file of the machine is read a
    /// MiB at a time and `done` is told its path once its bytes are written. Returns where each file is, and its hashes
    pub fn write_tar(&self, out: &mut dyn Write, done: &mut dyn FnMut(&Path)) -> Result<Vec<InLayer>, String> {
        let mut w = Counted { inner: out, n: 0 };
        let mut files = Vec::new();
        let err = |e: std::io::Error| format!("writing a layer: {e}");
        for (name, e) in &self.entries {
            let (full, size, kind, mode) = match e { Entry::Dir => (format!("{name}/"), 0, b'5', 0o755), Entry::File(d, x, _) => (name.clone(), d.size(), b'0', if *x { 0o755 } else { 0o644 }), Entry::Link(_) => (name.clone(), 0, b'2', 0o777) };
            let mtime = if let Entry::File(_, _, t) = e { *t } else { 0 };
            let (prefix, short) = split_name(&full);
            let target = if let Entry::Link(t) = e { t.as_str() } else { "" };
            if short.is_none() || target.len() > 100 {
                let mut rec = String::new();
                if short.is_none() { rec.push_str(&pax_record("path", &full)); }
                if target.len() > 100 { rec.push_str(&pax_record("linkpath", target)); }
                w.write_all(&header("PaxHeaders/entry", "", rec.len() as u64, b'x', 0o644, 0, "")).map_err(err)?;
                w.write_all(rec.as_bytes()).map_err(err)?; w.pad().map_err(err)?;
            }
            let (p, n) = match short { Some(n) => (prefix, n), None => ("", "long-name") };
            w.write_all(&header(n, p, size, kind, mode, mtime, if target.len() <= 100 { target } else { "" })).map_err(err)?;
            let Entry::File(body, _, _) = e else { continue };
            if body.size() > MTIME_MAX { return Err(format!("{name}: {} bytes, more than a tar's size field holds (8 GiB less a byte)", body.size())); }
            let offset = w.n;
            let big = body.size() > LARGE_FILE;
            let mut pieces = Vec::new();
            let sha = match body {
                Body::Bytes(d) => {
                    w.write_all(d).map_err(err)?;
                    if big { pieces = d.chunks(PIECE).map(sha256).collect(); }
                    sha256(d)
                }
                Body::Host { path, size, modified } => {
                    let what = |e: std::io::Error| format!("{}: {e}", path.display());
                    let mut f = std::fs::File::open(path).map_err(what)?;
                    let m = f.metadata().map_err(what)?;
                    if m.len() != *size || (modified.is_some() && m.modified().ok() != *modified) { return Err(format!("{}: changed while the build ran (it was {size} bytes, now {}): build again", path.display(), m.len())); }
                    let known = known_sha256(path, &m);
                    let mut whole = if known.is_none() { Some(Sha256::new()) } else { None };
                    let mut buf = vec![0u8; PIECE]; let mut left = *size;
                    while left > 0 {
                        let k = (left as usize).min(PIECE);
                        f.read_exact(&mut buf[..k]).map_err(what)?;
                        w.write_all(&buf[..k]).map_err(err)?;
                        if big { pieces.push(sha256(&buf[..k])); }
                        if let Some(h) = whole.as_mut() { h.update(&buf[..k]); }
                        left -= k as u64;
                    }
                    match (known, whole) { (Some(k), _) => k, (None, Some(h)) => hex(&h.finalize()), (None, None) => unreachable!() }
                }
            };
            w.pad().map_err(err)?;
            files.push(InLayer { offset, size: body.size(), sha256: sha, pieces: big.then_some(pieces) });
            if let Body::Host { path, .. } = body { done(path); }
        }
        w.write_all(&[0u8; 1024]).map_err(err)?;
        Ok(files)
    }
}
/// A writer that counts what went through it (a tar's offsets)
struct Counted<'a> { inner: &'a mut dyn Write, n: u64 }
impl Write for Counted<'_> {
    fn write(&mut self, b: &[u8]) -> std::io::Result<usize> { let k = self.inner.write(b)?; self.n += k as u64; Ok(k) }
    fn flush(&mut self) -> std::io::Result<()> { self.inner.flush() }
}
impl Counted<'_> {
    fn pad(&mut self) -> std::io::Result<()> { let k = (512 - self.n % 512) % 512; self.write_all(&[0u8; 512][..k as usize]) }
}
// ustar: a name of up to 100 bytes, or a prefix of up to 155 and the rest after a '/'
fn split_name(full: &str) -> (&str, Option<&str>) {
    if full.len() <= 100 { return ("", Some(full)); }
    let trimmed = full.trim_end_matches('/');
    for (i, _) in trimmed.match_indices('/') {
        let (p, n) = (&full[..i], &full[i + 1..]);
        if p.len() <= 155 && n.len() <= 100 && !n.is_empty() { return (p, Some(n)); }
    }
    ("", None)
}
fn pax_record(key: &str, value: &str) -> String {
    let body = format!(" {key}={value}\n");
    let mut n = body.len() + 1;
    while format!("{n}{body}").len() != n { n += 1; }
    format!("{n}{body}")
}
/// The largest time ustar's 11 octal digits hold (the year 2242)
pub const MTIME_MAX: u64 = 0o77777777777;
fn header(name: &str, prefix: &str, size: u64, kind: u8, mode: u32, mtime: u64, link: &str) -> [u8; 512] {
    let mut h = [0u8; 512];
    let put = |h: &mut [u8; 512], at: usize, s: &[u8]| h[at..at + s.len()].copy_from_slice(s);
    put(&mut h, 0, &name.as_bytes()[..name.len().min(100)]);
    put(&mut h, 100, format!("{mode:07o}\0").as_bytes());
    put(&mut h, 108, b"0000000\0");
    put(&mut h, 116, b"0000000\0");
    put(&mut h, 124, format!("{size:011o}\0").as_bytes());
    put(&mut h, 136, format!("{:011o}\0", mtime.min(MTIME_MAX)).as_bytes());
    h[156] = kind;
    put(&mut h, 157, link.as_bytes());
    put(&mut h, 257, b"ustar\x0000");
    put(&mut h, 345, prefix.as_bytes());
    h[148..156].copy_from_slice(b"        ");
    let sum: u32 = h.iter().map(|&b| b as u32).sum();
    put(&mut h, 148, format!("{sum:06o}\0 ").as_bytes());
    h
}
/// The entries of a tar (name, offset of the data, size, is a directory)
#[cfg(test)]
pub fn tar_list(data: &[u8]) -> Vec<(String, usize, usize, bool)> {
    let mut out = Vec::new(); let mut at = 0; let mut long: Option<String> = None;
    while at + 512 <= data.len() {
        let h = &data[at..at + 512];
        if h.iter().all(|&b| b == 0) { break; }
        let field = |a: usize, n: usize| { let s = &h[a..a + n]; String::from_utf8_lossy(&s[..s.iter().position(|&b| b == 0).unwrap_or(n)]).into_owned() };
        let size = usize::from_str_radix(field(124, 12).trim(), 8).unwrap_or(0);
        let kind = h[156];
        let mut name = field(0, 100); let prefix = field(345, 155);
        if !prefix.is_empty() { name = format!("{prefix}/{name}"); }
        let body = at + 512;
        if kind == b'x' {
            let rec = String::from_utf8_lossy(&data[body..body + size]).into_owned();
            long = rec.lines().find_map(|l| l.split_once(' ').and_then(|(_, kv)| kv.strip_prefix("path=")).map(|s| s.to_string()));
        } else {
            if let Some(l) = long.take() { name = l; }
            out.push((name.trim_end_matches('/').to_string(), body, size, kind == b'5'));
        }
        at = body + size.div_ceil(512) * 512;
    }
    out
}

// ---- the layout ----
pub struct Blob { pub media: String, pub digest: String, pub size: usize, pub annotations: BTreeMap<String, String> }
impl Blob {
    pub fn descriptor(&self) -> Value {
        let mut d = json!({ "mediaType": self.media, "digest": format!("sha256:{}", self.digest), "size": self.size });
        if !self.annotations.is_empty() { d["annotations"] = json!(self.annotations); }
        d
    }
}
pub struct Layout { pub dir: PathBuf }
impl Layout {
    /// A new layout in `dir` (what was there goes)
    pub fn create(dir: &Path) -> Result<Layout, String> {
        let _ = std::fs::remove_dir_all(dir);
        std::fs::create_dir_all(dir.join("blobs/sha256")).map_err(|e| format!("{}: {e}", dir.display()))?;
        std::fs::write(dir.join("oci-layout"), b"{\"imageLayoutVersion\":\"1.0.0\"}").map_err(|e| e.to_string())?;
        Ok(Layout { dir: dir.to_path_buf() })
    }
    pub fn put(&self, media: &str, data: &[u8], annotations: &[(&str, &str)]) -> Result<Blob, String> {
        let digest = sha256(data);
        let p = self.dir.join("blobs/sha256").join(&digest);
        if !p.exists() { std::fs::write(&p, data).map_err(|e| format!("{}: {e}", p.display()))?; }
        Ok(Blob { media: media.into(), digest, size: data.len(), annotations: annotations.iter().map(|(k, v)| (k.to_string(), v.to_string())).collect() })
    }
    /// The canonical JSON of a document: keys sorted (serde_json's map), no spaces, so equal documents are equal bytes
    pub fn put_json(&self, media: &str, v: &Value, annotations: &[(&str, &str)]) -> Result<Blob, String> {
        self.put(media, serde_json::to_string(v).unwrap().as_bytes(), annotations)
    }
    /// A file layer: the tree's tar written to its blob as it is made, hashed on the way (Tree::write_tar's `done`)
    pub fn put_tree(&self, media: &str, tree: &Tree, annotations: &[(&str, &str)], done: &mut dyn FnMut(&Path)) -> Result<(Blob, Vec<InLayer>), String> {
        let dir = self.dir.join("blobs/sha256");
        let tmp = dir.join(format!(".tar{}", crate::build::pid()));
        let f = std::fs::File::create(&tmp).map_err(|e| format!("{}: {e}", tmp.display()))?;
        let mut w = Hashed { inner: std::io::BufWriter::with_capacity(PIECE, f), h: Sha256::new(), n: 0 };
        let files = tree.write_tar(&mut w, done).inspect_err(|_| { let _ = std::fs::remove_file(&tmp); })?;
        w.inner.flush().map_err(|e| format!("{}: {e}", tmp.display()))?;
        let (digest, size) = (hex(&w.h.finalize()), w.n);
        let p = dir.join(&digest);
        if p.exists() { let _ = std::fs::remove_file(&tmp); } else { std::fs::rename(&tmp, &p).map_err(|e| format!("{}: {e}", p.display()))?; }
        Ok((Blob { media: media.into(), digest, size: size as usize, annotations: annotations.iter().map(|(k, v)| (k.to_string(), v.to_string())).collect() }, files))
    }
    /// A blob already on this machine (another image's, of the same digest): linked, else copied
    pub fn put_file(&self, media: &str, from: &Path, digest: &str, size: u64, annotations: &[(&str, &str)]) -> Result<Blob, String> {
        let p = self.dir.join("blobs/sha256").join(digest);
        if !p.exists() && std::fs::hard_link(from, &p).is_err() {
            let tmp = self.dir.join("blobs/sha256").join(format!(".copy{}", crate::build::pid()));
            std::fs::copy(from, &tmp).map_err(|e| format!("{}: {e}", from.display()))?;
            std::fs::rename(&tmp, &p).map_err(|e| format!("{}: {e}", p.display()))?;
        }
        Ok(Blob { media: media.into(), digest: digest.to_string(), size: size as usize, annotations: annotations.iter().map(|(k, v)| (k.to_string(), v.to_string())).collect() })
    }
    pub fn finish(&self, manifest: &Blob, name: &str) -> Result<(), String> {
        let mut m = manifest.descriptor();
        m["annotations"] = json!({ REF: name });
        let index = json!({ "schemaVersion": 2, "mediaType": INDEX, "manifests": [m] });
        std::fs::write(self.dir.join("index.json"), serde_json::to_string(&index).unwrap()).map_err(|e| e.to_string())
    }
}

/// A writer that hashes and counts what goes through it (a blob written as it is made)
struct Hashed<W: Write> { inner: W, h: Sha256, n: u64 }
impl<W: Write> Write for Hashed<W> {
    fn write(&mut self, b: &[u8]) -> std::io::Result<usize> { let k = self.inner.write(b)?; self.h.update(&b[..k]); self.n += k as u64; Ok(k) }
    fn flush(&mut self) -> std::io::Result<()> { self.inner.flush() }
}

// ---- what the build keeps of a layer (docs/images.md#large-apps) ----
// <cache>/layers/<digest>.json: where each file is in the layer's blob and its hashes ({ schema, files: [{ offset,
// size, sha256, pieces }] }), from which `pisco open` makes drive.json without reading the layer (web.rs);
// <cache>/layers/tree-<key>.json: the blob a tree's tar was ({ digest, size }), so that a build of the same files takes
// the blob an image already has (Tree::layer_key) and writes nothing
pub fn layer_record(cache: &Path, digest: &str) -> PathBuf { cache.join("layers").join(format!("{}.json", digest.trim_start_matches("sha256:"))) }
pub fn save_layer_record(cache: &Path, digest: &str, files: &[InLayer]) -> Result<(), String> {
    let v = json!({ "schema": 1, "files": files.iter().map(|f| { let mut o = json!({ "offset": f.offset, "size": f.size, "sha256": f.sha256 }); if let Some(p) = &f.pieces { o["pieces"] = json!(p); } o }).collect::<Vec<_>>() });
    write_atomic(&layer_record(cache, digest), serde_json::to_string(&v).unwrap().as_bytes())
}
/// A layer's record: by offset in the blob, each file's (size, sha256, pieces)
pub type LayerRecord = HashMap<u64, (u64, String, Option<Vec<String>>)>;
/// The record of a layer; None when there is none (or it is not this builder's)
pub fn load_layer_record(cache: &Path, digest: &str) -> Option<LayerRecord> {
    let v: Value = serde_json::from_slice(&std::fs::read(layer_record(cache, digest)).ok()?).ok()?;
    if v["schema"] != 1 { return None; }
    let mut out = HashMap::new();
    for f in v["files"].as_array()? {
        let pieces = f.get("pieces").and_then(|p| p.as_array()).map(|a| a.iter().filter_map(|x| x.as_str().map(String::from)).collect());
        out.insert(f["offset"].as_u64()?, (f["size"].as_u64()?, f["sha256"].as_str()?.to_string(), pieces));
    }
    Some(out)
}
pub fn tree_record(cache: &Path, key: &str) -> PathBuf { cache.join("layers").join(format!("tree-{key}.json")) }
pub fn write_atomic(p: &Path, data: &[u8]) -> Result<(), String> {
    if let Some(d) = p.parent() { std::fs::create_dir_all(d).map_err(|e| format!("{}: {e}", d.display()))?; }
    let mut tmp = p.as_os_str().to_owned(); tmp.push(format!(".tmp{}", crate::build::pid()));
    std::fs::write(&tmp, data).map_err(|e| format!("{}: {e}", p.display()))?;
    std::fs::rename(&tmp, p).map_err(|e| format!("{}: {e}", p.display()))
}

// ---- reading an image ----
pub struct Image { pub dir: PathBuf, pub manifest_digest: String, pub manifest: Value, pub config: Value }
pub fn blob(dir: &Path, digest: &str) -> Result<Vec<u8>, String> {
    let hexd = digest.strip_prefix("sha256:").ok_or_else(|| format!("{digest}: not a sha256 digest"))?;
    let data = std::fs::read(dir.join("blobs/sha256").join(hexd)).map_err(|e| format!("{}: blob {digest}: {e}", dir.display()))?;
    if sha256(&data) != hexd { return Err(format!("{}: blob {digest} does not have that digest", dir.display())); }
    Ok(data)
}
/// A blob's file, checked against its digest (read a MiB at a time) when it is at most `check_max` bytes: a larger one,
/// a file layer read by parts, is not read through (docs/images.md#large-apps)
pub fn blob_file(dir: &Path, digest: &str, check_max: u64) -> Result<PathBuf, String> {
    let hexd = digest.strip_prefix("sha256:").ok_or_else(|| format!("{digest}: not a sha256 digest"))?;
    let p = dir.join("blobs/sha256").join(hexd);
    let m = std::fs::metadata(&p).map_err(|e| format!("{}: blob {digest}: {e}", dir.display()))?;
    if m.len() <= check_max {
        let mut f = std::fs::File::open(&p).map_err(|e| format!("{}: {e}", p.display()))?;
        let mut h = Sha256::new(); let mut buf = vec![0u8; PIECE];
        loop { let n = f.read(&mut buf).map_err(|e| format!("{}: {e}", p.display()))?; if n == 0 { break; } h.update(&buf[..n]); }
        if hex(&h.finalize()) != hexd { return Err(format!("{}: blob {digest} does not have that digest", dir.display())); }
    }
    Ok(p)
}
pub fn is_image(p: &Path) -> bool { p.join("oci-layout").is_file() && p.join("index.json").is_file() }
pub fn open(dir: &Path) -> Result<Image, String> {
    let index: Value = serde_json::from_slice(&std::fs::read(dir.join("index.json")).map_err(|e| format!("{}: {e}", dir.display()))?).map_err(|e| e.to_string())?;
    let m = index["manifests"].as_array().and_then(|a| a.first()).ok_or("index.json has no manifest")?;
    let digest = m["digest"].as_str().ok_or("manifest without a digest")?.to_string();
    let manifest: Value = serde_json::from_slice(&blob(dir, &digest)?).map_err(|e| e.to_string())?;
    if manifest["artifactType"] != ARTIFACT { return Err(format!("{}: not a pisco app image (artifactType {}{})", dir.display(), manifest["artifactType"], if manifest["artifactType"] == "application/vnd.pisco.title.v1" { ": an image of an older pisco, build it again" } else { "" })); }
    let config: Value = serde_json::from_slice(&blob(dir, manifest["config"]["digest"].as_str().ok_or("no config")?)?).map_err(|e| e.to_string())?;
    Ok(Image { dir: dir.to_path_buf(), manifest_digest: digest, manifest, config })
}
