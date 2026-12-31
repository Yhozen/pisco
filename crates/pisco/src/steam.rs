// SPDX-License-Identifier: GPL-2.0-or-later
// Steam on this computer: its libraries, and the games the person has installed or downloaded in them, for an input
// that says which Steam app ships it ([input.steam], docs/spec/recipe.md#steam). pisco reads two kinds of Steam's own
// files, libraryfolders.vdf and appmanifest_<app>.acf, and then the input's folder or file. It never reads Steam's
// login, never talks to Steam's servers, and starts nothing of Steam's. What it finds is checked as any input is.
// And one question to the Steam client that runs here, when a game asks it at its start: does Steam accept the account
// signed in to it for this app (accepted(), below; docs/spec/local.md#steams-answer)? pisco passes the answer on.
#![deny(clippy::disallowed_methods)]
use crate::recipe::{SteamRef, R};
use serde_json::{json, Value};
use std::path::{Path, PathBuf};

/// How long pisco-steam may take: it ends itself after 15 seconds, and is ended here after this many
const ANSWER_WITHIN: std::time::Duration = std::time::Duration::from_secs(20);
/// The program that asks (crates/pisco/src/bin/pisco-steam.rs): beside this one, in a kit and in target/release. No
/// setting names another
pub fn helper() -> Option<PathBuf> {
    let me = std::env::current_exe().ok()?;
    Some(std::fs::canonicalize(&me).unwrap_or(me).with_file_name(format!("pisco-steam{}", std::env::consts::EXE_SUFFIX))).filter(|p| p.is_file())
}
/// Whether the Steam client on this computer accepts the account signed in to it for `app`; Err says why not. Asked
/// anew each time, nothing kept. Whatever is not exactly a yes is a no. One question at a time
pub fn accepted(app: u32) -> R<()> {
    static ONE: std::sync::Mutex<()> = std::sync::Mutex::new(());
    let _one = ONE.lock().unwrap_or_else(|e| e.into_inner());
    ask(&helper().ok_or("this pisco has no pisco-steam beside it (cargo build --release -p pisco makes both)")?, app, ANSWER_WITHIN)
}
#[allow(clippy::disallowed_methods)] // (a program of this computer: under WASI helper() finds none)
fn ask(helper: &Path, app: u32, within: std::time::Duration) -> R<()> {
    use std::process::{Command, Stdio};
    // (an empty environment: what it needs it finds out itself, and nothing of the caller's reaches it, LD_PRELOAD included)
    let mut cmd = Command::new(helper); cmd.arg(app.to_string()).env_clear();
    // (Windows loads no library without its own folder's name, which it gives itself; and no console window is opened)
    #[cfg(windows)] { cmd.env("SystemRoot", crate::winreg::windows()); std::os::windows::process::CommandExt::creation_flags(&mut cmd, 0x0800_0000); }
    let mut child = cmd.stdin(Stdio::null()).stdout(Stdio::piped()).stderr(Stdio::null()).spawn().map_err(|e| format!("{}: {e}", helper.display()))?;
    let mut pipe = child.stdout.take().ok_or("pisco-steam: no output")?;
    let (tx, rx) = std::sync::mpsc::channel();
    std::thread::spawn(move || { let mut s = Vec::new(); let _ = std::io::Read::read_to_end(&mut pipe, &mut s); let _ = tx.send(s); });
    let end = std::time::Instant::now() + within;
    let status = loop {
        match child.try_wait() {
            Ok(Some(s)) => break s,
            Ok(None) if std::time::Instant::now() < end => std::thread::sleep(std::time::Duration::from_millis(10)),
            _ => { let _ = child.kill(); let _ = child.wait(); return Err("Steam did not answer in time".into()) }
        }
    };
    // (the output ends with the process; a second is for a child of it that would hold the pipe open)
    let out = rx.recv_timeout(std::time::Duration::from_secs(1)).unwrap_or_default();
    answer(&String::from_utf8_lossy(&out), status.code(), app)
}
/// pisco-steam's answer: a yes is its exact last line for this app and exit code 0, both
fn answer(out: &str, code: Option<i32>, app: u32) -> R<()> {
    let last = out.trim_end_matches('\n').rsplit('\n').next().unwrap_or("");
    if code == Some(0) && last == format!("pisco-steam: accepted {app}") { return Ok(()); }
    Err(match last.strip_prefix(&format!("pisco-steam: no {app}: ")) { Some(why) if code != Some(0) => why.to_string(), _ => format!("no answer from Steam (pisco-steam ended with {})", code.map_or("a signal".into(), |c| format!("code {c}"))) })
}

