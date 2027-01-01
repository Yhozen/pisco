// SPDX-License-Identifier: GPL-2.0-or-later
// Recipes (recipes/<app>/recipe.toml, docs/spec/recipe.md) and the bases they start FROM (bases/<name>/<version>/base.toml).
// docs/images.md has the reference of both.
#![deny(clippy::disallowed_methods)]
use std::collections::BTreeMap;
use std::path::{Path, PathBuf};
use toml::{Table, Value};

pub type R<T> = Result<T, String>;

#[derive(Clone, Debug, PartialEq)]
pub enum RegData { Dword(u32), Sz(String) }
#[derive(Clone, Debug)]
pub struct RegValue { pub key: String, pub name: String, pub data: RegData }

/// What pins an input (docs/spec/recipe.md#inputs)
#[derive(Clone, Debug)]
pub enum Pin { Sha256(Vec<String>), BuiltBy(String), Unpinned(String) }
/// [[input]]: a file or folder the user supplies
#[derive(Clone, Debug)]
pub struct Input { pub id: String, pub folder: bool, pub file: String, pub files: Option<Vec<String>>, pub pin: Pin,
    /// where a builder may fetch it, tried in order (a pinned file input only: docs/spec/recipe.md#inputs)
    pub urls: Vec<String>,
    /// its size in bytes, as its publisher's server should say it (a pinned file input only)
    pub size: Option<u64>,
    /// for a person: where it comes from
    pub where_: Option<String>,
    /// [input.steam]: the Steam app that ships it, where a builder may find it on the person's computer
    /// (docs/spec/recipe.md#steam)
    pub steam: Option<SteamRef>,
    /// [[input.beside]]: the files the input reads beside it (an installer's .bin slices), each pinned
    /// (docs/spec/recipe.md#files-beside-an-input)
    pub beside: Vec<Beside> }
/// [[input.beside]]: a file an input reads beside it, by its name there, its size and its sha256
#[derive(Clone, Debug)]
pub struct Beside { pub file: String, pub size: u64, pub sha256: String }
/// [input.steam]: the input as a Steam app ships it. A builder may look for it in the person's Steam libraries; what it
/// finds there is checked as any input is
#[derive(Clone, Debug)]
pub struct SteamRef {
    /// the app's id on Steam (its store page's number)
    pub app: u64,
    /// the depot that holds the input, for an app downloaded with Steam's console (download_depot)
    pub depot: Option<u64>,
    /// the depot's manifest the recipe was checked with: download_depot fetches that version
    pub manifest: Option<String>,
    /// the input, below the app's folder ("/" between names, found without regard to case); "" the folder itself
    pub path: String }
/// The recipe's steps as pisco runs them: the first ([[extract]] innosetup, zip, wise, installshield-setup, file or folder) with what
/// follows it (installshield, cab, copy)
pub struct Source { pub extract: String, pub app: Option<String>,
    /// innosetup: where the installer's other folders go ('-': not placed)
    pub map: BTreeMap<String, String>, pub cabs: Vec<Cab>,
    /// innosetup: the language of a GOG Galaxy installer's files that differ by language (None: en-US)
    pub language: Option<String>,
    pub root: Option<String>, pub adds: Vec<Add>,
    /// zip: only these files and folders of the archive (below `root`), with the archive's layout below them
    pub only: Vec<String>,
    /// [source.installshield] groups: where each file group of an InstallShield setup inside the installer
    /// goes, below the app's folder ("" the folder itself, "-" not installed); InstallShield's own script says
    /// it, and is not read
    pub installshield: Option<BTreeMap<String, String>> }
/// [[extract]] copy: the files of a folder input that the app needs and its download does not carry (Microsoft's
/// C++ runtime DLLs beside an app built with /MD), from the folder named on the command line (`pisco build --input
/// <id>=<folder>`, or --with) or by the environment variable <ID>, put in a folder of C:
pub struct Add { pub from: String, pub files: Vec<String>, pub to: String, pub pin: Pin }
/// [[extract]] cab: files taken out of a cabinet (read inside pisco), put in a folder of C:. `cab`: its place among the
/// installer's files; or `input`: the file input that is the cabinet, by its id
pub struct Cab { pub cab: String, pub input: Option<String>, pub files: Vec<String>, pub to: String }
pub struct Recipe {
    pub dir: PathBuf, pub name: String, pub from: String, pub platform: String, pub libraries: Vec<String>, pub source: Source,
    pub display_name: Option<String>, pub version: Option<String>, pub revision: Option<i64>,
    pub inputs: Vec<Input>, pub primary: Input,
    pub exe: String, pub display: Option<String>, pub args: Vec<String>,
    /// [run] native: the app gains from the native host (a window of its own, ray queries), and its arguments there
    pub native: Option<Vec<String>>,
    /// [run] starts: other ways to start the app, beside run.args (docs/spec/recipe.md#starts)
    pub starts: Vec<Start>,
    /// [run] cwd: a Windows app's current folder at its start, a folder of C: (none: C:\title, the exe's folder)
    pub cwd: Option<String>,
    /// run.blaster (dos): the sound card, as the DOS environment's BLASTER says it
    pub blaster: Option<String>,
    /// run.env (dos): variables of the DOS environment
    pub env: BTreeMap<String, String>,
    pub cpu: Option<Vec<String>>, pub dll: BTreeMap<String, String>, pub registry: Vec<RegValue>,
    pub processors: Option<u32>, // cpu.processors: the processors Windows reports to the app (one when not said)
    pub ordered: bool, // cpu.ordered: the app's loads and stores stay in the order its code has them
    pub split: usize, pub entries: Vec<u64>, pub base_address: Option<u64>, pub opt: String,
    /// [hints.pisco] width: the module's memory, "wasm32" (the default: at most 4 GiB) or "wasm64" (Memory64, up to
    /// 16 GiB: a 64-bit Windows app on base/windows-x64; docs/memory.md)
    pub width: String,
    /// [code] load: DLLs the app loads itself (LoadLibrary), lifted with it: by their path below the exe's folder, or
    /// by their whole path where they are elsewhere (loaded)
    pub load: Vec<String>,
    /// [files]: small text files a setup step would write (settings), by their place on C:
    pub files: BTreeMap<String, String>,
    /// [permissions] network: the app may be given a network (docs/spec/recipe.md#permissions)
    pub network: bool,
    pub heap_fill: Option<u8>, // [quirks] heap_fill: the byte a heap block the app did not ask to be zeroed holds
    /// [quirks] vsync = "forced": every present waits for the display's next vertical blank, whatever interval the app
    /// asked for (base/windows-x86's Direct3D 9); the display's refresh is run.display's `@<hz>`
    pub vsync_forced: bool,
    /// [quirks] longest_frame = <ms>: on the host's clock no more than that much of the app's time passes between two
    /// presented frames (the Windows bases; rt/clock.c)
    pub longest_frame: Option<u32>,
    /// [quirks] pool_work_first = <ms>: a call that gives work to the thread pool returns when the work's callback has
    /// returned, or after that much time (the Windows bases; rt/kernel32.c)
    pub pool_work_first: Option<u32>,
    /// [quirks] ticks_at_once = <n>: a DOS program's timer interrupts come so many together (rt/dos/irq.c)
    pub ticks_at_once: Option<u32>,
    /// [quirks] opengl = "2.1": the app is told of OpenGL 2.1, GLSL 1.20 and framebuffer objects, not of 1.1
    /// (base/windows-x86's opengl32)
    pub opengl_21: bool,
    /// [quirks] one_processor = true: the app's code runs in one of its threads at a time (base/windows-x86; rt/process.c)
    pub one_processor: bool,
    pub shaders: Option<Shaders>,
    /// [shaders] translate: the app's own shader bytecode (an engine's shader cache), by its place on the drive: each
    /// file, or every file below each folder, translated to WGSL when the image is built (docs/spec/recipe.md#shaders)
    pub translate: Vec<String>,
    /// [shaders] without: shaders among them, by digest, that the app never uses and that have no translation
    pub without: Vec<String>,
    /// [shaders] pipelines: a file of the recipe, a record of the pipelines a run of the app drew with (shader digests
    /// and pipeline state, web/gpu/pipelines.js), shipped as `shaders/pipelines.txt`: the page makes them at the start
    /// (docs/spec/recipe.md#shaders)
    pub pipelines: Option<String>,
    /// [shaders] pipeline_wait: how long a frame may take, in ms from the last one shown, while the page waits for the
    /// pipelines its draws need; past it, a draw whose pipeline is not made is not drawn (0: never waited for). The
    /// image's default for the page's &pipelines= (web/gpu/pipelines.js); none: a frame waits for all of them
    pub pipeline_wait: Option<u32>,
    /// the library `steam`: the app the game asks the local Steam client about, the `app` of the [input.steam] beside a
    /// sha256 (docs/spec/recipe.md#a-game-that-asks-steam). The image's config carries it as run.steam_app
    pub steam_app: Option<u32>,
}
/// [warmup]: the HLSL an app compiles at run time (D3DCompile), compiled when the image is built: the image is run
/// once in Node for `frames` frames (with the `session`, if one is given), the sources it logged are compiled with
/// dxc and translated, and the results become a layer of the image (docs/images.md)
pub struct Shaders { pub frames: u64, pub session: Option<String> }
pub struct Library { pub description: String, pub sources: Vec<String>, pub provides: Vec<String> }
pub struct Base {
    pub dir: PathBuf, pub name: String, pub version: i64, pub architecture: String, pub os: String,
    pub platform: String, pub stability: String, pub provides: Vec<String>,
    pub cpu: Vec<String>, pub sources: Vec<String>, pub opt: String, pub registry: Vec<RegValue>,
    pub files_dir: PathBuf, pub dirs: Vec<String>, pub fonts: BTreeMap<String, String>, pub system32: String,
    pub libraries: BTreeMap<String, Library>,
}
impl Base { pub fn reference(&self) -> String { format!("{}:{}", self.name, self.version) } }

