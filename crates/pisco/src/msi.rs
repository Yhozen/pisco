// SPDX-License-Identifier: GPL-2.0-or-later
// A Windows Installer database (.msi) read without running it: the compound file it is (Microsoft's [MS-CFB]:
// sectors, the table that chains them, a directory of streams), and in it the database's tables, each a stream of its
// own written column by column, their strings in one pool. Written from [MS-CFB] and from the databases as they are
// found in the files; enough to read a table's rows (File and Media: the name a file installs as, and its cabinet).
#![deny(clippy::disallowed_methods)]
use crate::recipe::R;
use std::collections::BTreeMap;

const SIGNATURE: [u8; 8] = [0xD0, 0xCF, 0x11, 0xE0, 0xA1, 0xB1, 0x1A, 0xE1];
/// A sector number at or above this is not a sector (the end of a chain, a free one, a FAT's or a DIFAT's own)
const MAX_SECTOR: u32 = 0xFFFF_FFFA;
const END_OF_CHAIN: u32 = 0xFFFF_FFFE;

fn u16_at(b: &[u8], o: usize) -> R<u16> { b.get(o..o + 2).map(|x| u16::from_le_bytes([x[0], x[1]])).ok_or("cut short".to_string()) }
fn u32_at(b: &[u8], o: usize) -> R<u32> { b.get(o..o + 4).map(|x| u32::from_le_bytes([x[0], x[1], x[2], x[3]])).ok_or("cut short".to_string()) }

/// The largest directory of a compound file that is taken, in bytes: 131,072 streams. (Each of these could name every
/// sector of the file, and each is held beside it)
const LARGEST_DIRECTORY: usize = 16 << 20;
/// The largest mini stream, which holds the streams of less than 4 KiB
const LARGEST_MINI_STREAM: usize = 64 << 20;

