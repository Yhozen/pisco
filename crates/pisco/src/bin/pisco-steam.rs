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
//     library is looked for in the home folder the system gives the user, not in $HOME, and pisco takes no other
//     name for it (on Windows it is the one the running Steam has written in the person's registry, where Steam's own DLL
//     finds it);
//   - an app every account has (480, Valve's example) is a no: a yes to it says nothing of any game.
// Its callers start it with an empty environment, so that no variable of theirs (LD_PRELOAD) puts code into it.
// It reads no password, cookie or file of Steam's, never starts Steam, and prints no account name or id.
//
// It is a program of its own, not a part of pisco: Steam ties an app to a process, so each question needs its own; and
// pisco's Linux release is linked statically, and such a program cannot load a library.
//
// In WSL, where no Steam for Linux is installed, the Steam of the Windows around it is asked: by pisco-steam.exe, this
// program built for Windows, in the folder this one is in. Its answer is passed on as it is.
//
// Output: its last line is `pisco-steam: accepted <app>` or `pisco-steam: no <app>: <why>` (Steam's library may print
// before it). Exit code: 0 accepted, 1 Steam refused, 2 Steam could not be asked. A caller takes the line and the code
// together, both exact, and anything else is a no: crates/pisco/src/steam.rs accepted(), web/steam-node.mjs.
#[cfg(all(any(unix, all(windows, target_arch = "x86_64")), not(test)))]
fn main() {
    let args: Vec<String> = std::env::args().skip(1).collect();
    let Some(app) = args.first().and_then(|a| a.parse::<u32>().ok()).filter(|a| *a != 0 && args.len() == 1) else {
        eprintln!("usage: pisco-steam <a Steam app's id>");
        std::process::exit(2)
    };
    #[cfg(target_os = "linux")]
    if let Some(code) = wsl::ask(app) { std::process::exit(code) }
    let (line, code) = match steam::home().and_then(|h| steam::library(&h)).and_then(|(home, lib)| steam::ask(&home, &lib, app)) {
        Ok(()) => (format!("accepted {app}"), 0),
        Err(steam::No::Refused) => (format!("no {app}: Steam refuses it: nobody is signed in to Steam here, or the account that is does not have this app"), 1),
        Err(steam::No::Unasked(why)) => (format!("no {app}: {why}"), 2),
    };
    println!("pisco-steam: {line}");
    // (at once: what Steam's library would do at the end of the process has no part in the answer)
    steam::end(code)
}
#[cfg(not(any(unix, all(windows, target_arch = "x86_64"))))]
fn main() { println!("pisco-steam: no 0: not on this system"); std::process::exit(2) }
#[cfg(all(any(unix, all(windows, target_arch = "x86_64")), test))]
fn main() {}

/// In WSL without a Steam for Linux: pisco-steam.exe beside this program asks Windows' Steam. None: not so here
#[cfg(all(target_os = "linux", not(test)))]
mod wsl {
    pub fn ask(app: u32) -> Option<i32> {
        // (Microsoft's kernel names itself; a Steam for Linux in WSL is asked itself)
        if !std::fs::read_to_string("/proc/sys/kernel/osrelease").ok()?.to_lowercase().contains("microsoft") { return None; }
        if super::steam::home().and_then(|h| super::steam::library(&h)).is_ok() { return None; }
        let me = std::env::current_exe().ok()?;
        let exe = std::fs::canonicalize(&me).unwrap_or(me).with_file_name("pisco-steam.exe");
        if !exe.is_file() { return None; }
        // (it takes this program's place: its line and its exit code are the answer. No child is started, which with Rust's
        // library would need a glibc newer than the 2.34 the releases promise)
        let e = std::os::unix::process::CommandExt::exec(std::process::Command::new(exe).arg(app.to_string()).env_clear());
        println!("pisco-steam: no {app}: pisco-steam.exe does not start ({e})");
        Some(2)
    }
}

#[cfg(all(windows, target_arch = "x86_64"))]
#[path = "../winreg.rs"]
mod winreg;

#[cfg(any(unix, all(windows, target_arch = "x86_64")))]
#[cfg_attr(test, allow(dead_code))] // (the tests name their own library)
mod steam {
    use std::ffi::{c_char, c_int, c_void};
    #[cfg(unix)] use std::{ffi::{CStr, CString}, os::unix::ffi::OsStrExt};
    use std::path::{Path, PathBuf};

