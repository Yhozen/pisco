// SPDX-License-Identifier: GPL-2.0-or-later
// pisco: builds, runs and inspects app images (docs/images.md).
//   pisco upgrade: the latest stable release of pisco and its kit (packaging/install.sh)
//   pisco build <recipe dir> [--input <id>=<path>]... [--yes] [--json] [--files-only] [--source <path>] [--out <image dir>] [--cache <dir>] [--compare <installed folder>]
//   pisco recipe <recipe dir> [--json | --keys]: the recipe as pisco reads it (JSON, for pisco gen and tools/build-app.sh), or the keys schema 1 knows
//   pisco install <name | recipe dir> [--rev <commit>] [--input <id>=<path>]... [--pull] [--yes] [--json]: built into the store
//     ($PISCO_HOME, ~/.pisco), or for an official app made only from this repository's sources, pulled (always
//     without a checkout; with --pull in one). A name: tag (official), owner/repo/tag (GitHub), @ns/tag, <git url>#tag
//     (docs/spec/distribution.md). An input with a url is fetched once the user says so (--yes says it)
//   pisco push <image | name> <ref>; pisco pull <ref> [--as <name>]: a registry (ghcr.io/<owner>/<name>:<tag>), for
//     apps made only from this repository's sources (docs/spec/distribution.md#registries)
//   pisco list; pisco remove <name>; pisco search [words]; pisco source add <@ns> <git url> | remove <@ns> | list
//   pisco run <image | name> [--session <session.json>] [--saves <dir>] [--chrome | --window] [-- app arguments]: --window is the native
//     host, in a window of its own (docs/native-host.md)
//   pisco open <image | name> [--port <n>] [--browser <name> | --no-browser] [-- app arguments]: the app in a browser's page (WebGPU, sound,
//     keyboard and mouse): serves the player and the app on this machine itself (no Node) and opens the page. `pisco run` is Node: no screen
//   pisco steam [--json]: Steam's libraries on this computer, and the apps whose input Steam ships that Steam has here
//   pisco launcher [--port <n>] [--browser <name> | --no-browser]: the launcher's page (launcher/README.md), in Chrome's app mode
//   pisco serve: PISCO on this computer for a page, http://127.0.0.1:7472/ with its API (/v1/: docs/spec/local.md)
//   --json (build, install): the steps as events a page can follow, one JSON object a line (crates/pisco/src/events.rs)
//   pisco census <image | title.exe> [--recipe <recipe dir> | --from base/windows-x86:1 --libraries a,b] [--dll-dir <system32>] [--all]
//   pisco inspect <image> [--files]
//   pisco sources <base | recipe dir> [--libraries a,b | --all-libraries]: the runtime files an app of that base links
//   pisco toolchain [fetch <tool>...]: the tools a build runs (packaging/toolchain.lock), where they are, fetched now
//   pisco kit <folder> [--bin <folder>] [--host <file>] [--native <folder>] [--launcher <folder>] [--store <folder>]: a kit (packaging/kit.toml) made from this checkout; pisco --version
//   pisco gen imports|recipe|lifter-options ...: the C a module is built with besides the runtime (crates/pisco/src/gen.rs)
//   (pisco page <phase> <request.json>: one phase of a build, its jobs written for a page to run: crates/pisco/src/page.rs)
// Its files (bases/, rt/, web/, tools) are a checkout's, found from this program's own place (target/release/pisco) or
// SW_ROOT, or a kit's ($PISCO_HOME/kit/<version>: crates/pisco/src/kit.rs).
#![allow(clippy::disallowed_methods)]   // (denied in the modules `pisco page` runs: crates/pisco/clippy.toml)
mod build;
mod census;
mod condition;
mod events;
mod gen;
mod installers;
mod kit;
mod msi;
mod native;
mod oci;
mod page;
mod recipe;
mod registry;
mod runner;
mod serve;
mod sources;
mod steam;
#[cfg(windows)] mod winreg;
mod store;
mod toolchain;
mod web;

use recipe::R;
use serde_json::json;
use std::path::{Path, PathBuf};
use std::process::Command;

fn usage() -> ! {
    eprintln!("usage:\n  pisco --version\n  pisco upgrade\n  pisco build <recipe dir> [--input <id>=<path>]... [--yes] [--json] [--files-only] [--source <path>] [--out <image dir>] [--cache <dir>] [--compare <installed folder>]\n  pisco recipe <recipe dir> [--json | --keys]\n  pisco base <base> [--check]\n  pisco install <app | owner/repo/app | @ns/app | <git url>#app | recipe dir | image dir> [--rev <commit>] [--input <id>=<path>]... [--pull] [--yes] [--json]\n  pisco push <image | name> <registry>/<repository>:<tag>\n  pisco pull <registry>/<repository>[:<tag> | @sha256:<digest>] [--as <name>]\n  pisco list\n  pisco remove <name>\n  pisco search [words]\n  pisco source add <@ns> <git url> | remove <@ns> | list\n  pisco run <image | name> [--session <session.json>] [--saves <dir>] [--chrome | --window] [-- app arguments]\n  pisco open <image | name> [--port <n>] [--browser <name> | --no-browser] [-- app arguments]\n  pisco serve\n  pisco launcher [--port <n>] [--browser <name> | --no-browser] [--replace]\n  pisco steam [--json]\n  pisco census <image | title.exe> [--recipe <recipe dir> | --from <base> --libraries a,b] [--all]\n  pisco inspect <image> [--files]\n  pisco sources <base | recipe dir> [--libraries a,b | --all-libraries]\n  pisco toolchain [fetch <tool>...]\n  pisco kit <folder> [--bin <folder>] [--host <file>] [--native <folder>] [--launcher <folder>] [--store <folder>]\n  pisco gen imports <guest bits> <lifted dir> <out.c> <runtime sources...> | gen recipe [recipe.json] | gen lifter-options <recipe.json>");
    std::process::exit(2);
}
struct Args { pos: Vec<String>, opts: Vec<(String, Option<String>)>, rest: Vec<String> }
fn parse(args: &[String], with_value: &[&str]) -> Args {
    let (mut pos, mut opts, mut rest) = (Vec::new(), Vec::new(), Vec::new());
    let mut i = 0;
    while i < args.len() {
        let a = &args[i];
        if a == "--" { rest = args[i + 1..].to_vec(); break; }
        if let Some(name) = a.strip_prefix("--") {
            if with_value.contains(&name) { opts.push((name.to_string(), args.get(i + 1).cloned())); i += 1; } else { opts.push((name.to_string(), None)); }
        } else { pos.push(a.clone()); }
        i += 1;
    }
    Args { pos, opts, rest }
}
impl Args {
    fn get(&self, k: &str) -> Option<PathBuf> { self.opts.iter().find(|(n, _)| n == k).and_then(|(_, v)| v.clone()).map(PathBuf::from) }
    fn flag(&self, k: &str) -> bool { self.opts.iter().any(|(n, _)| n == k) }
}

