// SPDX-License-Identifier: GPL-2.0-or-later
// Installer formats of the 2000s read without running them: a Wise installer (the setup stub followed by the files,
// each a raw deflate stream with its CRC-32 after it, and a script that names them), an InstallShield setup program
// (the same with the files stored), and the InstallShield cabinets either carries (data1.hdr: the file table;
// data<N>.cab: each file in chunks, each chunk a deflate stream of its own). Written from the formats as they are found in the files themselves and as unshield (MIT)
// documents InstallShield's; nothing of either program is run, and no code of unshield's is used.
#![deny(clippy::disallowed_methods)]
use crate::recipe::R;
use miniz_oxide::inflate::core::{decompress, inflate_flags, DecompressorOxide};
use miniz_oxide::inflate::TINFLStatus;
use std::collections::BTreeMap;

/// The CRC-32 of zip and gzip (reflected 0xEDB88320), which Wise keeps after each stream
pub fn crc32(data: &[u8]) -> u32 {
    static TABLE: std::sync::OnceLock<[u32; 256]> = std::sync::OnceLock::new();
    let t = TABLE.get_or_init(|| {
        let mut t = [0u32; 256];
        for (i, e) in t.iter_mut().enumerate() { let mut c = i as u32; for _ in 0..8 { c = if c & 1 != 0 { 0xEDB8_8320 ^ (c >> 1) } else { c >> 1 }; } *e = c; }
        t
    });
    !data.iter().fold(!0u32, |c, &b| t[((c ^ b as u32) & 0xff) as usize] ^ (c >> 8))
}

/// One raw deflate stream at the start of `input`: what it inflates to and how many bytes of `input` it took;
/// None if those bytes are not a whole deflate stream
fn inflate(input: &[u8], limit: usize) -> Option<(Vec<u8>, usize)> {
    let mut d = DecompressorOxide::new();
    let mut out = vec![0u8; 64 * 1024];
    let (mut ip, mut op) = (0usize, 0usize);
    loop {
        let flags = inflate_flags::TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF;
        let (st, i, o) = decompress(&mut d, &input[ip..], &mut out, op, flags);
        ip += i; op += o;
        match st {
            TINFLStatus::Done => { out.truncate(op); return Some((out, ip)); }
            TINFLStatus::HasMoreOutput => { if out.len() >= limit { return None; } let n = (out.len() * 2).min(limit.max(out.len() + 1)); out.resize(n, 0); }
            _ => return None,
        }
    }
}
fn u16at(b: &[u8], o: usize) -> R<u16> { b.get(o..o + 2).map(|x| u16::from_le_bytes([x[0], x[1]])).ok_or_else(|| "cut short".to_string()) }
fn u32at(b: &[u8], o: usize) -> R<u32> { b.get(o..o + 4).map(|x| u32::from_le_bytes([x[0], x[1], x[2], x[3]])).ok_or_else(|| "cut short".to_string()) }
fn u64at(b: &[u8], o: usize) -> R<u64> { Ok(u32at(b, o)? as u64 | (u32at(b, o + 4)? as u64) << 32) }
fn cstr(b: &[u8], o: usize) -> R<String> {
    let s = b.get(o..).ok_or("a name out of the file")?;
    let n = s.iter().position(|&c| c == 0).ok_or("a name without its end")?;
    Ok(s[..n].iter().map(|&c| c as char).collect())   // Latin-1, as the installers of the time wrote names
}
/// A relative path from an installer's name for it: `\` becomes `/`; refused if it would leave its folder
fn rel_path(name: &str) -> R<String> {
    let p = name.replace('\\', "/");
    let p = p.trim_matches('/');
    if p.split('/').any(|s| s == ".." || s == "." || s.is_empty() || s.contains(':')) { return Err(format!("{name}: a path that leaves its folder")); }
    Ok(p.to_string())
}

/// The setup stub's size: the end of its last section; what follows is the installer's data
fn pe_end(b: &[u8]) -> R<usize> {
    if b.get(..2) != Some(b"MZ") { return Err("not a Windows program".into()); }
    let pe = u32at(b, 0x3c)? as usize;
    if b.get(pe..pe + 4) != Some(b"PE\0\0") { return Err("not a Windows program".into()); }
    let (n, opt) = (u16at(b, pe + 6)? as usize, u16at(b, pe + 20)? as usize);
    let mut end = 0;
    for i in 0..n { let s = pe + 24 + opt + 40 * i; end = end.max(u32at(b, s + 20)? as usize + u32at(b, s + 16)? as usize); }
    Ok(end)
}

/// A Wise installer's files under %MAINDIR% (the folder it installs to), by their path below it. Every stream is
/// inflated and checked against the CRC-32 after it; the script's file records (a size and a CRC-32 before each
/// name) say which stream is which file.
pub fn wise(exe: &[u8]) -> R<Vec<(String, Vec<u8>)>> {
    let start = pe_end(exe)?;
    let crc_after = |out: &[u8], at: usize| -> Option<usize> { let c = crc32(out); (0..8).find(|k| u32at(exe, at + k).ok() == Some(c)) };
    // the first stream: the header before it has no fixed size in the versions seen, so the first offset where a
    // stream with its CRC-32 after it starts is taken
    let first = (start..(start + 0x10000).min(exe.len())).find(|&p| matches!(inflate(&exe[p..], 1 << 24), Some((out, n)) if out.len() > 0 && crc_after(&out, p + n).is_some()))
        .ok_or("a Wise installer's first stream was not found (not a Wise installer?)")?;
    let mut streams: Vec<Vec<u8>> = Vec::new();
    let mut p = first;
    while p + 4 < exe.len() {
        let Some((out, n)) = inflate(&exe[p..], 1 << 31) else { break };
        let Some(k) = crc_after(&out, p + n) else { return Err(format!("Wise: stream {} at {p:#x}: its CRC-32 does not match", streams.len())); };
        p += n + k + 4;
        streams.push(out);
    }
    if exe.len() - p > 16 { return Err(format!("Wise: {} bytes after the last stream ({} streams read)", exe.len() - p, streams.len())); }
    let mut by_sum: BTreeMap<(usize, u32), usize> = BTreeMap::new();
    for (i, s) in streams.iter().enumerate() { by_sum.entry((s.len(), crc32(s))).or_insert(i); }
    // file records: "%MAINDIR%\name\0", the CRC-32 4 bytes before the name, the size 28 bytes before it
    let mut files: BTreeMap<String, (String, usize)> = BTreeMap::new();
    let key = b"%MAINDIR%\\";
    for s in &streams {
        let mut i = 0;
        while let Some(f) = s[i..].windows(key.len()).position(|w| w == key) {
            let at = i + f; i = at + key.len();
            if at < 28 { continue; }
            let (size, crc) = (u32at(s, at - 28)? as usize, u32at(s, at - 4)?);
            let Some(&ix) = by_sum.get(&(size, crc)) else { continue };
            let name = cstr(s, at + key.len())?;
            if name.is_empty() || name.contains('*') { continue; }
            let rel = rel_path(&name)?;
            files.entry(rel.to_ascii_lowercase()).or_insert((rel, ix));
        }
    }
    if files.is_empty() { return Err(format!("Wise: {} streams, but no script names a file in %MAINDIR%", streams.len())); }
    Ok(files.into_values().map(|(rel, ix)| (rel, streams[ix].clone())).collect())
}

/// The files an InstallShield setup program carries (its "Setup Player", one `setup.exe` with the Disk1 folder after
/// its image: read so far, one of version 11), by their path as the program has them (`Disk1/data1.hdr`): where each
/// is in `exe`. After the image's last section, each file is four strings, each ended by a zero byte (its name, its path,
/// its version, its size in decimal), then its bytes, stored; the last ends where the program ends.
pub fn installshield_setup(exe: &[u8]) -> R<Vec<(String, std::ops::Range<usize>)>> {
    let mut p = pe_end(exe)?;
    let mut out = Vec::new();
    let field = |p: &mut usize, n: usize, what: &str| -> R<String> {
        let s = cstr(exe, *p).map_err(|e| format!("InstallShield setup: file {n} at {p:#x}: its {what}: {e}"))?;
        if s.is_empty() || s.len() > 260 { return Err(format!("InstallShield setup: file {n} at {p:#x}: no {what} (not an InstallShield setup program?)")); }
        *p += s.len() + 1; Ok(s)
    };
    while p < exe.len() {
        let at = p;
        let n = out.len();
        let (_name, path, _version, size) = (field(&mut p, n, "name")?, field(&mut p, n, "path")?, field(&mut p, n, "version")?, field(&mut p, n, "size")?);
        let size: usize = size.parse().map_err(|_| format!("InstallShield setup: file {} at {at:#x}: its size is \"{size}\" (not an InstallShield setup program?)", out.len()))?;
        // (checked: a size near 2^64 would lead back to a record already read)
        let end = p.checked_add(size).filter(|&e| e <= exe.len()).ok_or_else(|| format!("InstallShield setup: {path}: {size} bytes, past the end of the program"))?;
        out.push((rel_path(&path)?, p..end));
        p = end;
    }
    if out.is_empty() { return Err("InstallShield setup: no files after the program's image".into()); }
    Ok(out)
}

/// One file of an InstallShield cabinet set: its folder (relative, as the file table has it), and the file group it
/// belongs to
pub struct IsFile { pub name: String, pub dir: String, pub group: String }

/// The files of an InstallShield cabinet set whose header says 5 to 9 (one layout from 6 on, as unshield reads them;
/// InstallShield 11 writes 9): `hdr` is data1.hdr, `volume(n)` gives data<n>.cab. A file the table marks as neither
/// compressed nor in a cabinet is one the setup copies from beside itself: `loose(name, size)` gives it. `place` says
/// where each file is written (None: it is not read), and a file is written chunk by chunk as it is inflated: a pack
/// is most of an installer of hundreds of MB.
pub fn installshield<'a>(hdr: &[u8], volume: &dyn Fn(u16) -> R<&'a [u8]>, loose: &dyn Fn(&str, usize) -> R<&'a [u8]>, place: &mut dyn FnMut(&IsFile) -> R<Option<std::fs::File>>) -> R<()> {
    if u32at(hdr, 0)? != 0x2863_5349 { return Err("data1.hdr: not an InstallShield header (no ISc( signature)".into()); }
    let ver = u32at(hdr, 4)?;
    let major = if ver >> 24 == 1 { (ver >> 12) & 0xf } else { (ver & 0xffff) / 100 };
    if !(5..=9).contains(&major) { return Err(format!("data1.hdr: InstallShield header version {major} ({ver:#x}); 5 to 9 are read")); }
    let c = u32at(hdr, 12)? as usize;   // the cabinet descriptor
    let ft = c + u32at(hdr, c + 0x0c)? as usize;   // the file table
    let dirs = u32at(hdr, c + 0x1c)? as usize;
    let (count, ft2) = (u32at(hdr, c + 0x28)? as usize, u32at(hdr, c + 0x2c)? as usize);
    let dir_names: Vec<String> = (0..dirs).map(|i| cstr(hdr, ft + u32at(hdr, ft + 4 * i)? as usize)).collect::<R<_>>()?;
    // file groups, from the descriptor's table of 71 lists: a name and the first and last file of each
    let mut groups: Vec<(usize, usize, String)> = Vec::new();
    let mut seen = std::collections::BTreeSet::new();
    for k in 0..71 {
        let mut off = u32at(hdr, c + 0x3e + 4 * k)? as usize;
        while off != 0 && seen.insert(off) {
            let (desc, next) = (u32at(hdr, c + off + 4)? as usize, u32at(hdr, c + off + 8)? as usize);
            let g = c + desc;
            let name = cstr(hdr, c + u32at(hdr, g)? as usize)?;
            let q = g + 4 + if major <= 5 { 0x48 } else { 0x12 };
            groups.push((u32at(hdr, q)? as usize, u32at(hdr, q + 4)? as usize, name));
            off = next;
        }
    }
    for i in 0..count {
        let o = ft + ft2 + i * 0x57;
        let flags = u16at(hdr, o)?;
        let (size, csize, at) = (u64at(hdr, o + 2)? as usize, u64at(hdr, o + 0x0a)? as usize, u64at(hdr, o + 0x12)? as usize);
        let name_off = u32at(hdr, o + 0x3a)? as usize;
        let di = u16at(hdr, o + 0x3e)? as usize;
        let vol = u16at(hdr, o + 0x55)?;
        if flags & 8 != 0 || name_off == 0 { continue; }   // not a file (a folder's entry, or marked invalid)
        let name = cstr(hdr, ft + name_off)?;
        if name.is_empty() { continue; }
        let group = groups.iter().find(|(a, b, _)| (*a..=*b).contains(&i)).map(|g| g.2.clone()).unwrap_or_default();
        let dir = if di < dir_names.len() { dir_names[di].clone() } else { String::new() };
        let f = IsFile { name, dir, group };
        let Some(mut to) = place(&f)? else { continue };
        let name = &f.name;
        if flags & 1 != 0 { return Err(format!("{name}: split across cabinets, which is not read yet")); }
        if flags & 2 != 0 { return Err(format!("{name}: obfuscated, which is not read yet")); }
        let mut written = 0;
        let mut write = |b: &[u8]| -> R<()> { written += b.len(); std::io::Write::write_all(&mut to, b).map_err(|e| format!("{name}: {e}")) };
        // (a file from beside the setup: its size there, which is not always the table's)
        if flags & 4 == 0 && at == 0 { write(loose(name, size)?)?; continue; }
        let raw = volume(vol)?.get(at..at.saturating_add(csize)).ok_or(format!("{name}: beyond the end of data{vol}.cab"))?;
        if flags & 4 == 0 { write(raw)?; } else {
            let mut p = 0;
            while p < raw.len() {
                let n = u16at(raw, p)? as usize; p += 2;
                let chunk = raw.get(p..p + n).ok_or(format!("{name}: a chunk cut short"))?;
                let (b, _) = inflate(chunk, 1 << 20).ok_or(format!("{name}: a chunk that does not inflate"))?;
                write(&b)?; p += n;
            }
        }
        if written != size { return Err(format!("{name}: {written} bytes, the file table says {size}")); }
    }
    Ok(())
}

