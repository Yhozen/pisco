// SPDX-License-Identifier: GPL-2.0-or-later
// pisco-steam <app id>: asks the Steam client that is running on this computer whether it accepts the account signed in
// to it for one app, and says what it answered (docs/research/steam.md, docs/spec/local.md#steams-answer).
//
// The question is the one a game asks at its start (SteamAPI_Init), asked the same way: the person's own Steam's client
// library is loaded, and connected to the signed-in user as that app. The library then asks the client to accept the app
// for the account, and gives no user when the client refuses. PISCO has no opinion of its own on it:
//   - "accepted" is printed only when Steam gave a user and says it took this program for that app;
//   - everything else (no Steam, not running, nobody signed in, refused, an interface missing, a crash, a time-out) is a no;
//   - nothing is kept, so the next start asks again; and nothing sets the answer: no option, no variable, no file. The
//     library is looked for in the home folder the system gives the user, not in $HOME, and no other can be named;
//   - an app every account has (480, Valve's example) is a no: a yes to it says nothing of any game.
// Its callers start it with an empty environment, so that no variable of theirs (LD_PRELOAD) puts code into it.
// It reads no password, cookie or file of Steam's, never starts Steam, and prints no account name or id.
//
// It is a program of its own, not a part of pisco: Steam ties an app to a process, so each question needs its own; and
// pisco's Linux release is linked statically, and such a program cannot load a library.
//
// Output: its last line is `pisco-steam: accepted <app>` or `pisco-steam: no <app>: <why>` (Steam's library may print
// before it). Exit code: 0 accepted, 1 Steam refused, 2 Steam could not be asked. A caller takes the line and the code
// together, both exact, and anything else is a no: crates/pisco/src/steam.rs accepted(), web/steam-node.mjs.
#[cfg(all(unix, not(test)))]
fn main() {
    let args: Vec<String> = std::env::args().skip(1).collect();
    let Some(app) = args.first().and_then(|a| a.parse::<u32>().ok()).filter(|a| *a != 0 && args.len() == 1) else {
        eprintln!("usage: pisco-steam <a Steam app's id>");
        std::process::exit(2)
    };
    let (line, code) = match steam::home().and_then(|h| steam::library(&h)).and_then(|(home, lib)| steam::ask(&home, &lib, app)) {
        Ok(()) => (format!("accepted {app}"), 0),
        Err(steam::No::Refused) => (format!("no {app}: Steam refuses it: nobody is signed in to Steam here, or the account that is does not have this app"), 1),
        Err(steam::No::Unasked(why)) => (format!("no {app}: {why}"), 2),
    };
    println!("pisco-steam: {line}");
    // (at once: what Steam's library would do at the end of the process has no part in the answer)
    // SAFETY: println! has written the line out, and there is nothing else to end
    unsafe { libc::_exit(code) }
}
#[cfg(not(unix))]
fn main() { println!("pisco-steam: no 0: not on this system"); std::process::exit(2) }
#[cfg(all(unix, test))]
fn main() {}

#[cfg(unix)]
mod steam {
    use std::ffi::{c_char, c_int, c_void, CStr, CString};
    use std::os::unix::ffi::OsStrExt;
    use std::path::{Path, PathBuf};

    #[derive(Debug, PartialEq)]
    pub enum No { Refused, Unasked(String) }
    fn unasked<T>(why: impl Into<String>) -> Result<T, No> { Err(No::Unasked(why.into())) }

    /// The user's home folder as the system has it (not $HOME, which anything may set)
    pub fn home() -> Result<PathBuf, No> {
        // SAFETY: getpwuid's record is the C library's, read at once; this program has one thread
        let dir = unsafe { let p = libc::getpwuid(libc::getuid()); if p.is_null() || (*p).pw_dir.is_null() { None } else { Some(CStr::from_ptr((*p).pw_dir).to_bytes().to_vec()) } };
        match dir { Some(d) if d.starts_with(b"/") => Ok(PathBuf::from(std::ffi::OsStr::from_bytes(&d))), _ => unasked("the system names no home folder for this user") }
    }
    /// Steam's own client library in that home, where Steam keeps it for the games it starts
    pub fn library(home: &Path) -> Result<(PathBuf, PathBuf), No> {
        let places: &[&str] = if cfg!(target_os = "macos") { &["Library/Application Support/Steam/Steam.AppBundle/Steam/Contents/MacOS/steamclient.dylib"] }
            else { &[".steam/sdk64/steamclient.so", ".local/share/Steam/linux64/steamclient.so"] };
        match places.iter().map(|p| home.join(p)).find(|p| p.is_file()) { Some(l) => Ok((home.to_path_buf(), l)), None => unasked("no Steam client is installed for this user") }
    }