fn main() {
    let args: Vec<String> = std::env::args().skip(1).collect();
    let Some(cmd) = args.first() else { usage() };
    let root = kit::root();
    // --json: the events of a build a page can follow, one a line on stdout (crates/pisco/src/events.rs)
    if matches!(cmd.as_str(), "build" | "install") && args.iter().take_while(|a| *a != "--").any(|a| a == "--json") {
        events::set_json(true);
        events::emit(json!({ "event": "start", "command": cmd, "what": args.iter().skip(1).find(|a| !a.starts_with("--")), "pisco": kit::VERSION }));
    }
    // what a build that was stopped (Ctrl-C) left half made is removed first (crates/pisco/src/serve.rs sweep_dead)
    if matches!(cmd.as_str(), "build" | "install") { serve::sweep_dead(&root); }
    let r = match cmd.as_str() {
        "--version" | "-V" | "version" => { version(&root); Ok(()) }
        "upgrade" => { if args.len() != 1 { usage() } kit::upgrade() }
        "toolchain" => toolchain::cmd(&root, &args[1..]),
        "gen" => gen::cmd(&root, &args[1..], &|dll| native::api_table(&root, dll)),
        "page" => page::cmd(&root, &args[1..]),
        "kit" => { let a = parse(&args[1..], &["bin", "host", "native", "launcher", "store"]); let Some(out) = a.pos.first() else { usage() }; kit::make(&root, Path::new(out), a.get("bin").as_deref(), a.get("host").as_deref(), a.get("native").as_deref(), a.get("launcher").as_deref(), a.get("store").as_deref()) }
        "build" => { let a = parse(&args[1..], &["source", "out", "cache", "compare", "with", "input"]); let Some(p) = a.pos.first() else { usage() };
            build::build(&root, &build::Opts { recipe: p.into(), lock: a.flag("lock"), files_only: a.flag("files-only"), keep_inputs: false, yes: a.flag("yes"), source: a.get("source"), out: a.get("out"), cache: a.get("cache"), compare: a.get("compare"),
                with: a.opts.iter().filter(|(n, _)| n == "with" || n == "input").filter_map(|(_, v)| v.as_ref()?.split_once('=').map(|(k, p)| (k.to_string(), PathBuf::from(p)))).collect() }) }
        "install" => install(&root, &parse(&args[1..], &["input", "with", "source", "cache", "rev"])),
        "search" => { let a = parse(&args[1..], &[]); sources::search(&root, &a.pos).map(|found| {
            if found.is_empty() { println!("no recipe found"); }
            for (n, d, from, how) in found { println!("{n:24} {d:36} {from:22} pisco install {how}"); } }) }
        "source" => source_cmd(&root, &parse(&args[1..], &[])),
        "list" => list(),
        "push" => { let a = parse(&args[1..], &[]); let (Some(what), Some(to)) = (a.pos.first(), a.pos.get(1)) else { usage() };
            store::resolve_image(what).and_then(|img| registry::push(&img, to)).map(|d| println!("{what}: pushed to {to} ({d})")) }
        "pull" => { let a = parse(&args[1..], &["as"]); let Some(from) = a.pos.first() else { usage() };
            registry::pull(from).and_then(|(dir, name, digest)| {
                let name = a.get("as").map(|p| p.to_string_lossy().into_owned()).unwrap_or(name);
                let r = store::adopt(&dir, &name, &[("org.pisco.source", format!("oci:{from}@{digest}"))]);
                if r.is_err() { let _ = std::fs::remove_dir_all(&dir); }
                r.map(|app| {
                    if oci::open(&app).is_ok_and(|i| i.config["permissions"]["network"] == true) { println!("{name}: may be given a network ([permissions] network): no host of this pisco gives one"); }
                    println!("{name}: pulled into {} (pisco run {name})", app.display()) }) }) }
        "remove" => { let a = parse(&args[1..], &[]); let Some(n) = a.pos.first() else { usage() }; store::remove(n).map(|_| println!("{n}: removed")) }
        "run" => run(&root, &parse(&args[1..], &["session", "saves"])),
        "open" => open(&root, &parse(&args[1..], &["port", "browser"])),
        "launcher" => launcher(&root, &parse(&args[1..], &["port", "browser"])),
        "serve" => serve::serve(&root, parse(&args[1..], &[]).flag("list")),
        "steam" => steam_cmd(&root, &parse(&args[1..], &[])),
        "recipe" => recipe_cmd(&parse(&args[1..], &[])),
        "base" => base_cmd(&root, &parse(&args[1..], &[])),
        "census" => census(&root, &parse(&args[1..], &["from", "libraries", "recipe", "dll-dir"])),
        "inspect" => inspect(&parse(&args[1..], &[])),
        "sources" => sources(&root, &parse(&args[1..], &["libraries"])),
        "-h" | "--help" | "help" => usage(),
        _ => { eprintln!("pisco: unknown command {cmd}"); usage() }
    };
    if let Err(e) = r {
        if events::json() { events::emit(json!({ "event": "error", "message": e })); }
        eprintln!("pisco: {e}"); std::process::exit(1);
    }
}