#[cfg(test)]
pub(crate) mod tests {
    use super::*;
    #[test]
    fn crc32_check_value() { assert_eq!(crc32(b"123456789"), 0xCBF4_3926); }
    #[test]
    fn inflate_reports_what_it_took() {
        let packed = miniz_oxide::deflate::compress_to_vec(b"hello hello hello", 6);
        let mut input = packed.clone(); input.extend_from_slice(b"TAIL");
        let (out, n) = inflate(&input, 1 << 20).unwrap();
        assert_eq!(out, b"hello hello hello"); assert_eq!(n, packed.len());
    }
    #[test]
    fn paths_stay_inside() { assert!(rel_path("..\\x").is_err()); assert_eq!(rel_path("redist\\directx8\\a.cab").unwrap(), "redist/directx8/a.cab"); }
    /// a setup program of two files: a PE image of one section, then each file's four strings and its bytes
    pub(crate) fn setup_program(files: &[(&str, &[u8])]) -> Vec<u8> {
        let mut b = vec![0u8; 0x200];
        b[..2].copy_from_slice(b"MZ"); b[0x3c] = 0x40; b[0x40..0x44].copy_from_slice(b"PE\0\0");
        b[0x46] = 1; b[0x54] = 0;   // one section, no optional header
        let s = 0x40 + 24; b[s + 16..s + 20].copy_from_slice(&0x100u32.to_le_bytes()); b[s + 20..s + 24].copy_from_slice(&0x100u32.to_le_bytes());
        for (name, data) in files {
            for f in [name.to_string(), format!("Disk1\\{name}"), "0.0.0.0".into(), data.len().to_string()] { b.extend_from_slice(f.as_bytes()); b.push(0); }
            b.extend_from_slice(data);
        }
        b
    }
    /// data1.hdr and data1.cab of InstallShield 11's layout: (file group, name, bytes), each file a group of its own
    pub(crate) fn cabinet_set(files: &[(&str, &str, &[u8])]) -> (Vec<u8>, Vec<u8>) {
        const D: usize = 0x57;   // a file's record
        fn put(b: &mut [u8], at: usize, v: usize, n: usize) { b[at..at + n].copy_from_slice(&(v as u64).to_le_bytes()[..n]); }
        fn text(b: &mut Vec<u8>, s: &str) -> usize { let at = b.len(); b.extend_from_slice(s.as_bytes()); b.push(0); at }
        // the descriptor with its 71 lists of groups; the file table: one folder's name, then the records; the cabinet
        let (mut c, mut t, mut cab) = (vec![0u8; 0x3e + 4 * 71], vec![0u8; 4 + D * files.len()], vec![0u8; 0x40]);
        let root = text(&mut t, ""); put(&mut t, 0, root, 4);
        for (i, (group, name, data)) in files.iter().enumerate() {
            let node = c.len(); c.resize(node + 12 + 0x1e, 0);
            let (g, n) = (node + 12, text(&mut c, group));
            for (at, v) in [(0x3e + 4 * i, node), (node + 4, g), (g, n), (g + 0x16, i), (g + 0x1a, i)] { put(&mut c, at, v, 4); }
            let at = cab.len();
            for part in data.chunks(0x8000) { let z = miniz_oxide::deflate::compress_to_vec(part, 6); cab.extend((z.len() as u16).to_le_bytes()); cab.extend(z); }
            let (o, n) = (4 + D * i, text(&mut t, name));
            for (f, v, w) in [(0, 4, 2), (2, data.len(), 8), (0x0a, cab.len() - at, 8), (0x12, at, 8), (0x3a, n, 4), (0x55, 1, 2)] { put(&mut t, o + f, v, w); }
        }
        let ft = c.len();
        for (at, v) in [(0x0c, ft), (0x1c, 1), (0x28, files.len()), (0x2c, 4)] { put(&mut c, at, v, 4); }
        let mut hdr = b"ISc(".to_vec(); hdr.extend(0x0100_9500u32.to_le_bytes()); hdr.extend([0, 0, 0, 0, 0x20, 0, 0, 0]); hdr.resize(0x20, 0);
        hdr.extend(c); hdr.extend(t);
        (hdr, cab)
    }
    #[test]
    fn installshield_setup_files() {
        let exe = setup_program(&[("data1.hdr", b"ISc(header"), ("setup.ini", b"[Startup]\r\n")]);
        let f = installshield_setup(&exe).unwrap();
        assert_eq!(f.iter().map(|(p, r)| (p.as_str(), &exe[r.clone()])).collect::<Vec<_>>(), [("Disk1/data1.hdr", &b"ISc(header"[..]), ("Disk1/setup.ini", &b"[Startup]\r\n"[..])]);
        let mut cut = exe.clone(); cut.truncate(exe.len() - 1);
        assert!(installshield_setup(&cut).is_err());
        let mut odd = setup_program(&[]); odd.extend_from_slice(b"x\0y\0z\0ten\0");
        assert!(installshield_setup(&odd).is_err());
        // a size that leads back to its own record (2^64 less the record's 33 bytes), and a path out of the folder
        let mut back = setup_program(&[]); back.extend_from_slice(b"a\0Disk1\\a\0v\018446744073709551583\0");
        assert!(installshield_setup(&back).unwrap_err().contains("past the end"));
        let mut out = setup_program(&[]); out.extend_from_slice(b"a\0Disk1\\..\\..\\a\0v\00\0");
        assert!(installshield_setup(&out).unwrap_err().contains("leaves its folder"));
    }
}

// ---- Inno Setup and cabinets: read by maintained crates (inno, cab), so that no extractor is left to the person ----
/// The crates' versions, as Cargo.lock has them (the config's build.tools)
pub const INNO: &str = "0.7.6";
pub const CAB: &str = "0.6.0";

/// An Inno Setup path as innoextract 1.9 writes it (its setup/filename.cpp): each `{constant}` becomes the
/// constant's name (`{app}` -> `app`), `{{` is `{`, the characters a Windows name may not have become `$`, and the
/// path is made relative (empty and `.` parts dropped, `..` goes back up but never above the top)
pub fn inno_path(p: &str) -> String {
    fn unsafe_char(c: char) -> bool { (c as u32) < 32 || "<>:\"|?*".contains(c) }
    fn expand(chars: &[char], at: &mut usize, close: bool) -> String {
        let mut out = String::new();
        while *at < chars.len() {
            let c = chars[*at]; *at += 1;
            match c {
                '}' if close => return out,
                '}' => out.push('}'),
                '{' if chars.get(*at) == Some(&'{') => { *at += 1; out.push('{'); }
                '{' => { let inner = expand(chars, at, true); out.extend(inner.chars().map(|c| if unsafe_char(c) { '$' } else { c })); }
                c => out.push(if unsafe_char(c) { '$' } else { c }),
            }
        }
        out
    }
    let chars: Vec<char> = p.chars().collect();
    let mut at = 0;
    let expanded = expand(&chars, &mut at, false);
    let mut parts: Vec<&str> = Vec::new();
    for s in expanded.split(['\\', '/']) {
        match s { "" | "." => {} ".." => { parts.pop(); } s => parts.push(s) }
    }
    parts.join("/")
}

/// The language of a GOG Galaxy installer's files that differ by language, when the recipe does not say one
pub const LANGUAGE: &str = "en-US";

/// extract = "innosetup": the installer's files and folders into `to`, as innoextract 1.9 gives them with
/// `--extract` (its cli/extract.cpp): every file with data in the installer, all languages and components, its
/// temporary files (deleteafterinstall) left out, and the folders of its [Dirs] made, empty or not. Two files for one
/// path (without regard to case) with different bytes are refused: innoextract chooses between them by their
/// versions and times, which is not done here. A GOG Galaxy installer's files are rejoined from their parts (galaxy
/// below), those of one `language`. Each file is streamed to disk, never held whole.
///
/// Its data is in the installer, or in .bin slices beside it. `beside` names those (the recipe's names, and where they
/// were found): the installer and they are then read through links in a folder of their own, under the recipe's
/// names (`name` the installer's), so that it finds them as its own wherever they are (the store keeps them by sha256)
pub fn innosetup(src: &std::path::Path, name: &str, beside: &[(String, std::path::PathBuf)], to: &std::path::Path, language: &str) -> R<usize> {
    if beside.is_empty() { return innosetup_from(src, to, language); }
    let mut at = to.as_os_str().to_owned(); at.push(".stage");
    let stage = std::path::PathBuf::from(at);
    let r = (|| {
        let io = |e: std::io::Error, p: &std::path::Path| format!("{}: {e}", p.display());
        let _ = std::fs::remove_dir_all(&stage);
        std::fs::create_dir_all(&stage).map_err(|e| io(e, &stage))?;
        let link = |from: &std::path::Path, n: &str| -> R<()> {
            let abs = from.canonicalize().map_err(|e| io(e, from))?;
            crate::build::symlink(&abs.to_string_lossy(), &stage.join(n)).map_err(|e| format!("{}: a link to {} (the files beside an installer are read through links): {e}", stage.join(n).display(), abs.display()))
        };
        let exe = std::path::Path::new(name).file_name().map(|n| n.to_string_lossy().into_owned()).unwrap_or_else(|| name.to_string());
        link(src, &exe)?;
        for (n, p) in beside { link(p, n)?; }
        innosetup_from(&stage.join(&exe), to, language)
    })();
    let _ = std::fs::remove_dir_all(&stage);
    r
}

/// What one file entry of the installer gives: a file of its own at this path, or a part of a Galaxy file
enum Use { File(String), Part { file: usize, part: usize } }