fn load(path: &Path) -> R<Table> {
    let text = std::fs::read_to_string(path).map_err(|e| format!("{}: {e}", path.display()))?;
    text.parse::<Table>().map_err(|e| format!("{}: {e}", path.display()))
}
fn s(t: &Table, k: &str) -> Option<String> { t.get(k).and_then(|v| v.as_str()).map(|s| s.to_string()) }
fn strs(t: &Table, k: &str) -> R<Option<Vec<String>>> {
    match t.get(k) {
        None => Ok(None),
        Some(Value::Array(a)) => a.iter().map(|v| v.as_str().map(|s| s.to_string()).ok_or(format!("{k}: a list of strings"))).collect::<R<Vec<_>>>().map(Some),
        Some(_) => Err(format!("{k}: a list of strings")),
    }
}
fn table<'a>(t: &'a Table, k: &str) -> R<Option<&'a Table>> {
    match t.get(k) { None => Ok(None), Some(Value::Table(x)) => Ok(Some(x)), Some(_) => Err(format!("[{k}] must be a table")) }
}
fn int(v: &Value, what: &str) -> R<u64> {
    match v { Value::Integer(i) if *i >= 0 => Ok(*i as u64), Value::String(x) => u64::from_str_radix(x.trim_start_matches("0x"), 16).map_err(|_| format!("{what}: {x} is not hex")), _ => Err(format!("{what}: a number")) }
}

/// A registry table: 'HKLM\Key' = { Name = 1, Other = "text" }, roots written short or long
pub fn registry(t: Option<&Table>) -> R<Vec<RegValue>> {
    let mut out = Vec::new();
    for (key, values) in t.into_iter().flatten() {
        let (root, rest) = key.split_once('\\').unwrap_or((key.as_str(), ""));
        let root = match root.to_ascii_uppercase().as_str() {
            "HKLM" | "HKEY_LOCAL_MACHINE" => "HKEY_LOCAL_MACHINE", "HKCU" | "HKEY_CURRENT_USER" => "HKEY_CURRENT_USER",
            "HKCR" | "HKEY_CLASSES_ROOT" => "HKEY_CLASSES_ROOT", "HKU" | "HKEY_USERS" => "HKEY_USERS",
            r => return Err(format!("registry: {r} is not a root key (HKLM, HKCU, HKCR, HKU)")),
        };
        let full = if rest.is_empty() { root.to_string() } else { format!("{root}\\{}", rest.trim_matches('\\')) };
        let Value::Table(vals) = values else { return Err(format!("registry: '{key}' = {{ Name = value, ... }}")) };
        for (name, v) in vals {
            let data = match v {
                Value::Integer(i) if (0..=u32::MAX as i64).contains(i) => RegData::Dword(*i as u32),
                Value::String(x) => RegData::Sz(x.clone()),
                _ => return Err(format!("registry: {key}\\{name}: a number (REG_DWORD, 0 to 4294967295) or a string (REG_SZ)")),
            };
            if full.contains('\t') || name.contains('\t') || matches!(&data, RegData::Sz(x) if x.contains('\n') || x.contains('\t')) { return Err(format!("registry: {key}\\{name}: no tabs or line breaks")); }
            out.push(RegValue { key: full.clone(), name: name.clone(), data });
        }
    }
    Ok(out)
}
/// Values of `over` replace those of `base` with the same key and name (without regard to case); sorted
pub fn merge_registry(base: &[RegValue], over: &[RegValue]) -> Vec<RegValue> {
    let mut m: BTreeMap<(String, String), RegValue> = BTreeMap::new();
    for v in base.iter().chain(over) { m.insert((v.key.to_ascii_lowercase(), v.name.to_ascii_lowercase()), v.clone()); }
    m.into_values().collect()
}

/// 'C:\Program Files\X' -> "Program Files/X"; a Linux app's '/usr/bin/x' -> "usr/bin/x" (its root is the drive)
pub fn drive_path(p: &str) -> R<String> {
    if p.starts_with('/') { return Ok(p.split('/').filter(|s| !s.is_empty() && *s != ".").collect::<Vec<_>>().join("/")); }
    let rest = p.strip_prefix("C:\\").or_else(|| p.strip_prefix("c:\\")).ok_or(format!("{p}: a path on C:\\ (or, for a Linux app, from /) is expected"))?;
    Ok(rest.split('\\').filter(|s| !s.is_empty()).collect::<Vec<_>>().join("/"))
}

/// What a [code] load entry names: the file on the app's drive, and the name its module gets from the lifter. That is its
/// path below the exe's folder, or "c:/..." where the entry is a whole path ("C:\\..."): an engine keeps its plugins' DLLs
/// in folders of their own. (The runtime makes the path an app is told of either: rt/kernel32.c module_path_of)
pub fn loaded(exe: &str, l: &str) -> R<(String, String)> {
    if l.contains(':') {
        let p = drive_path(l)?;
        if l.contains('/') || p.is_empty() || l[3..].split('\\').any(|x| x.is_empty() || x == "." || x == "..") { return Err(format!("{l}: a file's whole path, as 'C:\\Games\\X\\y.dll'")); }
        return Ok((p.clone(), format!("c:/{p}")));
    }
    let rel = l.replace('\\', "/");
    let dir = drive_path(exe)?.rsplit_once('/').map(|x| x.0.to_string()).unwrap_or_default();
    Ok((if dir.is_empty() { rel.clone() } else { format!("{dir}/{rel}") }, rel))
}
/// The way from the exe's folder to a file of the drive ("../Plugins/x.dll"), for an app that is no image yet
pub fn from_exe(exe: &str, file: &str) -> R<String> {
    let exe = drive_path(exe)?;
    let (a, b): (Vec<&str>, Vec<&str>) = (exe.split('/').collect(), file.split('/').collect());
    let folders = a.len() - 1;
    let same = a[..folders].iter().zip(&b).take_while(|(x, y)| x.eq_ignore_ascii_case(y)).count();
    Ok("../".repeat(folders - same) + &b[same..].join("/"))
}

/// One more way to start an app in a page: what it is called there, its arguments in place of run.args, and the WebGPU
/// features a browser must have for it
#[derive(Debug, Clone, PartialEq)]
pub struct Start { pub id: String, pub title: String, pub args: Vec<String>, pub needs: Vec<String> }
impl Start { pub fn json(&self) -> serde_json::Value { serde_json::json!({ "id": self.id, "title": self.title, "args": self.args, "needs": self.needs }) } }
/// Every key a recipe of schema 1 may have, "table.key" (docs/spec/recipe.md has the same list: tests/run.sh spec)
pub const KEYS: &[&str] = &["schema", "name", "from", "libraries",
    "about.display_name", "about.version", "about.revision", "about.notes",
    "input.id", "input.kind", "input.file", "input.files", "input.sha256", "input.built_by", "input.unpinned", "input.url", "input.size", "input.where", "input.steam", "input.beside",
    "extract.kind", "extract.input", "extract.app", "extract.map", "extract.language", "extract.root", "extract.groups", "extract.from", "extract.files", "extract.to",
    "run.exe", "run.cwd", "run.display", "run.args", "run.env", "run.blaster", "run.native", "run.starts",
    "cpu.features", "cpu.processors", "cpu.ordered", "dll", "registry", "files", "quirks",
    "code.entries", "code.base", "code.load", "warmup.frames", "warmup.session", "shaders.translate", "shaders.without", "shaders.pipelines", "shaders.pipeline_wait", "permissions.network", "hints"];