/// `pisco --version`: its version, the host interface its images are built for, and where its files are
fn version(root: &Path) {
    println!("pisco {}", kit::VERSION);
    println!("host interface {}", oci::ABI);
    let what = if kit::is_checkout(root) { "a checkout" } else if kit::require(root).is_ok() { "a kit" } else { "missing" };
    println!("files {} ({what})", root.display());
    if let Ok((_, h)) = kit::host(root, "web/run-node.mjs") { println!("host {h}{}", if h == "node" { "" } else { " (experimental: Bun)" }); }
}
/// The image in Node (web/run-node.mjs) or in headless Chrome (tools/run-chrome.mjs): both read it with web/image.mjs.
/// Which program runs them is kit::host's (a kit's Bun host, or node)
fn run(root: &Path, a: &Args) -> R<()> {
    let Some(what) = a.pos.first() else { usage() };
    app_words(a, "run")?;
    kit::require(root)?;
    let image = store::resolve_image(what)?;
    let img = oci::open(&image)?;
    // an installed app keeps what it writes in the store (saves/<name>), unless --saves says where
    let saves = a.get("saves").or_else(|| image.starts_with(store::home().join("apps")).then(|| store::home().join("saves").join(img.config["name"].as_str().unwrap_or("app"))));
    // --window: the native host (docs/native-host.md), in a window of its own
    let window = a.flag("window");
    if window {
        if a.flag("chrome") { return Err("--window and --chrome: one of them".into()); }
        if !has_screen(&img.config) { return Err(format!("{what}: it draws nothing: it has no use for a window")); }
        if kit::native(root).is_none() { return Err(format!("--window: {}", kit::NO_NATIVE)); }
    }
    // Node has no screen: an app that draws runs unseen there. Said to a person (a terminal), not into a test's log
    if !a.flag("chrome") && !window && a.get("session").is_none() && has_screen(&img.config) && std::io::IsTerminal::is_terminal(&std::io::stderr()) {
        build::say(&format!("{0} draws to a screen, and pisco run has none: it runs unseen, with no keyboard. To see and play it: pisco open {what}", img.config["name"].as_str().unwrap_or("it")));
    }
    let script = if a.flag("chrome") { "tools/run-chrome.mjs" } else { "web/run-node.mjs" };
    let asks = kit::asks_steam(&img.config);
    if asks { kit::only_own(root)?; }
    let (mut cmd, host) = if window { kit::node(root, script) } else { kit::host(root, script)? };
    // (a page of the headless Chrome's never asks Steam: tools/run-chrome.mjs keeps its options)
    if asks && !a.flag("chrome") { kit::plain(&mut cmd); }
    // (on the native host an app has the arguments its recipe gives for it, unless some are given here)
    let own: Vec<String> = img.config["run"]["native"].as_array().filter(|_| window && a.rest.is_empty()).into_iter().flatten().filter_map(|v| v.as_str().map(String::from)).collect();
    cmd.arg(&image).args(&a.rest).args(&own);
    if window { cmd.env("SW_GPU", "native"); if std::env::var_os("SW_WINDOW").is_none() { cmd.env("SW_WINDOW", "full"); } }
    if let Some(s) = a.get("session") { cmd.env("SW_SESSION", s); }
    if let Some(s) = saves { std::fs::create_dir_all(&s).map_err(|e| format!("{}: {e}", s.display()))?; cmd.env("SW_SAVES", s); }
    let st = cmd.status().map_err(|e| format!("{host}: {e}{}", if host == "node" { " (pisco run needs Node 24: docs/images.md#installing-pisco)" } else { "" }))?;
    std::process::exit(st.code().unwrap_or(1));
}

/// The app's arguments go after `--`: words after the image without it were dropped, and the app ran without them
/// (Doom's timedemo, `-timedemo demo1`, then ran as the game, and met a case the lifter had missed)
fn app_words(a: &Args, cmd: &str) -> R<()> {
    if a.pos.len() > 1 {
        let words = a.pos[1..].join(" ");
        return Err(format!("{words}: the app's arguments go after `--` (pisco {cmd} {} -- {words})", a.pos[0]));
    }
    Ok(())
}
/// Whether the app draws to a screen: a Windows or console app with a display, a machine that is one
/// (web/image.mjs's settings)
fn has_screen(config: &serde_json::Value) -> bool {
    config["run"]["display"].is_string() || matches!(config["platform"].as_str(), Some("atari-2600" | "atari-800xl" | "ps5" | "dos" | "react-native" | "dotnet"))
}
/// `pisco open <image | name>`: the app in the player (web/browser: WebGPU, sound, keyboard, mouse; docs/player.md),
/// served from this machine by pisco itself until Ctrl-C (serve.rs, web.rs: docs/spec/image.md's tree), or by the
/// `pisco serve` of this version already running. The page keeps what the app saves (in the browser's own storage,
/// not in the store's saves/)
fn open(root: &Path, a: &Args) -> R<()> {
    let Some(what) = a.pos.first() else { usage() };
    app_words(a, "open")?;
    kit::require(root)?;
    let image = store::resolve_image(what)?;
    let img = oci::open(&image)?;
    if kit::asks_steam(&img.config) { kit::only_own_pages(root)?; }
    let image = image.canonicalize().map_err(|e| format!("{}: {e}", image.display()))?;
    let name = img.config["name"].as_str().unwrap_or("app").to_string();
    let installed = store::home().join("apps").canonicalize().is_ok_and(|apps| image.starts_with(apps));
    // PISCO's one port on this computer (serve::PORT, 7472): the page keeps what an app saves by its origin, port
    // included, so another port would not find the saves of the last run. --port says another
    let port: u16 = match a.get("port") {
        Some(p) => p.to_string_lossy().parse().map_err(|_| format!("--port {}: a port number", p.display()))?,
        None => serve::port(),
    };
    // PISCO on this computer is served by pisco itself (crates/pisco/src/serve.rs, web.rs): the page of this version
    // and the image, as docs/spec/image.md's tree; no Node. A pisco serve of this version already there serves it
    let running = serve::running(port);
    let server = match &running {
        Some(v) if v == kit::VERSION && installed => None,
        Some(v) if v == kit::VERSION => return Err(format!("{}: a pisco serve is running on 127.0.0.1:{port}, and serves installed apps only: install it (pisco install), or stop that one", image.display())),
        Some(v) => return Err(format!("127.0.0.1:{port}: pisco {v} is serving there, and this is pisco {}: stop it first", kit::VERSION)),
        None => {
            // (a server just stopped may hold the port a moment longer)
            let mut tries = 0;
            let s = loop {
                match serve::start_on(root, port) { Ok(s) => break s, Err(e) if tries >= 20 => return Err(format!("{e} (one at a time: the page keeps an app's saves by this address)")), Err(_) => { tries += 1; std::thread::sleep(std::time::Duration::from_millis(100)); } }
            };
            if !installed { s.add_image(&name, image.clone()); }
            Some(s)
        }
    };
    // the player (docs/player.md): this app, started at once; its arguments as &args= (one text: web::args_text)
    let enc = |s: &str| s.bytes().map(|b| if b.is_ascii_alphanumeric() || b"-_.~".contains(&b) { (b as char).to_string() } else { format!("%{b:02X}") }).collect::<String>();
    let url = format!("http://127.0.0.1:{port}/play/{}/?app={}&autostart=1{}", kit::VERSION, enc(&name), if a.rest.is_empty() { String::new() } else { format!("&args={}", enc(&web::args_text(&a.rest))) });
    println!("{name}: {url}");
    if server.is_some() { println!("{name}: served from this machine until Ctrl-C. The page needs a browser with WebGPU (it is tested in Chrome): click the page to give it the keyboard and the mouse"); }
    else { println!("{name}: served by the pisco serve already running on 127.0.0.1:{port}"); }
    let name = name.as_str();
    if !a.flag("no-browser") && !browse(a, &url, false) { println!("{name}: no browser was opened: open the address above in one with WebGPU"); }
    if server.is_some() { loop { std::thread::park(); } }
    Ok(())
}