/// A compound file: its streams by their names, each read whole
pub struct Cfb { b: Vec<u8>, shift: u32, fat: Vec<u32>, minifat: Vec<u32>, ministream: Vec<u8>, cutoff: u64, streams: BTreeMap<String, (u32, u64)>, parts: u64 }
impl Cfb {
    pub fn read(b: Vec<u8>) -> R<Cfb> {
        if b.len() < 512 || b[..8] != SIGNATURE { return Err("not a compound file".into()); }
        let shift = u16_at(&b, 0x1E)? as u32;
        if (shift != 9 && shift != 12) || u16_at(&b, 0x20)? != 6 { return Err("a compound file with sectors of another size".into()); }
        let major = u16_at(&b, 0x1A)?;
        let size = 1usize << shift;
        let sector = |n: u32| -> R<&[u8]> { let o = (n as usize + 1) << shift; b.get(o..o + size).ok_or(format!("sector {n} is past the end")) };
        // the FAT's sectors: 109 in the header, the rest in a chain of DIFAT sectors
        let mut fat_sectors = Vec::new();
        for k in 0..109 { let s = u32_at(&b, 0x4C + 4 * k)?; if s < MAX_SECTOR { fat_sectors.push(s); } }
        let (mut d, per) = (u32_at(&b, 0x44)?, size / 4);
        let held = b.len() >> shift;   // (no chain is longer than the file has sectors: one that is goes round)
        // (a FAT's sector names `per` sectors: what a FAT has past the file's own is of no use, and is not read)
        let needed = held.div_ceil(per);
        for n in 0..u32_at(&b, 0x48)? {
            if d >= MAX_SECTOR || fat_sectors.len() >= needed { break; }
            if n as usize >= held { return Err("its DIFAT's chain goes round".into()); }
            let s = sector(d)?;
            for k in 0..per - 1 { let x = u32_at(s, 4 * k)?; if x < MAX_SECTOR { fat_sectors.push(x); } }
            d = u32_at(s, 4 * (per - 1))?;
        }
        fat_sectors.truncate(needed.min(u32_at(&b, 0x2C)? as usize));
        let mut fat = Vec::with_capacity(fat_sectors.len() * per);
        for s in fat_sectors { let s = sector(s)?; for k in 0..per { fat.push(u32_at(s, 4 * k)?); } }
        let cutoff = u32_at(&b, 0x38)? as u64;
        let mut c = Cfb { b, shift, fat, minifat: Vec::new(), ministream: Vec::new(), cutoff, streams: BTreeMap::new(), parts: 0 };
        let dir = c.chain(u32_at(&c.b, 0x30)?, None, LARGEST_DIRECTORY)?;
        let entry = |i: u32| -> R<&[u8]> { dir.get(i as usize * 128..i as usize * 128 + 128).ok_or(format!("directory entry {i} is past the end")) };
        let (root, mut minifat) = (entry(0)?, Vec::new());
        if root[0x42] != 5 { return Err("a compound file without its root".into()); }
        let size_of = |e: &[u8]| -> R<u64> { let s = u32_at(e, 0x78)? as u64 | (u32_at(e, 0x7C)? as u64) << 32; Ok(if major == 3 { s & 0xFFFF_FFFF } else { s }) };
        c.ministream = c.chain(u32_at(root, 0x74)?, Some(size_of(root)?), LARGEST_MINI_STREAM)?;
        let mf = c.chain(u32_at(&c.b, 0x3C)?, None, LARGEST_MINI_STREAM / 16)?;   // (4 bytes for each 64 of the mini stream)
        for k in 0..mf.len() / 4 { minifat.push(u32_at(&mf, 4 * k)?); }
        c.minifat = minifat;
        c.parts = (dir.len() + c.ministream.len() + mf.len()) as u64;
        // the streams the root holds: its child, and that one's siblings (a tree by name), not those of storages in it
        let (mut todo, mut seen) = (vec![u32_at(root, 0x4C)?], std::collections::BTreeSet::new());
        while let Some(i) = todo.pop() {
            if i >= MAX_SECTOR || !seen.insert(i) { continue; }
            let e = entry(i)?;
            todo.push(u32_at(e, 0x44)?); todo.push(u32_at(e, 0x48)?);
            if e[0x42] != 2 { continue; }
            let n = (u16_at(e, 0x40)? as usize).clamp(2, 64) / 2 - 1;
            let name: Vec<u16> = (0..n).map(|k| u16_at(e, 2 * k)).collect::<R<_>>()?;
            c.streams.insert(stream_name(&name), (u32_at(e, 0x74)?, size_of(e)?));
        }
        Ok(c)
    }
    /// The sectors of a chain, joined (cut to `len` when given): more than `most` bytes are an error
    fn chain(&self, mut s: u32, len: Option<u64>, most: usize) -> R<Vec<u8>> {
        let size = 1usize << self.shift;
        let mut out = Vec::new();
        // (by the file's size and not the FAT's: a FAT may name one of its sectors many times)
        for n in 0.. {
            if s == END_OF_CHAIN || s >= MAX_SECTOR || len.is_some_and(|l| out.len() as u64 >= l) { break; }
            if n >= self.b.len() >> self.shift { return Err("a chain of sectors goes round".into()); }
            if out.len() + size > most { return Err(format!("a chain of sectors of more than {most} bytes, more than one is taken to have")); }
            let o = (s as usize + 1) << self.shift;
            out.extend_from_slice(self.b.get(o..o + size).ok_or(format!("sector {s} is past the end"))?);
            s = *self.fat.get(s as usize).ok_or(format!("sector {s} is not in the FAT"))?;
        }
        if let Some(l) = len { if (out.len() as u64) < l { return Err("a stream cut short".into()); } out.truncate(l as usize); }
        Ok(out)
    }
    /// A stream by its name (decoded), read whole: from the mini stream when it is smaller than the cutoff. One of more
    /// than `most` bytes is an error, and is not read
    pub fn stream(&self, name: &str, most: usize) -> Option<R<Vec<u8>>> {
        let &(start, len) = self.streams.get(name)?;
        if len > most as u64 { return Some(Err(format!("{name}: {len} bytes, more than one is taken to have"))); }
        if len >= self.cutoff { return Some(self.chain(start, Some(len), usize::MAX)); }
        let (mut s, mut out) = (start, Vec::new());
        for _ in 0..=self.ministream.len() / 64 {   // (as in chain: no more than there are)
            if out.len() as u64 >= len || s >= MAX_SECTOR { break; }
            let Some(b) = self.ministream.get(s as usize * 64..s as usize * 64 + 64) else { return Some(Err(format!("{name}: mini sector {s} is past the end"))) };
            out.extend_from_slice(b);
            let Some(&n) = self.minifat.get(s as usize) else { return Some(Err(format!("{name}: mini sector {s} is not in the mini FAT"))) };
            s = n;
        }
        if (out.len() as u64) < len { return Some(Err(format!("{name}: cut short"))); }
        out.truncate(len as usize);
        Some(Ok(out))
    }
}

/// A stream's name as Windows Installer writes it: two characters of [0-9A-Za-z._] in one UTF-16 unit from U+3800,
/// one in a unit from U+4800; a table's stream starts with U+4840, written here as `!`
pub fn stream_name(units: &[u16]) -> String {
    const ABC: &[u8; 64] = b"0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz._";
    let mut out = String::new();
    for &u in units {
        match u {
            0x3800..0x4800 => { let v = u - 0x3800; out.push(ABC[(v & 0x3F) as usize] as char); out.push(ABC[((v >> 6) & 0x3F) as usize] as char); }
            0x4800..0x4840 => out.push(ABC[(u - 0x4800) as usize] as char),
            0x4840 => out.push('!'),
            _ => out.push(char::from_u32(u as u32).unwrap_or('\u{FFFD}')),
        }
    }
    out
}

