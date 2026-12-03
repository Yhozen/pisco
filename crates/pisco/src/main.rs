// SPDX-License-Identifier: GPL-2.0-or-later
// pisco: builds, runs and inspects app images (docs/images.md).
//   pisco build <recipe dir> [--input <id>=<path>]... [--yes] [--source <path>] [--out <image dir>] [--cache <dir>] [--compare <installed folder>]
//   pisco recipe <recipe dir> [--json | --keys]: the recipe as pisco reads it (JSON, for tools/recipe-gen.py), or the keys schema 1 knows
//   pisco install <name | recipe dir> [--rev <commit>] [--input <id>=<path>]... [--pull] [--yes]: built into the store
//     ($PISCO_HOME, ~/.pisco), or for an official app made only from this repository's sources, pulled (always
//     without a checkout; with --pull in one). A name: tag (official), owner/repo/tag (GitHub), @ns/tag, <git url>#tag
//     (docs/spec/distribution.md). An input with a url is fetched once the user says so (--yes says it)
//   pisco push <image | name> <ref>; pisco pull <ref> [--as <name>]: a registry (ghcr.io/<owner>/<name>:<tag>), for
//     apps made only from this repository's sources (docs/spec/distribution.md#registries)
//   pisco list; pisco remove <name>; pisco search [words]; pisco source add <@ns> <git url> | remove <@ns> | list
//   pisco run <image | name> [--session <session.json>] [--saves <dir>] [--chrome] [-- app arguments]
//   pisco open <image | name> [--port <n>] [--no-browser] [-- app arguments]: the app in a browser's page (WebGPU, sound,
//     keyboard and mouse): serves it on this machine (tools/serve.mjs) and opens the page. `pisco run` is Node: no screen
//   pisco census <image | title.exe> [--recipe <recipe dir> | --from base/windows-x86:1 --libraries a,b] [--dll-dir <system32>] [--all]
//   pisco inspect <image> [--files]
//   pisco sources <base | recipe dir> [--libraries a,b | --all-libraries]: the runtime files an app of that base links
//   pisco toolchain [fetch <tool>...]: the tools a build runs (packaging/toolchain.lock), where they are, fetched now
//   pisco kit <folder> [--bin <folder>] [--host <file>]: a kit (packaging/kit.toml) made from this checkout; pisco --version
// Its files (bases/, rt/, web/, tools) are a checkout's, found from this program's own place (target/release/pisco) or
// SW_ROOT, or a kit's ($PISCO_HOME/kit/<version>: crates/pisco/src/kit.rs).
mod build;
mod census;
mod installers;
mod kit;
mod oci;
mod recipe;
mod registry;
mod sources;
mod store;
mod toolchain;

use recipe::R;
use serde_json::json;
use std::path::{Path, PathBuf};
use std::process::Command;

fn usage() -> ! {
    eprintln!("usage:\n  pisco --version\n  pisco build <recipe dir> [--input <id>=<path>]... [--yes] [--source <path>] [--out <image dir>] [--cache <dir>] [--compare <installed folder>]\n  pisco recipe <recipe dir> [--json | --keys]\n  pisco base <base> [--check]\n  pisco install <app | owner/repo/app | @ns/app | <git url>#app | recipe dir> [--rev <commit>] [--input <id>=<path>]... [--pull] [--yes]\n  pisco push <image | name> <registry>/<repository>:<tag>\n  pisco pull <registry>/<repository>[:<tag> | @sha256:<digest>] [--as <name>]\n  pisco list\n  pisco remove <name>\n  pisco search [words]\n  pisco source add <@ns> <git url> | remove <@ns> | list\n  pisco run <image | name> [--session <session.json>] [--saves <dir>] [--chrome] [-- app arguments]\n  pisco open <image | name> [--port <n>] [--no-browser] [-- app arguments]\n  pisco census <image | title.exe> [--recipe <recipe dir> | --from <base> --libraries a,b] [--all]\n  pisco inspect <image> [--files]\n  pisco sources <base | recipe dir> [--libraries a,b | --all-libraries]\n  pisco toolchain [fetch <tool>...]\n  pisco kit <folder> [--bin <folder>] [--host <file>]");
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
    let r = match cmd.as_str() {
        "--version" | "-V" | "version" => { version(&root); Ok(()) }
        "toolchain" => toolchain::cmd(&root, &args[1..]),
        "kit" => { let a = parse(&args[1..], &["bin", "host"]); let Some(out) = a.pos.first() else { usage() }; kit::make(&root, Path::new(out), a.get("bin").as_deref(), a.get("host").as_deref()) }
        "build" => { let a = parse(&args[1..], &["source", "out", "cache", "compare", "with", "input"]); let Some(p) = a.pos.first() else { usage() };
            build::build(&root, &build::Opts { recipe: p.into(), lock: a.flag("lock"), keep_inputs: false, yes: a.flag("yes"), source: a.get("source"), out: a.get("out"), cache: a.get("cache"), compare: a.get("compare"),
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
                    if oci::open(&app).is_ok_and(|i| i.config["permissions"]["network"] == true) { println!("{name}: may be given a network ([permissions] network): a run gives it one only when asked (SW_NET=1)"); }
                    println!("{name}: pulled into {} (pisco run {name})", app.display()) }) }) }
        "remove" => { let a = parse(&args[1..], &[]); let Some(n) = a.pos.first() else { usage() }; store::remove(n).map(|_| println!("{n}: removed")) }
        "run" => run(&root, &parse(&args[1..], &["session", "saves"])),
        "open" => open(&root, &parse(&args[1..], &["port"])),
        "recipe" => recipe_cmd(&parse(&args[1..], &[])),
        "base" => base_cmd(&root, &parse(&args[1..], &[])),
        "census" => census(&root, &parse(&args[1..], &["from", "libraries", "recipe", "dll-dir"])),
        "inspect" => inspect(&parse(&args[1..], &[])),
        "sources" => sources(&root, &parse(&args[1..], &["libraries"])),
        "-h" | "--help" | "help" => usage(),
        _ => { eprintln!("pisco: unknown command {cmd}"); usage() }
    };
    if let Err(e) = r { eprintln!("pisco: {e}"); std::process::exit(1); }
}