/// Opens `url` in a browser: --browser <program or macOS app>, or `default` (the system's); otherwise Chrome when it is
/// there, as the page is tested in it and the system's default may have no WebGPU (Safari before macOS 26). `app`: in
/// Chrome's app mode (a window of its own, no address bar), for the launcher
fn browse(a: &Args, url: &str, app: bool) -> bool {
    let quiet = |c: &mut Command| c.stdout(std::process::Stdio::null()).stderr(std::process::Stdio::null()).status().is_ok_and(|s| s.success());
    let system = || quiet(&mut if cfg!(windows) { let mut c = Command::new("rundll32"); c.arg("url.dll,FileProtocolHandler").arg(url); c } else { let mut c = Command::new(if cfg!(target_os = "macos") { "open" } else { "xdg-open" }); c.arg(url); c });
    let chrome_args: Vec<String> = if app { vec![format!("--app={url}")] } else { vec![url.to_string()] };
    let with = |b: &str| if cfg!(target_os = "macos") { quiet(Command::new("open").args(if app { vec!["-na", b, "--args"] } else { vec!["-a", b] }).args(&chrome_args)) }
        else { Command::new(b).args(&chrome_args).stdout(std::process::Stdio::null()).stderr(std::process::Stdio::null()).spawn().is_ok() };
    match a.get("browser").map(|b| b.to_string_lossy().into_owned()) {
        Some(b) if b == "default" => system(),
        Some(b) => with(&b) || { println!("{b} could not be started"); false },
        None if cfg!(windows) => windows_browsers().iter().any(|b| with(b)) || system(),
        None => (if cfg!(target_os = "macos") { vec!["Google Chrome"] } else { vec!["google-chrome", "google-chrome-stable", "chromium", "chromium-browser"] }).into_iter().any(with) || system(),
    }
}

/// Chrome and Edge where their installers put them on Windows (neither is on the PATH there)
fn windows_browsers() -> Vec<String> {
    ["Google\\Chrome\\Application\\chrome.exe", "Microsoft\\Edge\\Application\\msedge.exe"].iter()
        .flat_map(|b| ["ProgramFiles", "ProgramFiles(x86)", "LOCALAPPDATA"].iter().filter_map(move |d| Some(PathBuf::from(std::env::var_os(d)?).join(b))))
        .filter(|p| p.is_file()).map(|p| p.to_string_lossy().into_owned()).collect()
}

/// The exit code of `pisco launcher` where another version is serving
const OTHER_VERSION: i32 = 3;
/// `pisco launcher [--port <n>] [--browser <name> | --no-browser] [--replace]`: the launcher (launcher/README.md), a page of PISCO
/// on this computer at /launcher/: a pisco serve of this version already running serves it, else this one does
/// until Ctrl-C. Opened in Chrome's app mode when Chrome is there. The launcher's own app (launcher/shell) does the
/// same with a window of its own. Another version serving there: exit code 3, or with --replace it is stopped
fn launcher(root: &Path, a: &Args) -> R<()> {
    kit::require(root)?;
    let port: u16 = match a.get("port") {
        Some(p) => p.to_string_lossy().parse().map_err(|_| format!("--port {}: a port number", p.display()))?,
        None => serve::port(),
    };
    let mut there = serve::running(port);
    if a.flag("replace") && there.as_ref().is_some_and(|v| v != kit::VERSION) { serve::end(port)?; there = None; }
    let server = match there {
        Some(v) if v == kit::VERSION => None,
        Some(v) => { eprintln!("pisco: 127.0.0.1:{port}: pisco {v} is serving there, and this is pisco {}: stop it first (--replace does)", kit::VERSION); std::process::exit(OTHER_VERSION); }
        None => {
            if kit::launcher(root).is_none() { return Err("the launcher's pages are not here: in a checkout, pnpm --filter @pisco-cloud/launcher build in cloud/ (or PISCO_LAUNCHER=<folder>)".into()); }
            Some(serve::start_on(root, port)?)
        }
    };
    let url = format!("http://127.0.0.1:{port}/launcher/");
    println!("the launcher: {url}{}", if server.is_some() { " (served from this machine until Ctrl-C)" } else { " (served by the pisco serve already running)" });
    if !a.flag("no-browser") && !browse(a, &url, true) { println!("no browser was opened: open the address above in one with WebGPU"); }
    if server.is_some() { loop { std::thread::park(); } }
    Ok(())
}

/// `pisco base <base> [--check]`: what a base promises (docs/spec/base.md); --check: its provides against what its
/// sources answer for (tests/layout.sh)
fn base_cmd(root: &Path, a: &Args) -> R<()> {
    let Some(from) = a.pos.first() else { usage() };
    let b = recipe::load_base(root, from)?;
    if a.flag("check") {
        let bad = recipe::check_provides(root, &b)?;
        for l in &bad { println!("{l}"); }
        if !bad.is_empty() { std::process::exit(1); }
        println!("{}: provides is what its sources answer for ({} DLLs, {} libraries)", b.reference(), b.provides.len(), b.libraries.len());
        return Ok(());
    }
    println!("{} ({}, {}): {} {}", b.reference(), b.platform, b.stability, b.os, b.architecture);
    println!("  provides {}", if b.provides.is_empty() { "-".to_string() } else { b.provides.join(" ") });
    for (n, l) in &b.libraries { println!("  library {n}: {} ({})", l.provides.join(" "), l.description); }
    Ok(())
}

