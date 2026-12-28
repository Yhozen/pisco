// SPDX-License-Identifier: GPL-2.0-or-later
// An image over HTTP, served by pisco itself (docs/spec/image.md#an-image-over-http): what tools/web-export.mjs
// writes as files, made here from an image's folder when it is asked for, so that `pisco open` needs no Node.
//   drive.json   the file layers stacked, as web/image.mjs stacks them (its parseTar, Drive and driveIndex), each file
//                by the sha256 of its bytes: the same document, byte for byte, as tools/web-export.mjs writes
//   files        sha256 -> where those bytes are (a layer's blob, an offset, a size): /files/sha256/<hex>
use crate::oci;
use crate::recipe::R;
use serde_json::{json, Value};
use std::collections::{BTreeMap, HashMap};
use std::path::{Path, PathBuf};

/// The systems whose drive tells case apart and has links and modes (web/image.mjs CASE_SENSITIVE)
const CASE_SENSITIVE: &[&str] = &["linux", "ps5"];

/// An entry of a tar layer, as web/image.mjs parseTar gives it (`mtime`: a file's time, seconds since 1970; 0 none)
#[derive(Clone, Debug)]
pub struct TarEntry { pub name: String, pub offset: u64, pub size: u64, pub dir: bool, pub exec: bool, pub link: Option<String>, pub mtime: u64 }

/// A tar's entries: plain ustar, pax `path`, `linkpath` and `mtime`, GNU long names; files, folders and symbolic links
#[cfg_attr(not(test), allow(dead_code))]
pub fn parse_tar(t: &[u8]) -> Vec<TarEntry> {
    parse_tar_with(&mut |at, n| { let a = (at as usize).min(t.len()); Some(t[a..(a + n).min(t.len())].to_vec()) }, t.len() as u64)
}
/// The same of a layer's blob on disk, reading its headers only (and a pax record's few bytes): a layer of gigabytes
/// is listed without its files being read
pub fn parse_tar_file(p: &Path) -> R<Vec<TarEntry>> {
    use std::io::{Read, Seek, SeekFrom};
    let mut f = std::fs::File::open(p).map_err(|e| format!("{}: {e}", p.display()))?;
    let size = f.metadata().map_err(|e| format!("{}: {e}", p.display()))?.len();
    Ok(parse_tar_with(&mut |at, n| { let mut b = vec![0u8; n.min(size.saturating_sub(at) as usize)]; f.seek(SeekFrom::Start(at)).ok()?; f.read_exact(&mut b).ok()?; Some(b) }, size))
}
/// `read(at, n)`: n bytes of the tar at `at` (fewer at its end), or None when they cannot be read
fn parse_tar_with(read: &mut dyn FnMut(u64, usize) -> Option<Vec<u8>>, size: u64) -> Vec<TarEntry> {
    let field = |h: &[u8], a: usize, n: usize| -> String { let s = &h[a..a + n]; let z = s.iter().position(|&b| b == 0).unwrap_or(n); String::from_utf8_lossy(&s[..z]).into_owned() };
    let mut out = Vec::new();
    let (mut at, mut long, mut long_link, mut long_time): (u64, Option<String>, Option<String>, Option<u64>) = (0, None, None, None);
    while at + 512 <= size {
        let Some(h) = read(at, 512).filter(|h| h.len() == 512) else { break };
        if h.iter().all(|&b| b == 0) { break; }
        let len = u64::from_str_radix(field(&h, 124, 12).trim(), 8).unwrap_or(0);
        let kind = if h[156] == 0 { b'0' } else { h[156] };
        let mut name = field(&h, 0, 100);
        let prefix = field(&h, 345, 155);
        if !prefix.is_empty() { name = format!("{prefix}/{name}"); }
        let body = at + 512;
        // (a record's bytes are read: a pax header's, a GNU long name's; a file's are not)
        let data = if matches!(kind, b'x' | b'L') { read(body, len as usize).unwrap_or_default() } else { Vec::new() };
        match kind {
            b'x' => {
                let rec = String::from_utf8_lossy(&data);
                let rec_of = |k: &str| rec.lines().find_map(|l| l.split_once(' ').and_then(|(_, kv)| kv.strip_prefix(k)).map(String::from));
                long = rec_of("path="); long_link = rec_of("linkpath=");
                long_time = rec_of("mtime=").and_then(|t| t.split('.').next().and_then(|s| s.parse().ok()));
            }
            b'L' => { let s = String::from_utf8_lossy(&data); long = Some(s.split('\0').next().unwrap_or("").to_string()); }
            _ => {
                if let Some(l) = long.take() { name = l; }
                let mode = u32::from_str_radix(field(&h, 100, 8).trim(), 8).unwrap_or(0);
                let mtime = long_time.take().unwrap_or_else(|| u64::from_str_radix(field(&h, 136, 12).trim(), 8).unwrap_or(0));
                let name = name.trim_end_matches('/').to_string();
                if kind == b'0' || kind == b'5' {
                    out.push(TarEntry { name, offset: body, size: len, dir: kind == b'5', exec: kind != b'5' && mode & 0o100 != 0, link: None, mtime });
                } else if kind == b'2' {
                    let target = long_link.clone().unwrap_or_else(|| field(&h, 157, 100));
                    out.push(TarEntry { name, offset: body, size: 0, dir: false, exec: false, link: Some(target), mtime });
                }
                long_link = None;
            }
        }
        at = body + len.div_ceil(512) * 512;
    }
    out
}