/// [run] starts, each { id, title, args, needs }
fn starts(run: &toml::Table, at: &dyn std::fmt::Display) -> R<Vec<Start>> {
    let Some(v) = run.get("starts") else { return Ok(Vec::new()) };
    if s(run, "display").is_none() { return Err(format!("{at}: run.starts: for an app that draws (run.display)")); }
    let list = v.as_array().filter(|l| !l.is_empty()).ok_or(format!("{at}: run.starts: a list of {{ id, title, args }}"))?;
    let mut out: Vec<Start> = Vec::new();
    for x in list {
        let t = x.as_table().ok_or(format!("{at}: run.starts: each is a table {{ id, title, args }}"))?;
        if let Some(k) = t.keys().find(|k| !["id", "title", "args", "needs"].contains(&k.as_str())) { return Err(format!("{at}: run.starts: {k} is not a key of a start (id, title, args, needs)")); }
        let id = s(t, "id").filter(|i| !i.is_empty() && i.len() <= 32 && i.bytes().all(|b| b.is_ascii_lowercase() || b.is_ascii_digit() || b == b'-')).ok_or(format!("{at}: run.starts: id: a-z, 0-9 and -, at most 32"))?;
        let title = s(t, "title").filter(|n| !n.trim().is_empty() && n.chars().count() <= 60 && !n.chars().any(char::is_control)).ok_or(format!("{at}: run.starts: {id}: title: what it is called, at most 60 characters"))?;
        let args = strs(t, "args")?.filter(|a| !a.is_empty()).ok_or(format!("{at}: run.starts: {id}: args: its arguments"))?;
        let needs = strs(t, "needs")?.unwrap_or_default();
        if let Some(n) = needs.iter().find(|n| n.is_empty() || !n.bytes().all(|b| b.is_ascii_lowercase() || b.is_ascii_digit() || b == b'-')) { return Err(format!("{at}: run.starts: {id}: needs: \"{n}\" is no name of a WebGPU feature")); }
        if out.iter().any(|o| o.id == id) { return Err(format!("{at}: run.starts: {id} is there twice")); }
        out.push(Start { id: id.to_string(), title: title.to_string(), args, needs });
    }
    Ok(out)
}
/// [hints.pisco] opt as clang's arguments: its level (-O0 to -O3, -Os, -Oz), then any of LLVM's own options, each as
/// `-mllvm -<name>` or `-mllvm -<name>=<value>` (ezEngine's recipes turn off GVN's memory dependence, which is most
/// of their build's time: docs/ezengine.md). Nothing else: a recipe does not choose clang's other arguments.
pub fn opt_words(opt: &str) -> R<Vec<String>> {
    let w: Vec<&str> = opt.split_whitespace().collect();
    let level = |x: &str| matches!(x, "-O0" | "-O1" | "-O2" | "-O3" | "-Os" | "-Oz");
    let llvm = |x: &str| x.len() > 1 && x.starts_with('-') && x[1..].chars().all(|c| c.is_ascii_alphanumeric() || matches!(c, '-' | '_' | '=' | '.'));
    if w.is_empty() || !level(w[0]) { return Err(format!("\"{opt}\": clang's level first (-O0 to -O3, -Os, -Oz)")); }
    if w.len() % 2 == 0 || w[1..].chunks(2).any(|c| c[0] != "-mllvm" || !llvm(c[1])) { return Err(format!("\"{opt}\": after the level, LLVM's options as -mllvm -<name>=<value>")); }
    Ok(w.into_iter().map(String::from).collect())
}
/// run.display: `<width>x<height>`, or `<width>x<height>@<hz>` with the display's refresh in Hz (1 to 1000; 60 when
/// it is not said): (width, height, refresh)
pub fn display_mode(d: &str) -> R<(u32, u32, u32)> {
    let form = || format!("\"{d}\": <width>x<height>, or <width>x<height>@<hz>");
    let num = |x: &str| if !x.is_empty() && x.bytes().all(|b| b.is_ascii_digit()) { x.parse::<u32>().ok() } else { None };
    let (size, hz) = match d.split_once('@') { Some((a, b)) => (a, Some(b)), None => (d, None) };
    let (w, h) = size.split_once('x').ok_or_else(form)?;
    let (w, h) = (num(w).ok_or_else(form)?, num(h).ok_or_else(form)?);
    let hz = match hz { None => 60, Some(x) => num(x).ok_or_else(form)? };
    if !(1..=1000).contains(&hz) { return Err(format!("\"{d}\": a refresh of 1 to 1000 Hz")); }
    Ok((w, h, hz))
}
/// run.blaster: the settings of a Sound Blaster 16, each once and in this order, as Creative's setup writes them
pub fn sound_blaster_16(b: &str) -> bool {
    let w: Vec<&str> = b.split(' ').collect();
    let one = |k: usize, of: &[&str]| of.contains(&w[k]);
    w.len() == 5 && one(0, &["A220", "A240", "A260", "A280"]) && one(1, &["I5", "I7", "I10"]) && one(2, &["D0", "D1", "D3"]) && one(3, &["H5", "H6", "H7"]) && w[4] == "T6"
}
/// pisco's own options, [hints.pisco] (docs/spec/recipe.md)
pub const HINTS: &[&str] = &["split", "opt", "width"];
/// The keys of [input.steam] (docs/spec/recipe.md#steam)
pub const STEAM_KEYS: &[&str] = &["app", "depot", "manifest", "path"];
/// The keys of [[input.beside]] (docs/spec/recipe.md#files-beside-an-input)
pub const BESIDE_KEYS: &[&str] = &["file", "size", "sha256"];
pub const EXTRACT_KINDS: &[&str] = &["innosetup", "zip", "wise", "installshield-setup", "installshield", "file", "folder", "cab", "copy"];
pub const DLL_CHOICES: &[&str] = &["native", "builtin"];
pub const QUIRKS: &[&str] = &["heap_fill", "longest_frame", "one_processor", "opengl", "pool_work_first", "ticks_at_once", "vsync"];
impl Recipe {
    /// [quirks] as gen.rs's recipe_c reads it: the one place, for `pisco recipe --json` and for `pisco build`
    pub fn quirks_json(&self) -> serde_json::Value {
        serde_json::json!({ "heap_fill": self.heap_fill, "longest_frame": self.longest_frame, "one_processor": self.one_processor.then_some(true), "opengl": self.opengl_21.then_some("2.1"), "pool_work_first": self.pool_work_first, "ticks_at_once": self.ticks_at_once, "vsync": self.vsync_forced.then_some("forced") })
    }
}
/// The CPU features a recipe may name (crates/pisco/src/gen.rs has their bits)
pub const CPU_FEATURES: &[&str] = &["fpu", "tsc", "cx8", "cmov", "mmx", "fxsr", "sse", "sse2", "sse3", "ssse3", "sse4.1", "sse4.2", "popcnt", "cx16", "pclmul"];