/// `pisco recipe <dir> --json`: the recipe as pisco reads it, the one reader of recipes (pisco gen and
/// tools/build-app.sh take this); `--keys`: what schema 1 knows, for tests/run.sh spec
fn recipe_cmd(a: &Args) -> R<()> {
    if a.flag("keys") {
        for k in recipe::KEYS { println!("key {k}"); }
        for k in recipe::HINTS { println!("hint {k}"); }
        for k in recipe::EXTRACT_KINDS { println!("extract-kind {k}"); }
        for k in recipe::CPU_FEATURES { println!("cpu-feature {k}"); }
        for k in recipe::DLL_CHOICES { println!("dll-choice {k}"); }
        for k in recipe::QUIRKS { println!("quirk {k}"); }
        for k in recipe::STEAM_KEYS { println!("steam-key {k}"); }
        for k in recipe::BESIDE_KEYS { println!("beside-key {k}"); }
        for k in recipe::BASE_KEYS { println!("base-key {k}"); }
        return Ok(());
    }
    let Some(dir) = a.pos.first() else { usage() };
    let r = recipe::load_recipe(Path::new(dir))?;
    let pin = |p: &recipe::Pin| match p { recipe::Pin::Sha256(l) => json!({ "sha256": l }), recipe::Pin::BuiltBy(b) => json!({ "built_by": b }), recipe::Pin::Unpinned(w) => json!({ "unpinned": w }) };
    let mut j = json!({
        "schema": 1, "name": r.name, "from": r.from, "platform": r.platform, "libraries": r.libraries,
        "about": { "display_name": r.display_name, "version": r.version, "revision": r.revision },
        "inputs": r.inputs.iter().map(|i| json!({ "id": i.id, "kind": if i.folder { "folder" } else { "file" }, "file": i.file, "files": i.files, "pin": pin(&i.pin), "url": i.urls, "size": i.size, "where": i.where_, "steam": i.steam.as_ref().map(|x| json!({ "app": x.app, "depot": x.depot, "manifest": x.manifest, "path": x.path })),
            "beside": i.beside.iter().map(|b| json!({ "file": b.file, "size": b.size, "sha256": b.sha256 })).collect::<Vec<_>>() })).collect::<Vec<_>>(),
        "run": { "exe": r.exe, "display": r.display, "args": r.args, "env": r.env, "blaster": r.blaster, "pipeline_wait": r.pipeline_wait },
        "cpu": { "features": r.cpu, "processors": r.processors, "ordered": r.ordered.then_some(true) }, "dll": r.dll, "files": r.files, "quirks": r.quirks_json(), "permissions": { "network": r.network },
        "registry": r.registry.iter().map(|v| match &v.data {
            recipe::RegData::Dword(n) => json!({ "key": v.key, "name": v.name, "type": "dword", "value": n }),
            recipe::RegData::Sz(s) => json!({ "key": v.key, "name": v.name, "type": "sz", "value": s }) }).collect::<Vec<_>>(),
        "code": { "entries": r.entries.iter().map(|e| format!("{e:x}")).collect::<Vec<_>>(), "base": r.base_address.map(|b| format!("{b:x}")), "load": r.load },
        "warmup": r.shaders.as_ref().map(|w| json!({ "frames": w.frames, "session": w.session })),
        "hints": { "pisco": { "split": r.split, "opt": r.opt, "width": r.width } },
    });
    if let Some(d) = &r.cwd { j["run"]["cwd"] = json!(d); }
    if let Some(a) = r.steam_app { j["run"]["steam_app"] = json!(a); }
    if let Some(n) = &r.native { j["run"]["native"] = json!(n); }
    if !r.starts.is_empty() { j["run"]["starts"] = r.starts.iter().map(|s| s.json()).collect(); }
    println!("{}", serde_json::to_string_pretty(&j).map_err(|e| e.to_string())?);
    Ok(())
}

