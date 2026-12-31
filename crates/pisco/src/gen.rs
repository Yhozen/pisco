// SPDX-License-Identifier: GPL-2.0-or-later
// The C an app's module is built with besides the runtime's sources, made inside pisco (it was three scripts:
// tools/gen-imports.sh, tools/stdcall-sizes.sh and tools/recipe-gen.py, which a page cannot run). The bytes are the
// scripts' (tests/gen.sh compares them for every recipe and tools/build-app.sh's fixtures).
//   pisco gen imports <guest bits> <lifted dir> <out.c> <runtime sources...>   the import table (and imports.txt beside it)
//   pisco gen recipe [recipe.json]                                            the recipe's CPU, registry and quirks as C
//   pisco gen lifter-options <recipe.json>                                    the lifter's options the recipe implies
// recipe.json is what `pisco recipe <dir> --json` writes. Its `dll` table is read sorted by name (serde_json without
// preserve_order), so the lifter's --builtin options come in that order; the script kept the JSON's order, which for
// `pisco recipe --json` is the same (it writes them sorted).
//
// The import table: every IMP(dll, name) the runtime's sources define, sorted and made unique as raw text (as
// `LC_ALL=C sort -u` did) before it is rewritten; every ALIAS(dll, "imported name", fn, bytes); and for a 32-bit app
// what each import removes from the stack (rt_stdcall_table): first rt/windows-x86/stdcall.txt, then what the 32-bit
// import libraries say of the runtime's functions and of the imports named in the lifted C (<lifted dir>/app*.c).
// What a DLL's import library exports is a table of "name bytes" lines (apis/i686/<dll>): a kit carries every one;
// in a checkout native.rs makes them with llvm-nm into out/apis/i686 when first needed. This module reads them
// through a callback, so that it runs no program.
#![deny(clippy::disallowed_methods)]
use crate::recipe::R;
use serde_json::Value;
use std::collections::{BTreeMap, BTreeSet};
use std::path::Path;

fn io<T>(r: std::io::Result<T>, what: &Path) -> R<T> { r.map_err(|e| format!("{}: {e}", what.display())) }

/// awk's fields: the line split at runs of blanks
fn fields(l: &str) -> Vec<&str> { l.split([' ', '\t']).filter(|s| !s.is_empty()).collect() }
/// awk's $n (1-based): "" past the last
fn field<'a>(f: &[&'a str], n: usize) -> &'a str { f.get(n - 1).copied().unwrap_or("") }