fn innosetup_from(src: &std::path::Path, to: &std::path::Path, language: &str) -> R<usize> {
    let mut setup = inno::Inno::open(src).map_err(|e| format!("not an Inno Setup installer that can be read: {e}"))?;
    // [Dirs]: made even when empty (DirectoryFlags::DELETE_AFTER_INSTALL is 1 << 1)
    let mut dirs: Vec<String> = setup.directories().iter().filter(|d| d.flags().bits() & 2 == 0).filter_map(|d| d.name().map(inno_path)).filter(|p| !p.is_empty()).collect();
    dirs.sort();
    // a GOG Galaxy installer, told as innoextract tells one (its publisher, or one of its links): its files rejoined
    let h = setup.header();
    let has = |v: Option<&str>, w: &str| v.is_some_and(|v| v.contains(w));
    let gog = has(h.app_publisher(), "GOG.com") || [h.app_publisher_url(), h.app_support_url(), h.app_updates_url()].into_iter().any(|u| has(u, "www.gog.com"));
    let locations = setup.file_locations();
    let entries = setup.file_entries();
    let galaxy = if !gog { Vec::new() } else {
        let cond = |e: &inno::entry::File, f: fn(&inno::entry::Condition) -> Option<&str>| e.condition().and_then(f).unwrap_or("").to_string();
        let list: Vec<(String, String, String, Option<u64>)> = entries.iter().map(|e| (cond(e, inno::entry::Condition::before_install), cond(e, inno::entry::Condition::after_install), cond(e, inno::entry::Condition::check),
            locations.get(e.location() as usize).map(|l| l.file().size()))).collect();
        galaxy_files(&list.iter().map(|(b, a, c, p)| GalaxyEntry { before: b, after: a, check: c, packed: *p }).collect::<Vec<_>>())?
    };
    let mut plan: BTreeMap<usize, Use> = BTreeMap::new();
    let parts: std::collections::BTreeSet<usize> = galaxy.iter().flat_map(|f| f.parts.iter().map(|p| p.entry)).collect();
    let chosen = galaxy_chosen(&galaxy, language)?;
    for &k in &chosen { for (n, p) in galaxy[k].parts.iter().enumerate() { plan.insert(p.entry, Use::Part { file: k, part: n }); } }
    let paths: Vec<String> = galaxy.iter().map(|f| galaxy_path(&f.path)).collect::<R<_>>()?;
    for (i, e) in entries.iter().enumerate() {
        // FileFlags::DELETE_AFTER_INSTALL is 1 << 3; an entry with no data (an external file) is not extracted
        if parts.contains(&i) || e.flags().bits() & (1 << 3) != 0 || locations.get(e.location() as usize).is_none() { continue; }
        if let Some(p) = e.destination().map(inno_path).filter(|p| !p.is_empty()) { plan.insert(i, Use::File(p)); }
    }
    let mut out = Out { to: to.to_path_buf(), written: BTreeMap::new(), n: 0 };
    let mut joining: Option<(OutFile, md5::Md5, u64)> = None;
    let mut st = setup.streaming_files(|e| plan.contains_key(&e.index()));
    while let Some(x) = st.next() {
        let (e, mut rd) = x.map_err(|e| format!("a file of the installer: {e}"))?;
        match &plan[&e.index()] {
            Use::File(path) => {
                let mut f = out.create(path)?;
                std::io::copy(&mut rd, &mut f.w).map_err(|e| format!("{path}: {e}"))?;
                out.finish(f)?;
            }
            &Use::Part { file, part } => {
                let g = &galaxy[file];
                let what = format!("{} (GOG Galaxy part {} of {})", g.path, part + 1, g.parts.len());
                if part == 0 { if let Some((f, ..)) = &joining { return Err(format!("{}: not whole when {what} starts", f.path)); } joining = Some((out.create(&paths[file])?, md5::Md5::default(), 0)); }
                let Some((f, sum, size)) = joining.as_mut().filter(|(f, ..)| f.path == paths[file]) else { return Err(format!("{what}: its earlier parts were not read")) };
                *size += join_part(&mut rd, &mut f.w, sum, &g.parts[part], &what)?;
                if part + 1 == g.parts.len() {
                    let (f, sum, size) = joining.take().unwrap();
                    if let Err(e) = galaxy_whole(g, sum, size) { let _ = std::fs::remove_file(&f.at); return Err(e); }
                    out.finish(f)?;
                }
            }
        }
    }
    drop(st);
    if let Some((f, ..)) = joining { return Err(format!("{}: its last parts are not in the installer", f.path)); }
    if !galaxy.is_empty() {
        let deps = chosen.iter().filter(|&&k| galaxy[k].dependency).count();
        crate::build::say(&format!("innosetup: a GOG Galaxy installer: {} files ({deps} of them its dependencies) rejoined from {} parts, each file checked by its MD5; language {language}", chosen.len(), chosen.iter().map(|&k| galaxy[k].parts.len()).sum::<usize>()));
    }
    let io = |e: std::io::Error, p: &std::path::Path| format!("{}: {e}", p.display());
    for d in &dirs { let p = to.join(d); std::fs::create_dir_all(&p).map_err(|e| io(e, &p))?; }
    Ok(out.n)
}
fn hex(b: &[u8]) -> String { b.iter().map(|x| format!("{x:02x}")).collect() }

/// Where an Inno Setup installer's files are written, each at its path below `to`. Two files whose paths differ only
/// in case: the second is written beside the first, then compared with it; with the same bytes the later one's name is
/// kept, as innoextract keeps it; with others it is refused. Folders whose names differ only in case stay two folders,
/// as on Linux (and in the page's memory), where names are told apart by case; on macOS they would be one
/// (docs/folded.md#bp1-pisco-in-phases)
struct Out { to: std::path::PathBuf, written: BTreeMap<String, String>, n: usize }
/// A file being written: its path, and where it is written (its place, or beside the file already there)
struct OutFile { path: String, at: std::path::PathBuf, w: std::io::BufWriter<std::fs::File> }
impl Out {
    fn create(&self, path: &str) -> R<OutFile> {
        let io = |e: std::io::Error, p: &std::path::Path| format!("{}: {e}", p.display());
        let dst = self.to.join(path);
        if let Some(p) = dst.parent() { std::fs::create_dir_all(p).map_err(|e| io(e, p))?; }
        let at = if self.written.contains_key(&path.to_lowercase()) { self.to.join(format!(".second-{}", self.n)) } else { dst };
        let f = std::fs::File::create(&at).map_err(|e| io(e, &at))?;
        Ok(OutFile { path: path.to_string(), at, w: std::io::BufWriter::with_capacity(1 << 20, f) })
    }
    fn finish(&mut self, f: OutFile) -> R<()> {
        let io = |e: std::io::Error, p: &std::path::Path| format!("{}: {e}", p.display());
        let OutFile { path, at, w } = f;
        w.into_inner().map_err(|e| io(e.into_error(), &at))?;
        let key = path.to_lowercase();
        if let Some(old) = self.written.get(&key) {
            let first = self.to.join(old);
            if !same_bytes(&first, &at)? { let _ = std::fs::remove_file(&at); return Err(format!("two of its files go to {path} ({old}), with different bytes: which one innoextract would keep is not decided here")); }
            // the same bytes: the later one's name is kept, as innoextract keeps it
            std::fs::remove_file(&first).map_err(|e| io(e, &first))?;
            let dst = self.to.join(&path);
            std::fs::rename(&at, &dst).map_err(|e| io(e, &dst))?;
        }
        self.written.insert(key, path);
        self.n += 1;
        Ok(())
    }
}
/// Whether two files hold the same bytes
fn same_bytes(a: &std::path::Path, b: &std::path::Path) -> R<bool> {
    use std::io::Read;
    let io = |e: std::io::Error, p: &std::path::Path| format!("{}: {e}", p.display());
    let (fa, fb) = (std::fs::File::open(a).map_err(|e| io(e, a))?, std::fs::File::open(b).map_err(|e| io(e, b))?);
    if fa.metadata().map_err(|e| io(e, a))?.len() != fb.metadata().map_err(|e| io(e, b))?.len() { return Ok(false); }
    let (mut ra, mut rb) = (std::io::BufReader::with_capacity(1 << 20, fa), std::io::BufReader::with_capacity(1 << 20, fb));
    let (mut x, mut y) = (vec![0u8; 1 << 16], vec![0u8; 1 << 16]);
    loop {
        let n = ra.read(&mut x).map_err(|e| io(e, a))?;
        if n == 0 { return Ok(true); }
        rb.read_exact(&mut y[..n]).map_err(|e| io(e, b))?;
        if x[..n] != y[..n] { return Ok(false); }
    }
}

// ---- GOG Galaxy installers: each file in parts, each part deflated on its own ----
// GOG's installers of the Galaxy kind (innoextract reads them since 1.7: its cli/goggalaxy.cpp, which this follows) keep each file of
// the game as parts (most of 10 MiB), each a zlib stream, each a file entry of its own whose destination is
// {tmp}\xx\yy\<its MD5>. The installer's Pascal code rejoins them, told by the entries' own calls of it:
//   BeforeInstall  before_install('<MD5 of the file>', '<its path below {app}>', <parts>)   (on the first part)
//   AfterInstall   after_install('<MD5 of the part>', <bytes in the installer>, <bytes inflated>)   (on every part)
//   Check          check_if_install('<languages, each ended by #>', '<32#64#>', '<OS>')
// and the same with _dependency for the installer's dependencies (its __redist folder), whose Check is
// check_if_install_dependency('<id>', False). The parts of one file are consecutive entries.

/// The arguments of a call of `name` in an installer's Pascal code, read as innoextract reads Galaxy's (its
/// parse_function_call): `name(arg, 'text', ...)`, a quote in text doubled, an optional `;` after it. None when the
/// code is not a call of `name`; an error when it is one that cannot be read
pub fn galaxy_call(code: &str, name: &str) -> R<Option<Vec<String>>> {
    let ws = |c: char| matches!(c, ' ' | '\t' | '\r' | '\n');
    let sep = |c: char| ws(c) || matches!(c, '(' | ')' | ',' | '\'');
    let c = code.trim_start_matches(ws);
    let Some(end) = c.find(sep) else { return Ok(None) };
    let rest = c[end..].trim_start_matches(ws);
    if &c[..end] != name || !rest.starts_with('(') { return Ok(None); }
    let bad = || format!("{code}: a call of {name} that cannot be read");
    let chars: Vec<char> = rest[1..].chars().collect();
    let (mut p, mut args) = (0usize, Vec::new());
    let skip = |p: &mut usize| while *p < chars.len() && ws(chars[*p]) { *p += 1; };
    loop {
        skip(&mut p);
        let Some(&c0) = chars.get(p) else { return Err(bad()) };
        let mut arg = String::new();
        if c0 == '\'' {
            p += 1;
            loop {
                let Some(&c) = chars.get(p) else { return Err(bad()) };
                p += 1;
                if c != '\'' { arg.push(c); continue; }
                if chars.get(p) == Some(&'\'') { arg.push('\''); p += 1; } else { break; }
            }
        } else {
            while p < chars.len() && !sep(chars[p]) { arg.push(chars[p]); p += 1; }
            if p == chars.len() { return Err(bad()); }
        }
        args.push(arg);
        skip(&mut p);
        match chars.get(p) { Some(')') => break, Some(',') => p += 1, _ => return Err(bad()) }
    }
    let tail: String = chars[p + 1..].iter().collect();
    let tail = tail.trim_matches(ws);
    if !(tail.is_empty() || tail == ";") { return Err(bad()); }
    Ok(Some(args))
}
/// One file entry as galaxy_files reads it: its BeforeInstall, AfterInstall and Check, and how many bytes of the
/// installer its data takes (None: it has none)
pub struct GalaxyEntry<'a> { pub before: &'a str, pub after: &'a str, pub check: &'a str, pub packed: Option<u64> }
/// A part: its file entry, its bytes in the installer (a zlib stream) and inflated
#[derive(Debug)]
pub struct GalaxyPart { pub entry: usize, pub packed: u64, pub size: u64 }
/// A Galaxy file: its path below {app} (as the installer writes it), its MD5, its parts in order, the languages its
/// Check names (`!` before one: all but it), and whether it is one of the installer's dependencies
#[derive(Debug)]
pub struct GalaxyFile { pub path: String, pub md5: [u8; 16], pub parts: Vec<GalaxyPart>, pub languages: Vec<String>, pub dependency: bool }
/// The Galaxy files of an installer's file entries (none: not a Galaxy installer). A file whose parts are not all
/// there, in order, or whose sizes are not the installer's, is an error: such an installer is not read
pub fn galaxy_files(entries: &[GalaxyEntry]) -> R<Vec<GalaxyFile>> {
    let mut files: Vec<GalaxyFile> = Vec::new();
    let mut left = 0usize;
    let short = |f: &GalaxyFile, left: usize| format!("{}: {} of its {} GOG Galaxy parts are in the installer", f.path, f.parts.len(), f.parts.len() + left);
    for (i, e) in entries.iter().enumerate() {
        let start = match galaxy_call(e.before, "before_install")? { Some(a) => Some((a, false)), None => galaxy_call(e.before, "before_install_dependency")?.map(|a| (a, true)) };
        let part = match galaxy_call(e.after, "after_install")? { Some(a) => Some(a), None => galaxy_call(e.after, "after_install_dependency")? };
        let starts = start.is_some();
        if let Some((a, dependency)) = start {
            if left != 0 { return Err(short(files.last().unwrap(), left)); }
            let [md5, path, count, ..] = a.as_slice() else { return Err(format!("file entry {i}: {}: the file's MD5, its path and its count of parts expected", e.before)) };
            let md5 = md5_of(md5).ok_or(format!("{path}: MD5 \"{md5}\": 32 hex digits expected"))?;
            let n: usize = count.trim().parse().ok().filter(|n| *n >= 1).ok_or(format!("{path}: \"{count}\" parts"))?;
            let languages = match galaxy_call(e.check, "check_if_install")? {
                Some(c) => c.first().map(|l| l.split('#').map(|x| x.trim().to_string()).filter(|x| !x.is_empty() && x != "!").collect()).unwrap_or_default(),
                None => Vec::new(),
            };
            files.push(GalaxyFile { path: path.clone(), md5, parts: Vec::new(), languages, dependency });
            left = n;
        }
        match part {
            Some(a) => {
                let Some(f) = files.last_mut().filter(|_| left > 0) else { return Err(format!("file entry {i}: a GOG Galaxy part ({}) of no file", e.after)) };
                let n = f.parts.len() + 1;
                let num = |x: Option<&String>| x.and_then(|x| x.trim().parse::<u64>().ok());
                let (Some(packed), Some(size)) = (num(a.get(1)), num(a.get(2))) else { return Err(format!("{}: part {n}: {}: its sizes expected", f.path, e.after)) };
                match e.packed {
                    None => return Err(format!("{}: part {n} has no data in the installer", f.path)),
                    Some(p) if p != packed => return Err(format!("{}: part {n} is {p} bytes in the installer, its after_install says {packed}", f.path)),
                    _ => {}
                }
                f.parts.push(GalaxyPart { entry: i, packed, size });
                left -= 1;
            }
            None if starts => return Err(format!("{}: its first part has no after_install", files.last().unwrap().path)),
            None if left != 0 => return Err(short(files.last().unwrap(), left)),
            None => {}
        }
    }
    if left != 0 { return Err(short(files.last().unwrap(), left)); }
    Ok(files)
}
fn md5_of(s: &str) -> Option<[u8; 16]> {
    if s.len() != 32 || !s.is_ascii() { return None; }
    let mut m = [0u8; 16];
    for (k, b) in m.iter_mut().enumerate() { *b = u8::from_str_radix(&s[2 * k..2 * k + 2], 16).ok()?; }
    Some(m)
}
/// Which Galaxy files are placed for `language`, by their index: a file whose Check names languages is placed when
/// `language` is one of them (and not one named with `!`); the others always. An error when the installer's files name
/// languages and `language` is none of them
pub fn galaxy_chosen(files: &[GalaxyFile], language: &str) -> R<Vec<usize>> {
    let all: std::collections::BTreeSet<&str> = files.iter().flat_map(|f| f.languages.iter().map(|l| l.trim_start_matches('!'))).collect();
    if !all.is_empty() && !all.contains(language) {
        return Err(format!("language = \"{language}\": the installer's languages are {}: say one in the innosetup step (language = \"...\")", all.into_iter().collect::<Vec<_>>().join(", ")));
    }
    Ok((0..files.len()).filter(|&k| {
        let l = &files[k].languages;
        let (not, yes): (Vec<&String>, Vec<&String>) = l.iter().partition(|x| x.starts_with('!'));
        (yes.is_empty() || yes.iter().any(|x| *x == language)) && !not.iter().any(|x| &x[1..] == language)
    }).collect())
}
/// Where a Galaxy file goes in the extraction: `app/` and its path (`\` or `/` between names), which must stay inside
/// it (no `..`, no drive, not from the root). innoextract writes it at the top of its output, without `app/`: the
/// installer installs it below {app}, and so does pisco. Characters a Windows name may not have become `$`, as
/// innoextract writes them
pub fn galaxy_path(p: &str) -> R<String> {
    let names: Vec<&str> = p.split(['\\', '/']).collect();
    if p.starts_with(['\\', '/']) || names.iter().any(|n| *n == ".." || n.contains(':')) { return Err(format!("{p}: a GOG Galaxy file whose path leaves the game's folder")); }
    let rel: Vec<String> = names.iter().filter(|n| !n.is_empty() && **n != ".").map(|n| n.chars().map(|c| if (c as u32) < 32 || "<>\"|?*".contains(c) { '$' } else { c }).collect()).collect();
    if rel.is_empty() { return Err(format!("\"{p}\": a GOG Galaxy file without a path")); }
    Ok(format!("app/{}", rel.join("/")))
}
/// A Galaxy file rejoined: its MD5 and size checked against what its entries say
fn galaxy_whole(g: &GalaxyFile, sum: md5::Md5, size: u64) -> R<()> {
    let got = md5::Digest::finalize(sum);
    if got.as_slice() != g.md5 { return Err(format!("{}: MD5 {}, its before_install says {}: not the file the installer has", g.path, hex(got.as_slice()), hex(&g.md5))); }
    let want: u64 = g.parts.iter().map(|p| p.size).sum();
    if size != want { return Err(format!("{}: {size} bytes, its parts say {want}", g.path)); }
    Ok(())
}
/// One part, inflated onto the end of `w` and into `sum`; checked against its sizes. It is read to its end, where
/// the installer's own checksum of its bytes is checked (the inno crate's reader). Returns the bytes it gave
fn join_part(r: &mut impl std::io::Read, w: &mut impl std::io::Write, sum: &mut md5::Md5, part: &GalaxyPart, what: &str) -> R<u64> {
    struct Tee<'a, W> { w: &'a mut W, sum: &'a mut md5::Md5, n: u64 }
    impl<W: std::io::Write> std::io::Write for Tee<'_, W> {
        fn write(&mut self, b: &[u8]) -> std::io::Result<usize> { let k = self.w.write(b)?; md5::Digest::update(self.sum, &b[..k]); self.n += k as u64; Ok(k) }
        fn flush(&mut self) -> std::io::Result<()> { self.w.flush() }
    }
    let mut z = flate2::bufread::ZlibDecoder::new(std::io::BufReader::with_capacity(1 << 16, r));
    let mut tee = Tee { w, sum, n: 0 };
    std::io::copy(&mut z, &mut tee).map_err(|e| format!("{what}: {e}"))?;
    let (packed, size) = (z.total_in(), tee.n);
    let rest = std::io::copy(&mut z.into_inner(), &mut std::io::sink()).map_err(|e| format!("{what}: {e}"))?;
    if packed != part.packed || rest != 0 { return Err(format!("{what}: its zlib stream is {packed} of its {} bytes", part.packed)); }
    if size != part.size { return Err(format!("{what}: {size} bytes inflated, its after_install says {}", part.size)); }
    Ok(size)
}