/// `pisco install <recipe dir | name>`: the recipe (a folder, or a name: docs/spec/distribution.md#names) built into
/// the store, where `pisco run <name>` finds it. An official app whose inputs are all built_by is pulled instead
/// (<images>/<name>:<pisco's version>, packaging/registry.toml) when there is no checkout, or with --pull
fn install(root: &Path, a: &Args) -> R<()> {
    let Some(what) = a.pos.first() else { usage() };
    let rev = a.get("rev").map(|p| p.to_string_lossy().into_owned());
    if oci::is_image(Path::new(what)) { return install_image(Path::new(what)); }
    if !kit::builds(root) { return install_without_building(root, what); }
    let found = sources::resolve(root, what, rev.as_deref())?;
    let r = recipe::load_recipe(&found.dir)?;
    let official = !found.third_party && !found.source.starts_with("dir:");
    let built_by_only = !r.inputs.is_empty() && r.inputs.iter().all(|i| matches!(i.pin, recipe::Pin::BuiltBy(_)));
    if a.flag("pull") && !(official && built_by_only) {
        return Err(format!("{}: --pull is for an official app made only from this repository's sources; this one is made from {} here", r.name, if official { "files of the user's or of their publisher's: it is built" } else { "a recipe that is not official: it is built" }));
    }
    if official && built_by_only && (a.flag("pull") || !kit::is_checkout(root)) { return install_pull(root, &r.name); }
    if found.third_party {
        sources::check_third_party(&r, &found.dir.file_name().unwrap_or_default().to_string_lossy())?;
        build::say(&format!("{}: a third party's recipe ({}): PISCO's reviewers have not read it; read it before you give it your files", r.name, found.source));
    }
    if official && built_by_only { build::say(&format!("{}: built here from this checkout's sources (pisco install {} --pull takes the official image instead)", r.name, r.name)); }
    let staging = store::staging(&r.name)?;
    let with = a.opts.iter().filter(|(n, _)| n == "with" || n == "input").filter_map(|(_, v)| v.as_ref()?.split_once('=').map(|(k, p)| (k.to_string(), PathBuf::from(p)))).collect();
    let res = build::build(root, &build::Opts { recipe: found.dir.clone(), lock: false, files_only: false, keep_inputs: true, yes: a.flag("yes"), source: a.get("source"), out: Some(staging.clone()), cache: a.get("cache"), compare: None, with });
    if let Err(e) = res { let _ = std::fs::remove_dir_all(&staging); return Err(e); }
    let source = found.source.clone();
    let app = store::adopt(&staging, &r.name, &[("org.pisco.source", found.source)])?;
    if r.network { tell(&format!("{}: may be given a network ([permissions] network): no host of this pisco gives one", r.name)); }
    installed(&r.name, &app, &source, &format!("{}: installed in {} (pisco run {})", r.name, app.display(), r.name));
    Ok(())
}
/// An image's folder copied to `to` with the blobs it names, no others: an app's folder in a store has a link to the blobs of
/// all of them. Windows does not follow that link in WSL's files, so the store's blobs are looked for beside it too. Its name
fn copy_image(at: &Path, to: &Path) -> R<String> {
    let has = |d: PathBuf| Some(d).filter(|d| d.is_dir());
    let blobs = has(at.join("blobs").join("sha256")).or_else(|| has(at.parent()?.parent()?.join("blobs").join("sha256"))).ok_or(format!("{}: no blobs/sha256 there", at.display()))?;
    let own = to.join("blobs").join("sha256");
    for f in ["oci-layout", "index.json"] { kit::copy_tree(&at.join(f), &to.join(f))?; }
    let take = |digest: &str| -> R<()> {
        let hex = digest.strip_prefix("sha256:").unwrap_or(digest);
        if hex.len() != 64 || !hex.bytes().all(|b| b.is_ascii_hexdigit()) { return Err(format!("{}: {digest}: not a blob's digest", at.display())); }
        if !own.join(hex).is_file() { kit::copy_tree(&blobs.join(hex), &own.join(hex))?; }
        Ok(())
    };
    // the manifest and the config first: an image opens with them, and then says what else it names
    let read = |p: &Path| -> R<serde_json::Value> { serde_json::from_slice(&std::fs::read(p).map_err(|e| format!("{}: {e}", p.display()))?).map_err(|e| format!("{}: {e}", p.display())) };
    let index = read(&to.join("index.json"))?;
    let manifest = index["manifests"][0]["digest"].as_str().ok_or(format!("{}: its index names no manifest", at.display()))?;
    take(manifest)?;
    let m = read(&own.join(manifest.trim_start_matches("sha256:")))?;
    take(m["config"]["digest"].as_str().unwrap_or(""))?;
    let img = oci::open(to)?;
    for d in store::blobs_of(&img) { take(&d)?; }
    img.config["name"].as_str().map(String::from).ok_or(format!("{}: its config has no name", at.display()))
}
/// An image folder (pisco build --out, here or on another computer of the person's: Windows builds none) copied into the store
fn install_image(dir: &Path) -> R<()> {
    let at = dir.canonicalize().map_err(|e| format!("{}: {e}", dir.display()))?;
    let staging = store::staging("image")?;
    let source = format!("image:{}", dir.display());
    let app = copy_image(&at, &staging).and_then(|name| Ok((store::adopt(&staging, &name, &[("org.pisco.source", source.clone())])?, name)));
    if app.is_err() { let _ = std::fs::remove_dir_all(&staging); }
    let (app, name) = app?;
    installed(&name, &app, &source, &format!("{name}: installed in {} from the image {} (pisco run {name})", app.display(), dir.display()));
    Ok(())
}
/// `pisco install <name>` where nothing is built (a kit for Windows): an official app that is pulled, as the catalogue
/// says, so no recipe is fetched and git is not needed. Any other is refused before anything is downloaded
fn install_without_building(root: &Path, what: &str) -> R<()> {
    if store::check_name(what).is_err() || Path::new(what).join("recipe.toml").is_file() { return Err(kit::no_build(what.rsplit(['/', '\\', '#']).next().unwrap_or(what))); }
    let index = sources::catalogue_index(root)?;
    let app = index["apps"].as_array().into_iter().flatten().find(|x| x["name"] == what).ok_or(format!("{what}: no app of that name (pisco search), and not a folder"))?;
    if app["needs"] == "pull" { install_pull(root, what) } else { Err(kit::no_build(what)) }
}
/// An official image pulled into the store: <images>/<name>:<version>, the one this pisco's release published
fn install_pull(root: &Path, name: &str) -> R<()> {
    let o = kit::official(root)?;
    if let Some(why) = o.unpublished.get(name) { return Err(format!("{name}: made only from this repository's sources, but not published ({why}): it is built in a checkout of the repository (pisco install {name} there)")); }
    let from = format!("{}/{name}:{}", o.images, kit::VERSION);
    build::say(&format!("{name}: made only from this repository's sources: pulling the official image {from}"));
    let (dir, title, digest) = registry::pull(&from).map_err(|e| format!("{e} (the official image of {name} for pisco {}: tools/publish.sh pushes it)", kit::VERSION))?;
    if title != name { let _ = std::fs::remove_dir_all(&dir); return Err(format!("{from}: its manifest names {title}, not {name}")); }
    let app = store::adopt(&dir, name, &[("org.pisco.source", format!("oci:{from}@{digest}"))]);
    if app.is_err() { let _ = std::fs::remove_dir_all(&dir); }
    let app = app?;
    if oci::open(&app).is_ok_and(|i| i.config["permissions"]["network"] == true) { tell(&format!("{name}: may be given a network ([permissions] network): no host of this pisco gives one")); }
    installed(name, &app, &format!("oci:{from}@{digest}"), &format!("{name}: installed in {} from {from} (pisco run {name})", app.display()));
    Ok(())
}
/// `pisco steam [--json]`: Steam's libraries on this computer, and for each app whose input Steam ships
/// ([input.steam]) whether Steam has it, and how to install the app
fn steam_cmd(root: &Path, a: &Args) -> R<()> {
    let rep = steam::report(&sources::steam_apps(root, None)?);
    if a.flag("json") { println!("{}", serde_json::to_string_pretty(&rep).map_err(|e| e.to_string())?); return Ok(()); }
    let libs = rep["libraries"].as_array().cloned().unwrap_or_default();
    if libs.is_empty() { println!("Steam: not found on this computer (PISCO_STEAM names its folder: the one with steamapps/ in it)"); }
    else { println!("Steam: {} {}", if libs.len() == 1 { "a library," } else { "libraries:" }, libs.iter().filter_map(|l| l.as_str()).collect::<Vec<_>>().join(", ")); }
    for x in rep["apps"].as_array().into_iter().flatten() {
        let (name, input, app) = (x["app"].as_str().unwrap_or(""), x["input"].as_str().unwrap_or(""), x["steam"].as_u64().unwrap_or(0));
        let f = &x["found"];
        if let (true, Some(o)) = (f.is_null(), x["other"].as_object()) {
            println!("{name:20} Steam app {app}: installed in {}, but not the depot the recipe wants (it has {}). Type `{}` in Steam's console: steam://open/console", o["path"].as_str().unwrap_or(""),
                o["depots"].as_array().into_iter().flatten().map(|d| d.to_string()).collect::<Vec<_>>().join(", "), x["depot_line"].as_str().unwrap_or(""));
        } else if f.is_null() {
            println!("{name:20} Steam app {app}: not in Steam's libraries here. Install it: {}{}", x["install"].as_str().unwrap_or(""),
                x["depot_line"].as_str().map(|d| format!(" (or, where Steam does not install it, type `{d}` in Steam's console: steam://open/console)")).unwrap_or_default());
        } else {
            let other = if f["same_manifest"] == false { ", another version than the recipe's" } else { "" };
            let unfinished = if f["complete"] == false { ", Steam has not finished installing it" } else { "" };
            println!("{name:20} Steam app {app}: {} {}{other}{unfinished} ({input}): pisco install {name}", if f["how"] == "depot" { "downloaded depot," } else { "installed," }, f["path"].as_str().unwrap_or(""));
        }
    }
    Ok(())
}
/// A line for a person: on stdout, or with --json a log event
fn tell(text: &str) { if events::json() { events::emit(json!({ "event": "log", "text": text })); } else { println!("{text}"); } }
/// The end of an install: its line, or with --json the event "done"
fn installed(name: &str, app: &Path, source: &str, text: &str) {
    if !events::json() { println!("{text}"); return; }
    let digest = oci::open(app).map(|i| i.manifest_digest).unwrap_or_default();
    events::emit(json!({ "event": "done", "app": name, "dir": app, "source": source, "manifest": format!("sha256:{}", digest.trim_start_matches("sha256:")) }));
}
/// `pisco source add <@ns> <git url> | remove <@ns> | list`: the namespaces a name `@ns/app` is looked for in
fn source_cmd(root: &Path, a: &Args) -> R<()> {
    match (a.pos.first().map(|s| s.as_str()), a.pos.get(1), a.pos.get(2)) {
        (Some("add"), Some(ns), Some(url)) => { sources::add(ns, url)?; println!("{ns}: {url} (pisco install {ns}/<app>)"); }
        (Some("remove"), Some(ns), None) => { sources::remove(ns)?; println!("{ns}: removed"); }
        (Some("list") | None, None, None) => {
            let (mine, listed) = (sources::namespaces()?, sources::listed(root)?);
            for (ns, url) in sources::all_namespaces(root)? { println!("{ns:16} {url}{}", if mine.contains_key(&ns) { if listed.contains_key(&ns) { "  (yours, over the listed one)" } else { "" } } else { "  (listed: sources.toml)" }); }
        }
        _ => usage(),
    }
    Ok(())
}
/// `pisco list`: the installed apps, their base, and the bytes they take (and of those, how many no other app shares)
fn list() -> R<()> {
    let apps = store::installed()?;
    if apps.is_empty() { println!("no app is installed in {} (pisco install <recipe>)", store::home().display()); return Ok(()); }
    let mb = |b: u64| format!("{:.1} MB", b as f64 / 1e6);
    for (a, (all, own)) in apps.iter().zip(store::sizes(&apps)) {
        let c = &a.image.config;
        println!("{:24} {:28} {:24} {:>10} ({} its own)  {}", a.name, c["about"]["display_name"].as_str().unwrap_or("-"), c["base"].as_str().unwrap_or("?"), mb(all), mb(own), a.annotations["org.pisco.source"].as_str().unwrap_or("-"));
    }
    Ok(())
}