/// A table's keys, each one of `known` (keys of KEYS under `prefix`); the message lists them
fn only(t: &Table, prefix: &str, what: &str) -> R<()> {
    let known: Vec<&str> = KEYS.iter().filter_map(|k| if prefix.is_empty() { Some(k.split('.').next().unwrap()) } else { k.strip_prefix(&format!("{prefix}.")) }).collect();
    for k in t.keys() {
        if !known.contains(&k.as_str()) {
            let mut list = known.clone(); list.dedup();
            return Err(format!("{what}: {k} is not a key of {} (schema 1 knows {})", if prefix.is_empty() { "a recipe".to_string() } else { format!("[{prefix}]") }, list.join(", ")));
        }
    }
    Ok(())
}
fn slug(x: &str) -> bool { !x.is_empty() && x.bytes().all(|b| b.is_ascii_lowercase() || b.is_ascii_digit() || b == b'-') }
fn sha_list(v: &Value, what: &str) -> R<Vec<String>> {
    let list = match v { Value::String(x) => vec![x.clone()], Value::Array(a) => a.iter().map(|x| x.as_str().map(String::from).ok_or(format!("{what}: strings"))).collect::<R<_>>()?, _ => return Err(format!("{what}: a sha256, or a list of them")) };
    let list: Vec<String> = list.into_iter().map(|x| x.trim_start_matches("sha256:").to_ascii_lowercase()).collect();
    if list.is_empty() || list.iter().any(|x| x.len() != 64 || !x.bytes().all(|b| b.is_ascii_hexdigit())) { return Err(format!("{what}: 64 hex digits")); }
    Ok(list)
}
/// [input.steam]: { app, depot, manifest, path }
fn steam_ref(v: &Value, what: &str) -> R<SteamRef> {
    let t = v.as_table().ok_or(format!("{what}: a table ({})", STEAM_KEYS.join(", ")))?;
    if let Some(k) = t.keys().find(|k| !STEAM_KEYS.contains(&k.as_str())) { return Err(format!("{what}: {k} is not a key of it ({})", STEAM_KEYS.join(", "))); }
    let id = |k: &str| -> R<Option<u64>> { match t.get(k) { None => Ok(None), Some(Value::Integer(n)) if *n > 0 => Ok(Some(*n as u64)), Some(_) => Err(format!("{what}: {k}: a positive integer")) } };
    let app = id("app")?.ok_or(format!("{what}: app, the app's id on Steam, is required"))?;
    let depot = id("depot")?;
    let manifest = match t.get("manifest") {
        None => None,
        Some(Value::String(m)) if !m.is_empty() && m.bytes().all(|b| b.is_ascii_digit()) => Some(m.clone()),
        Some(_) => return Err(format!("{what}: manifest: the manifest's id, a string of digits (it does not fit TOML's integers)")),
    };
    if manifest.is_some() && depot.is_none() { return Err(format!("{what}: manifest is a depot's: say depot too")); }
    let path = match t.get("path") { None => String::new(), Some(Value::String(p)) => p.clone(), Some(_) => return Err(format!("{what}: path: a string")) };
    if path.starts_with('/') || path.contains('\\') || path.split('/').any(|c| c == "..") { return Err(format!("{what}: path = \"{path}\": below the app's folder, names with / between them")); }
    Ok(SteamRef { app, depot, manifest, path: path.trim_end_matches('/').to_string() })
}
/// The app a recipe with the library `steam` is about: the one its pinned inputs name. It stands beside the sha256 of
/// the game's own files, so an image built from them asks Steam about that game and no other
fn steam_app(inputs: &[Input]) -> R<u32> {
    let mut apps: Vec<u64> = inputs.iter().filter(|i| matches!(i.pin, Pin::Sha256(_))).filter_map(|i| i.steam.as_ref()).map(|s| s.app).collect();
    apps.sort_unstable(); apps.dedup();
    match apps[..] {
        [a] => u32::try_from(a).map_err(|_| format!("app {a}: an app's id on Steam is below 2^32")),
        [] => Err("the game asks Steam about its app: an input pinned by its sha256 must say which, steam = { app = <id> }".into()),
        _ => Err(format!("the pinned inputs name more than one Steam app ({}): the game asks about one", apps.iter().map(u64::to_string).collect::<Vec<_>>().join(", "))),
    }
}
/// [[input.beside]]: { file, size, sha256 }, each required: a file by its name beside the input (no folder), its size in
/// bytes and its one sha256
fn beside(v: &Value, what: &str) -> R<Vec<Beside>> {
    let list = v.as_array().ok_or(format!("{what}: a list of tables, [[input.beside]] ({})", BESIDE_KEYS.join(", ")))?;
    let mut out: Vec<Beside> = Vec::new();
    for b in list {
        let t = b.as_table().ok_or(format!("{what}: tables, each {{ {} }}", BESIDE_KEYS.join(", ")))?;
        if let Some(k) = t.keys().find(|k| !BESIDE_KEYS.contains(&k.as_str())) { return Err(format!("{what}: {k} is not a key of it ({})", BESIDE_KEYS.join(", "))); }
        let file = match t.get("file") { Some(Value::String(f)) => f.clone(), _ => return Err(format!("{what}: file, the file's name beside the input, is required")) };
        if file.is_empty() || file.contains(['/', '\\', ':']) || file == "." || file == ".." { return Err(format!("{what}: file = \"{file}\": a name in the input's folder, not a path")); }
        let size = match t.get("size") { Some(Value::Integer(n)) if *n > 0 => *n as u64, _ => return Err(format!("{what}: {file}: size, its size in bytes, is required")) };
        let sha256 = match t.get("sha256") { Some(Value::String(_)) => sha_list(&t["sha256"], &format!("{what}: {file}: sha256"))?.remove(0), _ => return Err(format!("{what}: {file}: sha256, one sha256 (64 hex digits), is required")) };
        if out.iter().any(|o| o.file.eq_ignore_ascii_case(&file)) { return Err(format!("{what}: {file} is named twice")); }
        out.push(Beside { file, size, sha256 });
    }
    Ok(out)
}
/// The platform a base imitates, from its name (the [run] keys depend on it)
pub fn platform_of(from: &str) -> &str {
    from.strip_prefix("base/").and_then(|x| x.split(':').next()).unwrap_or("")
}