/// A node of the drive: a folder (its children by key), a file (in which layer, where), or a link
struct Node { name: String, dir: bool, children: BTreeMap<String, usize>, layer: usize, offset: u64, size: u64, exec: bool, link: Option<String>, mtime: u64 }

/// The layers stacked, as web/image.mjs's Drive does: a later entry replaces an earlier one of the same key, a
/// `.wh.<name>` removes <name> and what is below it, a folder's parents are made as needed
struct Drive { cs: bool, nodes: Vec<Node>, by_key: HashMap<String, usize> }
impl Drive {
    fn new(cs: bool) -> Self {
        let root = Node { name: String::new(), dir: true, children: BTreeMap::new(), layer: 0, offset: 0, size: 0, exec: false, link: None, mtime: 0 };
        Drive { cs, nodes: vec![root], by_key: HashMap::from([(String::new(), 0)]) }
    }
    fn key(&self, p: &str) -> String { if self.cs { p.to_string() } else { p.to_lowercase() } }
    fn parent(&mut self, path: &str) -> usize {
        let dir = path.rfind('/').map(|i| &path[..i]).unwrap_or("");
        let k = self.key(dir);
        if !self.by_key.contains_key(&k) { self.add(&TarEntry { name: dir.to_string(), offset: 0, size: 0, dir: true, exec: false, link: None, mtime: 0 }, usize::MAX); }
        self.by_key[&k]
    }
    fn add(&mut self, e: &TarEntry, layer: usize) {
        let base = e.name.rsplit('/').next().unwrap_or("").to_string();
        if let Some(rest) = base.strip_prefix(".wh.") {
            let gone = self.key(&format!("{}{rest}", &e.name[..e.name.len() - base.len()]));
            let under = format!("{gone}/");
            self.by_key.retain(|k, _| *k != gone && !k.starts_with(&under));
            let p = self.parent(&gone);
            let child = gone.rsplit('/').next().unwrap_or("").to_string();
            self.nodes[p].children.remove(&child);
            return;
        }
        if e.name.is_empty() { return; }
        let lower = self.key(&e.name);
        let p = self.parent(&e.name);
        if e.dir && self.by_key.get(&lower).is_some_and(|&o| self.nodes[o].dir) { return; }
        let node = Node { name: base.clone(), dir: e.dir, children: BTreeMap::new(), layer, offset: e.offset, size: if e.link.is_some() { 0 } else { e.size }, exec: e.exec, link: e.link.clone(), mtime: if e.dir || e.link.is_some() { 0 } else { e.mtime } };
        self.nodes.push(node);
        let id = self.nodes.len() - 1;
        self.by_key.insert(lower, id);
        let ck = self.key(&base);
        self.nodes[p].children.insert(ck, id);
    }
    /// Every entry below the root, with its path as written
    fn walk(&self, id: usize, at: &str, out: &mut Vec<(String, usize)>) {
        for &c in self.nodes[id].children.values() {
            let path = if at.is_empty() { self.nodes[c].name.clone() } else { format!("{at}/{}", self.nodes[c].name) };
            out.push((path.clone(), c));
            if self.nodes[c].dir { self.walk(c, &path, out); }
        }
    }
}