fn census(root: &Path, a: &Args) -> R<()> {
    let Some(target) = a.pos.first() else { usage() };
    let target = store::resolve_image(target).unwrap_or(PathBuf::from(target));
    let (imports, base, libraries, shipped) = if oci::is_image(&target) {
        let img = oci::open(&target)?;
        let c = &img.config;
        let strs = |v: &serde_json::Value| v.as_array().map(|a| a.iter().filter_map(|x| x.as_str().map(String::from)).collect::<Vec<_>>()).unwrap_or_default();
        (strs(&c["imports"]), c["base"].as_str().unwrap_or("").to_string(), strs(&c["libraries"]), vec![])
    } else {
        // an exe: lifted (with the recipe's builtin DLLs, if one is given) into a folder of its own to read its import table
        let rec = a.get("recipe").map(|r| recipe::load_recipe(&r)).transpose()?;
        let builtin: Vec<String> = rec.as_ref().map(|r| r.dll.keys().cloned().collect()).unwrap_or_default();
        let tmp = kit::cache(root).join("census"); let _ = std::fs::remove_dir_all(&tmp); std::fs::create_dir_all(&tmp).map_err(|e| e.to_string())?;
        let t = build::tools(root, &native::Native)?;
        // --dll-dir <folder>: DLLs it imports from the system's folder (an image's C:\WINDOWS\system32) are lifted with it
        let dll_dir = a.get("dll-dir").map(|d| format!("{}=c:/WINDOWS/system32", d.canonicalize().unwrap_or(d.clone()).display()));
        // the recipe's [code] load: DLLs the app loads itself (plugins), lifted with it, so their imports are counted too
        let exe_dir = target.parent().unwrap_or(Path::new(".")).to_path_buf();
        let loads: Vec<String> = rec.as_ref().map(|r| r.load.iter().map(|l| { let (file, name) = recipe::loaded(&r.exe, l)?; let p = exe_dir.join(recipe::from_exe(&r.exe, &file)?); Ok(format!("{}={name}", p.canonicalize().unwrap_or(p).display())) }).collect::<Result<_, String>>()).transpose()?.unwrap_or_default();
        let o = Command::new(&t.lifter).arg(target.canonicalize().map_err(|e| format!("{}: {e}", target.display()))?).arg("app.c").args(builtin.iter().flat_map(|d| ["--builtin", d.as_str()])).args(loads.iter().flat_map(|l| ["--load", l.as_str()]))
            .args(dll_dir.iter().flat_map(|d| ["--dll-dir", d.as_str()])).current_dir(&tmp).output().map_err(|e| e.to_string())?;
        std::fs::write(tmp.join("lifter.log"), [&o.stdout[..], &o.stderr[..]].concat()).map_err(|e| e.to_string())?;
        if !o.status.success() { return Err(format!("the lifter failed: {}", tmp.join("lifter.log").display())); }
        let dir = target.parent().unwrap_or(Path::new("."));
        // (the DLLs lifted with it: those beside the exe, and the list's, which may be elsewhere)
        let listed = loads.iter().filter_map(|l| l.rsplit(['/', '=']).next()).map(str::to_ascii_lowercase);
        let shipped = std::fs::read_dir(dir).map(|d| d.filter_map(|e| e.ok()).map(|e| e.file_name().to_string_lossy().to_ascii_lowercase()).filter(|n| n.ends_with(".dll") && !builtin.contains(n)).chain(listed).collect()).unwrap_or_default();
        let libs = if let Some(r) = &rec { r.libraries.clone() } else { a.get("libraries").map(|l| l.to_string_lossy().split(',').filter(|s| !s.is_empty()).map(String::from).collect()).unwrap_or_default() };
        let from = rec.as_ref().map(|r| r.from.clone()).or(a.get("from").map(|p| p.to_string_lossy().into_owned())).unwrap_or("base/windows-x86:1".into());
        (build::lifted_imports(&tmp.join("app.c"))?, from, libs, shipped)
    };
    let base = recipe::load_base(root, &base)?;
    let c = census::Census::new(root, &base, &libraries, &shipped)?;
    let rep = c.check(&imports);
    println!("{} FROM {}, libraries: {}", target.display(), base.reference(), if libraries.is_empty() { "none".into() } else { libraries.join(", ") });
    for (n, l) in &base.libraries { println!("  library {n:8} {} ({})", if libraries.contains(n) { "chosen    " } else if rep.needs.contains(n) { "NEEDED    " } else { "not needed" }, l.description); }
    // by DLL: how many of its imports are answered
    let mut by: std::collections::BTreeMap<String, (usize, usize)> = Default::default();
    for l in &rep.lines { let imp = l.split_whitespace().nth(1).unwrap_or(""); let e = by.entry(imp.split('!').next().unwrap_or("").to_ascii_lowercase()).or_default(); e.1 += 1; if !l.starts_with("missing") && !l.starts_with("needs") { e.0 += 1; } }
    for (d, (ok, n)) in &by { println!("  {ok:4} / {n:<4} {d}"); }
    for l in rep.lines.iter().filter(|l| a.flag("all") || l.starts_with("missing") || l.starts_with("needs")) { println!("  {l}"); }
    println!("{}", rep.summary);
    Ok(())
}