pub fn load_recipe(dir: &Path) -> R<Recipe> {
    let path = if dir.is_dir() { dir.join("recipe.toml") } else { dir.to_path_buf() };
    if !path.is_file() && path.with_file_name("title.toml").is_file() { return Err(format!("{}: a recipe is recipe.toml now (git mv title.toml recipe.toml)", path.with_file_name("title.toml").display())); }
    let t = load(&path)?;
    let at = path.display().to_string();
    let dir = path.parent().unwrap().to_path_buf();
    match t.get("schema") {
        Some(Value::Integer(1)) => {}
        Some(v) => return Err(format!("{at}: schema = {}: this pisco reads recipes of schema 1 (docs/spec/recipe.md)", match v { Value::Integer(i) => i.to_string(), other => format!("a {}", other.type_str()) })),
        None => return Err(format!("{at}: no schema: a recipe starts with `schema = 1` (docs/spec/recipe.md)")),
    }
    only(&t, "", &at)?;
    let name = s(&t, "name").ok_or(format!("{at}: no name"))?;
    if !slug(&name) { return Err(format!("{at}: name = \"{name}\": lower-case letters, digits and -")); }
    let from = s(&t, "from").ok_or(format!("{at}: no from (a base, e.g. \"base/windows-x86:1\")"))?;
    let platform = platform_of(&from).to_string();
    for k in ["about", "run", "cpu", "code", "warmup", "shaders", "permissions"] { if let Some(x) = table(&t, k)? { only(x, k, &at)?; } }
    let about = table(&t, "about")?.cloned().unwrap_or_default();
    if let Some(v) = about.get("revision") { if !matches!(v, Value::Integer(n) if *n >= 1) { return Err(format!("{at}: about.revision: an integer from 1")); } }
    for k in ["display_name", "version", "notes"] { if about.get(k).is_some_and(|v| !v.is_str()) { return Err(format!("{at}: about.{k}: a string")); } }

    // [[input]]
    let mut inputs: Vec<Input> = Vec::new();
    for v in t.get("input").map(|v| v.as_array().cloned().ok_or(format!("{at}: [[input]]: an array of tables"))).transpose()?.unwrap_or_default() {
        let i = v.as_table().ok_or(format!("{at}: [[input]]: tables"))?;
        only(i, "input", &at)?;
        let id = s(i, "id").ok_or(format!("{at}: an [[input]] without id"))?;
        if !slug(&id) { return Err(format!("{at}: input id \"{id}\": lower-case letters, digits and -")); }
        if inputs.iter().any(|x| x.id == id) { return Err(format!("{at}: two inputs are \"{id}\"")); }
        let kind = s(i, "kind").unwrap_or("file".into());
        if kind != "file" && kind != "folder" { return Err(format!("{at}: input {id}: kind = \"{kind}\": \"file\" or \"folder\"")); }
        let files = strs(i, "files")?.map(|l| l.into_iter().map(|f| f.replace('\\', "/")).collect::<Vec<_>>());
        for (n, f) in files.iter().flatten().enumerate() {
            // (a name that ends in "/" is a folder, everything below it)
            if f.strip_suffix('/').unwrap_or(f).split('/').any(|p| p.is_empty() || p == "." || p == "..") { return Err(format!("{at}: input {id}: files: \"{f}\" is not a path below the folder")); }
            if files.iter().flatten().take(n).any(|o| o.eq_ignore_ascii_case(f)) { return Err(format!("{at}: input {id}: files: {f} is named twice")); }
            if let Some(o) = files.iter().flatten().find(|o| o.ends_with('/') && f.len() > o.len() && f.get(..o.len()).is_some_and(|p| p.eq_ignore_ascii_case(o))) { return Err(format!("{at}: input {id}: files: {f} is below {o}, which is named too")); }
        }
        if files.is_some() && kind != "folder" { return Err(format!("{at}: input {id}: files are for a folder input (kind = \"folder\")")); }
        let pins = ["sha256", "built_by", "unpinned"].iter().filter(|k| i.contains_key(**k)).count();
        if pins != 1 { return Err(format!("{at}: input {id}: say exactly one of sha256 (pinned), built_by (made here by a script) or unpinned (and why)")); }
        let pin = if let Some(v) = i.get("sha256") { Pin::Sha256(sha_list(v, &format!("{at}: input {id}: sha256"))?) }
            else if let Some(b) = s(i, "built_by") { Pin::BuiltBy(b) } else { Pin::Unpinned(s(i, "unpinned").ok_or(format!("{at}: input {id}: unpinned = \"why\""))?) };
        // url: one URL or a list of them (tried in order)
        let urls: Vec<String> = match i.get("url") {
            None => vec![],
            Some(toml::Value::String(u)) => vec![u.clone()],
            Some(toml::Value::Array(a)) if !a.is_empty() => a.iter().map(|v| v.as_str().map(String::from).ok_or(format!("{at}: input {id}: url: a string, or a list of strings"))).collect::<R<_>>()?,
            Some(_) => return Err(format!("{at}: input {id}: url: a string, or a list of strings")),
        };
        for u in &urls {
            if !matches!(pin, Pin::Sha256(_)) || kind != "file" { return Err(format!("{at}: input {id}: url is for a file input pinned by its sha256")); }
            if !(u.starts_with("https://") || u.starts_with("http://")) { return Err(format!("{at}: input {id}: url = \"{u}\": an https:// (or http://) URL")); }
        }
        let size = match i.get("size") {
            None => None,
            Some(toml::Value::Integer(n)) if *n > 0 => Some(*n as u64),
            Some(_) => return Err(format!("{at}: input {id}: size: its size in bytes, an integer")),
        };
        if size.is_some() && (!matches!(pin, Pin::Sha256(_)) || kind != "file") { return Err(format!("{at}: input {id}: size is for a file input pinned by its sha256")); }
        let steam = match i.get("steam") { None => None, Some(v) => Some(steam_ref(v, &format!("{at}: input {id}: steam"))?) };
        if steam.is_some() && matches!(pin, Pin::BuiltBy(_)) { return Err(format!("{at}: input {id}: steam is for an input the person has, not one built here")); }
        let beside = match i.get("beside") { None => vec![], Some(v) => beside(v, &format!("{at}: input {id}: beside"))? };
        if !beside.is_empty() && (!matches!(pin, Pin::Sha256(_)) || kind != "file") { return Err(format!("{at}: input {id}: beside is for a file input pinned by its sha256")); }
        inputs.push(Input { id: id.clone(), folder: kind == "folder", file: s(i, "file").ok_or(format!("{at}: input {id}: no file"))?, files, pin, urls, size, where_: s(i, "where"), steam, beside });
    }
    let input = |id: &Option<String>, step: &str| -> R<Input> {
        let id = id.as_ref().ok_or(format!("{at}: [[extract]] {step}: no input"))?;
        inputs.iter().find(|x| &x.id == id).cloned().ok_or(format!("{at}: [[extract]] {step}: no input \"{id}\""))
    };

    // [[extract]]: the first step unpacks the app; installshield follows wise or installshield-setup; copy and cab steps follow
    let steps = t.get("extract").map(|v| v.as_array().cloned().ok_or(format!("{at}: [[extract]]: an array of tables"))).transpose()?.unwrap_or_default();
    if steps.is_empty() { return Err(format!("{at}: no [[extract]] step")); }
    let (mut source, mut primary): (Option<Source>, Option<Input>) = (None, None);
    for (n, v) in steps.iter().enumerate() {
        let e = v.as_table().ok_or(format!("{at}: [[extract]]: tables"))?;
        only(e, "extract", &at)?;
        let kind = s(e, "kind").ok_or(format!("{at}: an [[extract]] step without kind"))?;
        if !EXTRACT_KINDS.contains(&kind.as_str()) { return Err(format!("{at}: [[extract]] kind = \"{kind}\": one of {}", EXTRACT_KINDS.join(", "))); }
        let allowed: &[&str] = match kind.as_str() {
            "innosetup" => &["kind", "input", "app", "map", "language"], "zip" => &["kind", "input", "app", "root", "files"], "wise" | "installshield-setup" | "folder" => &["kind", "input", "app"], "file" => &["kind", "input"],
            "installshield" => &["kind", "groups"], "cab" => &["kind", "from", "input", "files", "to"], _ => &["kind", "input", "to"],
        };
        if let Some(k) = e.keys().find(|k| !allowed.contains(&k.as_str())) { return Err(format!("{at}: [[extract]] {kind}: {k} is not one of its keys ({})", allowed.join(", "))); }
        let first = matches!(kind.as_str(), "innosetup" | "zip" | "wise" | "installshield-setup" | "file" | "folder");
        if first != (n == 0) { return Err(format!("{at}: [[extract]] {kind}: {}", if first { "only the first step unpacks the app (there is one such step)" } else { "the first step unpacks the app: innosetup, zip, wise, installshield-setup, file or folder" })); }
        match kind.as_str() {
            _ if first => {
                let i = input(&s(e, "input"), &kind)?;
                if (kind == "folder") != i.folder { return Err(format!("{at}: [[extract]] {kind} reads input {}, a {}", i.id, if i.folder { "folder" } else { "file" })); }
                let mut map = BTreeMap::new();
                for (k, v) in table(e, "map")?.into_iter().flatten() { map.insert(k.clone(), v.as_str().ok_or(format!("{at}: [[extract]] map: strings"))?.to_string()); }
                let language = match e.get("language") {
                    None => None,
                    Some(Value::String(l)) if !l.is_empty() && l.bytes().all(|b| b.is_ascii_alphanumeric() || b == b'-' || b == b'_') => Some(l.clone()),
                    Some(_) => return Err(format!("{at}: [[extract]] innosetup: language: a language as the installer names it (\"en-US\")")),
                };
                source = Some(Source { extract: kind.clone(), app: s(e, "app"), map, cabs: vec![], language,
                    root: s(e, "root").map(|r| r.trim_matches('/').to_string()), adds: vec![], installshield: None,
                    only: strs(e, "files")?.unwrap_or_default().into_iter().map(|f| f.replace('\\', "/").trim_matches('/').to_string()).collect() });
                if kind == "zip" { if let Some(f) = source.as_ref().unwrap().only.iter().find(|f| f.is_empty() || f.split('/').any(|p| p == ".." || p == ".")) { return Err(format!("{at}: [[extract]] zip: files: \"{f}\" is not a path below the archive's root")); } }
                primary = Some(i);
            }
            "installshield" => {
                let src = source.as_mut().unwrap();
                if n != 1 || !matches!(src.extract.as_str(), "wise" | "installshield-setup") { return Err(format!("{at}: [[extract]] installshield: pisco reads it straight after the wise or installshield-setup step that unpacks it")); }
                let mut g = BTreeMap::new();
                for (k, v) in table(e, "groups")?.ok_or(format!("{at}: [[extract]] installshield: groups = {{ \"group\" = 'folder', ... }}"))? { g.insert(k.clone(), v.as_str().ok_or(format!("{at}: [[extract]] installshield groups: strings"))?.to_string()); }
                src.installshield = Some(g);
            }
            "cab" => {
                let from = s(e, "from");
                let id = match (&from, e.contains_key("input")) {
                    (Some(_), false) => None,
                    (None, true) => { let i = input(&s(e, "input"), "cab")?; if i.folder { return Err(format!("{at}: [[extract]] cab reads input {}, a folder: a file input is expected", i.id)); } Some(i.id) }
                    _ => return Err(format!("{at}: [[extract]] cab: say exactly one of from = 'C:\\...\\x.cab' (a file an earlier step placed) or input (a file input, by its id)")),
                };
                source.as_mut().unwrap().cabs.push(Cab { cab: from.or(id.clone()).unwrap(), input: id,
                files: strs(e, "files")?.filter(|f| !f.is_empty()).ok_or(format!("{at}: [[extract]] cab: files = [\"name.dll\"]"))?, to: s(e, "to").ok_or(format!("{at}: [[extract]] cab: to = 'C:\\...'"))? })
            }
            _ => { // copy
                let i = input(&s(e, "input"), "copy")?;
                let files = i.files.clone().filter(|f| !f.is_empty()).ok_or(format!("{at}: [[extract]] copy reads input {}: a folder input with its files named", i.id))?;
                if let Some(f) = files.iter().find(|f| f.ends_with('/')) { return Err(format!("{at}: [[extract]] copy reads input {}: {f} is a folder: copy takes files", i.id)); }
                source.as_mut().unwrap().adds.push(Add { from: i.id.clone(), files, to: s(e, "to").ok_or(format!("{at}: [[extract]] copy: to = 'C:\\...'"))?, pin: i.pin.clone() });
            }
        }
    }
    let source = source.unwrap(); let primary = primary.unwrap();
    for i in &inputs { if i.id != primary.id && !source.adds.iter().any(|a| a.from == i.id) && !source.cabs.iter().any(|c| c.input.as_ref() == Some(&i.id)) { return Err(format!("{at}: input {} is read by no step", i.id)); } }

    // [run], by platform
    let run = table(&t, "run")?.ok_or(format!("{at}: no [run]"))?;
    let run_keys: &[&str] = match platform.as_str() { "linux-x64" | "linux-a64" | "linux-rv64" | "ps5" | "dotnet" => &["exe", "args"], "dos" => &["exe", "args", "env", "blaster"], "atari-2600" | "atari-800xl" | "react-native" => &["exe"], "windows-x86" | "windows-x64" => &["exe", "cwd", "display", "args", "native", "starts"], _ => &["exe", "display", "args"] };
    if let Some(k) = run.keys().find(|k| !run_keys.contains(&k.as_str())) { return Err(format!("{at}: [run] {k}: not a key of {platform}'s [run] ({}; docs/spec/platforms/)", run_keys.join(", "))); }
    let exe = s(run, "exe").ok_or(format!("{at}: [run] exe"))?;

    let mut dll = BTreeMap::new();
    for (k, v) in table(&t, "dll")?.into_iter().flatten() {
        let how = v.as_str().ok_or(format!("{at}: [dll]: \"name.dll\" = \"builtin\""))?;
        if !DLL_CHOICES.contains(&how) { return Err(format!("{at}: [dll] {k} = \"{how}\": one of {}", DLL_CHOICES.join(", "))); }
        if how == "builtin" { dll.insert(k.to_ascii_lowercase(), how.to_string()); }   // native: what a shipped DLL gets anyway
    }
    let cpu = match table(&t, "cpu")? { Some(c) => strs(c, "features")?, None => None };
    let processors = match table(&t, "cpu")?.and_then(|c| c.get("processors")) {
        None => None,
        Some(_) if !platform.starts_with("windows-") => return Err(format!("{at}: cpu.processors: for a Windows app (base/windows-x86, base/windows-x64)")),
        Some(v) => Some(v.as_integer().filter(|n| (1..=32).contains(n)).ok_or(format!("{at}: cpu.processors: a number, 1 to 32"))? as u32),
    };
    let ordered = match table(&t, "cpu")?.and_then(|c| c.get("ordered")) {
        None => false,
        Some(_) if !platform.starts_with("windows-") => return Err(format!("{at}: cpu.ordered: for a Windows app (base/windows-x86, base/windows-x64)")),
        Some(toml::Value::Boolean(true)) => true,
        Some(_) => return Err(format!("{at}: cpu.ordered: true (loads and stores stay in the order the code has them)")),
    };
    if let Some(f) = cpu.iter().flatten().find(|f| !CPU_FEATURES.contains(&f.as_str())) { return Err(format!("{at}: cpu.features: {f} is not one of {}", CPU_FEATURES.join(" "))); }
    let quirks = table(&t, "quirks")?.cloned().unwrap_or_default();
    if let Some(k) = quirks.keys().find(|k| !QUIRKS.contains(&k.as_str())) { return Err(format!("{at}: [quirks] {k}: not a quirk ({})", QUIRKS.join(", "))); }
    let code = table(&t, "code")?.cloned().unwrap_or_default();
    let load = strs(&code, "load")?.unwrap_or_default();
    for l in &load { loaded(&exe, l).map_err(|e| format!("{at}: code.load: {e}"))?; }
    let hints = table(&t, "hints")?.cloned().unwrap_or_default();
    for (k, v) in &hints { if !v.is_table() { return Err(format!("{at}: hints.{k}: a table, [hints.{k}]")); } }
    let ours = table(&hints, "pisco")?.cloned().unwrap_or_default();
    if let Some(k) = ours.keys().find(|k| !HINTS.contains(&k.as_str())) { return Err(format!("{at}: [hints.pisco] {k}: not one of pisco's ({})", HINTS.join(", "))); }
    let mut files = BTreeMap::new();
    for (k, v) in table(&t, "files")?.into_iter().flatten() { files.insert(k.clone(), v.as_str().ok_or(format!("{at}: [files] {k}: a string"))?.to_string()); }
    let network = match table(&t, "permissions")?.and_then(|p| p.get("network")) { None => false, Some(Value::Boolean(b)) => *b, Some(_) => return Err(format!("{at}: permissions.network: true or false")) };
    let libraries = strs(&t, "libraries")?.unwrap_or_default();
    let steam_app = if libraries.iter().any(|l| l == "steam") { Some(steam_app(&inputs).map_err(|e| format!("{at}: libraries: steam: {e}"))?) } else { None };
    Ok(Recipe {
        network, steam_app,
        display_name: s(&about, "display_name"), version: s(&about, "version"), revision: about.get("revision").and_then(|v| v.as_integer()),
        display: match s(run, "display") {
            None => None,
            Some(d) => { display_mode(&d).map_err(|e| format!("{at}: run.display: {e}"))?; Some(d) }
        },
        args: strs(run, "args")?.unwrap_or_default(),
        env: table(run, "env")?.into_iter().flatten().try_fold((BTreeMap::new(), 0), |(mut all, size), (k, v)| match v.as_str() {
            Some(v) if !k.is_empty() && k.bytes().all(|b| b.is_ascii_alphanumeric() || b == b'_') && v.bytes().all(|b| (0x20..0x7F).contains(&b)) => {
                if k.eq_ignore_ascii_case("BLASTER") { return Err(format!("{at}: run.env.{k}: run.blaster says the sound card")); }
                let size = size + k.len() + v.len() + 2;   // (rt/dos/start.c has room for so much after its own)
                if size > 800 { return Err(format!("{at}: run.env: more than 800 bytes")); }
                if all.insert(k.to_ascii_uppercase(), v.to_string()).is_some() { return Err(format!("{at}: run.env.{k}: named twice (DOS's names have no case)")); }
                Ok((all, size))
            }
            _ => Err(format!("{at}: run.env.{k}: NAME = \"a value\", printable ASCII")),
        })?.0,
        native: match strs(run, "native")? {
            Some(_) if s(run, "display").is_none() => return Err(format!("{at}: run.native: for an app that draws (run.display)")),
            n => n,
        },
        starts: starts(run, &at)?,
        cwd: match run.get("cwd") {
            None => None,
            Some(Value::String(d)) if d.starts_with("C:\\") && !d.contains('/') && !d[3..].split('\\').any(|p| p.is_empty() || p == "." || p == "..") => Some(d.clone()),
            Some(_) => return Err(format!("{at}: run.cwd: a folder of C:, as 'C:\\Games\\X'")),
        },
        blaster: match run.get("blaster") {
            None => None,
            Some(v) => Some(v.as_str().filter(|b| sound_blaster_16(b)).ok_or(format!("{at}: run.blaster: a Sound Blaster 16, \"A220 I7 D1 H5 T6\": port 220 to 280, IRQ 5, 7 or 10, DMA 0, 1 or 3, 16-bit DMA 5 to 7, type 6"))?.to_string()),
        },
        cpu, processors, ordered, dll, files,
        registry: registry(table(&t, "registry")?)?,
        split: ours.get("split").map(|v| v.as_integer().filter(|n| *n >= 1).ok_or(format!("{at}: hints.pisco.split: a number from 1"))).transpose()?.unwrap_or(8) as usize,
        entries: match code.get("entries") { Some(Value::Array(a)) => a.iter().map(|v| int(v, "code.entries")).collect::<R<_>>()?, Some(_) => return Err(format!("{at}: code.entries: a list")), None => vec![] },
        load,
        base_address: code.get("base").map(|v| int(v, "code.base")).transpose()?,
        opt: { let o = s(&ours, "opt").unwrap_or("-O2".into()); opt_words(&o).map_err(|e| format!("{at}: hints.pisco.opt: {e}"))?; o },
        width: match ours.get("width") {
            None => "wasm32".into(),
            Some(v) => match v.as_str() {
                Some("wasm32") => "wasm32".into(),
                Some("wasm64") if platform == "windows-x64" => "wasm64".into(),
                Some("wasm64") => return Err(format!("{at}: [hints.pisco] width = \"wasm64\": for a 64-bit Windows app (base/windows-x64)")),
                _ => return Err(format!("{at}: hints.pisco.width: \"wasm32\" or \"wasm64\"")),
            },
        },
        vsync_forced: match quirks.get("vsync") {
            None => false,
            Some(v) if v.as_str() == Some("forced") => {
                if platform != "windows-x86" { return Err(format!("{at}: [quirks] vsync: for base/windows-x86's Direct3D 9")); }
                true
            }
            Some(_) => return Err(format!("{at}: quirks.vsync: \"forced\" (every present waits for the display's refresh)")),
        },
        longest_frame: match quirks.get("longest_frame") {
            None => None,
            Some(v) => {
                if !platform.starts_with("windows-") { return Err(format!("{at}: [quirks] longest_frame: for the Windows bases")); }
                Some(v.as_integer().filter(|n| (1..=1000).contains(n)).ok_or(format!("{at}: quirks.longest_frame: milliseconds, 1 to 1000"))? as u32)
            }
        },
        pool_work_first: match quirks.get("pool_work_first") {
            None => None,
            Some(v) => {
                if !platform.starts_with("windows-") { return Err(format!("{at}: [quirks] pool_work_first: for the Windows bases")); }
                Some(v.as_integer().filter(|n| (1..=1000).contains(n)).ok_or(format!("{at}: quirks.pool_work_first: milliseconds, 1 to 1000"))? as u32)
            }
        },
        ticks_at_once: match quirks.get("ticks_at_once") {
            None => None,
            Some(v) => {
                if platform != "dos" { return Err(format!("{at}: [quirks] ticks_at_once: for base/dos")); }
                Some(v.as_integer().filter(|n| (2..=16).contains(n)).ok_or(format!("{at}: quirks.ticks_at_once: 2 to 16"))? as u32)
            }
        },
        opengl_21: match quirks.get("opengl") {
            None => false,
            Some(v) if v.as_str() == Some("2.1") => {
                if platform != "windows-x86" { return Err(format!("{at}: [quirks] opengl: for base/windows-x86's opengl32")); }
                true
            }
            Some(_) => return Err(format!("{at}: quirks.opengl: \"2.1\" (the version the app is told; without it, 1.1)")),
        },
        one_processor: match quirks.get("one_processor") {
            None => false,
            Some(v) if v.as_bool() == Some(true) => {
                if platform != "windows-x86" { return Err(format!("{at}: [quirks] one_processor: for base/windows-x86")); }
                if t.get("cpu").and_then(|c| c.get("processors")).and_then(|n| n.as_integer()).is_some_and(|n| n != 1) { return Err(format!("{at}: [quirks] one_processor: cpu.processors says there are more")); }
                true
            }
            Some(_) => return Err(format!("{at}: quirks.one_processor: true (the app's threads take turns)")),
        },
        heap_fill: match quirks.get("heap_fill") {
            None => None,
            Some(v) => Some(v.as_integer().filter(|n| (0..=255).contains(n)).ok_or(format!("{at}: quirks.heap_fill: a byte, 0 to 255"))? as u8),
        },
        shaders: match table(&t, "warmup")? {
            None => None,
            Some(sh) => Some(Shaders { frames: sh.get("frames").and_then(|v| v.as_integer()).filter(|n| *n > 0).ok_or(format!("{at}: [warmup] frames = <frames to run for>"))? as u64, session: s(sh, "session") }),
        },
        translate: match table(&t, "shaders")? {
            Some(sh) if sh.contains_key("translate") => {
                let v = strs(sh, "translate")?.filter(|v| !v.is_empty()).ok_or(format!("{at}: [shaders] translate = [<a folder or file of the app's>, ...]"))?;
                for p in &v { drive_path(p).map_err(|e| format!("{at}: shaders.translate: {e}"))?; }
                v
            }
            _ => vec![],
        },
        without: match table(&t, "shaders")? {
            Some(sh) if sh.contains_key("without") => {
                let v = strs(sh, "without")?.unwrap_or_default();
                if !sh.contains_key("translate") { return Err(format!("{at}: shaders.without: which of shaders.translate's shaders are left out, and there is no translate")); }
                if let Some(d) = v.iter().find(|d| d.len() != 32 || !d.bytes().all(|b| b.is_ascii_digit() || (b'a'..=b'f').contains(&b))) { return Err(format!("{at}: shaders.without: {d}: a shader's digest (32 hex digits, as tools/shader-prep.mjs names it)")); }
                v
            }
            _ => vec![],
        },
        pipelines: match table(&t, "shaders")?.and_then(|sh| sh.get("pipelines")) {
            None => None,
            Some(v) => {
                let f = v.as_str().filter(|f| !f.is_empty() && !f.starts_with('/') && !f.split(['/', '\\']).any(|x| x == "..")).ok_or(format!("{at}: [shaders] pipelines = \"<a file of the recipe's folder>\""))?;
                let text = std::fs::read_to_string(dir.join(f)).map_err(|e| format!("{at}: shaders.pipelines: {f}: {e}"))?;
                pipelines_record(text.lines().next().unwrap_or(""), &platform, &libraries).map_err(|e| format!("{at}: shaders.pipelines: {f} {e}"))?;
                Some(f.to_string())
            }
        },
        pipeline_wait: match table(&t, "shaders")?.and_then(|sh| sh.get("pipeline_wait")) {
            None => None,
            Some(v) => Some(v.as_integer().filter(|n| (0..=1000).contains(n)).ok_or(format!("{at}: shaders.pipeline_wait: milliseconds, 0 to 1000"))? as u32),
        },
        primary, inputs, source, exe, platform, libraries, name, from, dir,
    })
}