/// Steam's text KeyValues ("VDF"): `"key" "value"` and `"key" { ... }`, with // comments
#[derive(Clone, Debug, PartialEq)]
pub enum Kv { S(String), T(Vec<(String, Kv)>) }
impl Kv {
    /// a key's value, its name found without regard to case (Steam writes "InstallDir" and "installdir")
    pub fn get(&self, k: &str) -> Option<&Kv> {
        match self { Kv::T(e) => e.iter().find(|(n, _)| n.eq_ignore_ascii_case(k)).map(|x| &x.1), Kv::S(_) => None }
    }
    pub fn str(&self, k: &str) -> Option<&str> { match self.get(k) { Some(Kv::S(s)) => Some(s), _ => None } }
    pub fn entries(&self) -> &[(String, Kv)] { match self { Kv::T(e) => e, Kv::S(_) => &[] } }
}

/// The tokens of a VDF text: strings (quoted, with \\ \" \n \t; or bare) and braces. A [$WIN32]-style condition after a
/// value is dropped
fn tokens(text: &str) -> R<Vec<(bool, String)>> {
    let (mut out, mut c) = (Vec::new(), text.chars().peekable());
    while let Some(&ch) = c.peek() {
        if ch.is_whitespace() { c.next(); continue; }
        if ch == '/' { c.next(); if c.peek() == Some(&'/') { for x in c.by_ref() { if x == '\n' { break; } } continue; } return Err("a lone /".into()); }
        if ch == '{' || ch == '}' { c.next(); out.push((true, ch.to_string())); continue; }
        if ch == '[' { for x in c.by_ref() { if x == ']' { break; } } continue; }
        let mut s = String::new();
        if ch == '"' {
            c.next();
            loop {
                match c.next() {
                    None => return Err("a string without its closing \"".into()),
                    Some('"') => break,
                    Some('\\') => match c.next() { Some('n') => s.push('\n'), Some('t') => s.push('\t'), Some(x) => s.push(x), None => return Err("a \\ at the end".into()) },
                    Some(x) => s.push(x),
                }
            }
        } else {
            while let Some(&x) = c.peek() { if x.is_whitespace() || x == '{' || x == '}' || x == '"' { break; } s.push(x); c.next(); }
        }
        out.push((false, s));
    }
    Ok(out)
}
/// A VDF text, as one table of its top-level keys
pub fn parse(text: &str) -> R<Kv> {
    let t = tokens(text.trim_start_matches('\u{feff}'))?;
    let mut stack: Vec<Vec<(String, Kv)>> = vec![Vec::new()];
    let mut names: Vec<String> = Vec::new();
    let mut i = 0;
    while i < t.len() {
        match &t[i] {
            (true, b) if b == "}" => {
                let done = stack.pop().filter(|_| !stack.is_empty()).ok_or("a } with no {")?;
                let name = names.pop().ok_or("a } with no {")?;
                stack.last_mut().unwrap().push((name, Kv::T(done)));
                i += 1;
            }
            (true, _) => return Err("a { with no key before it".into()),
            (false, k) => match t.get(i + 1) {
                Some((true, b)) if b == "{" => { names.push(k.clone()); stack.push(Vec::new()); i += 2; }
                Some((false, v)) => { stack.last_mut().unwrap().push((k.clone(), Kv::S(v.clone()))); i += 2; }
                _ => return Err(format!("\"{k}\" has no value")),
            },
        }
    }
    if stack.len() != 1 { return Err("a { with no }".into()); }
    Ok(Kv::T(stack.pop().unwrap()))
}
fn read(p: &Path) -> Option<Kv> { parse(&std::fs::read_to_string(p).ok()?).ok() }