/// The runtime's source files for a base (and libraries), one per line, from the repository's root: the only list
/// of them is the bases' (tools/build-app.sh asks here)
fn sources(root: &Path, a: &Args) -> R<()> {
    let Some(what) = a.pos.first() else { usage() };
    let (base, libs) = if what.starts_with("base/") {
        let base = recipe::load_base(root, what)?;
        let libs: Vec<String> = if a.flag("all-libraries") { base.libraries.keys().cloned().collect() }
            else { a.get("libraries").map(|l| l.to_string_lossy().split(',').filter(|s| !s.is_empty()).map(String::from).collect()).unwrap_or_default() };
        (base, libs)
    } else {
        let r = recipe::load_recipe(Path::new(what))?;
        let base = recipe::load_base(root, &r.from)?;
        (base, r.libraries)
    };
    let mut files = base.sources.clone();
    for l in &libs { files.extend(base.libraries.get(l).ok_or(format!("{}: no library {l} (it has {})", base.reference(), base.libraries.keys().cloned().collect::<Vec<_>>().join(", ")))?.sources.iter().cloned()); }
    files.sort(); files.dedup();
    for f in files { println!("{f}"); }
    Ok(())
}

fn inspect(a: &Args) -> R<()> {
    let Some(image) = a.pos.first() else { usage() };
    let img = oci::open(&store::resolve_image(image)?)?;
    let c = &img.config;
    println!("{image}: {} (manifest sha256:{})", img.manifest["annotations"][oci::TITLE].as_str().unwrap_or("?"), img.manifest_digest.trim_start_matches("sha256:"));
    println!("  FROM {}, libraries {}", c["base"].as_str().unwrap_or("?"), c["libraries"]);
    println!("  run {} ({}), {}-bit, CPU {}", c["run"]["exe"].as_str().unwrap_or("?"), c["run"]["display"].as_str().unwrap_or("no display"), c["guest"]["bits"], c["cpu"]["features"]);
    if c["permissions"].is_object() { println!("  permissions {}", c["permissions"]); }
    println!("  dll {}, {} registry values, {} imports", c["dll"], c["registry"].as_array().map(|a| a.len()).unwrap_or(0), c["imports"].as_array().map(|a| a.len()).unwrap_or(0));
    for v in c["registry"].as_array().into_iter().flatten() { println!("    {}\\{} = {}", v["key"].as_str().unwrap_or(""), v["name"].as_str().unwrap_or(""), v["value"]); }
    println!("  config  {} {:>10} bytes", img.manifest["config"]["digest"].as_str().unwrap_or(""), img.manifest["config"]["size"]);
    for l in img.manifest["layers"].as_array().into_iter().flatten() {
        let d = l["digest"].as_str().unwrap_or("");
        let role = l["annotations"][oci::ROLE].as_str().unwrap_or("");
        let mut extra = String::new();
        if l["mediaType"] == oci::LAYER {
            // (its headers only: a layer of gigabytes is listed without reading its files)
            let list = crate::web::parse_tar_file(&oci::blob_file(&img.dir, d, crate::web::CHECK_LAYER)?)?;
            extra = format!(", {} files", list.iter().filter(|e| !e.dir).count());
            if a.flag("files") { for e in &list { if !e.dir { extra.push_str(&format!("\n      {:>10}  {}", e.size, e.name)); } } }
        }
        println!("  {role:7} {d} {:>10} bytes  {}{extra}", l["size"], l["annotations"][oci::TITLE].as_str().unwrap_or(""));
    }
    Ok(())
}
