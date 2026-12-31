// SPDX-License-Identifier: GPL-2.0-or-later
// PISCO Play on Windows, as the Start menu opens it (packaging/install.ps1): `pisco launcher` of the pisco.exe beside this
// program, with no console window. The server that is started then stays until the person signs out, and opening PISCO Play
// again uses it. What pisco says is in $PISCO_HOME\logs\launcher.log; a start that fails is said in a message.
#![cfg_attr(windows, windows_subsystem = "windows")]

#[cfg(not(windows))]
fn main() { eprintln!("pisco-play: for Windows; here: pisco launcher"); std::process::exit(2); }

#[cfg(windows)]
#[path = "../winreg.rs"]
mod winreg;

#[cfg(windows)]
fn main() {
    use std::{fs, os::windows::process::CommandExt, path::PathBuf, process::{Command, Stdio}};
    #[link(name = "user32")] unsafe extern "system" { fn MessageBoxW(window: *mut std::ffi::c_void, text: *const u16, title: *const u16, kind: u32) -> i32; }
    const OK_WARNING: u32 = 0x30;
    const YES_NO_QUESTION: u32 = 0x24;
    const YES: i32 = 6;
    const NO_WINDOW: u32 = 0x0800_0000;
    const OTHER_VERSION: i32 = 3;   // (pisco launcher's: crates/pisco/src/main.rs)
    let say = |text: &str, kind: u32| { let (text, title) = (winreg::wide(text), winreg::wide("PISCO Play")); unsafe { MessageBoxW(std::ptr::null_mut(), text.as_ptr(), title.as_ptr(), kind) } };

    let home = std::env::var_os("PISCO_HOME").map(PathBuf::from)
        .unwrap_or_else(|| PathBuf::from(std::env::var_os("HOME").or_else(|| std::env::var_os("USERPROFILE")).unwrap_or_else(|| ".".into())).join(".pisco"));
    let log = home.join("logs").join("launcher.log");
    let open = |more: &[&str]| -> Result<Option<i32>, String> {
        let pisco = std::env::current_exe().map_err(|e| e.to_string())?.with_file_name("pisco.exe");
        fs::create_dir_all(home.join("logs")).map_err(|e| format!("{}: {e}", home.display()))?;
        // (a file, not a pipe: the browser it starts would hold a pipe open. Added to, as an earlier one may still write)
        let file = || fs::OpenOptions::new().create(true).append(true).open(&log).map_err(|e| format!("{}: {e}", log.display()));
        let st = Command::new(&pisco).arg("launcher").args(more).args(std::env::args_os().skip(1)).creation_flags(NO_WINDOW)
            .stdin(Stdio::null()).stdout(file()?).stderr(file()?).status().map_err(|e| format!("{}: {e}", pisco.display()))?;
        Ok(st.code())
    };
    let mut ended = open(&[]);
    if ended == Ok(Some(OTHER_VERSION)) {
        if say("Another version of PISCO is running on this computer. Stop it and open this one?\n\nA game open in its window stops.", YES_NO_QUESTION) != YES { return; }
        ended = open(&["--replace"]);
    }
    let why = match ended {
        Ok(Some(0)) => return,
        Ok(_) => fs::read(&log).ok().and_then(|b| String::from_utf8_lossy(&b).lines().rev().find(|l| !l.trim().is_empty()).map(String::from)).unwrap_or_default(),
        Err(e) => e,
    };
    say(&format!("PISCO Play did not start, or stopped.\n\n{why}\n\nWhat it said is in {}", log.display()), OK_WARNING);
}