/// `pisco --version`: its version, the host interface its images are built for, and where its files are
fn version(root: &Path) {
    println!("pisco {}", kit::VERSION);
    println!("host interface {}", oci::ABI);
    let what = if kit::is_checkout(root) { "a checkout" } else if kit::require(root).is_ok() { "a kit" } else { "missing" };
    println!("files {} ({what})", root.display());
    if let Ok((_, h)) = kit::host(root, &serde_json::Value::Null, "web/run-node.mjs") { println!("host {h}{}", if h == "node" { "" } else { " (experimental: Bun)" }); }
}
/// The image in Node (web/run-node.mjs) or in headless Chrome (tools/run-chrome.mjs): both read it with web/image.mjs.
/// Which program runs them is kit::host's (a kit's Bun host, or node)
fn run(root: &Path, a: &Args) -> R<()> {
    let Some(what) = a.pos.first() else { usage() };
    kit::require(root)?;
    let image = store::resolve_image(what)?;
    let img = oci::open(&image)?;
    // an installed app keeps what it writes in the store (saves/<name>), unless --saves says where
    let saves = a.get("saves").or_else(|| image.starts_with(store::home().join("apps")).then(|| store::home().join("saves").join(img.config["name"].as_str().unwrap_or("app"))));
    // Node has no screen: an app that draws runs unseen there. Said to a person (a terminal), not into a test's log
    if !a.flag("chrome") && a.get("session").is_none() && has_screen(&img.config) && std::io::IsTerminal::is_terminal(&std::io::stderr()) {
        build::say(&format!("{0} draws to a screen, and pisco run has none: it runs unseen, with no keyboard. To see and play it: pisco open {what}", img.config["name"].as_str().unwrap_or("it")));
    }
    let script = if a.flag("chrome") { "tools/run-chrome.mjs" } else { "web/run-node.mjs" };
    let (mut cmd, host) = kit::host(root, &img.config, script)?;
    cmd.arg(&image).args(&a.rest);
    if let Some(s) = a.get("session") { cmd.env("SW_SESSION", s); }
    if let Some(s) = saves { std::fs::create_dir_all(&s).map_err(|e| format!("{}: {e}", s.display()))?; cmd.env("SW_SAVES", s); }
    let st = cmd.status().map_err(|e| format!("{host}: {e}{}", if host == "node" { " (pisco run needs Node 24: docs/images.md#installing-pisco)" } else { "" }))?;
    std::process::exit(st.code().unwrap_or(1));
}