/// Where Steam keeps its files on this computer: PISCO_STEAM (folders, : between them) when set, else Steam's own
/// places on macOS and on Linux (its .deb or distribution package, Flatpak and Snap), on Windows the folder it has written in
/// the person's registry. Only those with a steamapps folder
pub fn roots() -> Vec<PathBuf> {
    let list: Vec<PathBuf> = if let Some(v) = std::env::var_os("PISCO_STEAM") { std::env::split_paths(&v).collect() } else {
        #[cfg(windows)] if let Some(p) = crate::winreg::text(r"Software\Valve\Steam", "SteamPath") { return dedupe(std::iter::once(PathBuf::from(p)).filter(|r| r.join("steamapps").is_dir())); }
        let home = std::env::var_os("HOME").map(PathBuf::from).unwrap_or_default();
        if cfg!(target_os = "macos") { vec![home.join("Library/Application Support/Steam")] } else {
            [".local/share/Steam", ".steam/steam", ".steam/root", ".var/app/com.valvesoftware.Steam/.local/share/Steam",
             ".var/app/com.valvesoftware.Steam/data/Steam", "snap/steam/common/.local/share/Steam"].iter().map(|p| home.join(p)).collect()
        }
    };
    dedupe(list.into_iter().filter(|r| r.join("steamapps").is_dir()))
}
fn dedupe(it: impl Iterator<Item = PathBuf>) -> Vec<PathBuf> {
    let mut seen = Vec::new(); let mut out = Vec::new();
    for p in it { let c = p.canonicalize().unwrap_or(p.clone()); if !seen.contains(&c) { seen.push(c); out.push(p); } }
    out
}
/// Steam's libraries: each root's own, and the folders its libraryfolders.vdf names (Steam's newer form,
/// `"1" { "path" "..." }`, and its older one, `"1" "..."`)
pub fn libraries() -> Vec<PathBuf> {
    let mut all = Vec::new();
    for r in roots() {
        all.push(r.clone());
        for f in [r.join("steamapps/libraryfolders.vdf"), r.join("config/libraryfolders.vdf")] {
            let Some(kv) = read(&f) else { continue };
            for (_, top) in kv.entries() {
                for (k, v) in top.entries() {
                    if !k.bytes().all(|b| b.is_ascii_digit()) { continue; }
                    match v { Kv::S(p) => all.push(PathBuf::from(p)), Kv::T(_) => if let Some(p) = v.str("path") { all.push(PathBuf::from(p)) } }
                }
            }
        }
    }
    dedupe(all.into_iter().filter(|l| l.join("steamapps").is_dir()))
}

/// What a library's appmanifest_<app>.acf says of an app
#[derive(Clone, Debug)]
pub struct Installed { pub dir: PathBuf, pub build: Option<String>,
    /// StateFlags has 4: Steam has every file of it (not while it installs or updates)
    pub complete: bool,
    /// StateFlags has a bit of an update that waits, runs or is paused (2, 256, 512, 1024), beside 4 or without it: other
    /// depots may still come (a game switched to its Windows build)
    pub updating: bool,
    /// each installed depot and its manifest
    pub depots: Vec<(u64, String)> }