    type Obj = *mut c_void;
    /// A method of one of Steam's C++ interfaces by its place in the table: the object is its first argument, as the
    /// C++ ABI of Linux and macOS has it. The places are those of Valve's public Steamworks headers
    unsafe fn method(o: Obj, slot: usize) -> *const c_void { *(*(o as *const *const *const c_void)).add(slot) }

    /// Spacewar, the example of Valve's Steamworks: in every account's library
    const EVERYONES: u32 = 480;
    /// Asks. Called once in a process
    pub fn ask(home: &Path, lib: &Path, app: u32) -> Result<(), No> {
        if app == EVERYONES { return unasked("app 480 is Valve's example, which every account has: it is no game's own"); }
        // Steam's library reads which app this is from its environment, as Steam's launcher gives it. Nothing of another
        // game's start is left there, and no steam_appid.txt of the folder this was started in is found
        for (k, _) in std::env::vars_os() { if k.as_bytes().starts_with(b"Steam") { std::env::remove_var(k); } }
        std::env::set_var("SteamAppId", app.to_string());
        std::env::set_var("SteamGameId", app.to_string());
        std::env::set_var("HOME", home);
        let _ = std::env::set_current_dir("/");
        let path = CString::new(lib.as_os_str().as_bytes()).map_err(|_| No::Unasked("a path with a zero byte".into()))?;
        // SAFETY: the calls are those of Valve's public interfaces (SteamClient021, SteamUtils010), with their types. A
        // library that is not what it should be can crash this process: its caller then has no line, and that is a no
        unsafe {
            // no answer in 15 seconds ends the process (SIGALRM); 1 in the tests
            libc::alarm(if cfg!(test) { 1 } else { 15 });
            let so = libc::dlopen(path.as_ptr(), libc::RTLD_NOW);
            if so.is_null() {
                // (the loader's words have the home folder in them: for a person who runs this by hand, not in the answer)
                let e = libc::dlerror(); if !e.is_null() { eprintln!("pisco-steam: {}", CStr::from_ptr(e).to_string_lossy()); }
                return unasked("Steam's client library does not load");
            }
            let make = libc::dlsym(so, c"CreateInterface".as_ptr());
            if make.is_null() { return unasked("Steam's client library has no CreateInterface"); }
            let make: extern "C" fn(*const c_char, *mut c_int) -> Obj = std::mem::transmute(make);
            let client = make(c"SteamClient021".as_ptr(), std::ptr::null_mut());
            if client.is_null() { return unasked("this Steam has no interface SteamClient021"); }
            let create_pipe: extern "C" fn(Obj) -> i32 = std::mem::transmute(method(client, 0));
            let release_pipe: extern "C" fn(Obj, i32) -> u8 = std::mem::transmute(method(client, 1));
            let connect: extern "C" fn(Obj, i32) -> i32 = std::mem::transmute(method(client, 2));
            let release_user: extern "C" fn(Obj, i32, i32) = std::mem::transmute(method(client, 4));
            let utils_of: extern "C" fn(Obj, i32, *const c_char) -> Obj = std::mem::transmute(method(client, 9));
            let pipe = create_pipe(client);
            if pipe == 0 { return unasked("Steam is not running"); }
            let user = connect(client, pipe);
            // (no user: Steam refused the app, or nobody is signed in. Both are a no, and Steam's library does not say which)
            if user == 0 { release_pipe(client, pipe); return Err(No::Refused); }
            let utils = utils_of(client, pipe, c"SteamUtils010".as_ptr());
            let taken_for = if utils.is_null() { 0 } else { let app_id: extern "C" fn(Obj) -> u32 = std::mem::transmute(method(utils, 9)); app_id(utils) };
            release_user(client, pipe, user);
            release_pipe(client, pipe);
            // without an app id the library asks nothing and gives the user: that answer is about no app
            if taken_for != app { return unasked(format!("Steam took this for app {taken_for}, so it was not asked about {app}")); }
        }
        Ok(())
    }
}