/// A cell of a table: empty, a number, or a string
#[derive(Clone, Debug, PartialEq)]
pub enum Cell { Null, Int(i32), Str(std::rc::Rc<str>) }   // (a string is the pool's own, however many cells name it)
/// A table: its columns' names, in order, and its cells, row by row
pub struct Table { pub columns: Vec<std::rc::Rc<str>>, cells: Vec<Cell> }
impl Table {
    pub fn rows(&self) -> impl Iterator<Item = &[Cell]> { self.cells.chunks(self.columns.len()) }
    /// The cell of `row` in the column of that name
    pub fn get<'a>(&self, row: &'a [Cell], column: &str) -> Option<&'a Cell> { self.columns.iter().position(|c| **c == *column).and_then(|k| row.get(k)) }
    pub fn str<'a>(&self, row: &'a [Cell], column: &str) -> Option<&'a str> { match self.get(row, column) { Some(Cell::Str(s)) => Some(s), _ => None } }
    pub fn int(&self, row: &[Cell], column: &str) -> Option<i32> { match self.get(row, column) { Some(Cell::Int(n)) => Some(*n), _ => None } }
}

/// The longest name of a table, a column, a file's key or a cabinet that is taken, in bytes. The format's own are of 64
/// to 255 characters
pub const LONGEST_NAME: usize = 255 * 4;
/// The largest table that is taken, in bytes: a File table of about 730,000 rows. Its cells take up to 12 times that in
/// memory. Also the largest _StringPool: 4 million strings
pub const LARGEST_TABLE: usize = 16 << 20;
/// The largest _StringData that is taken, in bytes
pub const LARGEST_STRINGS: usize = 64 << 20;

/// A Windows Installer database: its streams, its strings, and each table's columns (name, type) from _Columns
pub struct Msi { pub cfb: Cfb, strings: Vec<std::rc::Rc<str>>, wide: bool, columns: BTreeMap<std::rc::Rc<str>, Vec<(u16, std::rc::Rc<str>, u16)>>, tables: std::cell::Cell<u64> }
// a column's type (msi.h's MSITYPE_*): its low byte its width; a string, or a stream (binary), is a string's number
const MSITYPE_STRING: u16 = 0x0800;
const MSITYPE_VALID: u16 = 0x0100;
const MSITYPE_NULLABLE: u16 = 0x1000;
impl Msi {
    pub fn read(b: Vec<u8>) -> R<Msi> { Msi::of(Cfb::read(b)?) }
    fn of(cfb: Cfb) -> R<Msi> {
        let get = |n: &str, most: usize| cfb.stream(n, most).unwrap_or(Ok(Vec::new()));
        let (pool, data) = (get("!_StringPool", LARGEST_TABLE)?, get("!_StringData", LARGEST_STRINGS)?);
        let (strings, wide) = string_pool(&pool, &data)?;
        let mut m = Msi { cfb, strings, wide, columns: BTreeMap::new(), tables: ((pool.len() + data.len()) as u64).into() };
        // _Columns: Table (a string), Number (2 bytes), Name (a string), Type (2 bytes)
        let raw = m.cfb.stream("!_Columns", LARGEST_TABLE).ok_or("a database without its _Columns table")??;
        let t = m.cells(&raw, &[MSITYPE_STRING | MSITYPE_VALID | 64, MSITYPE_VALID | 2, MSITYPE_STRING | MSITYPE_VALID | 64, MSITYPE_VALID | 2])?;
        for r in t.chunks(4) {
            let (Cell::Str(table), Cell::Int(n), Cell::Str(name), Cell::Int(ty)) = (&r[0], &r[1], &r[2], &r[3]) else { return Err("a _Columns row that cannot be read".into()) };
            // (a long one would be compared again for every row)
            if table.len().max(name.len()) > LONGEST_NAME { return Err("a _Columns row with a name longer than one can be".into()); }
            m.columns.entry(table.clone()).or_default().push((*n as u16, name.clone(), *ty as u16));
        }
        for c in m.columns.values_mut() { c.sort(); }
        Ok(m)
    }
    /// The bytes read of it so far, but for its cabinets: the tables, their strings, the compound file's own parts
    pub fn taken(&self) -> u64 { self.cfb.parts + self.tables.get() }
    fn width(&self, ty: u16) -> usize {
        if ty & !MSITYPE_NULLABLE == MSITYPE_STRING | MSITYPE_VALID { 2 } // a stream: its name's string
        else if ty & MSITYPE_STRING != 0 { if self.wide { 3 } else { 2 } }
        else if ty & 0xFF <= 2 { 2 } else { 4 }
    }
    /// The cells of a table's stream, row by row, its columns of these types: the stream has them column by column
    fn cells(&self, raw: &[u8], types: &[u16]) -> R<Vec<Cell>> {
        let widths: Vec<usize> = types.iter().map(|&t| self.width(t)).collect();
        let row: usize = widths.iter().sum();
        if row == 0 || !raw.len().is_multiple_of(row) { return Err(format!("a table of {} bytes, its rows {row} bytes each", raw.len())); }
        self.tables.set(self.tables.get() + raw.len() as u64);
        let n = raw.len() / row;
        let mut cells = vec![Cell::Null; n * types.len()];
        let mut at = 0;
        for (k, &t) in types.iter().enumerate() {
            let w = widths[k];
            for (i, r) in cells.chunks_mut(types.len()).enumerate() {
                let o = at + i * w;
                let v = match w { 2 => u16_at(raw, o)? as u32, 3 => u16_at(raw, o)? as u32 | (raw[o + 2] as u32) << 16, _ => u32_at(raw, o)? };
                r[k] = if t & MSITYPE_STRING != 0 {
                    if v == 0 { Cell::Null } else { Cell::Str(self.strings.get(v as usize).cloned().ok_or(format!("string {v} is not in the pool"))?) }
                } else if v == 0 { Cell::Null } else if w == 2 { Cell::Int(v as i32 - 0x8000) } else { Cell::Int((v ^ 0x8000_0000) as i32) };
            }
            at += n * w;
        }
        Ok(cells)
    }
    /// A table by its name: its columns as _Columns gives them, and its rows (none when it has no stream)
    pub fn table(&self, name: &str) -> R<Table> {
        let cols = self.columns.get(name).ok_or(format!("the database has no {name} table"))?;
        let raw = self.cfb.stream(&format!("!{name}"), LARGEST_TABLE).unwrap_or(Ok(Vec::new()))?;
        let cells = self.cells(&raw, &cols.iter().map(|c| c.2).collect::<Vec<_>>()).map_err(|e| format!("{name}: {e}"))?;
        Ok(Table { columns: cols.iter().map(|c| c.1.clone()).collect(), cells })
    }
}