/// Where a file's bytes are: a layer's blob, and the bytes in it
#[derive(Clone)]
pub struct Place { pub blob: PathBuf, pub offset: u64, pub size: u64 }

/// An image made ready to be served: its drive.json (the bytes), and its files by sha256
pub struct Served { pub drive_json: Vec<u8>, pub files: HashMap<String, Place> }

// a file larger than LARGE_FILE has its pieces' hashes in drive.json, each piece PIECE bytes long (web/image.mjs's)
use crate::oci::{LARGE_FILE, PIECE};
/// A file layer larger than this is not read through to be checked against its digest when it is served: the build
/// wrote it, and the page checks each file it reads against its sha256 in drive.json (docs/images.md#large-apps;
/// web/image.mjs CHECK_LAYER, the same for Node)
pub const CHECK_LAYER: u64 = 1 << 30;

/// An image's drive.json and the places of its files. Each layer is listed by its headers; each file's sha256 (and a
/// large one's pieces') comes from what the build kept of the layer (oci::load_layer_record, in `cache`), else the file
/// is read for it, a MiB at a time, and that is kept for next time. A layer of at most CHECK_LAYER bytes is checked
/// against its digest first; none is ever held in memory
pub fn serve_image(img: &oci::Image, cache: &Path) -> R<Served> {
    use sha2::Digest;
    use std::io::{Read, Seek, SeekFrom};
    let cs = CASE_SENSITIVE.contains(&img.config["os"].as_str().unwrap_or(""));
    let mut drive = Drive::new(cs);
    let mut blobs: Vec<(PathBuf, oci::LayerRecord)> = Vec::new();
    for l in img.manifest["layers"].as_array().into_iter().flatten().filter(|l| l["mediaType"] == oci::LAYER) {
        let d = l["digest"].as_str().ok_or("a layer without a digest")?;
        let file = oci::blob_file(&img.dir, d, CHECK_LAYER)?;
        let k = blobs.len();
        let entries = parse_tar_file(&file)?;
        for e in &entries { drive.add(e, k); }
        let mut known = oci::load_layer_record(cache, d).unwrap_or_default();
        // the files the build kept nothing of: read for their hashes, and kept
        let missing: Vec<&TarEntry> = entries.iter().filter(|e| !e.dir && e.link.is_none() && known.get(&e.offset).is_none_or(|x| x.0 != e.size)).collect();
        if !missing.is_empty() {
            let mut f = std::fs::File::open(&file).map_err(|e| format!("{}: {e}", file.display()))?;
            let mut buf = vec![0u8; PIECE];
            for e in missing {
                f.seek(SeekFrom::Start(e.offset)).map_err(|x| format!("{}: {x}", file.display()))?;
                let (mut whole, mut pieces, mut left) = (sha2::Sha256::new(), Vec::new(), e.size);
                while left > 0 {
                    let n = (left as usize).min(PIECE);
                    f.read_exact(&mut buf[..n]).map_err(|x| format!("{}: {x}", file.display()))?;
                    whole.update(&buf[..n]);
                    if e.size > LARGE_FILE { pieces.push(oci::sha256(&buf[..n])); }
                    left -= n as u64;
                }
                known.insert(e.offset, (e.size, oci::hex(&whole.finalize()), (e.size > LARGE_FILE).then_some(pieces)));
            }
            let files: Vec<oci::InLayer> = entries.iter().filter_map(|e| known.get(&e.offset).filter(|x| !e.dir && e.link.is_none() && x.0 == e.size).map(|x| oci::InLayer { offset: e.offset, size: x.0, sha256: x.1.clone(), pieces: x.2.clone() })).collect();
            let _ = oci::save_layer_record(cache, d, &files);
        }
        blobs.push((file, known));
    }
    let mut walk = Vec::new();
    drive.walk(0, "", &mut walk);
    let mut entries: Vec<(String, Value)> = Vec::new();
    let mut files = HashMap::new();
    for (path, id) in walk {
        let n = &drive.nodes[id];
        let v = if n.dir { json!({ "path": path, "type": "d" }) }
            else if let Some(t) = &n.link { json!({ "path": path, "type": "l", "target": t }) }
            else {
                let (blob, known) = &blobs[n.layer];
                let (_, hex, pieces) = known.get(&n.offset).ok_or_else(|| format!("{}: no hash of {path}", blob.display()))?;
                files.insert(hex.clone(), Place { blob: blob.clone(), offset: n.offset, size: n.size });
                let mut v = json!({ "path": path, "type": if cs && n.exec { "x" } else { "f" }, "sha256": hex, "size": n.size, "mtime": n.mtime });
                // a large file's pieces by their hashes (web/image.mjs LARGE_FILE, PIECE): a host reads it by ranges
                if let Some(p) = pieces.as_ref().filter(|_| n.size > LARGE_FILE) { v["pieces"] = json!(p); }
                v
            };
        entries.push((path, v));
    }
    // sorted by path, byte by byte (a Rust string compares by its UTF-8 bytes)
    entries.sort_by(|a, b| a.0.as_bytes().cmp(b.0.as_bytes()));
    // the document as JSON.stringify writes it: keys in the order web/image.mjs gives them, no spaces
    let mut s = format!("{{\"schema\":1,\"case_sensitive\":{cs},\"entries\":[");
    for (k, (_, v)) in entries.iter().enumerate() {
        if k > 0 { s.push(','); }
        let q = |x: &Value| serde_json::to_string(x).unwrap();
        s.push_str(&match v["type"].as_str().unwrap() {
            "d" => format!("{{\"path\":{},\"type\":\"d\"}}", q(&v["path"])),
            "l" => format!("{{\"path\":{},\"type\":\"l\",\"target\":{}}}", q(&v["path"]), q(&v["target"])),
            // (mtime only when the file has one: a zip's; pieces only for a large file)
            t => format!("{{\"path\":{},\"type\":\"{t}\",\"sha256\":{},\"size\":{}{}{}}}", q(&v["path"]), q(&v["sha256"]), v["size"],
                if v["mtime"] != 0 { format!(",\"mtime\":{}", v["mtime"]) } else { String::new() },
                if v.get("pieces").is_some() { format!(",\"pieces\":{}", v["pieces"]) } else { String::new() }),
        });
    }
    s.push_str("]}");
    Ok(Served { drive_json: s.into_bytes(), files })
}