/// Whether the app draws to a screen: a Windows or console app with a display, or a machine that is one
fn has_screen(config: &serde_json::Value) -> bool {
    config["run"]["display"].is_string() || matches!(config["platform"].as_str(), Some("atari-2600" | "atari-800xl" | "ps5" | "dos"))
}
/// `pisco open <image | name>`: the app in the browser's page (web/browser: WebGPU, sound, keyboard, mouse), served
/// from this machine by tools/serve.mjs until Ctrl-C. The page keeps what the app saves (in the browser's own
/// storage, not in the store's saves/)
fn open(root: &Path, a: &Args) -> R<()> {
    let Some(what) = a.pos.first() else { usage() };
    kit::require(root)?;
    let image = store::resolve_image(what)?;
    let img = oci::open(&image)?;
    let image = image.canonicalize().map_err(|e| format!("{}: {e}", image.display()))?;
    // --port, or one the system gives
    let port: u16 = match a.get("port") {
        Some(p) => p.to_string_lossy().parse().map_err(|_| format!("--port {}: a port number", p.display()))?,
        None => std::net::TcpListener::bind(("127.0.0.1", 0)).and_then(|l| l.local_addr()).map(|a| a.port()).map_err(|e| format!("no free port: {e}"))?,
    };
    let (mut server, host) = kit::host(root, &img.config, "tools/serve.mjs")?;
    let mut server = server.arg(port.to_string()).arg(root.join("web")).arg(&image)
        .stdout(std::process::Stdio::null()).spawn().map_err(|e| format!("{host}: {e} (the page is served by Node: docs/images.md#installing-pisco)"))?;
    // the app's arguments: the page takes them as &args= (spaces between them)
    let enc = |s: &str| s.bytes().map(|b| if b.is_ascii_alphanumeric() || b"-_.~".contains(&b) { (b as char).to_string() } else { format!("%{b:02X}") }).collect::<String>();
    let url = format!("http://127.0.0.1:{port}/browser/index.html?image=/files/0/{}", if a.rest.is_empty() { String::new() } else { format!("&args={}", enc(&a.rest.join(" "))) });
    let up = (0..100).any(|_| {
        if std::net::TcpStream::connect(("127.0.0.1", port)).is_ok() { return true; }
        if server.try_wait().ok().flatten().is_some() { return false; }
        std::thread::sleep(std::time::Duration::from_millis(50)); false
    });
    if !up { let _ = server.kill(); return Err(format!("tools/serve.mjs did not start on port {port}")); }
    let name = img.config["name"].as_str().unwrap_or("the app");
    println!("{name}: {url}");
    println!("{name}: served from this machine until Ctrl-C. The page needs a browser with WebGPU (it is tested in Chrome): click the page to give it the keyboard and the mouse");
    if !a.flag("no-browser") {
        let opener = if cfg!(target_os = "macos") { "open" } else { "xdg-open" };
        let opened = Command::new(opener).arg(&url).stdout(std::process::Stdio::null()).stderr(std::process::Stdio::null()).status().is_ok_and(|s| s.success());
        if !opened { println!("{name}: no browser was opened ({opener}): open the address above in one"); }
    }
    let st = server.wait().map_err(|e| format!("node: {e}"))?;
    std::process::exit(st.code().unwrap_or(0));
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

/// `pisco recipe <dir> --json`: the recipe as pisco reads it, the one reader of recipes (tools/recipe-gen.py and
/// tools/build-app.sh take this); `--keys`: what schema 1 knows, for tests/run.sh spec
fn recipe_cmd(a: &Args) -> R<()> {
    if a.flag("keys") {
        for k in recipe::KEYS { println!("key {k}"); }
        for k in recipe::HINTS { println!("hint {k}"); }
        for k in recipe::EXTRACT_KINDS { println!("extract-kind {k}"); }
        for k in recipe::CPU_FEATURES { println!("cpu-feature {k}"); }
        for k in recipe::DLL_CHOICES { println!("dll-choice {k}"); }
        for k in recipe::QUIRKS { println!("quirk {k}"); }
        for k in recipe::BASE_KEYS { println!("base-key {k}"); }
        return Ok(());
    }
    let Some(dir) = a.pos.first() else { usage() };
    let r = recipe::load_recipe(Path::new(dir))?;
    let pin = |p: &recipe::Pin| match p { recipe::Pin::Sha256(l) => json!({ "sha256": l }), recipe::Pin::BuiltBy(b) => json!({ "built_by": b }), recipe::Pin::Unpinned(w) => json!({ "unpinned": w }) };
    let j = json!({
        "schema": 1, "name": r.name, "from": r.from, "platform": r.platform, "libraries": r.libraries,
        "about": { "display_name": r.display_name, "version": r.version, "revision": r.revision },
        "inputs": r.inputs.iter().map(|i| json!({ "id": i.id, "kind": if i.folder { "folder" } else { "file" }, "file": i.file, "files": i.files, "pin": pin(&i.pin), "url": i.urls, "size": i.size, "where": i.where_ })).collect::<Vec<_>>(),
        "run": { "exe": r.exe, "display": r.display, "args": r.args, "initrd": r.initrd, "cmdline": r.cmdline },
        "cpu": { "features": r.cpu }, "dll": r.dll, "files": r.files, "quirks": { "heap_fill": r.heap_fill }, "permissions": { "network": r.network },
        "registry": r.registry.iter().map(|v| match &v.data {
            recipe::RegData::Dword(n) => json!({ "key": v.key, "name": v.name, "type": "dword", "value": n }),
            recipe::RegData::Sz(s) => json!({ "key": v.key, "name": v.name, "type": "sz", "value": s }) }).collect::<Vec<_>>(),
        "code": { "entries": r.entries.iter().map(|e| format!("{e:x}")).collect::<Vec<_>>(), "base": r.base_address.map(|b| format!("{b:x}")), "load": r.load },
        "warmup": r.shaders.as_ref().map(|w| json!({ "frames": w.frames, "session": w.session })),
        "hints": { "pisco": { "split": r.split, "opt": r.opt, "programs": r.programs, "modules": r.modules } },
    });
    println!("{}", serde_json::to_string_pretty(&j).map_err(|e| e.to_string())?);
    Ok(())
}

/// `pisco install <recipe dir | name>`: the recipe (a folder, or a name: docs/spec/distribution.md#names) built into
/// the store, where `pisco run <name>` finds it. An official app whose inputs are all built_by is pulled instead
/// (<images>/<name>:<pisco's version>, packaging/registry.toml) when there is no checkout, or with --pull
fn install(root: &Path, a: &Args) -> R<()> {
    let Some(what) = a.pos.first() else { usage() };
    let rev = a.get("rev").map(|p| p.to_string_lossy().into_owned());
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
    let res = build::build(root, &build::Opts { recipe: found.dir.clone(), lock: false, keep_inputs: true, yes: a.flag("yes"), source: a.get("source"), out: Some(staging.clone()), cache: a.get("cache"), compare: None, with });
    if let Err(e) = res { let _ = std::fs::remove_dir_all(&staging); return Err(e); }
    let app = store::adopt(&staging, &r.name, &[("org.pisco.source", found.source)])?;
    if r.network { println!("{}: may be given a network ([permissions] network): a run gives it one only when asked (SW_NET=1)", r.name); }
    println!("{}: installed in {} (pisco run {})", r.name, app.display(), r.name);
    Ok(())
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
    if oci::open(&app).is_ok_and(|i| i.config["permissions"]["network"] == true) { println!("{name}: may be given a network ([permissions] network): a run gives it one only when asked (SW_NET=1)"); }
    println!("{name}: installed in {} from {from} (pisco run {name})", app.display());
    Ok(())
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
        let t = build::tools(root)?;
        // --dll-dir <folder>: DLLs it imports from the system's folder (an image's C:\WINDOWS\system32) are lifted with it
        let dll_dir = a.get("dll-dir").map(|d| format!("{}=c:/WINDOWS/system32", d.canonicalize().unwrap_or(d.clone()).display()));
        let o = Command::new(&t.lifter).arg(target.canonicalize().map_err(|e| format!("{}: {e}", target.display()))?).arg("app.c").args(builtin.iter().flat_map(|d| ["--builtin", d.as_str()]))
            .args(dll_dir.iter().flat_map(|d| ["--dll-dir", d.as_str()])).current_dir(&tmp).output().map_err(|e| e.to_string())?;
        std::fs::write(tmp.join("lifter.log"), [&o.stdout[..], &o.stderr[..]].concat()).map_err(|e| e.to_string())?;
        if !o.status.success() { return Err(format!("the lifter failed: {}", tmp.join("lifter.log").display())); }
        let dir = target.parent().unwrap_or(Path::new("."));
        let shipped = std::fs::read_dir(dir).map(|d| d.filter_map(|e| e.ok()).map(|e| e.file_name().to_string_lossy().to_ascii_lowercase()).filter(|n| n.ends_with(".dll") && !builtin.contains(n)).collect()).unwrap_or_default();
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
            let data = oci::blob(&img.dir, d)?;
            let list = oci::tar_list(&data);
            extra = format!(", {} files", list.iter().filter(|e| !e.3).count());
            if a.flag("files") { for (n, _, size, dir) in &list { if !dir { extra.push_str(&format!("\n      {size:>10}  {n}")); } } }
        }
        println!("  {role:7} {d} {:>10} bytes  {}{extra}", l["size"], l["annotations"][oci::TITLE].as_str().unwrap_or(""));
    }
    Ok(())
}