/// A `[shaders] pipelines` file by its first line (docs/spec/shaders.md), refused when nothing of this app reads that
/// form: it would be shipped, and every pipeline still made at its draw, without a word.
/// The page reads its own record at an app's first pipeline state (GPU_R_PSO; web/gpu/backend.js startWarm). Only
/// Direct3D 11, Direct3D 12 and Vulkan send one: the runtimes of base/windows-x64 and base/xbox-series, and
/// base/windows-x86's d3d11 library. Direct3D 9's record is read by base/windows-x86's d3d9 library. The
/// OpenGL of both bases draws through the explicit records, as Direct3D 9 does, and reads no record. A recipe with d3d9 and d3d11
/// may draw with either (BioShock Remastered asks Direct3D 9 about the adapter and draws with Direct3D 11): both pass.
/// The error goes after the file's name.
fn pipelines_record(first: &str, platform: &str, libraries: &[String]) -> R<()> {
    let has = |l: &str| libraries.iter().any(|x| x == l);
    let d3d9 = platform == "windows-x86" && has("d3d9");
    if first == "pisco pipelines 1" {
        let head = "is the page's record (`pisco pipelines 1`), which the page reads at an app's first pipeline state";
        return match platform {
            "windows-x64" | "xbox-series" => Ok(()),
            "windows-x86" if has("d3d11") => Ok(()),
            "windows-x86" if d3d9 => Err(format!("{head}, and on base/windows-x86 only the d3d11 library sends one: nothing would read it. This recipe's d3d9 library reads Direct3D 9's record (`pisco d3d9 pipelines 1 ...`: SW_D3D9_PIPELINES=1, then node tools/d3d9-record.mjs)")),
            "windows-x86" => Err(format!("{head}, and on base/windows-x86 only the d3d11 library sends one: nothing would read it, and no library of this recipe reads a record of pipelines")),
            _ => Err(format!("{head} (Direct3D 11 and 12, Vulkan), and base/{platform} sends none: nothing would read it")),
        };
    }
    if let Some(sizes) = first.strip_prefix("pisco d3d9 pipelines 1 ") {
        // (the runtime takes the record only when the four sizes are its own: rt/windows-x86/d3d9_gpu.c warm_lines)
        let n: Vec<&str> = sizes.split(' ').collect();
        if n.len() != 4 || n.iter().any(|x| x.is_empty() || !x.bytes().all(|b| b.is_ascii_digit())) {
            return Err("is not a record of pipelines: after `pisco d3d9 pipelines 1` its first line has the sizes of the runtime's four keys, as a run writes them, and nothing else".into());
        }
        if !d3d9 {
            return Err("is Direct3D 9's record (`pisco d3d9 pipelines 1 ...`), which only base/windows-x86's d3d9 library reads, and this recipe does not have it: nothing would read it (the page's record begins `pisco pipelines 1`)".into());
        }
        return Ok(());
    }
    Err("is not a record of pipelines (its first line is neither `pisco pipelines 1` nor `pisco d3d9 pipelines 1 ...`)".into())
}