pub fn installed(library: &Path, app: u64) -> Option<Installed> {
    let kv = read(&library.join(format!("steamapps/appmanifest_{app}.acf")))?;
    let st = kv.get("AppState")?;
    let dir = library.join("steamapps/common").join(st.str("installdir")?);
    let flags = st.str("StateFlags").and_then(|f| f.parse::<u64>().ok()).unwrap_or(0);
    let (complete, updating) = (flags & 4 != 0, flags & (2 | 256 | 512 | 1024) != 0);
    let depots = st.get("InstalledDepots").map(|d| d.entries().iter().filter_map(|(k, v)| Some((k.parse().ok()?, v.str("manifest")?.to_string()))).collect()).unwrap_or_default();
    Some(Installed { dir, build: st.str("buildid").map(String::from), complete, updating, depots })
}
/// `path` below `dir`, each name found without regard to case (a Windows game's names, on a Mac's or Linux's disk)
pub fn below(dir: &Path, path: &str) -> Option<PathBuf> {
    let mut at = dir.to_path_buf();
    if !at.exists() { return None; }
    for name in path.split('/').filter(|n| !n.is_empty() && *n != ".") {
        let exact = at.join(name);
        at = if exact.exists() { exact } else {
            std::fs::read_dir(&at).ok()?.filter_map(|e| e.ok()).find(|e| e.file_name().to_string_lossy().eq_ignore_ascii_case(name))?.path()
        };
    }
    Some(at)
}

/// An input found in Steam's files
#[derive(Clone, Debug)]
pub struct Found { pub path: PathBuf,
    /// "installed" (in the library's steamapps/common) or "depot" (downloaded with Steam's console, in steamapps/content)
    pub how: &'static str,
    pub library: PathBuf, pub build: Option<String>,
    /// the depot's manifest Steam says it has, when it says
    pub manifest: Option<String>,
    /// for an installed app: whether Steam has all of it
    pub complete: bool }
/// Where Steam's console (download_depot) puts a depot, below Steam's folder: on Windows, on Linux (beside its 32-bit
/// client) and on a Mac (inside its application). As far as we know: not checked against each system's Steam here
pub const CONTENT: &[&str] = &["steamapps/content", "ubuntu12_32/steamapps/content", "Steam.AppBundle/Steam/Contents/MacOS/steamapps/content"];
/// Every place in Steam's libraries that has the input: an app Steam installed, then a depot downloaded with its
/// console (download_depot <app> <depot> [<manifest>] puts it in <one of CONTENT>/app_<app>/depot_<depot>/)
/// An install that has not the depot the recipe names is not one of them (others(), below)
pub fn find(s: &SteamRef) -> Vec<Found> { find_in(&libraries(), &roots(), s) }
fn find_in(libs: &[PathBuf], roots: &[PathBuf], s: &SteamRef) -> Vec<Found> {
    let mut out = Vec::new();
    for l in libs {
        let Some(i) = installed(l, s.app).filter(|i| !lacks(i, s)) else { continue };
        let Some(p) = below(&i.dir, &s.path) else { continue };
        let manifest = s.depot.and_then(|d| i.depots.iter().find(|(n, _)| *n == d).map(|x| x.1.clone()));
        out.push(Found { path: p, how: "installed", library: l.clone(), build: i.build.clone(), manifest, complete: i.complete && !foreign(&i, s) });
    }
    if let Some(d) = s.depot {
        // the console writes below the Steam client's own program, which is in another folder on each system
        for r in roots {
            for c in CONTENT {
                let Some(p) = below(&r.join(c).join(format!("app_{}/depot_{d}", s.app)), &s.path) else { continue };
                out.push(Found { path: p, how: "depot", library: r.clone(), build: None, manifest: None, complete: true });
            }
        }
    }
    out.sort_by_key(|f| (!(f.how == "installed" && f.complete), f.how == "installed"));
    out
}
/// Whether an install lists its depots and the one the recipe names is not among them: the files are another platform's
/// (Steam installs a game's Linux or Mac build there) or another edition's. Where it lists none that is not known
fn foreign(i: &Installed, s: &SteamRef) -> bool { s.depot.is_some_and(|d| !i.depots.is_empty() && i.depots.iter().all(|(n, _)| *n != d)) }
/// The same, and Steam is done with it: while it installs or updates, the depot may still come, and the install counts as one
/// that is not finished
fn lacks(i: &Installed, s: &SteamRef) -> bool { i.complete && !i.updating && foreign(i, s) }
/// The installs of the app that have not the depot the recipe names, their folder still there: each one's folder, and the depots it has
pub fn others(s: &SteamRef) -> Vec<(PathBuf, Vec<u64>)> { others_in(&libraries(), s) }
fn others_in(libs: &[PathBuf], s: &SteamRef) -> Vec<(PathBuf, Vec<u64>)> {
    libs.iter().filter_map(|l| installed(l, s.app)).filter(|i| lacks(i, s) && i.dir.is_dir()).map(|i| (i.dir, i.depots.iter().map(|x| x.0).collect())).collect()
}
/// others() for a message: "the one installed in <folder> has depot 247242, not 247241: ..."
pub fn others_text(s: &SteamRef) -> Option<String> {
    let (dir, depots) = others(s).into_iter().next()?;
    Some(format!("the one installed in {} has depot {}, not {}: another platform's or another edition's files", dir.display(),
        depots.iter().map(|d| d.to_string()).collect::<Vec<_>>().join(", "), s.depot?))
}
/// Why the place best() gives was taken, for a message
pub fn why(s: &SteamRef, f: &Found) -> String {
    if f.how != "depot" { return if f.complete { "Steam has all of it installed".into() } else { "Steam has not finished installing it, and there is no downloaded depot".into() }; }
    others_text(s).unwrap_or_else(|| no_install(&libraries(), s))
}
/// Why no install of the app was taken, where none is another platform's
fn no_install(libs: &[PathBuf], s: &SteamRef) -> String {
    match libs.iter().filter_map(|l| installed(l, s.app)).find(|i| i.dir.is_dir()) {
        None => "Steam has not installed the app".into(),
        Some(i) if !i.complete || foreign(&i, s) => format!("Steam has not finished installing the app in {}", i.dir.display()),
        Some(i) => format!("the app installed in {} has no {}", i.dir.display(), s.path),
    }
}
/// The best place: a complete install, else a downloaded depot, else an install Steam has not finished
pub fn best(s: &SteamRef) -> Option<Found> { find(s).into_iter().next() }