/// The page of this pisco's version: web/browser/index.html as tools/web-export.mjs writes play/<v>/index.html (its
/// scripts' and links' paths from one folder up, and the version it runs images of)
pub fn page_index(root: &Path, version: &str) -> R<Vec<u8>> {
    let f = root.join("web/browser/index.html");
    let html = std::fs::read_to_string(&f).map_err(|e| format!("{}: {e}", f.display()))?;
    let mut out = String::with_capacity(html.len() + 100);
    // (<script ... src=" and <link ... href=" not followed by a scheme or a /): browser/ put before the path
    let mut rest = html.as_str();
    while let Some(i) = rest.find('<') {
        out.push_str(&rest[..i]);
        rest = &rest[i..];
        let end = rest.find('>').map(|e| e + 1).unwrap_or(rest.len());
        let mut tag = rest[..end].to_string();
        for (el, attr) in [("<script", "src=\""), ("<link", "href=\"")] {
            if tag.starts_with(el) && tag[el.len()..].starts_with(|c: char| c.is_whitespace() || c == '>') {
                if let Some(a) = find_attr(&tag, attr) {
                    let v = &tag[a + attr.len()..];
                    let scheme = v.split(|c: char| !c.is_ascii_alphanumeric() && c != '_').next().is_some_and(|w| !w.is_empty() && v[w.len()..].starts_with(':'));
                    if !v.starts_with('/') && !scheme { tag.insert_str(a + attr.len(), "browser/"); }
                }
            }
        }
        out.push_str(&tag);
        rest = &rest[end..];
    }
    out.push_str(rest);
    Ok(out.replacen("<meta charset=\"utf-8\">", &format!("<meta charset=\"utf-8\">\n<meta name=\"pisco-version\" content=\"{version}\">"), 1).into_bytes())
}
/// The attribute's place in a tag: after a space (as web-export's `\bsrc="`, a word boundary)
fn find_attr(tag: &str, attr: &str) -> Option<usize> {
    let mut from = 0;
    while let Some(i) = tag[from..].find(attr) {
        let at = from + i;
        if at > 0 && !tag.as_bytes()[at - 1].is_ascii_alphanumeric() && tag.as_bytes()[at - 1] != b'_' { return Some(at); }
        from = at + 1;
    }
    None
}