/// [[extract]] cab: the named files of a Microsoft cabinet (MSZIP, LZX or stored) into `to`, each found without
/// regard to case, as cabextract -F gives them; or of a WiX Burn bundle's packages (burn, below), or of those of a setup
/// program of 2010 (setup_2010). Returns how many
pub fn cab(src: &std::path::Path, files: &[String], to: &std::path::Path, pc: Option<crate::condition::Pc>) -> R<usize> {
    let io = |e: std::io::Error, p: &std::path::Path| format!("{}: {e}", p.display());
    if let Some(n) = burn(src, files, to, pc)? { return Ok(n); }
    if let Some(n) = setup_2010(src, files, to)? { return Ok(n); }
    let f = std::fs::File::open(src).map_err(|e| io(e, src))?;
    let mut c = cab::Cabinet::new(std::io::BufReader::new(f)).map_err(|e| format!("{}: not a cabinet that can be read: {e}", src.display()))?;
    let names: Vec<String> = c.folder_entries().flat_map(|f| f.file_entries().map(|e| e.name().to_string()).collect::<Vec<_>>()).collect();
    let mut n = 0;
    for want in files {
        // a name in a cabinet may have folders (\): cabextract -F matches the whole name, and writes it in them
        let Some(name) = names.iter().find(|x| x.eq_ignore_ascii_case(want) || x.replace('\\', "/").eq_ignore_ascii_case(want)) else { continue };
        let mut r = c.read_file(name).map_err(|e| format!("{}: {name}: {e}", src.display()))?;
        let mut data = Vec::new();
        std::io::Read::read_to_end(&mut r, &mut data).map_err(|e| format!("{}: {name}: {e}", src.display()))?;
        let rel = name.replace('\\', "/");
        if rel.split('/').any(|p| p.is_empty() || p == "." || p == "..") { return Err(format!("{}: {name}: a name that leaves the folder", src.display())); }
        let dst = to.join(&rel);
        if let Some(p) = dst.parent() { std::fs::create_dir_all(p).map_err(|e| io(e, p))?; }
        std::fs::write(&dst, data).map_err(|e| io(e, &dst))?;
        n += 1;
    }
    Ok(n)
}

// ---- WiX Burn bundles: an exe with cabinets after it, holding Windows Installer packages ----
// A bundle made by WiX's Burn (the Visual C++ redistributables since 2012, vcredist_x86.exe) is its engine, a PE
// whose .wixburn section says where its containers are, each a cabinet: the first (the UX container) holds the
// bundle's manifest as its file `0`; the attached ones hold its payloads, each named by the manifest's SourcePath
// (a0, a1, ...). A payload may be a Windows Installer package (.msi), whose File table names each file it installs
// (FileName: `short|long`) and its Sequence, and whose Media table says which cabinet holds that sequence (a payload
// beside the .msi, or a stream in it, `#name`); in the cabinet the file is named by its File key. Written from WiX's
// burn/engine/section.cpp (the header and where the containers start) and from the bundles as they are found.

/// A part of a file, read as a file of its own
struct Window<F> { f: F, start: u64, len: u64, pos: u64 }
impl<F: std::io::Read + std::io::Seek> std::io::Read for Window<F> {
    fn read(&mut self, buf: &mut [u8]) -> std::io::Result<usize> {
        if self.pos >= self.len { return Ok(0); }
        let n = buf.len().min((self.len - self.pos) as usize);
        self.f.seek(std::io::SeekFrom::Start(self.start + self.pos))?;
        let k = self.f.read(&mut buf[..n])?;
        self.pos += k as u64;
        Ok(k)
    }
}
impl<F> std::io::Seek for Window<F> {
    fn seek(&mut self, to: std::io::SeekFrom) -> std::io::Result<u64> {
        let p = match to { std::io::SeekFrom::Start(p) => p as i128, std::io::SeekFrom::End(d) => self.len as i128 + d as i128, std::io::SeekFrom::Current(d) => self.pos as i128 + d as i128 };
        if p < 0 { return Err(std::io::Error::new(std::io::ErrorKind::InvalidInput, "before the start")); }
        self.pos = p as u64;
        Ok(self.pos)
    }
}

/// Where a bundle's containers are in its file (offset, size), the UX container first: None when the file is not a
/// Burn bundle (a PE with a .wixburn section)
pub fn burn_containers(head: &[u8], file_len: u64) -> R<Option<Vec<(u64, u64)>>> {
    let u16_at = |o: usize| head.get(o..o + 2).map(|x| u16::from_le_bytes([x[0], x[1]]) as usize);
    let u32_at = |o: usize| head.get(o..o + 4).map(|x| u32::from_le_bytes([x[0], x[1], x[2], x[3]]) as u64);
    if !head.starts_with(b"MZ") { return Ok(None); }
    let Some(pe) = u32_at(0x3C).map(|x| x as usize) else { return Ok(None) };
    if head.get(pe..pe + 4) != Some(b"PE\0\0") { return Ok(None); }
    let (Some(sections), Some(opt)) = (u16_at(pe + 6), u16_at(pe + 20)) else { return Ok(None) };
    // the certificate table (data directory 4): where a signature added after the bundle was made starts
    let dirs = pe + 24 + match u16_at(pe + 24) { Some(0x20B) => 112, _ => 96 };
    let signed = if opt >= dirs - pe - 24 + 40 { u32_at(dirs + 32).unwrap_or(0) } else { 0 };
    let Some(wixburn) = (0..sections).map(|k| pe + 24 + opt + 40 * k).find(|&s| head.get(s..s + 8) == Some(b".wixburn")) else { return Ok(None) };
    let raw = u32_at(wixburn + 20).ok_or("a .wixburn section past the end of the file's start")? as usize;
    let bad = |why: &str| format!("a WiX Burn bundle that cannot be read: {why}");
    let h = |o: usize| u32_at(raw + o).ok_or(bad("its .wixburn section is past the end of the file's start"));
    if h(0)? != 0x00F1_4300 { return Err(bad("its .wixburn section does not start with Burn's mark")); }
    if h(4)? != 2 { return Err(bad(&format!("its .wixburn section is version {}, 2 is read", h(4)?))); }
    let (stub, original_sig, original_sig_size, format, count) = (h(24)?, h(32)?, h(36)?, h(40)?, h(44)?);
    if format != 1 { return Err(bad(&format!("its containers are of format {format}, not cabinets (1)"))); }
    if count == 0 || count > 64 { return Err(bad(&format!("{count} containers"))); }
    let sizes: Vec<u64> = (0..count as usize).map(|k| h(48 + 4 * k)).collect::<R<_>>()?;
    // the UX container right after the engine's stub; the others after the whole engine: up to its first signature,
    // or the one it has now, or (unsigned) its UX container (section.cpp)
    let engine = if original_sig != 0 { original_sig + original_sig_size } else if signed != 0 { signed } else { stub + sizes[0] };
    let mut at = vec![(stub, sizes[0])];
    let mut o = engine;
    for &s in &sizes[1..] { at.push((o, s)); o += s; }
    if at.iter().any(|&(o, s)| o + s > file_len) { return Err(bad("a container past the end of the file")); }
    Ok(Some(at))
}