/// A pattern of grep's, as the scripts wrote them: each piece one character class repeated (or a literal)
#[derive(Clone, Copy)]
enum P { Lit(&'static [u8]), Many(fn(u8) -> bool), Opt(u8) }
/// grep -o: every match in a line, left to right, the next search after the end of the last match. The patterns here
/// have one way to match from a place (no class takes the byte that ends it), so the first try is grep's match
fn grep_o(text: &str, pat: &[P], out: &mut Vec<String>) {
    for line in text.split('\n') {
        let b = line.as_bytes();
        let mut at = 0;
        while at < b.len() {
            match match_at(b, at, pat) {
                Some(end) => { out.push(String::from_utf8_lossy(&b[at..end]).into_owned()); at = end; }
                None => at += 1,
            }
        }
    }
}
fn match_at(b: &[u8], mut at: usize, pat: &[P]) -> Option<usize> {
    for p in pat {
        match *p {
            P::Lit(l) => { if b.get(at..at + l.len())? != l { return None; } at += l.len(); }
            P::Many(f) => { while at < b.len() && f(b[at]) { at += 1; } }
            P::Opt(c) => { if b.get(at) == Some(&c) { at += 1; } }
        }
    }
    Some(at)
}
fn lower_digit_(c: u8) -> bool { c.is_ascii_lowercase() || c.is_ascii_digit() || c == b'_' }
fn word(c: u8) -> bool { c.is_ascii_alphanumeric() || c == b'_' }
fn space(c: u8) -> bool { c == b' ' }
fn not_quote(c: u8) -> bool { c != b'"' }
fn digit(c: u8) -> bool { c.is_ascii_digit() }
/// IMP([a-z0-9_]*, *[A-Za-z0-9_]*)
const IMP: &[P] = &[P::Lit(b"IMP("), P::Many(lower_digit_), P::Lit(b","), P::Many(space), P::Many(word), P::Lit(b")")];
/// ALIAS([a-z0-9_]*, *"[^"]*", *[A-Za-z0-9_]*, *-\{0,1\}[0-9]*)
const ALIAS: &[P] = &[P::Lit(b"ALIAS("), P::Many(lower_digit_), P::Lit(b","), P::Many(space), P::Lit(b"\""), P::Many(not_quote), P::Lit(b"\""), P::Lit(b","), P::Many(space),
    P::Many(word), P::Lit(b","), P::Many(space), P::Opt(b'-'), P::Many(digit), P::Lit(b")")];

/// sed -E 's/IMP\(([a-z0-9_]+), *([A-Za-z0-9_]+)\)/\1 \2/': "dll name", or the match as it is when a part is empty
fn imp_line(m: &str) -> String {
    let inner = &m[4..m.len() - 1];
    let (dll, name) = inner.split_once(',').unwrap();
    let name = name.trim_start_matches(' ');
    if dll.is_empty() || name.is_empty() { m.to_string() } else { format!("{dll} {name}") }
}
/// sed -E 's/ALIAS\(([a-z0-9_]+), *"([^"]*)", *([A-Za-z0-9_]+), *(-?[0-9]+)\)/\1.dll!\2 \1.dll!\3 \4/'
fn alias_line(m: &str) -> String {
    let inner = &m[6..m.len() - 1];
    let (dll, rest) = inner.split_once(',').unwrap();
    let rest = rest.trim_start_matches(' ');
    let close = 1 + rest[1..].find('"').unwrap();
    let name = &rest[1..close];
    let (_, rest) = rest[close + 1..].split_once(',').unwrap();
    let (func, bytes) = rest.trim_start_matches(' ').split_once(',').unwrap();
    let bytes = bytes.trim_start_matches(' ');
    if dll.is_empty() || func.is_empty() || bytes.trim_start_matches('-').is_empty() { return m.to_string(); }
    format!("{dll}.dll!{name} {dll}.dll!{func} {bytes}")
}
/// The lifted C's names of imports: every "...!...", (a string with a ! in it, then a comma), quotes and commas taken out
fn lifted_names(text: &str, out: &mut Vec<String>) {
    for line in text.split('\n') {
        let b = line.as_bytes();
        let mut at = 0;
        while at < b.len() {
            if b[at] == b'"' {
                if let Some(n) = b[at + 1..].iter().position(|&c| c == b'"') {
                    let close = at + 1 + n;
                    let inner = &b[at + 1..close];
                    if inner.contains(&b'!') && b.get(close + 1) == Some(&b',') {
                        out.push(String::from_utf8_lossy(inner).replace(',', ""));
                        at = close + 2;
                        continue;
                    }
                }
            }
            at += 1;
        }
    }
}

/// What a DLL's 32-bit import library exports, as "name bytes" lines (a stdcall function's bytes of arguments, 0 for
/// a cdecl one), from llvm-nm's listing of it: its defined functions ("T"), not the __imp_ ones, without the leading
/// underscore, split at "@"; sorted, each once
pub fn exports_table(nm: &str) -> String {
    let mut lines = BTreeSet::new();
    for l in nm.lines() {
        let f = fields(l);
        if field(&f, 2) != "T" || field(&f, 3).starts_with("__imp_") { continue; }
        let s: String = field(&f, 3).chars().skip(1).collect();
        let p: Vec<&str> = s.split('@').collect();
        lines.insert(format!("{} {}", p[0], if p.len() > 1 { p[1] } else { "0" }));
    }
    lines.into_iter().map(|l| l + "\n").collect()
}
/// A kit's table of a DLL (apis/i686/<dll>): None when it has none of that name
pub fn kit_table(apis: &Path, dll: &str) -> R<Option<String>> {
    let f = apis.join(dll);
    if !f.is_file() { return Ok(None); }
    io(std::fs::read_to_string(&f), &f).map(Some)
}

/// For each "dll!name": "dll!name bytes" when the DLL's table knows the function, or the name carries its own
/// decoration (`_Name@12`, as fmod.dll exports them), or it is a plain name of a C runtime DLL (cdecl). Names nothing
/// knows are left out: the runtime stops if one is called. By DLL, then by name
pub fn stdcall_sizes(names: &[String], table: &dyn Fn(&str) -> R<Option<String>>) -> R<Vec<String>> {
    let names: BTreeSet<&String> = names.iter().collect();
    let dlls: BTreeSet<&str> = names.iter().map(|n| n.split('!').next().unwrap()).collect();
    let mut out = Vec::new();
    for dll in dlls {
        let mut size: BTreeMap<String, String> = BTreeMap::new();
        // (a name no DLL has, as a lifted string can give: no table, as the script found none; never a path)
        let odd = dll.is_empty() || dll.contains(['/', '\\']) || dll.contains(char::is_whitespace) || dll.starts_with('.');
        if let Some(t) = if odd { None } else { table(dll)? } { for l in t.split('\n') { let f = fields(l); if !l.is_empty() { size.insert(field(&f, 1).to_string(), field(&f, 2).to_string()); } } }
        let crt = is_crt(dll);
        for line in &names {
            let mut a = line.split('!');
            if a.next() != Some(dll) { continue; }
            let n = a.next().unwrap_or("");
            if let Some(s) = size.get(n) { out.push(format!("{line} {s}")); }
            else if let Some(d) = decoration(n) { out.push(format!("{line} {d}")); }
            else if crt && !n.starts_with('?') { out.push(format!("{line} 0")); }
        }
    }
    Ok(out)
}
/// /@[0-9]+$/: the digits after the name's last "@"
fn decoration(n: &str) -> Option<&str> {
    let (_, d) = n.rsplit_once('@')?;
    (!d.is_empty() && d.bytes().all(|c| c.is_ascii_digit())).then_some(d)
}
/// /^(msvcrt?[0-9]*d?|ucrtbase|api-ms-win-crt-.*)\.dll$/
fn is_crt(dll: &str) -> bool {
    let Some(s) = dll.strip_suffix(".dll") else { return false };
    if s == "ucrtbase" || s.starts_with("api-ms-win-crt-") { return true; }
    let Some(s) = s.strip_prefix("msvcr") else { return false };
    let s = s.strip_prefix('t').unwrap_or(s);
    let s = s.trim_start_matches(|c: char| c.is_ascii_digit());
    s.is_empty() || s == "d"
}

/// The import table of an app's module (imports.gen.c), and its list of IMPs (imports.txt). `sources`: the runtime's
/// sources' text; `lifted`: the lifted C's files (app*.c) for a 32-bit app; `stdcall_txt`: rt/windows-x86/stdcall.txt
pub fn imports(bits: u32, sources: &[String], lifted: &[String], stdcall_txt: &str, table: &dyn Fn(&str) -> R<Option<String>>) -> R<(String, String)> {
    let (mut imp, mut alias) = (Vec::new(), Vec::new());
    for s in sources { grep_o(s, IMP, &mut imp); grep_o(s, ALIAS, &mut alias); }
    let imp: BTreeSet<String> = imp.into_iter().collect();
    let list: Vec<String> = imp.iter().map(|m| imp_line(m)).collect();
    let alias: BTreeSet<String> = alias.into_iter().collect();
    let mut c = String::from("#include \"rt.h\"\n");
    for l in &list { let f = fields(l); c.push_str(&format!("void imp_{}_{}(Cpu*);\n", field(&f, 1), field(&f, 2))); }
    c.push_str("typedef struct { const char *name; ImportFn fn; } ImportDef;\nconst ImportDef rt_import_table[] = {\n");
    for l in &list { let f = fields(l); c.push_str(&format!("  {{\"{0}.dll!{1}\", imp_{0}_{1}}},\n", field(&f, 1), field(&f, 2))); }
    c.push_str("};\nconst unsigned rt_import_table_count = sizeof rt_import_table / sizeof rt_import_table[0];\n");
    c.push_str("typedef struct { const char *name, *target; int bytes; } AliasDef;\nconst AliasDef rt_alias_table[] = {\n");
    for m in &alias { let l = alias_line(m); let f = fields(&l); c.push_str(&format!("  {{\"{}\", \"{}\", {}}},\n", field(&f, 1), field(&f, 2), field(&f, 3))); }
    c.push_str("  {0, 0, 0}};\nconst unsigned rt_alias_table_count = sizeof rt_alias_table / sizeof rt_alias_table[0] - 1;\n");
    c.push_str("typedef struct { const char *name; int bytes; } StdcallDef;\nconst StdcallDef rt_stdcall_table[] = {\n");
    if bits == 32 {
        let mut rows: Vec<String> = stdcall_txt.split_terminator('\n').filter(|l| !l.starts_with('#') && !l.bytes().all(|b| b == b' ')).map(String::from).collect();
        let mut names: Vec<String> = list.iter().map(|l| { let f = fields(l); format!("{}.dll!{}", field(&f, 1), field(&f, 2)) }).collect();
        for t in lifted { lifted_names(t, &mut names); }
        rows.extend(stdcall_sizes(&names, table)?);
        for r in rows { let f = fields(&r); c.push_str(&format!("  {{\"{}\", {}}},\n", field(&f, 1), field(&f, 2))); }
    }
    c.push_str("  {0, 0}};\nconst unsigned rt_stdcall_table_count = sizeof rt_stdcall_table / sizeof rt_stdcall_table[0] - 1;\n");
    Ok((list.iter().map(|l| format!("{l}\n")).collect(), c))
}
/// The lifted C of a folder (app*.c), by name
pub fn lifted_c(dir: &Path) -> R<Vec<String>> {
    let mut names: Vec<String> = io(std::fs::read_dir(dir), dir)?.filter_map(|e| e.ok()).map(|e| e.file_name().to_string_lossy().into_owned()).filter(|n| n.starts_with("app") && n.ends_with(".c")).collect();
    names.sort();
    names.iter().map(|n| { let p = dir.join(n); io(std::fs::read(&p), &p).map(|b| String::from_utf8_lossy(&b).into_owned()) }).collect()
}
/// The import table of the app lifted into `lifted`, with the runtime's sources `sources`, read from files
pub fn imports_of(root: &Path, bits: u32, lifted: &Path, sources: &[std::path::PathBuf], table: &dyn Fn(&str) -> R<Option<String>>) -> R<(String, String)> {
    let texts: Vec<String> = sources.iter().map(|p| io(std::fs::read(p), p).map(|b| String::from_utf8_lossy(&b).into_owned())).collect::<R<_>>()?;
    let (lifted, stdcall) = if bits == 32 {
        let f = root.join("rt/windows-x86/stdcall.txt");
        (lifted_c(lifted)?, io(std::fs::read_to_string(&f), &f)?)
    } else { (Vec::new(), String::new()) };
    imports(bits, &texts, &lifted, &stdcall, table)
}

/// The CPU feature bits of rt/rt.h's rt_cpu_features
const BITS: &[(&str, u32)] = &[("fpu", 1), ("tsc", 2), ("cx8", 4), ("cmov", 8), ("mmx", 0x10), ("fxsr", 0x20), ("sse", 0x40), ("sse2", 0x80), ("sse3", 0x100), ("ssse3", 0x200),
    ("sse4.1", 0x400), ("sse4.2", 0x800), ("popcnt", 0x1000), ("cx16", 0x2000), ("pclmul", 0x4000)];
/// recipe.gen.c: what an app's recipe says, for the runtime (rt/rt.h has the types): cpu.features (the virtual CPU;
/// without it, every feature the lifter supports), the registry (key, name, type, value), quirks.heap_fill,
/// run.display's size and refresh, quirks.vsync, quirks.longest_frame, quirks.pool_work_first, quirks.one_processor, quirks.opengl and quirks.ticks_at_once. `from` names the recipe's file in the first line; without a recipe, the
/// defaults
pub fn recipe_c(recipe: Option<&Value>, from: Option<&str>) -> R<String> {
    let null = Value::Null;
    let r = recipe.unwrap_or(&null);
    let mask = match r["cpu"]["features"].as_array() {
        None => BITS.iter().map(|b| b.1).sum::<u32>(),
        Some(fs) => {
            let names: Vec<String> = fs.iter().map(|f| f.as_str().map(String::from).unwrap_or_else(|| f.to_string())).collect();
            let unknown: Vec<&String> = names.iter().filter(|f| !BITS.iter().any(|b| b.0 == f.as_str())).collect();
            if !unknown.is_empty() {
                let mut known: Vec<&str> = BITS.iter().map(|b| b.0).collect(); known.sort();
                return Err(format!("pisco gen recipe: unknown CPU features {}; known: {}", py_list(&unknown.iter().map(|s| s.as_str()).collect::<Vec<_>>()), py_list(&known)));
            }
            names.iter().map(|f| BITS.iter().find(|b| b.0 == f).unwrap().1).sum()
        }
    };
    let cstr = |s: &str| format!("\"{}\"", s.replace('\\', "\\\\").replace('"', "\\\""));
    let mut c = format!("// @generated by pisco gen recipe{}. Do not edit.\n", match from { Some(f) => format!(" from {f}"), None => " (no recipe: the defaults)".into() });
    c.push_str("#include \"rt.h\"\n");
    c.push_str(&format!("const unsigned rt_cpu_features = {mask:#x};\n"));
    // cpu.processors: the processors the system reports to the app (one when the recipe says nothing)
    let processors = match &r["cpu"]["processors"] {
        Value::Null => 1,
        v => v.as_i64().filter(|n| (1..=32).contains(n)).ok_or(format!("pisco gen recipe: cpu.processors is 1 to 32, not {v}"))?,
    };
    c.push_str(&format!("const int rt_processors = {processors};\n"));
    let mut rows = Vec::new();
    for v in r["registry"].as_array().into_iter().flatten() {
        let sz = v["type"] == "sz";
        let s = |k: &str| v[k].as_str().map(String::from).unwrap_or_else(|| v[k].to_string());
        rows.push(format!("  {{{}, {}, {}, {}}},", cstr(&s("key")), cstr(&s("name")), if sz { cstr(&s("value")) } else { "0".into() }, if sz { "0".into() } else { s("value") }));
    }
    c.push_str(&format!("const RegistryValue rt_registry[] = {{\n{}\n  {{0, 0, 0, 0}}}};\n", rows.join("\n")));
    c.push_str(&format!("const unsigned rt_registry_count = {};\n", rows.len()));
    // [quirks] heap_fill = 0xCD: what a heap block the app did not ask to be zeroed holds (kernel32's HeapAlloc);
    // without it, whatever the runtime's allocator left there
    let fill = match &r["quirks"]["heap_fill"] {
        Value::Null => -1,
        Value::Number(n) if n.as_u64().is_some_and(|n| n <= 255) => n.as_u64().unwrap() as i64,
        v => return Err(format!("pisco gen recipe: quirks.heap_fill is a byte, not {v}")),
    };
    c.push_str(&format!("const int rt_heap_fill = {fill};\n"));
    // run.display's refresh (`<width>x<height>@<hz>`, 60 when it is not said: pisco has checked the form) and [quirks]
    // vsync = "forced": every present waits for the display's next vertical blank (rt/clock.c rt_clock_vblank_wait)
    let display = r["run"]["display"].as_str().unwrap_or("");
    let hz: i64 = match display.split('@').nth(1) { Some(h) => h.trim().parse().map_err(|_| format!("pisco gen recipe: run.display {display:?}: its refresh is not a number"))?, None => 60 };
    // run.display's size: the display's largest mode (0 x 0 when the recipe names no display)
    let (dw, dh) = if display.is_empty() { (0, 0) } else { let (w, h, _) = crate::recipe::display_mode(display).map_err(|e| format!("pisco gen recipe: run.display {e}"))?; (w, h) };
    let vsync = match &r["quirks"]["vsync"] { Value::Null => false, Value::String(s) if s == "forced" => true, v => return Err(format!("pisco gen recipe: quirks.vsync is \"forced\", not {v}")) };
    c.push_str(&format!("const int rt_display_hz = {hz};\nconst int rt_vsync_forced = {};\n", vsync as i32));
    c.push_str(&format!("const int rt_display_w = {dw}, rt_display_h = {dh};\n"));
    // [quirks] longest_frame = <ms>: the most of the host's clock that passes for the app between two presented frames
    // (rt/clock.c); 0 without it
    let longest = match &r["quirks"]["longest_frame"] {
        Value::Null => 0,
        v => v.as_i64().filter(|n| (1..=1000).contains(n)).ok_or(format!("pisco gen recipe: quirks.longest_frame is 1 to 1000 milliseconds, not {v}"))?,
    };
    c.push_str(&format!("const int rt_longest_frame = {longest};\n"));
    // [quirks] pool_work_first = <ms>: how long a call that gives work to the thread pool waits for the work's callback
    // to return (rt/kernel32.c); 0 without it
    let first = match &r["quirks"]["pool_work_first"] {
        Value::Null => 0,
        v => v.as_i64().filter(|n| (1..=1000).contains(n)).ok_or(format!("pisco gen recipe: quirks.pool_work_first is 1 to 1000 milliseconds, not {v}"))?,
    };
    c.push_str(&format!("const int rt_pool_work_first = {first};\n"));
    // [quirks] opengl = "2.1": the version of OpenGL the app is told, times ten (rt/windows-x86/opengl32.c)
    let opengl = match &r["quirks"]["opengl"] {
        serde_json::Value::Null => 11,
        v if v.as_str() == Some("2.1") => 21,
        v => return Err(format!("pisco gen recipe: quirks.opengl is \"2.1\", not {v}")),
    };
    c.push_str(&format!("const int rt_opengl = {opengl};\n"));
    // [quirks] one_processor = true: the app's code runs in one of its threads at a time (rt/process.c)
    let one = match &r["quirks"]["one_processor"] { Value::Null => false, Value::Bool(true) => true, v => return Err(format!("pisco gen recipe: quirks.one_processor is true, not {v}")) };
    c.push_str(&format!("const int rt_one_processor = {};\n", one as i32));
    // [quirks] ticks_at_once = <n>: how many of a DOS program's timer interrupts come together (rt/dos/irq.c); 1 without it
    let ticks = match &r["quirks"]["ticks_at_once"] {
        Value::Null => 1,
        v => v.as_i64().filter(|n| (2..=16).contains(n)).ok_or(format!("pisco gen recipe: quirks.ticks_at_once is 2 to 16, not {v}"))?,
    };
    c.push_str(&format!("const int rt_ticks_at_once = {ticks};\n"));
    Ok(c)
}
fn py_list(v: &[&str]) -> String { format!("[{}]", v.iter().map(|s| format!("'{s}'")).collect::<Vec<_>>().join(", ")) }
/// The lifter's options the recipe implies: `--builtin name.dll` for each `[dll] "name.dll" = "builtin"` (a shipped
/// DLL the runtime answers for)
pub fn lifter_options(recipe: &Value) -> String {
    let dlls = recipe["dll"].as_object().into_iter().flatten().filter(|(_, how)| *how == "builtin").map(|(n, _)| format!("--builtin {n}"));
    dlls.chain((recipe["cpu"]["ordered"] == true).then(|| "--ordered".to_string())).collect::<Vec<_>>().join(" ")
}

/// `pisco gen imports|recipe|lifter-options ...` (above). `table`: how a DLL's table is found (native.rs's)
pub fn cmd(root: &Path, args: &[String], table: &dyn Fn(&str) -> R<Option<String>>) -> R<()> {
    let usage = || "usage: pisco gen imports <guest bits> <lifted dir> <out.c> <runtime sources...> | pisco gen recipe [recipe.json] | pisco gen lifter-options <recipe.json>".to_string();
    let read_json = |f: &str| -> R<Value> { let p = Path::new(f); serde_json::from_slice(&io(std::fs::read(p), p)?).map_err(|e| format!("{f}: {e}")) };
    match args.first().map(String::as_str) {
        Some("imports") if args.len() >= 4 => {
            let bits: u32 = args[1].parse().map_err(|_| format!("{}: the guest's bits, 32 or 64", args[1]))?;
            let out = Path::new(&args[3]);
            let sources: Vec<std::path::PathBuf> = args[4..].iter().map(std::path::PathBuf::from).collect();
            let (list, c) = imports_of(root, bits, Path::new(&args[2]), &sources, table)?;
            let txt = out.parent().unwrap_or(Path::new(".")).join("imports.txt");
            io(std::fs::write(&txt, list), &txt)?;
            io(std::fs::write(out, c), out)
        }
        Some("recipe") if args.len() <= 2 => {
            let r = args.get(1).map(|f| read_json(f)).transpose()?;
            print!("{}", recipe_c(r.as_ref(), args.get(1).map(String::as_str))?);
            Ok(())
        }
        Some("lifter-options") if args.len() == 2 => { println!("{}", lifter_options(&read_json(&args[1])?)); Ok(()) }
        _ => Err(usage()),
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn imports_sorted_as_raw_text_then_rewritten() {
        // "IMP(a, z)" sorts before "IMP(ab, a)" as text (',' < 'b'), though "a z" would sort after "ab a"
        let src = "IMP(ab, a)\nx IMP(a,  z) y IMP(a, z)\nALIAS(k32, \"Foo\", foo_impl, -1)\n#define IMP(dll, name) ...\n".to_string();
        let (list, c) = imports(64, &[src], &[], "", &|_| Ok(None)).unwrap();
        assert_eq!(list, "a z\na z\nab a\ndll name\n");
        assert!(c.contains("  {\"k32.dll!Foo\", \"k32.dll!foo_impl\", -1},\n"), "{c}");
    }
    #[test]
    fn stdcall_sizes_as_the_script_gave_them() {
        let t = exports_table("lib.o:\n00000000 T _GetStdHandle@4\n00000000 T __imp__GetStdHandle@4\n         U _x\n00000000 T _abs\n");
        assert_eq!(t, "GetStdHandle 4\nabs 0\n");
        let names: Vec<String> = ["kernel32.dll!GetStdHandle", "kernel32.dll!Nope", "fmod.dll!_FSOUND_Init@12", "msvcrt.dll!printf", "msvcrt.dll!??2@YAPAXI@Z", "msvcr71.dll!puts"].map(String::from).to_vec();
        let got = stdcall_sizes(&names, &|d| Ok((d == "kernel32.dll").then(|| t.clone()))).unwrap();
        assert_eq!(got, ["fmod.dll!_FSOUND_Init@12 12", "kernel32.dll!GetStdHandle 4", "msvcr71.dll!puts 0", "msvcrt.dll!printf 0"]);
    }
    #[test]
    fn lifted_names_with_a_bang_and_a_comma_after() {
        let mut v = Vec::new();
        lifted_names("const char*const import_names[]={\"a.dll!F\",\"b.dll!G\",\"x\"};\nputs(\"hi!\");", &mut v);
        assert_eq!(v, ["a.dll!F", "b.dll!G"]);
    }
    #[test]
    fn recipe_defaults() {
        let c = recipe_c(None, None).unwrap();
        assert!(c.contains("rt_cpu_features = 0x7fff;") && c.contains("rt_registry[] = {\n\n  {0, 0, 0, 0}};") && c.contains("rt_display_hz = 60;"), "{c}");
        assert!(c.contains("rt_display_w = 0, rt_display_h = 0;") && c.contains("rt_processors = 1;"), "{c}");
    }
    #[test]
    fn recipe_ordered_is_a_lifter_option() {
        let j = |s: &str| lifter_options(&serde_json::from_str(s).unwrap());
        assert_eq!(j(r#"{"cpu":{"processors":4}}"#), "");
        assert_eq!(j(r#"{"cpu":{"ordered":true}}"#), "--ordered");
        assert_eq!(j(r#"{"cpu":{"ordered":true},"dll":{"a.dll":"builtin","b.dll":"native"}}"#), "--builtin a.dll --ordered");
    }
    #[test]
    fn recipe_processors() {
        let c = recipe_c(Some(&serde_json::json!({ "cpu": { "features": ["fpu"], "processors": 4 } })), None).unwrap();
        assert!(c.contains("rt_processors = 4;"), "{c}");
        assert!(recipe_c(Some(&serde_json::json!({ "cpu": { "processors": 0 } })), None).is_err());
        assert!(recipe_c(Some(&serde_json::json!({ "cpu": { "processors": 33 } })), None).is_err());
    }
    #[test]
    fn recipe_longest_frame() {
        let c = recipe_c(Some(&serde_json::json!({ "quirks": { "longest_frame": 50 } })), None).unwrap();
        assert!(c.contains("rt_longest_frame = 50;"), "{c}");
        assert!(recipe_c(None, None).unwrap().contains("rt_longest_frame = 0;"));
        assert!(recipe_c(Some(&serde_json::json!({ "quirks": { "longest_frame": 0 } })), None).is_err());
        assert!(recipe_c(Some(&serde_json::json!({ "quirks": { "longest_frame": 1001 } })), None).is_err());
    }
    #[test]
    fn recipe_one_processor() {
        assert!(recipe_c(Some(&serde_json::json!({ "quirks": { "one_processor": true } })), None).unwrap().contains("rt_one_processor = 1;"));
        assert!(recipe_c(None, None).unwrap().contains("rt_one_processor = 0;"));
        assert!(recipe_c(Some(&serde_json::json!({ "quirks": { "ticks_at_once": 5 } })), None).unwrap().contains("rt_ticks_at_once = 5;"));
        assert!(recipe_c(None, None).unwrap().contains("rt_ticks_at_once = 1;"));
        assert!(recipe_c(Some(&serde_json::json!({ "quirks": { "ticks_at_once": 1 } })), None).is_err());
        assert!(recipe_c(Some(&serde_json::json!({ "quirks": { "one_processor": 1 } })), None).is_err());
    }
    #[test]
    fn recipe_pool_work_first() {
        let c = recipe_c(Some(&serde_json::json!({ "quirks": { "pool_work_first": 100 } })), None).unwrap();
        assert!(c.contains("rt_pool_work_first = 100;"), "{c}");
        assert!(recipe_c(None, None).unwrap().contains("rt_pool_work_first = 0;"));
        assert!(recipe_c(Some(&serde_json::json!({ "quirks": { "pool_work_first": 0 } })), None).is_err());
        assert!(recipe_c(Some(&serde_json::json!({ "quirks": { "pool_work_first": 1001 } })), None).is_err());
    }
    #[test]
    fn recipe_opengl() {
        let c = recipe_c(Some(&serde_json::json!({ "quirks": { "opengl": "2.1" } })), None).unwrap();
        assert!(c.contains("rt_opengl = 21;"), "{c}");
        assert!(recipe_c(None, None).unwrap().contains("rt_opengl = 11;"));
        assert!(recipe_c(Some(&serde_json::json!({ "quirks": { "opengl": "3.0" } })), None).is_err());
    }
    #[test]
    fn recipe_display() {
        let r = serde_json::json!({ "run": { "display": "1280x720@75" } });
        let c = recipe_c(Some(&r), None).unwrap();
        assert!(c.contains("rt_display_hz = 75;") && c.contains("rt_display_w = 1280, rt_display_h = 720;"), "{c}");
        let r = serde_json::json!({ "run": { "display": "640x480" } });
        let c = recipe_c(Some(&r), None).unwrap();
        assert!(c.contains("rt_display_hz = 60;") && c.contains("rt_display_w = 640, rt_display_h = 480;"), "{c}");
    }
}