/// "base/windows-x86:1" -> <root>/bases/windows-x86/1/base.toml
/// Every key a base may have (docs/spec/base.md has the same list: tests/run.sh spec)
pub const BASE_KEYS: &[&str] = &["name", "version", "platform", "stability", "architecture", "os", "provides", "cpu.features", "registry",
    "files.dir", "files.dirs", "files.fonts", "files.system32", "libraries.<name>.description", "libraries.<name>.provides", "impl"];
pub fn load_base(root: &Path, from: &str) -> R<Base> {
    let (name, version) = from.split_once(':').ok_or(format!("from = \"{from}\": <base>:<version>"))?;
    let short = name.strip_prefix("base/").ok_or(format!("from = \"{from}\": bases are named base/<name>"))?;
    let dir = root.join("bases").join(short).join(version);
    let at = dir.join("base.toml").display().to_string();
    let t = load(&dir.join("base.toml"))?;
    // the contract's keys, then [impl] (pisco's own)
    let top: Vec<&str> = BASE_KEYS.iter().map(|k| k.split('.').next().unwrap()).collect();
    if let Some(k) = t.keys().find(|k| !top.contains(&k.as_str())) { return Err(format!("{at}: {k} is not a key of a base ({})", { let mut v = top.clone(); v.dedup(); v.join(", ") })); }
    let sub = |tab: &str, keys: &[&str]| -> R<()> { if let Some(x) = table(&t, tab)? { if let Some(k) = x.keys().find(|k| !keys.contains(&k.as_str())) { return Err(format!("{at}: [{tab}] {k}: not one of its keys ({})", keys.join(", "))); } } Ok(()) };
    sub("cpu", &["features"])?; sub("files", &["dir", "dirs", "fonts", "system32"])?; sub("impl", &["sources", "opt", "exclude", "libraries"])?;
    let stability = s(&t, "stability").ok_or(format!("{at}: no stability (stable or experimental)"))?;
    if stability != "stable" && stability != "experimental" { return Err(format!("{at}: stability = \"{stability}\": stable or experimental")); }
    let rt = table(&t, "impl")?.ok_or(format!("{at}: no [impl]"))?;
    let files = table(&t, "files")?.cloned().unwrap_or_default();
    let exclude = strs(rt, "exclude")?.unwrap_or_default();
    let impl_libs = table(rt, "libraries")?.cloned().unwrap_or_default();
    let mut libraries = BTreeMap::new();
    for (n, l) in table(&t, "libraries")?.into_iter().flatten() {
        let l = l.as_table().ok_or(format!("{at}: [libraries.<name>] tables"))?;
        if let Some(k) = l.keys().find(|k| !["description", "provides"].contains(&k.as_str())) { return Err(format!("{at}: [libraries.{n}] {k}: not one of its keys (description, provides; its sources are [impl.libraries.{n}])")); }
        let imp = impl_libs.get(n).and_then(|v| v.as_table()).ok_or(format!("{at}: library {n} has no [impl.libraries.{n}]"))?;
        let mut srcs = Vec::new();
        for g in strs(imp, "sources")?.unwrap_or_default() { srcs.extend(glob(root, &g)?); }
        libraries.insert(n.clone(), Library { description: s(l, "description").unwrap_or_default(), sources: srcs, provides: strs(l, "provides")?.unwrap_or_default() });
    }
    if let Some(n) = impl_libs.keys().find(|n| !libraries.contains_key(*n)) { return Err(format!("{at}: [impl.libraries.{n}], but no [libraries.{n}]")); }
    let mut sources = Vec::new();
    for g in strs(rt, "sources")?.unwrap_or_default() { sources.extend(glob(root, &g)?); }
    sources.retain(|f| !exclude.contains(f) && !libraries.values().any(|l| l.sources.contains(f)));
    sources.sort(); sources.dedup();
    let mut fonts = BTreeMap::new();
    for (k, v) in table(&files, "fonts")?.into_iter().flatten() { fonts.insert(k.clone(), v.as_str().ok_or("files.fonts: strings")?.to_string()); }
    let b = Base {
        name: s(&t, "name").ok_or("base: no name")?, version: t.get("version").and_then(|v| v.as_integer()).ok_or("base: no version")?,
        platform: s(&t, "platform").ok_or(format!("{at}: no platform"))?, stability, provides: strs(&t, "provides")?.unwrap_or_default(),
        architecture: s(&t, "architecture").ok_or(format!("{at}: no architecture"))?, os: s(&t, "os").ok_or(format!("{at}: no os"))?,
        cpu: table(&t, "cpu")?.map(|c| strs(c, "features")).transpose()?.flatten().unwrap_or_default(),
        sources, opt: s(rt, "opt").unwrap_or("-O2".into()), registry: registry(table(&t, "registry")?)?,
        files_dir: dir.join(s(&files, "dir").unwrap_or("files".into())), dirs: strs(&files, "dirs")?.unwrap_or_default(), fonts,
        system32: s(&files, "system32").unwrap_or("WINDOWS\\system32".into()), libraries, dir,
    };
    if b.reference() != from { return Err(format!("{}: is {}, not {from}", b.dir.display(), b.reference())); }
    if b.platform != short { return Err(format!("{at}: platform = \"{}\", but the base is {short}", b.platform)); }
    Ok(b)
}
/// What the base promises against what its sources answer for: a line for each DLL `provides` lists and the sources do
/// not answer, or the reverse (tests/layout.sh)
pub fn check_provides(root: &Path, b: &Base) -> R<Vec<String>> {
    let dlls = |files: &[String]| -> R<Vec<String>> { let mut v: Vec<String> = implemented(root, files)?.iter().map(|f| f.split('!').next().unwrap().to_string()).collect(); v.sort(); v.dedup(); Ok(v) };
    let mut out = Vec::new();
    let mut cmp = |what: &str, said: &[String], have: Vec<String>| {
        for d in &have { if !said.contains(d) { out.push(format!("{} {what}: its sources answer for {d}, which provides does not list", b.reference())); } }
        for d in said { if !have.contains(d) { out.push(format!("{} {what}: provides lists {d}, which its sources do not answer for", b.reference())); } }
    };
    cmp("(the base)", &b.provides, dlls(&b.sources)?);
    for (n, l) in &b.libraries { cmp(&format!("library {n}"), &l.provides, dlls(&l.sources)?); }
    Ok(out)
}