/// An element's attributes in XML: each `name="value"` (or '...') of every `<tag ...>`, entities replaced
pub fn xml_elements(xml: &str, tag: &str) -> Vec<BTreeMap<String, String>> {
    let mut out = Vec::new();
    let open = format!("<{tag}");
    let mut rest = xml;
    while let Some(i) = rest.find(&open) {
        rest = &rest[i + open.len()..];
        if !rest.starts_with(|c: char| c.is_whitespace() || c == '>' || c == '/') { continue; }
        let end = rest.find('>').unwrap_or(rest.len());
        let (mut a, mut attrs) = (&rest[..end], BTreeMap::new());
        while let Some(eq) = a.find('=') {
            let name = a[..eq].trim().to_string();
            let v = a[eq + 1..].trim_start();
            let Some(q) = v.chars().next().filter(|q| *q == '"' || *q == '\'') else { break };
            let Some(close) = v[1..].find(q) else { break };
            let value = v[1..1 + close].replace("&quot;", "\"").replace("&apos;", "'").replace("&lt;", "<").replace("&gt;", ">").replace("&amp;", "&");
            attrs.insert(name, value);
            a = &v[close + 2..];
        }
        out.push(attrs);
        rest = &rest[end..];
    }
    out
}

/// A cabinet's own name for one of its files, found without regard to case
fn cab_name<F: std::io::Read + std::io::Seek>(c: &cab::Cabinet<F>, name: &str) -> Option<String> {
    c.folder_entries().flat_map(|f| f.file_entries()).find(|e| e.name().eq_ignore_ascii_case(name)).map(|e| e.name().to_string())
}

/// A file of a cabinet, by its name (without regard to case), read whole: one of more than `most` bytes is an error
fn cab_file<F: std::io::Read + std::io::Seek>(c: &mut cab::Cabinet<F>, name: &str, most: u32) -> R<Option<Vec<u8>>> {
    let Some(n) = &cab_name(c, name) else { return Ok(None) };
    if let Some(e) = c.get_file_entry(n).filter(|e| e.uncompressed_size() > most) { return Err(format!("{n}: {} bytes, more than {most}", e.uncompressed_size())); }
    let mut data = Vec::new();
    std::io::Read::read_to_end(&mut c.read_file(n).map_err(|e| format!("{n}: {e}"))?, &mut data).map_err(|e| format!("{n}: {e}"))?;
    Ok(Some(data))
}

/// [[extract]] cab of a WiX Burn bundle: the named files of its Windows Installer packages, each found by the name it
/// installs as (without regard to case), into `to` under that name. A package the bundle certainly does not install on
/// this PC is left out (condition.rs); a name two of the others install with different bytes is refused. None when
/// `src` is not a bundle
fn burn(src: &std::path::Path, files: &[String], to: &std::path::Path, pc: Option<crate::condition::Pc>) -> R<Option<usize>> {
    use std::io::Read;
    let io = |e: std::io::Error, p: &std::path::Path| format!("{}: {e}", p.display());
    let mut f = std::fs::File::open(src).map_err(|e| io(e, src))?;
    let len = f.metadata().map_err(|e| io(e, src))?.len();
    let mut head = vec![0u8; len.min(1 << 20) as usize];
    f.read_exact(&mut head).map_err(|e| io(e, src))?;
    let Some(containers) = burn_containers(&head, len)? else { return Ok(None) };
    let blocks = Blocks::of_the_program();
    let open = |k: usize| -> R<cab::Cabinet<Counted<std::io::BufReader<Window<std::fs::File>>>>> {
        let (start, len) = containers[k];
        let f = std::fs::File::try_clone(&f).map_err(|e| io(e, src))?;
        cab::Cabinet::new(Counted { b: std::io::BufReader::new(Window { f, start, len, pos: 0 }), blocks: blocks.clone() }).map_err(|e| format!("container {k} of the bundle is not a cabinet that can be read: {e}"))
    };
    let manifest = cab_file(&mut open(0)?, "0", LARGEST_MANIFEST)?.ok_or("its UX container has no manifest (0)")?;
    let manifest = String::from_utf8_lossy(&manifest);
    let index: BTreeMap<String, usize> = xml_elements(&manifest, "Container").into_iter()
        .filter_map(|c| Some((c.get("Id")?.clone(), c.get("AttachedIndex")?.parse().ok()?))).collect();
    // each payload in an attached container: its path in the bundle, its container and its name there
    let left_out = crate::condition::left_out(&manifest, pc);
    let mut out_of: BTreeMap<String, &String> = BTreeMap::new();   // (the .msi files of the packages left out, with why)
    let payloads: Vec<(String, usize, String)> = xml_elements(&manifest, "Payload").into_iter().filter_map(|p| {
        let k = *index.get(p.get("Container")?)?;
        let path = p.get("FilePath")?.replace('/', "\\");
        if let Some(c) = p.get("Id").and_then(|id| left_out.get(id)) { out_of.insert(path.clone(), c); }
        Some((path, k, p.get("SourcePath")?.clone()))
    }).collect();
    let mut cabs: BTreeMap<usize, cab::Cabinet<Counted<std::io::BufReader<Window<std::fs::File>>>>> = BTreeMap::new();
    let mut payload = |path: &str| -> R<Vec<u8>> {
        let (p, k, name) = payloads.iter().find(|(p, ..)| p.eq_ignore_ascii_case(path)).ok_or(format!("{path}: not among the bundle's payloads"))?;
        if *k >= containers.len() { return Err(format!("{p}: in container {k}, which the bundle does not have")); }
        if let std::collections::btree_map::Entry::Vacant(e) = cabs.entry(*k) { e.insert(open(*k)?); }
        cab_file(cabs.get_mut(k).unwrap(), name, LARGEST_PACKAGE)?.ok_or(format!("{p}: {name} is not in container {k}"))
    };
    packages(files, to, payloads.iter().map(|(p, ..)| p.clone()).collect(), &out_of, &mut payload).map(Some)
}

/// The most rows of a bundle's File tables that may install one of the files asked for (a package has one for each folder
/// the file goes to)
const MOST_PLACES: usize = 100;
/// The most blocks of cabinets (of 32 KiB, as they are unpacked) read to compare files of one name, in the whole bundle:
/// 4 GiB, so that a file at the end of the largest folder a cabinet can have (2 GiB) can be compared
const MOST_AGAIN: u64 = (4 << 30) >> 15;
/// The most blocks read of the setup program's own cabinets: 16 GiB. Its packages and their cabinets are taken one at a
/// time, and for each what lies before it in its folder is unpacked and gone past
const MOST_OF_THE_PROGRAM: u64 = (16 << 30) >> 15;
/// The most packages of a setup program
const MOST_PACKAGES: usize = 1000;
/// The most bytes of tables, strings and directories read in all the packages of a setup program together
const MOST_TABLES: u64 = 256 << 20;
/// The largest package, or cabinet beside one, in a setup program: it is held in memory
const LARGEST_PACKAGE: u32 = 1 << 30;
/// The largest manifest of a bundle. In memory its elements take up to 40 times its text
const LARGEST_MANIFEST: u32 = 8 << 20;