/// How a person gets the input into Steam's files, for a message: the line to install it, and on a computer where
/// Steam does not install the app (a Windows game on a Mac) the console's line that downloads its depot
pub fn how_to_get(s: &SteamRef) -> String {
    // (to install it again would give the same files)
    if let (Some(line), false) = (depot_line(s), others(s).is_empty()) { return format!("with Steam's console (steam://open/console): {line}. pisco then finds it in Steam's files"); }
    let mut t = format!("in Steam: steam://install/{} (its page: https://store.steampowered.com/app/{}/)", s.app, s.app);
    if let Some(line) = depot_line(s) {
        t += &format!("; where Steam does not install it (a Windows game on a Mac, or on Linux without Steam Play), Steam's console (steam://open/console) downloads it: {line}");
    }
    t + ". pisco then finds it in Steam's files"
}
fn depot_line(s: &SteamRef) -> Option<String> { s.depot.map(|d| format!("download_depot {} {d}{}", s.app, s.manifest.as_ref().map(|m| format!(" {m}")).unwrap_or_default())) }

/// What `pisco steam` and the local server's GET /v1/steam say: Steam's libraries, and for each app of `apps` (its
/// name, its input's id and its [input.steam]) where Steam has it
pub fn report(apps: &[(String, String, SteamRef)]) -> Value {
    let libs = libraries();
    json!({
        "libraries": libs.iter().map(|l| l.display().to_string()).collect::<Vec<_>>(),
        "apps": apps.iter().map(|(name, input, s)| {
            let f = best(s);
            json!({
                "app": name, "input": input, "steam": s.app, "depot": s.depot,
                "found": f.as_ref().map(|f| json!({ "path": f.path.display().to_string(), "library": f.library.display().to_string(), "how": f.how, "build": f.build, "manifest": f.manifest, "complete": f.complete,
                    "same_manifest": match (&s.manifest, &f.manifest) { (Some(a), Some(b)) => Value::Bool(a == b), _ => Value::Null } })),
                "install": format!("steam://install/{}", s.app),
                "depot_line": depot_line(s),
                "other": others(s).first().map(|(dir, depots)| json!({ "path": dir.display().to_string(), "depots": depots })),
            })
        }).collect::<Vec<_>>(),
    })
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn takes_only_an_exact_yes() {
        assert_eq!(answer("pisco-steam: accepted 7\n", Some(0), 7), Ok(()));
        assert_eq!(answer("[S_API] a line of Steam's library\npisco-steam: accepted 7\n", Some(0), 7), Ok(()));
        // another app's, another code's, a signal's, a line that only begins so, one that is not the last, none
        for (out, code) in [("pisco-steam: accepted 70\n", Some(0)), ("pisco-steam: accepted 7\n", Some(1)), ("pisco-steam: accepted 7\n", None), ("pisco-steam: accepted 7 \n", Some(0)),
            ("pisco-steam: accepted 7\nmore\n", Some(0)), ("x pisco-steam: accepted 7\n", Some(0)), ("pisco-steam: no 7: refused\n", Some(0)), ("accepted", Some(0)), ("", Some(0))] {
            assert!(answer(out, code, 7).is_err(), "{out:?} {code:?}");
        }
        assert_eq!(answer("pisco-steam: no 7: Steam is not running\n", Some(2), 7), Err("Steam is not running".into()));
        assert_eq!(answer("", None, 7), Err("no answer from Steam (pisco-steam ended with a signal)".into()));
    }
    #[cfg(unix)]
    #[test]
    fn asks_the_program_and_does_not_wait_for_ever() {
        use std::os::unix::fs::PermissionsExt;
        let d = std::env::temp_dir().join(format!("pisco-steam-ask-{}", std::process::id()));
        std::fs::create_dir_all(&d).unwrap();
        // (a stand-in for pisco-steam, which this test alone runs: it says yes to app 1, which is no game)
        let p = d.join("pisco-steam");
        std::fs::write(&p, "#!/bin/sh\n[ \"$1\" = 3 ] && exec sleep 30\n[ \"$1\" = 1 ] && { echo 'pisco-steam: accepted 1'; exit 0; }\necho \"pisco-steam: no $1: refused\"; exit 1\n").unwrap();
        std::fs::set_permissions(&p, std::fs::Permissions::from_mode(0o755)).unwrap();
        let s = std::time::Duration::from_secs;
        assert_eq!(ask(&p, 1, s(20)), Ok(()));
        assert_eq!(ask(&p, 2, s(20)), Err("refused".into()));
        let t = std::time::Instant::now();
        assert_eq!(ask(&p, 3, std::time::Duration::from_millis(200)), Err("Steam did not answer in time".into()));
        assert!(t.elapsed() < s(10));
        assert!(ask(&d.join("none"), 1, s(20)).is_err());
        std::fs::remove_dir_all(&d).unwrap();
    }
    #[test]
    fn reads_vdf() {
        let kv = parse(r#""libraryfolders"
{
	"0"
	{
		"path"		"/home/a/.local/share/Steam"
		"apps" { "1812390" "1050666555" }
	}
	"1"		"D:\\SteamLibrary" // the older form
	"contentstatsid" "123" [$WIN32]
}"#).unwrap();
        let top = kv.get("LibraryFolders").unwrap();
        assert_eq!(top.get("0").unwrap().str("path"), Some("/home/a/.local/share/Steam"));
        assert_eq!(top.str("1"), Some("D:\\SteamLibrary"));
        assert_eq!(top.get("0").unwrap().get("apps").unwrap().str("1812390"), Some("1050666555"));
        assert_eq!(top.str("contentstatsid"), Some("123"));
        assert!(parse("\"a\" { \"b\" \"c\"").is_err());
        assert!(parse("\"a\" }").is_err());
        assert!(parse("\"a\"").is_err());
    }
    #[test]
    fn takes_the_depot_the_recipe_names() {
        let d = std::env::temp_dir().join(format!("pisco-steam-depots-{}", std::process::id()));
        let (lib, content) = (d.join("lib"), d.join("lib/steamapps/content/app_7/depot_71"));
        std::fs::create_dir_all(lib.join("steamapps/common/Game")).unwrap();
        let manifest = |flags: u32, depots: &str| std::fs::write(lib.join("steamapps/appmanifest_7.acf"), format!("\"AppState\" {{ \"installdir\" \"Game\" \"StateFlags\" \"{flags}\" {depots} }}")).unwrap();
        let s = SteamRef { app: 7, depot: Some(71), manifest: None, path: String::new() };
        let libs = [lib.clone()];
        let how = |s: &SteamRef| find_in(&libs, &libs, s).iter().map(|f| f.how).collect::<Vec<_>>();
        let (own, alien) = ("\"InstalledDepots\" { \"71\" { \"manifest\" \"1\" } }", "\"InstalledDepots\" { \"72\" { \"manifest\" \"2\" } }");
        let both = "\"InstalledDepots\" { \"72\" { \"manifest\" \"2\" } \"71\" { \"manifest\" \"1\" } }";
        // what Steam lists; what is found without a downloaded depot, and with one; whether the install is named as another's
        for (flags, depots, alone, beside, other) in [
            (4, own, vec!["installed"], vec!["installed", "depot"], false),
            (4, alien, vec![], vec!["depot"], true),
            (4, both, vec!["installed"], vec!["installed", "depot"], false),
            (4, "", vec!["installed"], vec!["installed", "depot"], false),
            (4, "\"InstalledDepots\" { }", vec!["installed"], vec!["installed", "depot"], false),
            // still installing, and an update that waits or runs beside what is there: the depot may come yet
            (1026, alien, vec!["installed"], vec!["depot", "installed"], false),
            (6, alien, vec!["installed"], vec!["depot", "installed"], false),
            (1030, alien, vec!["installed"], vec!["depot", "installed"], false),
            (6, own, vec!["installed"], vec!["installed", "depot"], false),   // (an update of the right one: as before)
            (68, alien, vec![], vec!["depot"], true),   // (4, and 64: the game runs)
        ] {
            manifest(flags, depots);
            let _ = std::fs::remove_dir_all(&content);
            assert_eq!(how(&s), alone, "{flags} {depots}");
            std::fs::create_dir_all(&content).unwrap();
            assert_eq!(how(&s), beside, "{flags} {depots}, with the depot downloaded");
            assert_eq!(others_in(&libs, &s), if other { vec![(lib.join("steamapps/common/Game"), vec![72])] } else { vec![] }, "{flags} {depots}");
        }
        // why an install was not taken; a manifest whose folder is gone is no install
        assert_eq!(no_install(&libs, &s), format!("Steam has not finished installing the app in {}", lib.join("steamapps/common/Game").display()));
        manifest(4, own);
        assert_eq!(no_install(&libs, &SteamRef { path: "DF".into(), ..s.clone() }), format!("the app installed in {} has no DF", lib.join("steamapps/common/Game").display()));
        manifest(4, alien);
        std::fs::remove_dir(lib.join("steamapps/common/Game")).unwrap();
        assert!(others_in(&libs, &s).is_empty());
        assert_eq!(no_install(&libs, &s), "Steam has not installed the app");
        std::fs::create_dir(lib.join("steamapps/common/Game")).unwrap();
        // a recipe that names no depot takes the install, whatever it has
        manifest(4, alien);
        let any = SteamRef { depot: None, ..s };
        assert_eq!(how(&any), ["installed"]);
        assert!(others_in(&libs, &any).is_empty());
        std::fs::remove_dir_all(&d).unwrap();
    }
    #[test]
    fn finds_a_path_without_regard_to_case() {
        let d = std::env::temp_dir().join(format!("pisco-steam-test-{}", std::process::id()));
        std::fs::create_dir_all(d.join("DF/DAGGER/ARENA2")).unwrap();
        // (the same folder: a disk that does not tell cases apart, as a Mac's, finds the name as it is asked)
        assert_eq!(below(&d, "df/dagger/arena2").unwrap().canonicalize().unwrap(), d.join("DF/DAGGER/ARENA2").canonicalize().unwrap());
        assert_eq!(below(&d, ""), Some(d.clone()));
        assert_eq!(below(&d, "DF/NOT"), None);
        std::fs::remove_dir_all(&d).unwrap();
    }
}