/// "rt/windows-x86/d3d9*.c" -> the files it names, sorted (a `*` matches within one file name)
pub fn glob(root: &Path, pattern: &str) -> R<Vec<String>> {
    let (dir, pat) = pattern.rsplit_once('/').unwrap_or((".", pattern));
    let mut out = Vec::new();
    for e in std::fs::read_dir(root.join(dir)).map_err(|e| format!("{dir}: {e}"))? {
        let n = e.map_err(|e| e.to_string())?.file_name().to_string_lossy().into_owned();
        if wild(pat.as_bytes(), n.as_bytes()) && root.join(dir).join(&n).is_file() { out.push(format!("{dir}/{n}")); }
    }
    out.sort();
    if out.is_empty() { return Err(format!("{pattern}: no such files")); }
    Ok(out)
}
fn wild(p: &[u8], s: &[u8]) -> bool {
    match p.split_first() {
        None => s.is_empty(),
        Some((b'*', rest)) => (0..=s.len()).any(|i| wild(rest, &s[i..])),
        Some((c, rest)) => s.first() == Some(c) && wild(rest, &s[1..]),
    }
}

/// The DLL a runtime's IMP(dll, ...) answers for: its C name, but for the DLLs whose names are not C identifiers
/// (rt/process.c's find_import maps an import of theirs back): vulkan_1 is vulkan-1.dll
pub fn dll_of_c(c: &str) -> &str { if c == "vulkan_1" { "vulkan-1" } else { c } }
/// Every IMP(dll, name) in the files: "dll.dll!name"
pub fn implemented(root: &Path, files: &[String]) -> R<Vec<String>> {
    let mut out = Vec::new();
    for f in files {
        let text = std::fs::read_to_string(root.join(f)).map_err(|e| format!("{f}: {e}"))?;
        let mut rest = text.as_str();
        while let Some(i) = rest.find("IMP(") {
            rest = &rest[i + 4..];
            let end = rest.find(')').unwrap_or(0);
            if let Some((dll, name)) = rest[..end].split_once(',') {
                let (dll, name) = (dll.trim(), name.trim());
                let ok = |s: &str, upper: bool| !s.is_empty() && s.bytes().all(|b| b.is_ascii_lowercase() || b.is_ascii_digit() || b == b'_' || (upper && b.is_ascii_uppercase()));
                if ok(dll, false) && ok(name, true) { out.push(format!("{}.dll!{name}", dll_of_c(dll))); }
            }
        }
        // ALIAS(dll, "imported name", fn, bytes): an import by ordinal or by a C++ name, answered by IMP(dll, fn)
        let mut rest = text.as_str();
        while let Some(i) = rest.find("ALIAS(") {
            rest = &rest[i + 6..];
            let (Some(q1), Some(comma)) = (rest.find('"'), rest.find(',')) else { continue };
            if comma > q1 { continue; }
            let dll = rest[..comma].trim();
            let Some(q2) = rest[q1 + 1..].find('"') else { continue };
            let name = &rest[q1 + 1..q1 + 1 + q2];
            if !dll.is_empty() && dll.bytes().all(|b| b.is_ascii_lowercase() || b.is_ascii_digit() || b == b'_') && !name.is_empty() { out.push(format!("{}.dll!{name}", dll_of_c(dll))); }
        }
    }
    out.sort(); out.dedup();
    Ok(out)
}

#[cfg(test)]
mod tests {
    use super::*;
    // [run] starts: what is taken, and what is refused
    #[test]
    fn other_starts() {
        let of = |l: &str| starts(&format!("display = \"1280x720\"\nstarts = {l}").parse::<toml::Table>().unwrap(), &"r");
        let good = of(r#"[{ id = "dx12", title = "Direct3D 12", args = ["-dx12"], needs = ["subgroups"] }, { id = "b", title = "B", args = ["-b"] }]"#).unwrap();
        assert_eq!((good.len(), good[0].id.as_str(), good[0].needs.len(), good[1].needs.len()), (2, "dx12", 1, 0));
        for wrong in [r#"[]"#, r#""dx12""#, r#"["dx12"]"#, r#"[{ id = "DX", title = "D", args = ["-a"] }]"#, r#"[{ id = "a", args = ["-a"] }]"#, r#"[{ id = "a", title = "A" }]"#, r#"[{ id = "a", title = "A", args = [] }]"#,
            r#"[{ id = "a", title = "A", args = ["-a"], needs = ["a b"] }]"#, r#"[{ id = "a", title = "A", args = ["-a"], more = 1 }]"#, r#"[{ id = "a", title = "A", args = ["-a"] }, { id = "a", title = "B", args = ["-b"] }]"#] { assert!(of(wrong).is_err(), "{wrong}"); }
        assert!(starts(&r#"starts = [{ id = "a", title = "A", args = ["-a"] }]"#.parse::<toml::Table>().unwrap(), &"r").is_err(), "without a display");
    }
    // [code] load: a DLL in the exe's folder or below it by its path from there, one elsewhere by its whole path
    #[test]
    fn a_dll_the_app_loads() {
        let exe = "C:\\Games\\X\\Game\\Binaries\\x.exe";
        let of = |l: &str| loaded(exe, l);
        assert_eq!(of("a.dll").unwrap(), ("Games/X/Game/Binaries/a.dll".to_string(), "a.dll".to_string()));
        assert_eq!(of("sub\\a.dll").unwrap(), ("Games/X/Game/Binaries/sub/a.dll".to_string(), "sub/a.dll".to_string()));
        assert_eq!(of("C:\\Games\\X\\Game\\Plugins\\a.dll").unwrap(), ("Games/X/Game/Plugins/a.dll".to_string(), "c:/Games/X/Game/Plugins/a.dll".to_string()));
        for wrong in ["D:\\a.dll", "C:a.dll", "C:\\", "C:\\x\\..\\a.dll", "C:\\x\\\\a.dll", "C:\\x/a.dll", "/x:/a.dll"] { assert!(of(wrong).is_err(), "{wrong}"); }
        assert_eq!(from_exe(exe, "Games/X/Game/Plugins/a.dll").unwrap(), "../Plugins/a.dll");
        assert_eq!(from_exe(exe, "games/x/Engine/a.dll").unwrap(), "../../Engine/a.dll");
        assert_eq!(from_exe(exe, "Games/X/Game/Binaries/sub/a.dll").unwrap(), "sub/a.dll");
        assert_eq!(from_exe("C:\\x.exe", "a/b.dll").unwrap(), "a/b.dll");
    }
}