/// The type a file is sent as, by its name
pub fn content_type(name: &str) -> &'static str {
    match name.rsplit('.').next().unwrap_or("") {
        "html" => "text/html; charset=utf-8", "js" | "mjs" => "text/javascript; charset=utf-8", "json" => "application/json", "wasm" => "application/wasm",
        "css" => "text/css; charset=utf-8", "wgsl" | "txt" => "text/plain; charset=utf-8", "png" => "image/png", "webp" => "image/webp", "svg" => "image/svg+xml",
        "mp4" => "video/mp4", "webm" => "video/webm", "cast" => "application/x-asciicast", _ => "application/octet-stream",
    }
}

#[cfg(test)]
mod tests {
    // a file's time: the ustar field (oci::Tree writes it), or a pax record's whole seconds
    #[test]
    fn tar_mtimes() {
        let mut t = crate::oci::Tree::default();
        t.file_time("a/zip.txt", b"z".to_vec(), false, 1767323045);
        t.file("a/none.txt", b"n".to_vec());
        let got: Vec<_> = super::parse_tar(&t.tar()).into_iter().map(|e| (e.name, e.mtime)).collect();
        assert_eq!(got, [("a".to_string(), 0), ("a/none.txt".to_string(), 0), ("a/zip.txt".to_string(), 1767323045)]);
        let rec = "20 mtime=12345.6789\n";
        let mut tar = vec![0u8; 512];
        tar[156] = b'x'; tar[124..136].copy_from_slice(format!("{:011o}\0", rec.len()).as_bytes());
        tar.extend(rec.as_bytes()); tar.resize(1024, 0);
        let mut h = [0u8; 512];
        h[..5].copy_from_slice(b"f.txt"); h[156] = b'0'; h[124..136].copy_from_slice(b"00000000000\0"); h[136..148].copy_from_slice(b"00000000001\0");
        tar.extend(h); tar.extend([0u8; 1024]);
        assert_eq!(super::parse_tar(&tar)[0].mtime, 12345);
    }
}

/// A list of arguments as the one text the page's `args=` is (web/image.mjs, `asText`; its `words` reads it): spaces between
/// them, one that is empty or has a space in quotes, a quote as `\"`, and the backslashes before a quote twice
pub fn args_text<S: AsRef<str>>(list: &[S]) -> String {
    let one = |a: &str| {
        let quoted = a.is_empty() || a.contains(' '); let (mut o, mut back) = (String::from(if quoted { "\"" } else { "" }), 0);
        for ch in a.chars() {
            if ch == '"' { o.push_str(&"\\".repeat(back + 1)); }
            back = if ch == '\\' { back + 1 } else { 0 };
            o.push(ch);
        }
        if quoted { o.push_str(&"\\".repeat(back)); o.push('"'); }
        o
    };
    list.iter().map(|a| one(a.as_ref())).collect::<Vec<_>>().join(" ")
}

#[cfg(test)]
mod args_text_tests {
    #[test]
    fn as_the_page_writes_them() { // (the same texts asText of web/image.mjs gives)
        let t = super::args_text(&["a", "two words", "", r#"[{"n":1}]"#, r"C:\my dir\", r"C:\dir\", r#"b\"c"#]);
        assert_eq!(t, r#"a "two words" "" [{\"n\":1}] "C:\my dir\\" C:\dir\ b\\\"c"#);
    }
}