/// A count of the blocks a cabinet's reader unpacks, while `on`: the `cab` library seeks twice for each (its header, its
/// data), those it goes past to get to a file among them. `left`: the seeks left, then it is an error, `more`. (A block
/// of a malformed cabinet can have 64 KiB: it counts as one)
#[derive(Clone)]
struct Blocks { on: std::rc::Rc<std::cell::Cell<bool>>, left: std::rc::Rc<std::cell::Cell<u64>>, more: &'static str }
impl Blocks {
    fn new(most: u64, on: bool, more: &'static str) -> Blocks { Blocks { on: std::rc::Rc::new(on.into()), left: std::rc::Rc::new((2 * most).into()), more } }
    fn to_compare() -> Blocks { Blocks::new(MOST_AGAIN, false, "more than 4 GiB unpacked to compare files of one name") }
    fn of_the_program() -> Blocks { Blocks::new(MOST_OF_THE_PROGRAM, true, "more than 16 GiB unpacked to get the packages out of the setup program") }
    fn seek(&self) -> std::io::Result<()> {
        if !self.on.get() { return Ok(()); }
        self.left.set(self.left.get().checked_sub(1).ok_or_else(|| std::io::Error::other(self.more))?); Ok(())
    }
}
struct Counted<F> { b: F, blocks: Blocks }
impl<F: std::io::Read> std::io::Read for Counted<F> { fn read(&mut self, to: &mut [u8]) -> std::io::Result<usize> { self.b.read(to) } }
impl<F: std::io::Seek> std::io::Seek for Counted<F> { fn seek(&mut self, to: std::io::SeekFrom) -> std::io::Result<u64> { self.blocks.seek()?; self.b.seek(to) } }

/// Whether what is left of two readers is the same
fn same(a: &mut impl std::io::Read, b: &mut impl std::io::Read) -> std::io::Result<bool> {
    let (mut x, mut y) = (vec![0u8; 1 << 16], vec![0u8; 1 << 16]);
    let fill = |r: &mut dyn std::io::Read, to: &mut [u8]| -> std::io::Result<usize> { let mut n = 0; while n < to.len() { let k = r.read(&mut to[n..])?; if k == 0 { break; } n += k; } Ok(n) };
    loop {
        let (n, m) = (fill(a, &mut x)?, fill(b, &mut y)?);
        if x[..n] != y[..m] { return Ok(false); }
        if n < x.len() { return Ok(true); }
    }
}

/// The files asked for out of the Windows Installer packages among a bundle's files (`names`; `payload` reads one), each
/// into `to` under the name it installs as. `out_of`: the packages the bundle does not install here, with why
fn packages(files: &[String], to: &std::path::Path, names: Vec<String>, out_of: &BTreeMap<String, &String>, payload: &mut dyn FnMut(&str) -> R<Vec<u8>>) -> R<usize> {
    let io = |e: std::io::Error, p: &std::path::Path| format!("{}: {e}", p.display());
    // the files asked for, by their names in lower case: the place written to, the package. Each is written while its
    // package is read, and nothing else is kept: neither the packages nor the files' bytes
    let mut taken: BTreeMap<String, (std::path::PathBuf, String)> = BTreeMap::new();
    let blocks = Blocks::to_compare();
    // (for each: how many rows install it, and its name as the first of them writes it)
    let (mut places, mut elsewhere) = (BTreeMap::<String, (usize, String)>::new(), BTreeMap::new());
    let names: Vec<String> = names.into_iter().filter(|p| p.to_ascii_lowercase().ends_with(".msi")).collect();
    if names.len() > MOST_PACKAGES { return Err(format!("{} packages in the setup program, more than {MOST_PACKAGES}", names.len())); }
    let mut tables = 0;
    for m in names {
        let db = crate::msi::Msi::read(payload(&m)?).map_err(|e| format!("{m}: {e}"))?;
        let (ft, mt) = (db.table("File").map_err(|e| format!("{m}: {e}"))?, db.table("Media").map_err(|e| format!("{m}: {e}"))?);
        tables += db.taken();
        if tables > MOST_TABLES { return Err(format!("{m}: more than {} MiB of tables in the setup program's packages", MOST_TABLES >> 20)); }
        let mut media: Vec<(i32, &str)> = mt.rows().filter_map(|r| Some((mt.int(r, "LastSequence")?, mt.str(r, "Cabinet")?))).collect();
        media.sort_by_key(|x| x.0);
        // what to take from each of its cabinets: the name asked for, the one it installs as, its key and its size
        let mut from: BTreeMap<&str, Vec<(String, &str, &str, i32)>> = BTreeMap::new();
        for r in ft.rows() {
            let (Some(key), Some(name), Some(size), Some(seq)) = (ft.str(r, "File"), ft.str(r, "FileName"), ft.int(r, "FileSize"), ft.int(r, "Sequence")) else { continue };
            // ("SHORT~1.DLL|the long name.dll", or one name. Only its end is looked at: many rows may name one long string)
            let Some((want, long)) = files.iter().find_map(|w| {
                let (rest, long) = name.split_at_checked(name.len().checked_sub(w.len())?)?;
                (w.eq_ignore_ascii_case(long) && (rest.is_empty() || rest.ends_with('|'))).then_some((w.to_lowercase(), long))
            }) else { continue };
            if let Some(c) = out_of.get(&m) { elsewhere.entry(want).or_insert_with(|| format!("{m}, which it does not install on this base's PC ({c})")); continue; }
            let cabinet = media.get(media.partition_point(|(last, _)| *last < seq)).ok_or(format!("{m}: {long}: no cabinet in its Media table holds sequence {seq}"))?.1;
            if key.len().max(cabinet.len()) > crate::msi::LONGEST_NAME { return Err(format!("{m}: {long}: its key or its cabinet has a name longer than one can be")); }
            // (each that differs from the others is unpacked and compared)
            let n = &mut places.entry(want.clone()).or_insert_with(|| (0, long.to_string())).0; *n += 1;
            if *n > MOST_PLACES { return Err(format!("{m}: {long}: more than {MOST_PLACES} rows of File tables install it")); }
            let (rows, row) = (from.entry(cabinet).or_default(), (want, long, key, size));
            if !rows.contains(&row) { rows.push(row); }
        }
        for (cabinet, rows) in from {
            let bytes = if let Some(stream) = cabinet.strip_prefix('#') {
                db.cfb.stream(stream, usize::MAX).ok_or(format!("{m}: its cabinet {stream} is not a stream in it"))??
            } else {
                payload(&format!("{}{cabinet}", m.rfind('\\').map(|i| &m[..=i]).unwrap_or("")))?
            };
            let mut c = cab::Cabinet::new(Counted { b: std::io::Cursor::new(bytes), blocks: blocks.clone() }).map_err(|e| format!("{m}: {cabinet}: not a cabinet that can be read: {e}"))?;
            for (want, long, key, size) in rows {
                let held = cab_name(&c, key).ok_or(format!("{m}: {long}: {key} is not in {cabinet}"))?;
                let said = c.get_file_entry(&held).map_or(0, |e| e.uncompressed_size());
                if said as i64 != size as i64 { return Err(format!("{m}: {long}: {said} bytes in {cabinet}, its File table says {size}")); }
                let was = taken.get(&want);
                blocks.on.set(was.is_some());
                let broken = |e: std::io::Error| format!("{m}: {long}: {key} in {cabinet}: {e}");
                let mut data = c.read_file(&held).map_err(broken)?;
                if let Some((dst, other)) = was {
                    let mut first = std::fs::File::open(dst).map_err(|e| io(e, dst))?;
                    if !same(&mut data, &mut first).map_err(broken)? {
                        let _ = std::fs::remove_file(dst);
                        return Err(format!("{want}: two of the bundle's packages install it with different bytes ({other}, {m}): which one is not decided here"));
                    }
                } else {
                    let name = &places[&want].1;
                    if name.contains(['/', '\\']) || name == ".." || name == "." { return Err(format!("{name}: a name that leaves the folder")); }
                    let dst = to.join(name);
                    let n = std::io::copy(&mut data, &mut std::fs::File::create(&dst).map_err(|e| io(e, &dst))?).map_err(|e| { let _ = std::fs::remove_file(&dst); broken(e) })?;
                    if n != said as u64 { let _ = std::fs::remove_file(&dst); return Err(format!("{m}: {long}: {n} bytes in {cabinet}, its File table says {size}")); }
                    taken.insert(want, (dst, m.clone()));
                }
            }
        }
    }
    if let Some((want, only)) = elsewhere.iter().find(|(w, _)| !taken.contains_key(*w)) { return Err(format!("{want}: the bundle has it only in {only}")); }
    Ok(taken.len())
}

// ---- Microsoft's own setup programs of 2010: an exe with a cabinet in its last section ----
// The Visual C++ 2010 redistributable (vcredist_x86.exe, vcredist_x64.exe; that of 2008 SP1 is made the same way)
// unpacks a cabinet it carries and starts the Setup.exe in it. The cabinet is in the file's bytes of the program's last
// section, past those the section has in memory (its virtual size, up to the file's alignment). It holds a Windows
// Installer package (vc_red.msi), that package's cabinet beside it (vc_red.cab) and a patch (.msp), which is not read:
// the files are the package's own. Its names have `.` folders: `.\.\.\.\vc_red.msi`. Written from the PE format and from
// the package as it is found.

/// Where such a program's cabinet starts in its file, and the bytes the section has from there: None when `head` is no
/// PE, or its last section has nothing past its virtual size
pub fn section_rest(head: &[u8]) -> Option<(u64, u64)> {
    let u16_at = |o: usize| head.get(o..o.checked_add(2)?).map(|x| u16::from_le_bytes([x[0], x[1]]) as usize);
    let u32_at = |o: usize| head.get(o..o.checked_add(4)?).map(|x| u32::from_le_bytes([x[0], x[1], x[2], x[3]]) as u64);
    if !head.starts_with(b"MZ") { return None; }
    let pe = u32_at(0x3C)? as usize;
    if head.get(pe..pe.checked_add(4)?) != Some(b"PE\0\0") { return None; }
    let last = pe + 24 + u16_at(pe + 20)? + 40 * u16_at(pe + 6)?.checked_sub(1)?;
    let (used, size, raw, align) = (u32_at(last + 8)?, u32_at(last + 16)?, u32_at(last + 20)?, u32_at(pe + 24 + 36)?.max(1));
    let used = used.div_ceil(align) * align;
    (used < size).then(|| (raw + used, size - used))
}
/// [[extract]] cab of such a program: the named files of its packages, as of a Burn bundle's. None when `src` is not one
/// (it carries no cabinet, or none with a package in it)
fn setup_2010(src: &std::path::Path, files: &[String], to: &std::path::Path) -> R<Option<usize>> {
    use std::io::{Read, Seek};
    let io = |e: std::io::Error| format!("{}: {e}", src.display());
    let mut f = std::fs::File::open(src).map_err(io)?;
    let len = f.metadata().map_err(io)?.len();
    let mut head = vec![0u8; len.min(1 << 20) as usize];
    f.read_exact(&mut head).map_err(io)?;
    let Some((start, rest)) = section_rest(&head).filter(|(at, n)| at + n <= len) else { return Ok(None) };
    // (a cabinet's header: its mark, four zero bytes, its size)
    let mut h = [0u8; 12];
    if f.seek(std::io::SeekFrom::Start(start)).and_then(|_| f.read_exact(&mut h)).is_err() || h[..8] != *b"MSCF\0\0\0\0" { return Ok(None); }
    let len = u32::from_le_bytes([h[8], h[9], h[10], h[11]]) as u64;
    if len > rest { return Err(format!("{}: its cabinet says {len} bytes, {rest} are there", src.display())); }
    let mut c = cab::Cabinet::new(Counted { b: std::io::BufReader::new(Window { f, start, len, pos: 0 }), blocks: Blocks::of_the_program() }).map_err(|e| format!("{}: the cabinet it carries cannot be read: {e}", src.display()))?;
    // (each by its path without the `.` folders, `\` between names as a package's Media table has them)
    let held: Vec<(String, String)> = c.folder_entries().flat_map(|f| f.file_entries().map(|e| e.name().to_string()).collect::<Vec<_>>())
        .map(|n| (n.split(['/', '\\']).filter(|p| !p.is_empty() && *p != ".").collect::<Vec<_>>().join("\\"), n)).collect();
    if !held.iter().any(|(p, _)| p.to_ascii_lowercase().ends_with(".msi")) { return Ok(None); }
    let mut payload = |path: &str| -> R<Vec<u8>> {
        let (p, name) = held.iter().find(|(p, _)| p.eq_ignore_ascii_case(path)).ok_or(format!("{path}: not in the setup program's cabinet"))?;
        cab_file(&mut c, name, LARGEST_PACKAGE)?.ok_or(format!("{p}: not in the setup program's cabinet"))
    };
    packages(files, to, held.iter().map(|(p, _)| p.clone()).collect(), &BTreeMap::new(), &mut payload).map(Some)
}

#[cfg(test)]
mod burn_tests {
    use super::*;
    use crate::msi::tests::{msi, I2, I4, S, SN};
    use crate::msi::Cell;
    /// A cabinet holding these files, stored
    fn cabinet(files: &[(&str, Vec<u8>)]) -> Vec<u8> {
        let mut b = cab::CabinetBuilder::new();
        let folder = b.add_folder(cab::CompressionType::None);
        for (n, _) in files { folder.add_file(*n); }
        let mut w = b.build(std::io::Cursor::new(Vec::new())).unwrap();
        while let Some(mut f) = w.next_file().unwrap() {
            let data = &files.iter().find(|(n, _)| *n == f.file_name()).unwrap().1;
            std::io::Write::write_all(&mut f, data).unwrap();
        }
        w.finish().unwrap().into_inner()
    }
    /// A PE of no code with a .wixburn section, its two containers after it: unsigned, or with the engine's
    /// signature (`signature` bytes) between them, as the header says when the engine was signed before they were put
    fn bundle(ux: &[u8], attached: &[u8], signature: usize) -> Vec<u8> {
        let mut b = vec![0u8; 0x400];
        b[..2].copy_from_slice(b"MZ");
        b[0x3C..0x40].copy_from_slice(&0x40u32.to_le_bytes());
        b[0x40..0x44].copy_from_slice(b"PE\0\0");
        b[0x44..0x46].copy_from_slice(&0x14Cu16.to_le_bytes());
        b[0x46..0x48].copy_from_slice(&1u16.to_le_bytes());
        b[0x54..0x56].copy_from_slice(&224u16.to_le_bytes());
        b[0x58..0x5A].copy_from_slice(&0x10Bu16.to_le_bytes());
        let sig_at = if signature > 0 { (0x400 + ux.len()) as u32 } else { 0 };
        let sec = 0x58 + 224;
        b[sec..sec + 8].copy_from_slice(b".wixburn");
        b[sec + 16..sec + 20].copy_from_slice(&0x200u32.to_le_bytes());
        b[sec + 20..sec + 24].copy_from_slice(&0x200u32.to_le_bytes());
        let mut h = Vec::new();
        for x in [0x00F1_4300u32, 2, 0, 0, 0, 0, 0x400, 0, sig_at, signature as u32, 1, 2, ux.len() as u32, attached.len() as u32] { h.extend(x.to_le_bytes()); }
        b[0x200..0x200 + h.len()].copy_from_slice(&h);
        b.extend(ux);
        b.extend(vec![0xEEu8; signature]);
        b.extend(attached);
        b
    }
    fn two_files() -> (Vec<u8>, Vec<u8>, Vec<u8>) {
        let (x, y) = (b"the x DLL".to_vec(), b"the y DLL, from a cabinet in the package".to_vec());
        let file = vec![("File", S), ("Component_", S), ("FileName", S), ("FileSize", I4), ("Sequence", I2)];
        let rows = vec![
            vec![Cell::Str("F_CENTRAL_x".into()), Cell::Str("C".into()), Cell::Str("X~1.DLL|x.dll".into()), Cell::Int(x.len() as i32), Cell::Int(1)],
            vec![Cell::Str("F_y".into()), Cell::Str("C".into()), Cell::Str("y.dll".into()), Cell::Int(y.len() as i32), Cell::Int(2)],
        ];
        let media = vec![("DiskId", I2), ("LastSequence", I4), ("Cabinet", SN)];
        let mrows = vec![vec![Cell::Int(1), Cell::Int(1), Cell::Str("cab1.cab".into())], vec![Cell::Int(2), Cell::Int(2), Cell::Str("#inner.cab".into())]];
        let package = msi(&[("File", file, rows), ("Media", media, mrows)], false, &[("inner.cab", cabinet(&[("F_y", y.clone())]))]);
        let manifest = r#"<?xml version="1.0"?><BurnManifest><Container Id="WixAttachedContainer" Attached="yes" AttachedIndex="1" />
            <Payload Id="ux" FilePath="wixstdba.dll" Packaging="embedded" SourcePath="u0" />
            <Payload Id="pkg" FilePath="packages\pkg\pkg.msi" Packaging="embedded" SourcePath="a0" Container="WixAttachedContainer" />
            <Payload Id="cab" FilePath="packages\pkg\cab1.cab" Packaging="embedded" SourcePath="a1" Container="WixAttachedContainer" /></BurnManifest>"#;
        let ux = cabinet(&[("0", manifest.as_bytes().to_vec()), ("u0", b"MZ".to_vec())]);
        let attached = cabinet(&[("a0", package), ("a1", cabinet(&[("F_CENTRAL_x", x.clone())]))]);
        (ux, attached, [x, y].concat())
    }
    #[test]
    fn a_bundles_files_by_the_names_they_install_as() {
        let (ux, attached, xy) = two_files();
        let d = std::env::temp_dir().join(format!("pisco-test-burn-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&d);
        std::fs::create_dir_all(d.join("out")).unwrap();
        // unsigned, and signed before its containers were put after it
        for signature in [0, 100] {
            let b = bundle(&ux, &attached, signature);
            let c = burn_containers(&b, b.len() as u64).unwrap().unwrap();
            assert_eq!(c, [(0x400, ux.len() as u64), ((0x400 + ux.len() + signature) as u64, attached.len() as u64)]);
            std::fs::write(d.join("vcredist_x86.exe"), &b).unwrap();
            let n = cab(&d.join("vcredist_x86.exe"), &["X.DLL".into(), "y.dll".into(), "z.dll".into()], &d.join("out"), None).unwrap();
            assert_eq!(n, 2);
            assert_eq!([std::fs::read(d.join("out/x.dll")).unwrap(), std::fs::read(d.join("out/y.dll")).unwrap()].concat(), xy);
        }
        // a cabinet is still read as one; an exe that is not a bundle is not one
        std::fs::write(d.join("plain.cab"), &ux).unwrap();
        assert_eq!(cab(&d.join("plain.cab"), &["0".into()], &d.join("out"), None).unwrap(), 1);
        let mut pe = bundle(&ux, &attached, 0);
        pe[0x58 + 224..0x58 + 232].copy_from_slice(b".text\0\0\0");
        assert_eq!(burn_containers(&pe, pe.len() as u64).unwrap(), None);
        // a bundle cut short
        let b = bundle(&ux, &attached, 0);
        assert!(burn_containers(&b[..b.len() - 1], b.len() as u64 - 1).unwrap_err().contains("past the end"));
        std::fs::remove_dir_all(&d).unwrap();
    }
    /// A Visual C++ redistributable's packages for two kinds of PC in one bundle (14.40's: an x64 one and an ARM64 one),
    /// each installing r.dll with bytes of its own: the one the bundle installs on the base's PC is read
    #[test]
    fn a_bundles_packages_by_their_conditions() {
        let package = |bytes: &[u8], names: &[&str]| {
            let file = vec![("File", S), ("Component_", S), ("FileName", S), ("FileSize", I4), ("Sequence", I2)];
            let rows = names.iter().map(|n| vec![Cell::Str(format!("F_{n}").into()), Cell::Str("C".into()), Cell::Str((*n).into()), Cell::Int(bytes.len() as i32), Cell::Int(1)]).collect();
            let held: Vec<(String, Vec<u8>)> = names.iter().map(|n| (format!("F_{n}"), bytes.to_vec())).collect();
            let inner = cabinet(&held.iter().map(|(n, b)| (n.as_str(), b.clone())).collect::<Vec<_>>());
            msi(&[("File", file, rows), ("Media", vec![("DiskId", I2), ("LastSequence", I4), ("Cabinet", SN)], vec![vec![Cell::Int(1), Cell::Int(1), Cell::Str("#c.cab".into())]])], false, &[("c.cab", inner)])
        };
        let make = |x64: &str, arm: &str| {
            let manifest = format!(r#"<BurnManifest><RegistrySearch Id="s" Variable="Arm64_Check" Root="HKLM" Key="SYSTEM\CurrentControlSet\Control\Session Manager\Environment" Value="PROCESSOR_ARCHITECTURE" Type="value" VariableType="string" />
                <Container Id="A" AttachedIndex="1" /><Payload Id="arm64" FilePath="a\arm64.msi" SourcePath="a0" Container="A" /><Payload Id="x64" FilePath="x\x64.msi" SourcePath="a1" Container="A" />
                <Chain><MsiPackage Id="x64" {x64}><PayloadRef Id="x64" /></MsiPackage><MsiPackage Id="arm64" {arm}><PayloadRef Id="arm64" /></MsiPackage></Chain></BurnManifest>"#);
            bundle(&cabinet(&[("0", manifest.into_bytes())]), &cabinet(&[("a0", package(b"for ARM64", &["r.dll", "arm.dll"])), ("a1", package(b"for x64", &["r.dll"]))]), 0)
        };
        let d = std::env::temp_dir().join(format!("pisco-test-burn-pc-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&d);
        std::fs::create_dir_all(&d).unwrap();
        let take = |b: &[u8], f: &str, base: &str| { std::fs::write(d.join("b.exe"), b).unwrap(); let _ = std::fs::remove_file(d.join(f)); cab(&d.join("b.exe"), &[f.into()], &d, crate::condition::Pc::of(base)).map(|n| (n, std::fs::read(d.join(f)).ok())) };
        let (x64, arm) = (r#"InstallCondition="(VersionNT64) AND NOT (Arm64_Check = &quot;ARM64&quot;)""#, r#"InstallCondition="Arm64_Check = &quot;ARM64&quot;""#);
        let b = make(x64, arm);
        assert_eq!(take(&b, "r.dll", "windows-x64").unwrap(), (1, Some(b"for x64".to_vec())));
        // a 32-bit PC gets neither, and a file only the ARM64 package has is not there for an x64 one
        assert!(take(&b, "r.dll", "windows-x86").unwrap_err().contains("does not install on this base's PC"));
        assert!(take(&b, "arm.dll", "windows-x64").unwrap_err().contains("arm.dll: the bundle has it only in a\\arm64.msi"));
        // conditions that do not say (none, or one that is not known): both packages stay, and nothing is chosen
        for b in [make("", ""), make("", r#"InstallCondition="Found""#), make(x64, r#"InstallCondition="Found AND VersionNT64""#)] { assert!(take(&b, "r.dll", "windows-x64").unwrap_err().contains("with different bytes")); }
        assert!(take(&make(x64, arm), "r.dll", "linux-x64").unwrap_err().contains("with different bytes"));
        std::fs::remove_dir_all(&d).unwrap();
    }
    /// A setup program as Visual C++ 2010's: a cabinet in its last section past the bytes the section has in memory, the
    /// package and its cabinet in it under `.` folders
    #[test]
    fn a_setup_program_of_2010() {
        let dll = b"the C runtime".to_vec();
        let package = msi(&[("File", vec![("File", S), ("Component_", S), ("FileName", S), ("FileSize", I4), ("Sequence", I2)],
                vec![vec![Cell::Str("F_CENTRAL_r".into()), Cell::Str("C".into()), Cell::Str("r.dll".into()), Cell::Int(dll.len() as i32), Cell::Int(1)]]),
            ("Media", vec![("DiskId", I2), ("LastSequence", I4), ("Cabinet", SN)], vec![vec![Cell::Int(1), Cell::Int(1), Cell::Str("vc_red.cab".into())]])], false, &[]);
        let program = |held: &[u8]| {
            let mut b = bundle(&[], &[], 0);
            let sec = 0x58 + 224;
            b[sec..sec + 8].copy_from_slice(b".rsrc\0\0\0");
            b[0x58 + 36..0x58 + 40].copy_from_slice(&0x200u32.to_le_bytes());                     // the file's alignment
            b[sec + 8..sec + 12].copy_from_slice(&0x123u32.to_le_bytes());                         // in memory: up to 0x200
            b[sec + 16..sec + 20].copy_from_slice(&(0x200 + held.len() as u32).to_le_bytes());
            b.extend(held); b
        };
        let held = cabinet(&[(r".\.\.\Setup.exe", b"MZ".to_vec()), (r".\.\.\.\vc_red.cab", cabinet(&[("F_CENTRAL_r", dll.clone())])), (r".\.\.\.\vc_red.msi", package)]);
        let b = program(&held);
        assert_eq!(section_rest(&b), Some((0x400, held.len() as u64)));
        let d = std::env::temp_dir().join(format!("pisco-test-2010-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&d);
        std::fs::create_dir_all(d.join("out")).unwrap();
        let take = |b: &[u8], f: &str| { std::fs::write(d.join("v.exe"), b).unwrap(); cab(&d.join("v.exe"), &[f.into()], &d.join("out"), None) };
        assert_eq!(take(&b, "R.DLL").unwrap(), 1);
        assert_eq!(std::fs::read(d.join("out/r.dll")).unwrap(), dll);
        assert_eq!(take(&b, "other.dll").unwrap(), 0);
        // no package in the cabinet, no cabinet there, a file cut short: not such a program
        for b in [program(&cabinet(&[("a", b"x".to_vec())])), program(b"something else in there"), b[..b.len() - 1].to_vec()] { assert!(take(&b, "r.dll").unwrap_err().contains("not a cabinet that can be read")); }
        // a cabinet that says it is longer than what is there
        let mut long = b.clone(); long[0x408..0x40C].copy_from_slice(&(held.len() as u32 + 1).to_le_bytes());
        assert!(take(&long, "r.dll").unwrap_err().contains("are there"));
        std::fs::remove_dir_all(&d).unwrap();
    }
    #[test]
    fn readers_compared() {
        let (a, b) = (vec![7u8; 200_000], { let mut b = vec![7u8; 200_000]; b[199_999] = 8; b });
        for (x, y, want) in [(&a[..], &a[..], true), (&a, &b, false), (&a, &a[..199_999], false), (&a[..65_536], &a[..], false), (&a[..65_536], &a[..65_536], true), (&[], &[], true)] {
            assert_eq!(same(&mut &x[..], &mut &y[..]).unwrap(), want);
        }
    }
    #[test]
    fn blocks_are_counted_while_they_are_asked_to_be() {
        // a folder of 8 blocks, a file at its end: what is gone past is counted too
        let bytes = cabinet(&[("long", vec![1; 7 * 0x8000]), ("end", b"x".to_vec())]);
        let blocks = Blocks::new(20, false, "more than there may be");
        let mut c = cab::Cabinet::new(Counted { b: std::io::Cursor::new(bytes), blocks: blocks.clone() }).unwrap();
        assert_eq!(cab_file(&mut c, "END", 1).unwrap().unwrap(), b"x");
        assert_eq!(blocks.left.get(), 40);
        blocks.on.set(true);
        cab_file(&mut c, "end", 1).unwrap();
        assert!(cab_file(&mut c, "end", 0).unwrap_err().contains("more than 0"));
        assert!((16..=20).contains(&(40 - blocks.left.get())), "{} seeks", 40 - blocks.left.get());
        assert!((0..2).map(|_| cab_file(&mut c, "end", 1)).any(|x| x.is_err_and(|e| e.contains("more than there may be"))));
    }
    #[test]
    fn a_name_in_many_rows() {
        // `rows` rows of each of `n` packages install the file asked for, under this key
        let take = |rows: usize, n: usize, key: &str| {
            let row = vec![Cell::Str(key.into()), Cell::Str("C".into()), Cell::Str("SHORT~1.DLL|r.dll".into()), Cell::Int(1), Cell::Int(1)];
            let package = msi(&[("File", vec![("File", S), ("Component_", S), ("FileName", S), ("FileSize", I4), ("Sequence", I2)], vec![row; rows]),
                ("Media", vec![("DiskId", I2), ("LastSequence", I4), ("Cabinet", SN)], vec![vec![Cell::Int(1), Cell::Int(1), Cell::Str("#c.cab".into())]])], false, &[("c.cab", cabinet(&[("F", b"x".to_vec())]))]);
            let d = std::env::temp_dir().join(format!("pisco-test-rows-{rows}-{n}-{}-{}", key.len(), std::process::id()));
            std::fs::create_dir_all(&d).unwrap();
            let mut reads = 0;
            let got = packages(&["R.dll".into(), "other.dll".into()], &d, (0..n).map(|k| format!("{k}.msi")).collect(), &BTreeMap::new(), &mut |_| { reads += 1; Ok(package.clone()) });
            let there = std::fs::read(d.join("r.dll")).ok();
            std::fs::remove_dir_all(&d).unwrap();
            (got, there, reads)
        };
        // each package is read once, however many rows it has
        assert_eq!(take(100, 1, "F"), (Ok(1), Some(b"x".to_vec()), 1));
        assert_eq!(take(50, 2, "F"), (Ok(1), Some(b"x".to_vec()), 2));
        for (rows, n) in [(101, 1), (1, 101)] {
            assert!(take(rows, n, "F").0.unwrap_err().contains("more than 100 rows"));
        }
        assert!(take(1, MOST_PACKAGES + 1, "F").0.unwrap_err().contains("packages in the setup program"));
        assert!(take(1, 1, &"k".repeat(crate::msi::LONGEST_NAME + 1)).0.unwrap_err().contains("longer than one can be"));
    }
    /// tests/galaxy.sh, tests/vc2010.sh: the named files (PISCO_BURN_FILES, `,` between) of a bundle (PISCO_BURN) into PISCO_BURN_OUT,
    /// for the PC of a platform (PISCO_BURN_PC)
    #[test]
    #[ignore = "tests/galaxy.sh and tests/vc2010.sh run it, with a bundle"]
    fn burn_bundle() {
        let src = std::path::PathBuf::from(std::env::var("PISCO_BURN").expect("PISCO_BURN"));
        let to = std::path::PathBuf::from(std::env::var("PISCO_BURN_OUT").expect("PISCO_BURN_OUT"));
        let files: Vec<String> = std::env::var("PISCO_BURN_FILES").expect("PISCO_BURN_FILES").split(',').map(String::from).collect();
        std::fs::create_dir_all(&to).unwrap();
        let pc = std::env::var("PISCO_BURN_PC").ok().and_then(|p| crate::condition::Pc::of(&p));
        assert_eq!(cab(&src, &files, &to, pc).unwrap(), files.len());
    }
    #[test]
    fn manifest_elements() {
        let e = xml_elements(r#"<a><Payload Id="1" FilePath='p\x &amp; y.msi'/><PayloadGroup Id="no"/><Payload
            Id="2" SourcePath="a1">"#, "Payload");
        assert_eq!(e.len(), 2);
        assert_eq!((e[0]["FilePath"].as_str(), e[1]["Id"].as_str(), e[1]["SourcePath"].as_str()), ("p\\x & y.msi", "2", "a1"));
    }
}

#[cfg(test)]
mod galaxy_tests {
    use super::*;
    fn zlib(b: &[u8]) -> Vec<u8> { miniz_oxide::deflate::compress_to_vec_zlib(b, 6) }
    fn md5(b: &[u8]) -> String { hex(md5::Digest::finalize(<md5::Md5 as md5::Digest>::new_with_prefix(b)).as_slice()) }
    fn entry<'a>(before: &'a str, after: &'a str, check: &'a str, packed: u64) -> GalaxyEntry<'a> { GalaxyEntry { before, after, check, packed: Some(packed) } }
    #[test]
    fn calls_as_innoextract_reads_them() {
        assert_eq!(galaxy_call("before_install('ab', 'Build\\Final\\a.exe', 2)", "before_install").unwrap(), Some(vec!["ab".into(), "Build\\Final\\a.exe".into(), "2".into()]));
        assert_eq!(galaxy_call("  after_install ( 'x''y' ,12,\t34 ) ; ", "after_install").unwrap(), Some(vec!["x'y".into(), "12".into(), "34".into()]));
        assert_eq!(galaxy_call("check_if_install_dependency('cd40', False)", "check_if_install_dependency").unwrap(), Some(vec!["cd40".into(), "False".into()]));
        // another function, or not a call: not one
        assert_eq!(galaxy_call("before_install_dependency('a', 'b', 1)", "before_install").unwrap(), None);
        assert_eq!(galaxy_call("not isWinXP", "check_if_install").unwrap(), None);
        assert_eq!(galaxy_call("", "after_install").unwrap(), None);
        // one that cannot be read
        assert!(galaxy_call("after_install('x', 1, 2", "after_install").is_err());
        assert!(galaxy_call("after_install('x, 1, 2)", "after_install").is_err());
        assert!(galaxy_call("after_install('x' 1)", "after_install").is_err());
        assert!(galaxy_call("after_install('x'); other()", "after_install").is_err());
    }
    /// Two files: a game file in two parts (one language), a dependency in one part, and an entry of the installer's
    /// own between them
    fn two_files(a: &[u8], b: &[u8], c: &[u8]) -> (Vec<Vec<u8>>, Vec<String>) {
        let parts = vec![zlib(a), zlib(b), zlib(c)];
        let ab = [a, b].concat();
        let text = vec![
            format!("before_install('{}', 'Build\\Final\\Game.exe', 2)", md5(&ab)), format!("after_install('{}', {}, {})", md5(a), parts[0].len(), a.len()),
            format!("after_install('{}', {}, {})", md5(b), parts[1].len(), b.len()),
            format!("before_install_dependency('{}', '__redist/MSVC2012/vcredist_x86.exe', 1)", md5(c)), format!("after_install_dependency('{}', {}, {})", md5(c), parts[2].len(), c.len()),
        ];
        (parts, text)
    }
    #[test]
    fn files_from_their_parts() {
        let (parts, t) = two_files(b"hello ", b"world", b"redist");
        let en = "check_if_install('en-US#fr-FR#','32#64#','')";
        let es = vec![entry(&t[0], &t[1], en, parts[0].len() as u64), entry("", &t[2], en, parts[1].len() as u64), GalaxyEntry { before: "", after: "", check: "", packed: Some(5) },
            entry(&t[3], &t[4], "check_if_install_dependency('cd40', False)", parts[2].len() as u64)];
        let f = galaxy_files(&es).unwrap();
        assert_eq!(f.len(), 2);
        assert_eq!((f[0].path.as_str(), f[0].parts.len(), f[0].parts[1].entry, f[0].dependency), ("Build\\Final\\Game.exe", 2, 1, false));
        assert_eq!(f[0].languages, ["en-US", "fr-FR"]);
        assert_eq!((f[1].path.as_str(), f[1].parts[0].entry, f[1].dependency), ("__redist/MSVC2012/vcredist_x86.exe", 3, true));
        assert_eq!(galaxy_path(&f[0].path).unwrap(), "app/Build/Final/Game.exe");
        assert_eq!(galaxy_path(&f[1].path).unwrap(), "app/__redist/MSVC2012/vcredist_x86.exe");
        // rejoined, inflated, checked by MD5 and size
        let (mut w, mut sum, mut n) = (Vec::new(), md5::Md5::default(), 0);
        for (k, p) in f[0].parts.iter().enumerate() { n += join_part(&mut &parts[k][..], &mut w, &mut sum, p, "part").unwrap(); }
        assert_eq!(w, b"hello world");
        galaxy_whole(&f[0], sum, n).unwrap();
    }
    #[test]
    fn a_wrong_md5_or_part_is_refused() {
        let (parts, t) = two_files(b"hello ", b"world", b"redist");
        let p = |k: usize| parts[k].len() as u64;
        // a wrong MD5 of the whole file
        let bad = t[0].replace(&md5(b"hello world"), &md5(b"hello there"));
        let f = galaxy_files(&[entry(&bad, &t[1], "", p(0)), entry("", &t[2], "", p(1))]).unwrap();
        let (mut w, mut sum, mut n) = (Vec::new(), md5::Md5::default(), 0);
        for (k, x) in f[0].parts.iter().enumerate() { n += join_part(&mut &parts[k][..], &mut w, &mut sum, x, "part").unwrap(); }
        assert!(galaxy_whole(&f[0], sum, n).unwrap_err().contains("MD5"));
        // a part missing: the file says 2, one is there
        assert!(galaxy_files(&[entry(&t[0], &t[1], "", p(0))]).unwrap_err().contains("1 of its 2"));
        assert!(galaxy_files(&[entry(&t[0], &t[1], "", p(0)), entry(&t[3], &t[4], "", p(2))]).unwrap_err().contains("1 of its 2"));
        // more parts than the file says: one of no file
        let one = t[0].replace(", 2)", ", 1)");
        assert!(galaxy_files(&[entry(&one, &t[1], "", p(0)), entry("", &t[2], "", p(1))]).unwrap_err().contains("of no file"));
        // a part whose bytes in the installer are not its after_install's, or that has none
        assert!(galaxy_files(&[entry(&t[0], &t[1], "", p(0) + 1), entry("", &t[2], "", p(1))]).unwrap_err().contains("bytes in the installer"));
        assert!(galaxy_files(&[entry(&t[0], &t[1], "", p(0)), GalaxyEntry { before: "", after: &t[2], check: "", packed: None }]).unwrap_err().contains("no data"));
        // a first part without after_install, a count that is not one
        assert!(galaxy_files(&[entry(&t[0], "", "", p(0))]).unwrap_err().contains("no after_install"));
        assert!(galaxy_files(&[entry(&t[0].replace(", 2)", ", 0)"), &t[1], "", p(0))]).is_err());
        // a part that inflates to another size, is cut short, or has bytes after its stream
        let mut part = GalaxyPart { entry: 0, packed: p(0), size: 7 };
        assert!(join_part(&mut &parts[0][..], &mut Vec::new(), &mut md5::Md5::default(), &part, "part").unwrap_err().contains("inflated"));
        part.size = 6;
        assert!(join_part(&mut &parts[0][..parts[0].len() - 3], &mut Vec::new(), &mut md5::Md5::default(), &part, "part").is_err());
        let longer = [&parts[0][..], b"xyz"].concat();
        assert!(join_part(&mut &longer[..], &mut Vec::new(), &mut md5::Md5::default(), &part, "part").unwrap_err().contains("zlib stream"));
    }
    #[test]
    fn paths_that_leave_are_refused() {
        for p in ["..\\evil.dll", "Build/../../evil.dll", "C:\\Windows\\evil.dll", "\\Windows\\evil.dll", "/etc/x", "a:b", "", "."] { assert!(galaxy_path(p).is_err(), "{p}"); }
        assert_eq!(galaxy_path("Build\\.\\Final//a?.ini").unwrap(), "app/Build/Final/a$.ini");
    }
    /// tests/galaxy.sh: a whole GOG Galaxy installer (PISCO_GALAXY_SETUP; its .bin files beside it, as a recipe's
    /// [[input.beside]] names them) read into PISCO_GALAXY_OUT, for PISCO_GALAXY_LANGUAGE (default en-US)
    #[test]
    #[ignore = "tests/galaxy.sh runs it, with an installer"]
    fn galaxy_installer() {
        let setup = std::path::PathBuf::from(std::env::var("PISCO_GALAXY_SETUP").expect("PISCO_GALAXY_SETUP"));
        let out = std::path::PathBuf::from(std::env::var("PISCO_GALAXY_OUT").expect("PISCO_GALAXY_OUT"));
        let name = setup.file_name().unwrap().to_string_lossy().into_owned();
        let stem = setup.file_stem().unwrap().to_string_lossy().into_owned();
        let mut beside: Vec<(String, std::path::PathBuf)> = std::fs::read_dir(setup.parent().unwrap()).unwrap().filter_map(|e| e.ok())
            .map(|e| (e.file_name().to_string_lossy().into_owned(), e.path())).filter(|(n, _)| n.starts_with(&format!("{stem}-")) && n.ends_with(".bin")).collect();
        beside.sort();
        let language = std::env::var("PISCO_GALAXY_LANGUAGE").unwrap_or(LANGUAGE.into());
        let n = innosetup(&setup, &name, &beside, &out, &language).unwrap();
        println!("innosetup: {n} files written, from {name} and the {} files beside it", beside.len());
    }
    #[test]
    fn one_language_is_placed() {
        let f = |path: &str, langs: &[&str]| GalaxyFile { path: path.into(), md5: [0; 16], parts: vec![], languages: langs.iter().map(|x| x.to_string()).collect(), dependency: false };
        let files = [f("goggame.info", &["en-US"]), f("goggame.info", &["fr-FR"]), f("all.dat", &["en-US", "fr-FR"]), f("redist.exe", &[]), f("not-fr.dat", &["!fr-FR"])];
        assert_eq!(galaxy_chosen(&files, "en-US").unwrap(), [0, 2, 3, 4]);
        assert_eq!(galaxy_chosen(&files, "fr-FR").unwrap(), [1, 2, 3]);
        assert!(galaxy_chosen(&files, "de-DE").unwrap_err().contains("en-US, fr-FR"));
        // an installer whose files name no language: any
        assert_eq!(galaxy_chosen(&files[3..4], "de-DE").unwrap(), [0]);
    }
}

/// The files (each where it goes) and then the folders, written into `to` as innosetup writes them
#[cfg(test)]
fn inno_write(files: impl Iterator<Item = R<(String, Vec<u8>)>>, dirs: &[String], to: &std::path::Path) -> R<usize> {
    let mut out = Out { to: to.to_path_buf(), written: BTreeMap::new(), n: 0 };
    for f in files {
        let (path, data) = f?;
        let mut o = out.create(&path)?;
        std::io::Write::write_all(&mut o.w, &data).map_err(|e| e.to_string())?;
        out.finish(o)?;
    }
    for d in dirs { std::fs::create_dir_all(to.join(d)).map_err(|e| e.to_string())?; }
    Ok(out.n)
}

#[cfg(test)]
mod inno_tests {
    #[test]
    fn paths_as_innoextract_writes_them() {
        use super::inno_path;
        assert_eq!(inno_path(r"{app}\Game Data\TAG.ini"), "app/Game Data/TAG.ini");
        assert_eq!(inno_path(r"{code:GetDir|x}\a.txt"), "code$GetDir$x/a.txt");
        assert_eq!(inno_path(r"{app}\..\..\evil.txt"), "evil.txt");
        assert_eq!(inno_path(r"{{literal}\.\b\\c"), "{literal}/b/c");
        assert_eq!(inno_path(r"{app}\what?.txt"), "app/what$.txt");
    }
    /// Names that differ only in case, as Linux (and the page's memory) keeps them: two folders stay two, and of two
    /// files with the same bytes the later name is kept. On macOS's case-insensitive disks the folders would be one:
    /// a known difference (docs/folded.md#bp1-pisco-in-phases)
    #[test]
    #[cfg_attr(target_os = "macos", ignore = "macOS's disks do not tell names apart by case")]
    fn names_that_differ_in_case() {
        let d = std::env::temp_dir().join(format!("pisco-test-innocase-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&d);
        let files = [("app/Data/a.txt", b"a"), ("app/data/b.txt", b"b"), ("app/README.TXT", b"r"), ("app/readme.txt", b"r")];
        let n = super::inno_write(files.iter().map(|(p, b)| Ok((p.to_string(), b.to_vec()))), &["app/DATA".to_string()], &d).unwrap();
        assert_eq!(n, 4);
        let mut names: Vec<String> = std::fs::read_dir(d.join("app")).unwrap().map(|e| e.unwrap().file_name().to_string_lossy().into_owned()).collect();
        names.sort();
        assert_eq!(names, ["DATA", "Data", "data", "readme.txt"]);
        assert_eq!(std::fs::read(d.join("app/Data/a.txt")).unwrap(), b"a");
        assert_eq!(std::fs::read(d.join("app/data/b.txt")).unwrap(), b"b");
        let other = [("app/X.txt", b"1"), ("app/x.txt", b"2")];
        assert!(super::inno_write(other.iter().map(|(p, b)| Ok((p.to_string(), b.to_vec()))), &[], &d).unwrap_err().contains("different bytes"));
        std::fs::remove_dir_all(&d).unwrap();
    }
}