// The question put to a stand-in for Steam's client library (fixtures/steam/steamclient.c, compiled here with the
// system's cc), which accepts app 1 only: no game has that id. Steam's library asks once a process, so does each case.
#[cfg(all(unix, test))]
mod tests {
    use super::steam::{ask, home, library, No};
    use std::path::{Path, PathBuf};
    use std::process::Command;

    #[test]
    #[ignore = "asks_a_client runs it, a process for each case"]
    fn one_question() {
        let v = |k: &str| std::env::var(k).unwrap();
        println!("\nanswer {:?}", ask(Path::new("/"), &PathBuf::from(v("FIXTURE_LIBRARY")), v("FIXTURE_APP").parse().unwrap()));
    }
    #[test]
    fn asks_a_client() {
        let d = std::env::temp_dir().join(format!("pisco-steam-client-{}", std::process::id()));
        std::fs::create_dir_all(&d).unwrap();
        let lib = d.join("steamclient.so");
        let c = concat!(env!("CARGO_MANIFEST_DIR"), "/../../fixtures/steam/steamclient.c");
        assert!(Command::new("cc").args(["-shared", "-fPIC", "-o"]).arg(&lib).arg(c).status().unwrap().success());
        // what the client is like, the app, the answer (None: the process ended without one)
        let refused = format!("{:?}", Err::<(), _>(No::Refused));
        for (mode, app, want) in [("signed-in", 1, Some("Ok(())")), ("signed-in", 480, Some("every account has")), ("signed-in", 2, Some(refused.as_str())), ("signed-out", 1, Some(refused.as_str())), ("not-running", 1, Some("Steam is not running")),
            ("other-app", 1, Some("Steam took this for app 2")), ("no-utils", 1, Some("Steam took this for app 0")), ("old", 1, Some("no interface SteamClient021")), ("crash", 1, None), ("hang", 1, None)] {
            // (a game's start leaves its app's id: it must not be asked about instead)
            let o = Command::new(std::env::current_exe().unwrap()).args(["--ignored", "--exact", "tests::one_question", "--nocapture"])
                .env("FIXTURE_LIBRARY", &lib).env("FIXTURE_APP", app.to_string()).env("FIXTURE_STEAM", mode).env("SteamAppId", "1").env("SteamOverlayGameId", "1").output().unwrap();
            let out = String::from_utf8_lossy(&o.stdout).into_owned();
            let line = out.lines().find_map(|l| l.strip_prefix("answer "));
            match want { Some(w) => assert!(line.is_some_and(|l| l.contains(w)), "{mode} {app}: {out}"), None => assert!(line.is_none() && !o.status.success(), "{mode} {app}: {out}") }
        }
        std::fs::remove_dir_all(&d).unwrap();
    }
    #[test]
    fn finds_steam_in_the_home_folder_only() {
        let d = std::env::temp_dir().join(format!("pisco-steam-home-{}", std::process::id()));
        std::fs::create_dir_all(&d).unwrap();
        assert!(matches!(library(&d), Err(No::Unasked(_))));
        assert!(home().unwrap().is_absolute());
        let at = d.join(if cfg!(target_os = "macos") { "Library/Application Support/Steam/Steam.AppBundle/Steam/Contents/MacOS/steamclient.dylib" } else { ".steam/sdk64/steamclient.so" });
        std::fs::create_dir_all(at.parent().unwrap()).unwrap(); std::fs::write(&at, "").unwrap();
        assert_eq!(library(&d), Ok((d.clone(), at)));
        std::fs::remove_dir_all(&d).unwrap();
    }
}