/// The strings of _StringPool and _StringData, by their numbers (0: none), and whether a table names one in 3 bytes.
/// The pool: the code page (its top bit: 3 bytes), then for each string its length and its count of uses (both 0:
/// a number no string has); a string of 64 KiB or more has a length of 0 and its count, then its length in 4 bytes
fn string_pool(pool: &[u8], data: &[u8]) -> R<(Vec<std::rc::Rc<str>>, bool)> {
    let w = |k: usize| u16_at(pool, 2 * k);
    if pool.len() < 4 { return Ok((vec!["".into()], false)); }
    let (cp, wide) = ((w(0)? as u32 | ((w(1)? as u32 & 0x7FFF) << 16)) as u16, w(1)? & 0x8000 != 0);
    let enc = if cp == 0 { encoding_rs::WINDOWS_1252 } else { codepage::to_encoding(cp).unwrap_or(encoding_rs::WINDOWS_1252) };
    let none: std::rc::Rc<str> = "".into();
    let (mut out, mut i, mut at) = (vec![none.clone()], 1usize, 0usize);
    let count = pool.len() / 4;
    while i < count {
        let (len, refs) = (w(2 * i)? as usize, w(2 * i + 1)?);
        let len = if len == 0 && refs == 0 { out.push(none.clone()); i += 1; continue }
            else if len == 0 { i += 1; w(2 * i)? as usize | (w(2 * i + 1)? as usize) << 16 } else { len };
        i += 1;
        let b = data.get(at..at + len).ok_or("_StringData is shorter than _StringPool says")?;
        out.push(enc.decode_without_bom_handling(b).0.into());
        at += len;
    }
    Ok((out, wide))
}