    #[derive(Debug, PartialEq)]
    pub enum No { Refused, Unasked(String) }
    fn unasked<T>(why: impl Into<String>) -> Result<T, No> { Err(No::Unasked(why.into())) }

    /// Ends the process at once
    #[cfg(not(test))]
    pub fn end(code: i32) -> ! {
        // SAFETY: the answer is written out, and there is nothing else to end
        #[cfg(unix)] unsafe { libc::_exit(code) }
        #[cfg(windows)] unsafe { TerminateProcess(GetCurrentProcess(), code as u32); std::process::abort() }
    }

    #[cfg(windows)]
    #[link(name = "kernel32")] unsafe extern "system" {
        fn LoadLibraryExW(name: *const u16, file: *mut c_void, flags: u32) -> *mut c_void;
        fn GetProcAddress(library: *mut c_void, name: *const c_char) -> *mut c_void;
        fn GetCurrentProcess() -> *mut c_void;
        fn TerminateProcess(process: *mut c_void, code: u32) -> i32;
        fn GetLastError() -> u32;
    }
    /// The folder of the person's Steam
    #[cfg(windows)]
    pub fn home() -> Result<PathBuf, No> {
        match crate::winreg::text(r"Software\Valve\Steam", "SteamPath") { Some(p) if Path::new(&p).is_absolute() => Ok(PathBuf::from(p)), _ => unasked("no Steam client is installed for this user") }
    }
    /// The client library the running Steam names for 64-bit programs
    #[cfg(windows)]
    pub fn library(home: &Path) -> Result<(PathBuf, PathBuf), No> {
        let l = crate::winreg::text(r"Software\Valve\Steam\ActiveProcess", "SteamClientDll64").map(PathBuf::from).unwrap_or_else(|| home.join("steamclient64.dll"));
        if l.is_absolute() && l.is_file() { Ok((home.to_path_buf(), l)) } else { unasked("no Steam client is installed for this user") }
    }
    /// The library's CreateInterface
    #[cfg(windows)]
    fn load(lib: &Path) -> Result<*mut c_void, No> {
        use std::os::windows::ffi::OsStrExt;
        let path: Vec<u16> = lib.as_os_str().encode_wide().chain([0]).collect();
        // SAFETY: a zero ends the path. What the library needs is looked for beside it and in the system's folder, not in
        // PATH nor in the current folder
        let so = unsafe { LoadLibraryExW(path.as_ptr(), std::ptr::null_mut(), 0x100 | 0x800) };
        if so.is_null() { let e = unsafe { GetLastError() }; eprintln!("pisco-steam: error {e}"); return unasked("Steam's client library does not load"); }
        // SAFETY: a loaded library and a name with its zero
        Ok(unsafe { GetProcAddress(so, c"CreateInterface".as_ptr()) })
    }
    /// The library's CreateInterface
    #[cfg(unix)]
    fn load(lib: &Path) -> Result<*mut c_void, No> {
        let path = CString::new(lib.as_os_str().as_bytes()).map_err(|_| No::Unasked("a path with a zero byte".into()))?;
        // SAFETY: a path with its zero, and what the loader gives back
        unsafe {
            let so = libc::dlopen(path.as_ptr(), libc::RTLD_NOW);
            if so.is_null() {
                // (the loader's words have the home folder in them: for a person who runs this by hand, not in the answer)
                let e = libc::dlerror(); if !e.is_null() { eprintln!("pisco-steam: {}", CStr::from_ptr(e).to_string_lossy()); }
                return unasked("Steam's client library does not load");
            }
            Ok(libc::dlsym(so, c"CreateInterface".as_ptr()))
        }
    }
    /// No answer in 15 seconds ends the process (1 in the tests)
    fn no_longer_than() {
        let s = if cfg!(test) { 1 } else { 15 };
        // SAFETY: an alarm of the process's own (SIGALRM)
        #[cfg(unix)] unsafe { libc::alarm(s); }
        // (the thread runs before this goes on: none starts while a library that is loading holds the loader)
        #[cfg(windows)] {
            let (runs, seen) = std::sync::mpsc::channel();
            std::thread::spawn(move || {
                let _ = runs.send(());
                std::thread::sleep(std::time::Duration::from_secs(s));
                // SAFETY: this process, which has no answer
                unsafe { TerminateProcess(GetCurrentProcess(), 3) }
            });
            let _ = seen.recv();
        }
    }

    /// The user's home folder as the system has it (not $HOME, which anything may set)
    #[cfg(unix)]
    pub fn home() -> Result<PathBuf, No> {
        // SAFETY: getpwuid's record is the C library's, read at once; this program has one thread
        let dir = unsafe { let p = libc::getpwuid(libc::getuid()); if p.is_null() || (*p).pw_dir.is_null() { None } else { Some(CStr::from_ptr((*p).pw_dir).to_bytes().to_vec()) } };
        match dir { Some(d) if d.starts_with(b"/") => Ok(PathBuf::from(std::ffi::OsStr::from_bytes(&d))), _ => unasked("the system names no home folder for this user") }
    }
    /// Steam's own client library in that home, where Steam keeps it for the games it starts
    #[cfg(unix)]
    pub fn library(home: &Path) -> Result<(PathBuf, PathBuf), No> {
        let places: &[&str] = if cfg!(target_os = "macos") { &["Library/Application Support/Steam/Steam.AppBundle/Steam/Contents/MacOS/steamclient.dylib"] }
            else { &[".steam/sdk64/steamclient.so", ".local/share/Steam/linux64/steamclient.so"] };
        match places.iter().map(|p| home.join(p)).find(|p| p.is_file()) { Some(l) => Ok((home.to_path_buf(), l)), None => unasked("no Steam client is installed for this user") }
    }

    type Obj = *mut c_void;
    /// A method of one of Steam's C++ interfaces by its place in the table: the object is its first argument, as the
    /// C++ ABI of Linux and macOS has it, and 64-bit Windows'. The places are those of Valve's public Steamworks headers
    unsafe fn method(o: Obj, slot: usize) -> *const c_void { *(*(o as *const *const *const c_void)).add(slot) }

    /// Spacewar, the example of Valve's Steamworks: in every account's library
    const EVERYONES: u32 = 480;
    /// Asks. Called once in a process
    pub fn ask(home: &Path, lib: &Path, app: u32) -> Result<(), No> {
        if app == EVERYONES { return unasked("app 480 is Valve's example, which every account has: it is no game's own"); }
        // Steam's library reads which app this is from its environment, as Steam's launcher gives it. Nothing of another
        // game's start is left there, and no steam_appid.txt of the folder this was started in is found
        for (k, _) in std::env::vars_os() { if k.as_encoded_bytes().get(..5).is_some_and(|b| b.eq_ignore_ascii_case(b"steam")) { std::env::remove_var(k); } }
        std::env::set_var("SteamAppId", app.to_string());
        std::env::set_var("SteamGameId", app.to_string());
        #[cfg(unix)] { std::env::set_var("HOME", home); let _ = std::env::set_current_dir("/"); }
        #[cfg(windows)] let _ = std::env::set_current_dir(home);
        // SAFETY: the calls are those of Valve's public interfaces (SteamClient021, SteamUtils010), with their types. A
        // library that is not what it should be can crash this process: its caller then has no line, and that is a no
        unsafe {
            no_longer_than();
            let make = load(lib)?;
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
// system's cc; for Windows it is built before, and FIXTURE_CLIENT names it), which accepts app 1 only: no game has that id. Steam's library asks once a process, so does each case.
#[cfg(all(any(unix, all(windows, target_arch = "x86_64")), test))]
mod tests {
    use super::steam::{ask, No};
    #[cfg(unix)] use super::steam::{home, library};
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
        let lib = d.join(if cfg!(windows) { "steamclient64.dll" } else { "steamclient.so" });
        let c = concat!(env!("CARGO_MANIFEST_DIR"), "/../../fixtures/steam/steamclient.c");
        if let Some(made) = std::env::var_os("FIXTURE_CLIENT") { std::fs::copy(made, &lib).unwrap(); }
        else { assert!(Command::new("cc").args(["-shared", "-fPIC", "-o"]).arg(&lib).arg(c).status().unwrap().success()); }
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
    #[cfg(unix)]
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