#[cfg(test)]
pub mod tests {
    use super::*;
    /// A stream's name as Windows Installer writes it (the reverse of stream_name)
    pub fn encode(name: &str) -> Vec<u16> {
        const ABC: &[u8; 64] = b"0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz._";
        let (mut out, mut c) = (Vec::new(), name.chars().peekable());
        if name.starts_with('!') { out.push(0x4840); c.next(); }
        while let Some(a) = c.next() {
            let Some(x) = ABC.iter().position(|&z| z as char == a) else { out.push(a as u16); continue };
            match c.peek().and_then(|b| ABC.iter().position(|&z| z as char == *b)) {
                Some(y) => { c.next(); out.push(0x3800 + x as u16 + ((y as u16) << 6)); }
                None => out.push(0x4800 + x as u16),
            }
        }
        out
    }
    /// A compound file (version 3, 512-byte sectors) holding these streams, the small ones in its mini stream
    pub fn cfb(streams: &[(&str, Vec<u8>)]) -> Vec<u8> {
        let mut sectors: Vec<[u8; 512]> = Vec::new();
        let mut fat: Vec<u32> = Vec::new();
        let mut put = |data: &[u8], sectors: &mut Vec<[u8; 512]>| -> u32 {
            if data.is_empty() { return END_OF_CHAIN; }
            let first = sectors.len() as u32;
            for (k, ch) in data.chunks(512).enumerate() {
                let mut s = [0u8; 512]; s[..ch.len()].copy_from_slice(ch); sectors.push(s);
                fat.push(if (k + 1) * 512 >= data.len() { END_OF_CHAIN } else { first + k as u32 + 1 });
            }
            first
        };
        let (mut mini, mut minifat, mut entries) = (Vec::new(), Vec::<u32>::new(), Vec::new());
        for (name, data) in streams {
            let start = if data.len() < 4096 && !data.is_empty() {
                let first = (mini.len() / 64) as u32;
                for (k, ch) in data.chunks(64).enumerate() {
                    mini.extend_from_slice(ch); mini.resize(mini.len().div_ceil(64) * 64, 0);
                    minifat.push(if (k + 1) * 64 >= data.len() { END_OF_CHAIN } else { first + k as u32 + 1 });
                }
                first
            } else { put(data, &mut sectors) };
            entries.push((encode(name), 2u8, start, data.len() as u64));
        }
        let mini_start = put(&mini, &mut sectors);
        let mf: Vec<u8> = minifat.iter().flat_map(|x| x.to_le_bytes()).collect();
        let mf_start = put(&mf, &mut sectors);
        // the directory: the root, then each stream, each the right sibling of the one before (a tree by name, but
        // the reader does not ask its order)
        let mut dir = Vec::new();
        let mut entry = |name: &[u16], ty: u8, right: u32, child: u32, start: u32, size: u64| {
            let mut e = [0u8; 128];
            for (k, u) in name.iter().enumerate() { e[2 * k..2 * k + 2].copy_from_slice(&u.to_le_bytes()); }
            e[0x40..0x42].copy_from_slice(&((name.len() as u16 + 1) * 2).to_le_bytes());
            e[0x42] = ty;
            e[0x44..0x48].copy_from_slice(&0xFFFF_FFFFu32.to_le_bytes());
            e[0x48..0x4C].copy_from_slice(&right.to_le_bytes());
            e[0x4C..0x50].copy_from_slice(&child.to_le_bytes());
            e[0x74..0x78].copy_from_slice(&start.to_le_bytes());
            e[0x78..0x80].copy_from_slice(&size.to_le_bytes());
            dir.extend_from_slice(&e);
        };
        let root: Vec<u16> = "Root Entry".encode_utf16().collect();
        entry(&root, 5, 0xFFFF_FFFF, if entries.is_empty() { 0xFFFF_FFFF } else { 1 }, mini_start, mini.len() as u64);
        for (k, (n, ty, start, size)) in entries.iter().enumerate() { entry(n, *ty, if k + 1 < entries.len() { k as u32 + 2 } else { 0xFFFF_FFFF }, 0xFFFF_FFFF, *start, *size); }
        let dir_start = put(&dir, &mut sectors);
        // the FAT itself: the last sectors, marked as the FAT's (0xFFFFFFFD)
        let fat_sector = sectors.len();
        let n = (1..).find(|n| (fat_sector + n).div_ceil(128) <= *n).unwrap();
        assert!(n <= 109, "a test file whose FAT needs a DIFAT");
        fat.resize(fat_sector + n, 0xFFFF_FFFD); fat.resize(128 * n, 0xFFFF_FFFF);
        for f in fat.chunks(128) { let mut s = [0u8; 512]; for (k, x) in f.iter().enumerate() { s[4 * k..4 * k + 4].copy_from_slice(&x.to_le_bytes()); } sectors.push(s); }
        let mut h = vec![0u8; 512];
        h[..8].copy_from_slice(&SIGNATURE);
        h[0x18..0x1A].copy_from_slice(&0x3Eu16.to_le_bytes());
        h[0x1A..0x1C].copy_from_slice(&3u16.to_le_bytes());
        h[0x1C..0x1E].copy_from_slice(&0xFFFEu16.to_le_bytes());
        h[0x1E..0x20].copy_from_slice(&9u16.to_le_bytes());
        h[0x20..0x22].copy_from_slice(&6u16.to_le_bytes());
        h[0x2C..0x30].copy_from_slice(&(n as u32).to_le_bytes());
        h[0x30..0x34].copy_from_slice(&dir_start.to_le_bytes());
        h[0x38..0x3C].copy_from_slice(&4096u32.to_le_bytes());
        h[0x3C..0x40].copy_from_slice(&mf_start.to_le_bytes());
        h[0x40..0x44].copy_from_slice(&(mf.len().div_ceil(512) as u32).to_le_bytes());
        h[0x44..0x48].copy_from_slice(&END_OF_CHAIN.to_le_bytes());
        for k in 0..109 { h[0x4C + 4 * k..0x50 + 4 * k].copy_from_slice(&if k < n { (fat_sector + k) as u32 } else { 0xFFFF_FFFF }.to_le_bytes()); }
        for s in sectors { h.extend_from_slice(&s); }
        h
    }
    /// A database with these tables (name, columns as (name, type), rows), its strings in 2 bytes or (`wide`) 3
    pub fn msi(tables: &[(&str, Vec<(&str, u16)>, Vec<Vec<Cell>>)], wide: bool, extra: &[(&str, Vec<u8>)]) -> Vec<u8> {
        let mut strings: Vec<String> = vec![String::new()];
        let mut id = |s: &str| -> u32 { if let Some(k) = strings.iter().skip(1).position(|x| x == s) { return k as u32 + 1; } strings.push(s.into()); strings.len() as u32 - 1 };
        let w = if wide { 3 } else { 2 };
        let cell = |c: &Cell, ty: u16, id: &mut dyn FnMut(&str) -> u32| -> Vec<u8> {
            let width = if ty & MSITYPE_STRING != 0 { w } else if ty & 0xFF <= 2 { 2 } else { 4 };
            let v: u32 = match c { Cell::Null => 0, Cell::Str(s) => id(s), Cell::Int(n) if width == 2 => (*n + 0x8000) as u32, Cell::Int(n) => (*n as u32) ^ 0x8000_0000 };
            v.to_le_bytes()[..width].to_vec()
        };
        let mut streams: Vec<(String, Vec<u8>)> = Vec::new();
        let mut columns: Vec<Vec<Cell>> = Vec::new();
        for (name, cols, rows) in tables {
            for (k, (c, ty)) in cols.iter().enumerate() { columns.push(vec![Cell::Str((*name).into()), Cell::Int(k as i32 + 1), Cell::Str((*c).into()), Cell::Int(*ty as i32)]); }
            let mut raw = Vec::new();
            for (k, (_, ty)) in cols.iter().enumerate() { for r in rows { raw.extend(cell(&r[k], *ty, &mut id)); } }
            streams.push((format!("!{name}"), raw));
        }
        let ctypes = [MSITYPE_STRING | MSITYPE_VALID | 64, MSITYPE_VALID | 2, MSITYPE_STRING | MSITYPE_VALID | 64, MSITYPE_VALID | 2];
        let mut raw = Vec::new();
        for (k, ty) in ctypes.iter().enumerate() { for r in &columns { raw.extend(cell(&r[k], *ty, &mut id)); } }
        streams.push(("!_Columns".into(), raw));
        let mut pool = vec![0xE4, 0x04, 0, if wide { 0x80 } else { 0 }]; // code page 1252
        let mut data = Vec::new();
        for s in &strings[1..] { pool.extend((s.len() as u16).to_le_bytes()); pool.extend(1u16.to_le_bytes()); data.extend(s.as_bytes()); }
        streams.push(("!_StringPool".into(), pool));
        streams.push(("!_StringData".into(), data));
        for (n, d) in extra { streams.push((n.to_string(), d.clone())); }
        cfb(&streams.iter().map(|(n, d)| (n.as_str(), d.clone())).collect::<Vec<_>>())
    }
    pub const S: u16 = MSITYPE_STRING | MSITYPE_VALID | 72;
    pub const SN: u16 = MSITYPE_STRING | MSITYPE_VALID | MSITYPE_NULLABLE | 72;
    pub const I2: u16 = MSITYPE_VALID | 2;
    pub const I4: u16 = MSITYPE_VALID | 4;
    pub const I2N: u16 = MSITYPE_VALID | MSITYPE_NULLABLE | 2;
    #[test]
    fn stream_names_as_windows_installer_writes_them() {
        for n in ["!File", "!_StringPool", "!_Columns", "cab1.cab", "x", "Abc._9", "\u{5}SummaryInformation"] { assert_eq!(stream_name(&encode(n)), n); }
        // two characters in one unit, the first in its low bits
        assert_eq!(stream_name(&[0x3800 + 10 + (11 << 6)]), "AB");
    }
    #[test]
    fn a_compound_files_streams() {
        let big: Vec<u8> = (0..5000u32).map(|i| (i * 7) as u8).collect();
        let small: Vec<u8> = (0..100u8).collect();
        let c = Cfb::read(cfb(&[("one", small.clone()), ("!two", big.clone()), ("empty", vec![])])).unwrap();
        assert_eq!(c.stream("one", usize::MAX).unwrap().unwrap(), small);
        assert_eq!(c.stream("!two", usize::MAX).unwrap().unwrap(), big);
        assert_eq!(c.stream("empty", usize::MAX).unwrap().unwrap(), Vec::<u8>::new());
        assert!(c.stream("three", usize::MAX).is_none());
        assert!(Cfb::read(vec![0u8; 1024]).is_err());
    }
    #[test]
    fn a_chain_that_goes_round() {
        // a header that names no sector of the FAT, and a DIFAT sector at the end that names itself as the next one, with
        // four billion of them said to be there: an error when it names none either, else read until the FAT is whole
        let mut b = cfb(&[("one", vec![1; 100])]);
        let size = 1usize << u16_at(&b, 0x1E).unwrap();
        b.resize(b.len().next_multiple_of(size), 0);
        let me = (b.len() / size - 1) as u32;
        b[0x44..0x48].copy_from_slice(&me.to_le_bytes());
        b[0x48..0x4C].copy_from_slice(&u32::MAX.to_le_bytes());
        let fat = u32_at(&b, 0x4C).unwrap();
        b[0x4C..0x50].copy_from_slice(&u32::MAX.to_le_bytes());
        b[0x2C..0x30].copy_from_slice(&u32::MAX.to_le_bytes());
        let with = |entry: u32| -> Vec<u8> { b.iter().copied().chain((0..size / 4).flat_map(|k| if k + 1 < size / 4 { entry } else { me }.to_le_bytes())).collect() };
        assert!(Cfb::read(with(u32::MAX)).err().unwrap().contains("goes round"));
        assert_eq!(Cfb::read(with(fat)).unwrap().stream("one", usize::MAX).unwrap().unwrap(), vec![1; 100]);
        // a FAT whose every place names one sector, and each entry there itself: the directory's chain never ends
        let mut b = cfb(&[("one", vec![1; 100])]);
        let size = 1usize << u16_at(&b, 0x1E).unwrap();
        let n = b.len().div_ceil(size);
        b.resize(n * size, 0);
        for k in 0..size as u32 / 4 { b.extend(k.to_le_bytes()); }
        for k in 0..109 { b[0x4C + 4 * k..0x50 + 4 * k].copy_from_slice(&(n as u32 - 1).to_le_bytes()); }
        b[0x2C..0x30].copy_from_slice(&109u32.to_le_bytes());
        b[0x30..0x34].copy_from_slice(&0u32.to_le_bytes());
        assert!(Cfb::read(b).err().unwrap().contains("goes round"));
    }
    #[test]
    fn a_mini_streams_chain_that_goes_round() {
        // a stream of 4000 bytes, as its entry says, in a mini stream of 128: its first sector names itself as the next
        let mut b = cfb(&[("one", vec![7; 100])]);
        let size = 1usize << u16_at(&b, 0x1E).unwrap();
        let at = |n: u32| (n as usize + 1) * size;
        let (dir, mini) = (at(u32_at(&b, 0x30).unwrap()), at(u32_at(&b, 0x3C).unwrap()));
        let first = u32_at(&b, dir + 128 + 0x74).unwrap();
        b[dir + 128 + 0x78..dir + 128 + 0x7C].copy_from_slice(&4000u32.to_le_bytes());
        b[mini + 4 * first as usize..mini + 4 * first as usize + 4].copy_from_slice(&first.to_le_bytes());
        assert!(Cfb::read(b).unwrap().stream("one", usize::MAX).unwrap().unwrap_err().contains("cut short"));
    }
    #[test]
    fn a_chain_that_is_too_long() {
        let c = Cfb::read(cfb(&[("one", vec![1; 5000])])).unwrap();
        let (start, len) = c.streams["one"];
        assert_eq!(c.chain(start, Some(len), 5120).unwrap(), vec![1; 5000]);
        assert!(c.chain(start, Some(len), 5119).unwrap_err().contains("more than one is taken to have"));
    }
    #[test]
    fn a_table_that_is_too_large() {
        // (its size is its directory entry's: more is an error before a byte of it is read)
        let c = Cfb::read(cfb(&[("one", vec![1; 100]), ("two", vec![2; 5000])])).unwrap();
        for (name, n) in [("one", 100), ("two", 5000)] {
            assert_eq!(c.stream(name, n).unwrap().unwrap().len(), n);
            assert!(c.stream(name, n - 1).unwrap().unwrap_err().contains("more than one is taken to have"));
        }
        // a table, the strings and their pool, each a byte or two too large
        for (name, most) in [("!File", LARGEST_TABLE), ("!_Columns", LARGEST_TABLE), ("!_StringPool", LARGEST_TABLE), ("!_StringData", LARGEST_STRINGS)] {
            let mut c = Cfb::read(msi(&[("File", vec![("File", S)], vec![vec![Cell::Str("a".into())]])], false, &[])).unwrap();
            c.streams.get_mut(name).unwrap().1 = most as u64 + 1;
            assert!(Msi::of(c).and_then(|m| m.table("File").map(|_| ())).unwrap_err().contains("more than one is taken to have"), "{name}");
        }
        // what is read of a package is counted
        let m = Msi::read(msi(&[("File", vec![("File", S)], vec![])], false, &[])).unwrap();
        let was = m.taken();
        m.cells(&[0; 200], &[S]).unwrap();
        assert_eq!(m.taken(), was + 200);
    }
    #[test]
    fn a_column_with_a_long_name() {
        let long = "n".repeat(LONGEST_NAME + 1);
        assert!(Msi::read(msi(&[("File", vec![(long.as_str(), S)], vec![])], false, &[])).err().unwrap().contains("longer than one can be"));
    }
    #[test]
    fn a_databases_tables() {
        for wide in [false, true] {
            let file = vec![("File", S), ("Component_", S), ("FileName", MSITYPE_STRING | MSITYPE_VALID | 255), ("FileSize", I4), ("Attributes", I2N), ("Sequence", I2)];
            let rows = vec![
                vec![Cell::Str("F_CENTRAL_msvcr110_x86".into()), Cell::Str("C1".into()), Cell::Str("msvcr110.dll|msvcr110.dll".into()), Cell::Int(875472), Cell::Null, Cell::Int(2)],
                vec![Cell::Str("F_two".into()), Cell::Str("C1".into()), Cell::Str("MSVCP1~1.DLL|msvcp110.dll".into()), Cell::Int(70000), Cell::Int(512), Cell::Int(1)],
            ];
            let media = vec![("DiskId", I2), ("LastSequence", I4), ("Cabinet", SN)];
            let m = Msi::read(msi(&[("File", file, rows.clone()), ("Media", media, vec![vec![Cell::Int(1), Cell::Int(2), Cell::Str("cab1.cab".into())]])], wide, &[])).unwrap();
            let t = m.table("File").unwrap();
            assert_eq!(t.columns.iter().map(|c| &**c).collect::<Vec<_>>(), ["File", "Component_", "FileName", "FileSize", "Attributes", "Sequence"]);
            let got: Vec<&[Cell]> = t.rows().collect();
            assert_eq!(got, rows);
            // two cells of one string: the pool's, not a copy each
            let (Cell::Str(a), Cell::Str(b)) = (&got[0][1], &got[1][1]) else { panic!() };
            assert!(std::rc::Rc::ptr_eq(a, b));
            assert_eq!(t.str(&got[1], "FileName"), Some("MSVCP1~1.DLL|msvcp110.dll"));
            assert_eq!(t.int(&got[0], "FileSize"), Some(875472));
            let md = m.table("Media").unwrap();
            let disk = md.rows().next().unwrap();
            assert_eq!((md.int(disk, "LastSequence"), md.str(disk, "Cabinet")), (Some(2), Some("cab1.cab")));
            assert!(m.table("Registry").is_err());
        }
    }
    #[test]
    fn a_long_string_in_the_pool() {
        // a string of 70,000 bytes: an entry of 0 length with its count, then its length in 4 bytes
        let long = "x".repeat(70_000);
        let mut pool = vec![0xE4, 0x04, 0, 0];
        pool.extend(2u16.to_le_bytes()); pool.extend(1u16.to_le_bytes());
        pool.extend(0u16.to_le_bytes()); pool.extend(1u16.to_le_bytes());
        pool.extend(70_000u32.to_le_bytes());
        pool.extend(0u16.to_le_bytes()); pool.extend(0u16.to_le_bytes());
        pool.extend(1u16.to_le_bytes()); pool.extend(1u16.to_le_bytes());
        let data = format!("ab{long}c");
        let (s, wide) = string_pool(&pool, data.as_bytes()).unwrap();
        assert_eq!((s.len(), wide), (5, false));
        assert_eq!((&*s[1], s[2].len(), &*s[3], &*s[4]), ("ab", 70_000, "", "c"));
        assert!(string_pool(&pool, b"ab").is_err());
    }
}
