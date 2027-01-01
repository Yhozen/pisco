// SPDX-License-Identifier: GPL-2.0-or-later
// pisco serve: PISCO on this computer, for a page (docs/spec/local.md). An HTTP server on 127.0.0.1:7472 only,
// always that port (the page keeps an app's saves by origin, port included), with an API under /v1/: the installed
// apps, the space they take, the catalogue, installs that a page follows as a stream of events (the build's own:
// crates/pisco/src/events.rs), cancelling one, removing an app. What changes something needs the server's token.
// Nothing is open to another origin but GET /v1/version, to the store's origin (packaging/registry.toml's store).
// Written on std alone: HTTP/1.1, one thread a connection, keep-alive, chunked responses for the streams.
use crate::recipe::R;
use crate::{kit, oci, store};
use serde_json::{json, Value};
use std::collections::{BTreeMap, HashMap, HashSet, VecDeque};
use std::io::{BufRead, BufReader, Read, Write};
use std::net::{TcpListener, TcpStream};
use std::path::{Path, PathBuf};
use std::sync::{Arc, Condvar, Mutex};
use std::time::{Duration, Instant};

/// The one port of PISCO on this computer. PISCO_PORT says another, for tests only: a page served on another port
/// is another origin, and does not find the saves it made on this one
pub const PORT: u16 = 7472;
pub fn port() -> u16 { std::env::var("PISCO_PORT").ok().and_then(|p| p.parse().ok()).unwrap_or(PORT) }
/// The API's version: its paths begin /v1/
pub const API: u32 = 1;
/// The API's routes, as docs/spec/local.md lists them (tests/spec.sh checks the two are the same; Server::handle
/// answers them)
pub const ROUTES: &[&str] = &["GET /v1/version", "GET /v1/token", "GET /v1/apps", "GET /v1/apps/<name>", "DELETE /v1/apps/<name>", "GET /v1/space", "GET /v1/catalogue", "GET /v1/steam",
    "POST /v1/apps/<name>/run", "POST /v1/apps/<name>/steam", "POST /v1/install", "PUT /v1/inputs", "GET /v1/jobs", "GET /v1/jobs/<id>", "GET /v1/jobs/<id>/events", "POST /v1/jobs/<id>/cancel"];

// ---- HTTP ----
pub struct Req { pub method: String, pub path: String, pub query: String, pub headers: Vec<(String, String)>, pub length: u64 }
impl Req {
    pub fn header(&self, k: &str) -> Option<&str> { self.headers.iter().find(|(n, _)| n.eq_ignore_ascii_case(k)).map(|(_, v)| v.as_str()) }
    pub fn param(&self, k: &str) -> Option<String> {
        self.query.split('&').filter_map(|kv| kv.split_once('=')).find(|(n, _)| *n == k).map(|(_, v)| decode(v))
    }
}
/// %xx and + in a query or a path
pub fn decode(s: &str) -> String {
    let b = s.as_bytes(); let mut out = Vec::with_capacity(b.len()); let mut i = 0;
    while i < b.len() {
        match b[i] {
            b'%' if i + 2 < b.len() => match u8::from_str_radix(&s[i + 1..i + 3], 16) { Ok(x) => { out.push(x); i += 3; continue } Err(_) => out.push(b'%') },
            b'+' => out.push(b' '),
            c => out.push(c),
        }
        i += 1;
    }
    String::from_utf8_lossy(&out).into_owned()
}
/// The request's line and headers (the body is left in the reader). None: the connection is closed
pub fn read_req(r: &mut BufReader<TcpStream>) -> std::io::Result<Option<Req>> {
    let mut line = String::new();
    if r.read_line(&mut line)? == 0 { return Ok(None); }
    let mut parts = line.split_whitespace();
    let (Some(method), Some(target)) = (parts.next(), parts.next()) else { return Ok(None) };
    let (path, query) = target.split_once('?').unwrap_or((target, ""));
    let mut headers = Vec::new();
    loop {
        let mut h = String::new();
        if r.read_line(&mut h)? == 0 { return Ok(None); }
        let h = h.trim_end();
        if h.is_empty() { break; }
        if let Some((k, v)) = h.split_once(':') { headers.push((k.trim().to_string(), v.trim().to_string())); }
        if headers.len() > 100 { return Ok(None); }
    }
    let length = headers.iter().find(|(k, _)| k.eq_ignore_ascii_case("content-length")).and_then(|(_, v)| v.parse().ok()).unwrap_or(0);
    Ok(Some(Req { method: method.to_string(), path: decode(path), query: query.to_string(), headers, length }))
}
/// The headers every answer has: cross-origin isolation (the page needs shared memory), nothing cached unless said
pub const ISOLATION: &[(&str, &str)] = &[("Cross-Origin-Opener-Policy", "same-origin"), ("Cross-Origin-Embedder-Policy", "require-corp"), ("Cross-Origin-Resource-Policy", "same-origin")];
pub fn respond(w: &mut TcpStream, status: u16, headers: &[(&str, String)], body: &[u8]) -> std::io::Result<()> {
    let mut h = format!("HTTP/1.1 {status} {}\r\nContent-Length: {}\r\n", reason(status), body.len());
    for (k, v) in ISOLATION { h.push_str(&format!("{k}: {v}\r\n")); }
    if !headers.iter().any(|(k, _)| k.eq_ignore_ascii_case("cache-control")) { h.push_str("Cache-Control: no-store\r\n"); }
    for (k, v) in headers { h.push_str(&format!("{k}: {v}\r\n")); }
    h.push_str("\r\n");
    w.write_all(h.as_bytes())?;
    w.write_all(body)?;
    w.flush()
}
fn reason(s: u16) -> &'static str {
    match s { 200 => "OK", 202 => "Accepted", 204 => "No Content", 206 => "Partial Content", 304 => "Not Modified", 400 => "Bad Request", 401 => "Unauthorized", 403 => "Forbidden", 404 => "Not Found",
        405 => "Method Not Allowed", 409 => "Conflict", 411 => "Length Required", 413 => "Content Too Large", 416 => "Range Not Satisfiable", 421 => "Misdirected Request", 500 => "Internal Server Error", 502 => "Bad Gateway", _ => "" }
}
fn send_json(w: &mut TcpStream, status: u16, v: &Value) -> std::io::Result<()> {
    respond(w, status, &[("Content-Type", "application/json".into())], format!("{v}\n").as_bytes())
}
fn error(w: &mut TcpStream, status: u16, message: &str) -> std::io::Result<()> { send_json(w, status, &json!({ "error": message })) }
/// A response of unknown length, line by line (NDJSON), chunked: `begin`, then `line`s, then `end`
struct Chunked<'a>(&'a mut TcpStream);
impl<'a> Chunked<'a> {
    fn begin(w: &'a mut TcpStream) -> std::io::Result<Self> {
        let mut h = String::from("HTTP/1.1 200 OK\r\nContent-Type: application/x-ndjson\r\nTransfer-Encoding: chunked\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\n");
        for (k, v) in ISOLATION { h.push_str(&format!("{k}: {v}\r\n")); }
        h.push_str("\r\n");
        w.write_all(h.as_bytes())?; w.flush()?;
        Ok(Chunked(w))
    }
    fn line(&mut self, s: &str) -> std::io::Result<()> { write!(self.0, "{:x}\r\n{s}\n\r\n", s.len() + 1)?; self.0.flush() }
    fn end(self) -> std::io::Result<()> { self.0.write_all(b"0\r\n\r\n")?; self.0.flush() }
}

// ---- jobs: installs, one at a time, each a `pisco install --json` of its own ----
#[derive(Clone, Copy, PartialEq, Debug)]
enum JobState { Queued, Running, Done, Failed, Cancelled }
impl JobState { fn name(self) -> &'static str { match self { Self::Queued => "queued", Self::Running => "running", Self::Done => "done", Self::Failed => "failed", Self::Cancelled => "cancelled" } } }
struct JobInner { state: JobState, events: Vec<String>, pid: Option<u32>, cancel: bool, started: Option<Instant>, ended: Option<f64> }
pub struct Job { id: String, app: String, args: Vec<String>, inner: Mutex<JobInner>, cv: Condvar }
impl Job {
    fn push(&self, line: String) { let mut i = self.inner.lock().unwrap(); i.events.push(line); self.cv.notify_all(); }
    fn summary(&self) -> Value {
        let i = self.inner.lock().unwrap();
        json!({ "id": self.id, "app": self.app, "state": i.state.name(), "events": i.events.len(), "seconds": i.ended.or(i.started.map(|s| s.elapsed().as_secs_f64())) })
    }
}

pub struct Server { root: PathBuf, token: String, port: u16, store_origin: Option<String>, jobs: Mutex<Vec<Arc<Job>>>, queue: Mutex<VecDeque<Arc<Job>>>, wake: Condvar, catalogue: Mutex<Option<(Instant, Value)>>,
    /// the images served over HTTP (docs/spec/image.md#an-image-over-http), by manifest digest, made when first asked for
    served: Mutex<HashMap<String, Arc<crate::web::Served>>>,
    /// every file of those drives, by sha256
    files: Mutex<HashMap<String, crate::web::Place>>,
    /// images that are not installed, served by their app's name (`pisco open <image folder>`)
    extra: Mutex<BTreeMap<String, PathBuf>>,
    /// apps running on the native host in a window of their own (POST /v1/apps/<name>/run)
    windows: Mutex<HashSet<String>>,
    /// documents sent compressed, by their content's sha256
    gz: Mutex<HashMap<String, Arc<Vec<u8>>>> }

/// A token no other origin can guess: 32 bytes of the system's randomness
fn new_token() -> R<String> {
    let mut b = [0u8; 32];
    random(&mut b)?;
    Ok(oci::hex(&b))
}
#[cfg(not(windows))]
fn random(b: &mut [u8]) -> R<()> { std::fs::File::open("/dev/urandom").and_then(|mut f| f.read_exact(b)).map_err(|e| format!("/dev/urandom: {e}")) }
#[cfg(windows)]
fn random(b: &mut [u8]) -> R<()> {
    #[link(name = "bcrypt")] unsafe extern "system" { fn BCryptGenRandom(algorithm: *mut std::ffi::c_void, buffer: *mut u8, length: u32, flags: u32) -> i32; }
    const SYSTEM_PREFERRED: u32 = 2;
    let st = unsafe { BCryptGenRandom(std::ptr::null_mut(), b.as_mut_ptr(), b.len() as u32, SYSTEM_PREFERRED) };
    if st == 0 { Ok(()) } else { Err(format!("BCryptGenRandom: {st:#x}")) }
}
/// $PISCO_HOME/serve.json: the running server's port, token and process (0600): how a program of this computer (and
/// `pisco open`) finds it and may change something through it
pub fn info_file() -> PathBuf { store::home().join("serve.json") }

/// `pisco serve`: the server, until Ctrl-C
pub fn serve(root: &Path, list: bool) -> R<()> {
    if list {
        for r in ROUTES { println!("route {r}"); }
        for e in crate::events::EVENTS { println!("event {e}"); }
        for (s, _) in crate::events::STEPS { println!("step {s}"); }
        return Ok(());
    }
    let s = start(root)?;
    println!("pisco: serving PISCO on this computer at http://127.0.0.1:{}/ (API: /v1/, docs/spec/local.md{}) until Ctrl-C", s.port, if kit::store_pages(root).is_some() { "; the store's pages: /" } else { "" });
    loop { std::thread::park(); }
}
/// The version of the pisco serving on this computer's port, if one is
pub fn running(port: u16) -> Option<String> {
    let mut c = TcpStream::connect_timeout(&std::net::SocketAddr::from(([127, 0, 0, 1], port)), Duration::from_millis(500)).ok()?;
    c.set_read_timeout(Some(Duration::from_secs(2))).ok()?;
    write!(c, "GET /v1/version HTTP/1.1\r\nHost: 127.0.0.1:{port}\r\nConnection: close\r\n\r\n").ok()?;
    let mut s = String::new();
    let _ = c.read_to_string(&mut s);
    let body = s.split("\r\n\r\n").nth(1)?;
    serde_json::from_str::<Value>(body.trim()).ok()?["pisco"].as_str().map(String::from)
}
/// The server at `port` ended, for one of this version in its place: the process serve.json names for that port (an app
/// in a window of its own goes on)
pub fn end(port: u16) -> R<()> {
    let f = info_file();
    let v: Value = std::fs::read(&f).ok().and_then(|b| serde_json::from_slice(&b).ok()).unwrap_or(Value::Null);
    let pid = v["pid"].as_u64().and_then(|p| u32::try_from(p).ok()).filter(|p| *p > 0 && v["port"] == port && v["pisco"].as_str() == running(port).as_deref());
    let pid = pid.ok_or(format!("the server at 127.0.0.1:{port} is not the one {} names: stop it by hand", f.display()))?;
    end_process(pid);
    for _ in 0..50 { if running(port).is_none() { return Ok(()); } std::thread::sleep(Duration::from_millis(100)); }
    Err(format!("the server at 127.0.0.1:{port} (process {pid}) did not stop"))
}
#[cfg(unix)]
fn end_process(pid: u32) { unsafe { libc::kill(pid as i32, libc::SIGTERM); } }
/// (with exit code 0: nothing went wrong, so the pisco-play.exe that waits for it says nothing)
#[cfg(windows)]
fn end_process(pid: u32) {
    #[link(name = "kernel32")] unsafe extern "system" {
        fn OpenProcess(access: u32, inherit: i32, pid: u32) -> *mut std::ffi::c_void;
        fn TerminateProcess(process: *mut std::ffi::c_void, code: u32) -> i32;
        fn CloseHandle(h: *mut std::ffi::c_void) -> i32;
    }
    const PROCESS_TERMINATE: u32 = 1;
    // SAFETY: the handle is used only when Windows gave one, and closed once
    unsafe { let h = OpenProcess(PROCESS_TERMINATE, 0, pid); if !h.is_null() { TerminateProcess(h, 0); CloseHandle(h); } }
}
#[cfg(not(any(unix, windows)))]
fn end_process(_: u32) {}
/// The server, listening, its threads started
pub fn start(root: &Path) -> R<Arc<Server>> { start_on(root, port()) }
pub fn start_on(root: &Path, port: u16) -> R<Arc<Server>> {
    kit::require(root)?;
    let l = TcpListener::bind(("127.0.0.1", port)).map_err(|e| format!("127.0.0.1:{port}: {e}{}", if e.kind() == std::io::ErrorKind::AddrInUse { " (another pisco serve or pisco open is running: PISCO on this computer is served on this one port)" } else { "" }))?;
    let token = new_token()?;
    let store_origin = kit::official(root).ok().and_then(|o| o.store);
    let s = Arc::new(Server { root: root.to_path_buf(), token, port, store_origin, jobs: Mutex::new(Vec::new()), queue: Mutex::new(VecDeque::new()), wake: Condvar::new(), catalogue: Mutex::new(None),
        served: Mutex::new(HashMap::new()), files: Mutex::new(HashMap::new()), extra: Mutex::new(BTreeMap::new()), windows: Mutex::new(HashSet::new()), gz: Mutex::new(HashMap::new()) });
    let f = info_file();
    if let Some(p) = f.parent() { let _ = std::fs::create_dir_all(p); }
    {
        let mut o = crate::store::private(std::fs::OpenOptions::new().write(true).create(true).truncate(true)).open(&f).map_err(|e| format!("{}: {e}", f.display()))?;
        writeln!(o, "{}", json!({ "port": port, "token": s.token, "pid": std::process::id(), "pisco": kit::VERSION })).map_err(|e| format!("{}: {e}", f.display()))?;
    }
    let w = s.clone();
    std::thread::spawn(move || w.worker());
    let a = s.clone();
    std::thread::spawn(move || {
        for c in l.incoming().flatten() {
            let s = a.clone();
            std::thread::spawn(move || { let _ = s.connection(c); });
        }
    });
    Ok(s)
}

impl Server {
    fn origin_ok(&self, o: &str) -> bool { o == format!("http://127.0.0.1:{}", self.port) || o == format!("http://localhost:{}", self.port) }
    fn connection(self: &Arc<Self>, c: TcpStream) -> std::io::Result<()> {
        c.set_read_timeout(Some(Duration::from_secs(120)))?;
        let mut w = c.try_clone()?;
        let mut r = BufReader::new(c);
        // PISCO_SERVE_LOG=1: each request on stderr as it comes, and again once it is answered (a request that is not
        // answered is found so: tests/bigapp.sh)
        let log = std::env::var("PISCO_SERVE_LOG").is_ok_and(|v| v == "1");
        let from = w.peer_addr().map(|a| a.port()).unwrap_or(0); let mut n = 0;
        while let Some(req) = read_req(&mut r)? {
            n += 1;
            let what = || format!("{from}.{n} {} {} {}", req.method, req.path, req.header("range").unwrap_or("-"));
            if log { eprintln!("serve: asked {}", what()); }
            let keep = self.handle(&req, &mut r, &mut w)?;
            if log { eprintln!("serve: answered {}", what()); }
            if !keep || req.header("connection").is_some_and(|v| v.eq_ignore_ascii_case("close")) { break; }
        }
        Ok(())
    }
    /// One request; false: the connection is to be closed (a stream was sent, or the body was not read)
    fn handle(self: &Arc<Self>, req: &Req, r: &mut BufReader<TcpStream>, w: &mut TcpStream) -> std::io::Result<bool> {
        // a name that is not this computer's is refused (DNS rebinding: another site's name made to point here)
        let host_ok = req.header("host").is_some_and(|h| h == format!("127.0.0.1:{}", self.port) || h == format!("localhost:{}", self.port));
        if !host_ok { error(w, 421, "PISCO on this computer answers to http://127.0.0.1:7472 only")?; return Ok(false); }
        let origin = req.header("origin");
        // the store's page on the web may ask "is PISCO here, and which version" (with Chrome's Private Network Access
        // preflight); nothing else is open to another origin
        if req.path == "/v1/version" {
            let mut h: Vec<(&str, String)> = vec![("Content-Type", "application/json".into())];
            if let (Some(o), Some(st)) = (origin, &self.store_origin) { if o == st {
                h.push(("Access-Control-Allow-Origin", o.to_string())); h.push(("Vary", "Origin".into()));
                // the store's page is another origin: it reads this answer, so it is not held to our CORP
                h.push(("Cross-Origin-Resource-Policy", "cross-origin".into()));
                if req.method == "OPTIONS" {
                    h.push(("Access-Control-Allow-Methods", "GET".into()));
                    h.push(("Access-Control-Allow-Private-Network", "true".into()));
                    h.push(("Access-Control-Max-Age", "600".into()));
                    respond_no_corp(w, 204, &h, b"")?; return Ok(true);
                }
            } }
            if req.method != "GET" && req.method != "HEAD" { error(w, 405, "GET")?; return Ok(true); }
            let body = format!("{}\n", json!({ "pisco": kit::VERSION, "abi": oci::ABI, "api": API, "port": self.port, "builds": kit::builds(&self.root) }));
            if h.iter().any(|(k, _)| *k == "Cross-Origin-Resource-Policy") { respond_no_corp(w, 200, &h, body.as_bytes())?; } else { respond(w, 200, &h, body.as_bytes())?; }
            return Ok(true);
        }
        if let Some(o) = origin { if !self.origin_ok(o) { error(w, 403, "another origin: only GET /v1/version is open to it")?; return Ok(false); } }
        if req.method == "OPTIONS" { error(w, 403, "no other origin is answered")?; return Ok(false); }
        // what changes something needs the token: Authorization: Bearer <token>
        let changes = !matches!(req.method.as_str(), "GET" | "HEAD");
        if changes {
            let given = req.header("authorization").and_then(|a| a.strip_prefix("Bearer ")).unwrap_or("");
            if !eq_ct(given, &self.token) { error(w, 401, "this changes something: it needs the token (Authorization: Bearer <token>; GET /v1/token from a page of this origin, or $PISCO_HOME/serve.json)")?; return Ok(false); }
        }
        if !req.path.starts_with("/v1/") { return self.tree(req, w); }
        let parts: Vec<&str> = req.path.trim_start_matches("/v1/").trim_end_matches('/').split('/').collect();
        let read_body = |r: &mut BufReader<TcpStream>, max: u64| -> std::io::Result<Option<Vec<u8>>> {
            if req.length > max { return Ok(None); }
            let mut b = vec![0u8; req.length as usize]; r.read_exact(&mut b)?; Ok(Some(b))
        };
        match (req.method.as_str(), parts.as_slice()) {
            ("GET", ["token"]) => {
                // a page of this origin (a browser says where a request comes from), or a program of this computer
                if req.header("sec-fetch-site").is_some_and(|s| s != "same-origin" && s != "none") { error(w, 403, "only a page of this origin")?; return Ok(false); }
                send_json(w, 200, &json!({ "token": self.token }))?;
            }
            ("GET", ["apps"]) => match apps(&self.root, &self.catalogue_apps()) { Ok(v) => send_json(w, 200, &json!({ "apps": v }))?, Err(e) => error(w, 500, &e)? },
            ("GET", ["apps", name]) => match apps(&self.root, &self.catalogue_apps()) {
                Ok(v) => match v.into_iter().find(|a| a["name"] == *name) { Some(a) => send_json(w, 200, &a)?, None => error(w, 404, &format!("{name}: not installed"))? },
                Err(e) => error(w, 500, &e)?,
            },
            ("DELETE", ["apps", name]) => {
                if self.busy_with(name) { error(w, 409, &format!("{name}: being installed: cancel that first"))?; }
                else if self.in_window(name) { error(w, 409, &format!("{name}: running in its window: close it first"))?; }
                else { match store::remove(name) { Ok(()) => send_json(w, 200, &json!({ "removed": name, "saves": "kept: what the app saved is not removed with it" }))?, Err(e) => error(w, 404, &e)? } }
            }
            // the game asks Steam whether it may start: the app is the image's (its config), never the request's
            ("POST", ["apps", name, "steam"]) => {
                if req.length > 0 { error(w, 400, "no body: the app is the image's")?; return Ok(false); }
                let config = self.image_of(name).and_then(|d| oci::open(&d).ok()).map(|i| i.config);
                match config.as_ref().map(|c| c["run"]["steam_app"].as_u64().and_then(|a| u32::try_from(a).ok())) {
                    None => error(w, 404, &format!("{name}: not installed"))?,
                    Some(None) => error(w, 404, &format!("{name}: it does not ask Steam (no run.steam_app in its config)"))?,
                    Some(Some(app)) => { let r = kit::only_own_pages(&self.root).and_then(|()| crate::steam::accepted(app)); send_json(w, 200, &json!({ "app": app, "accepted": r.is_ok(), "why": r.err() }))? }
                }
            }
            // the app on the native host, in a window of its own: what is run is the image's, never the request's
            ("POST", ["apps", name, "run"]) => {
                if req.length > 0 { error(w, 400, "no body: its arguments are the image's")?; return Ok(false); }
                match self.window(name) { Ok(child) => { self.watch(name, child, w)?; return Ok(false); } Err((status, e)) => error(w, status, &e)? }
            }
            ("GET", ["space"]) => send_json(w, 200, &space(&self.root))?,
            // the apps whose input Steam ships, and where Steam's libraries on this computer have them
            ("GET", ["steam"]) => {
                let index = if crate::kit::is_checkout(&self.root) { None } else { self.catalogue().ok() };
                if index.is_none() && !crate::kit::is_checkout(&self.root) { error(w, 502, "the catalogue cannot be read: it says which apps Steam ships")?; }
                else { match crate::sources::steam_apps(&self.root, index.as_ref()) { Ok(a) => send_json(w, 200, &crate::steam::report(&a))?, Err(e) => error(w, 500, &e)? } }
            }
            ("GET", ["catalogue"]) => match self.catalogue() { Ok(v) => send_json(w, 200, &v)?, Err(e) => error(w, 502, &e)? },
            ("GET", ["jobs"]) => { let v: Vec<Value> = self.jobs.lock().unwrap().iter().map(|j| j.summary()).collect(); send_json(w, 200, &json!({ "jobs": v }))?; }
            ("GET", ["jobs", id]) => match self.job(id) { Some(j) => send_json(w, 200, &j.summary())?, None => error(w, 404, "no such job")? },
            ("GET", ["jobs", id, "events"]) => match self.job(id) { Some(j) => { stream(&j, w)?; return Ok(false); } None => error(w, 404, "no such job")? },
            ("POST", ["jobs", id, "cancel"]) => match self.job(id) { Some(j) => send_json(w, 200, &self.cancel(&j))?, None => error(w, 404, "no such job")? },
            ("POST", ["install"]) => {
                let Some(body) = read_body(r, 1 << 20)? else { error(w, 413, "a JSON body of at most 1 MiB")?; return Ok(false) };
                let v: Value = match serde_json::from_slice(&body) { Ok(v) => v, Err(e) => { error(w, 400, &format!("the body: {e}"))?; return Ok(true) } };
                match self.install(&v) {
                    Ok(j) => { if req.param("stream") == Some("0".into()) { send_json(w, 202, &j.summary())?; } else { stream(&j, w)?; return Ok(false); } }
                    Err(e) => error(w, 400, &e)?,
                }
            }
            ("PUT", ["inputs"]) => {
                match self.keep_upload(req, r) { Ok(v) => send_json(w, 200, &v)?, Err(e) => { error(w, 400, &e)?; return Ok(false); } }
            }
            _ => { error(w, 404, &format!("{} {}: not a path of the API (docs/spec/local.md)", req.method, req.path))?; if req.length > 0 { return Ok(false); } }
        }
        Ok(true)
    }

    fn job(&self, id: &str) -> Option<Arc<Job>> { self.jobs.lock().unwrap().iter().find(|j| j.id == id).cloned() }
    fn busy_with(&self, app: &str) -> bool { self.jobs.lock().unwrap().iter().any(|j| j.app == app && matches!(j.inner.lock().unwrap().state, JobState::Queued | JobState::Running)) }

    /// POST /v1/install: { "app": <name>, "inputs": { <id>: <path> }, "fetch": <bool> } or { "file": <path> }: an
    /// install queued; it runs when the one before it has ended
    fn install(&self, v: &Value) -> R<Arc<Job>> {
        let mut args: Vec<String> = Vec::new();
        let mut app = v["app"].as_str().map(String::from);
        if let Some(f) = v["file"].as_str() {
            // a file dropped on the page (its path, from a program that knows it): the app whose recipe names it
            let p = PathBuf::from(f);
            if !p.is_file() { return Err(format!("{f}: not a file")); }
            let sha = crate::toolchain::sha256_file(&p)?;
            let found = self.who_wants(&sha);
            let Some((a, input)) = found.first().cloned() else { return Err(format!("{f}: no recipe PISCO knows names this file (sha256 {sha})")) };
            if app.as_ref().is_some_and(|x| *x != a) { return Err(format!("{f}: this file is {a}'s, not {}'s", app.unwrap())); }
            args.push("--input".into()); args.push(format!("{input}={f}"));
            app = Some(a);
        }
        let app = app.ok_or("say which app: { \"app\": <name> } or { \"file\": <path> }")?;
        if app.starts_with('-') || app.is_empty() { return Err(format!("{app}: not an app's name")); }
        if let Some(m) = v["inputs"].as_object() {
            for (k, p) in m {
                let p = p.as_str().ok_or(format!("inputs.{k}: a path"))?;
                if k.contains('=') || k.starts_with('-') { return Err(format!("inputs.{k}: not an input's id")); }
                args.push("--input".into()); args.push(format!("{k}={p}"));
            }
        }
        // an input with a url is fetched only when the person said so (the page asked them)
        if v["fetch"] == true { args.push("--yes".into()); }
        if self.busy_with(&app) { return Err(format!("{app}: already being installed")); }
        if self.in_window(&app) { return Err(format!("{app}: running in its window: close it first")); }
        let id = format!("{}-{}", app.trim_start_matches('@').replace('/', "-"), &new_token()?[..8]);
        let j = Arc::new(Job { id, app: app.clone(), args, inner: Mutex::new(JobInner { state: JobState::Queued, events: Vec::new(), pid: None, cancel: false, started: None, ended: None }), cv: Condvar::new() });
        j.push(json!({ "event": "job", "id": j.id, "app": app, "state": "queued" }).to_string());
        self.jobs.lock().unwrap().push(j.clone());
        self.queue.lock().unwrap().push_back(j.clone());
        self.wake.notify_all();
        Ok(j)
    }
    fn worker(self: Arc<Self>) {
        loop {
            let j = {
                let mut q = self.queue.lock().unwrap();
                loop { if let Some(j) = q.pop_front() { break j; } q = self.wake.wait(q).unwrap(); }
            };
            if j.inner.lock().unwrap().cancel { continue; }
            self.run(&j);
        }
    }
    fn run(&self, j: &Arc<Job>) {
        let exe = std::env::current_exe().unwrap_or_else(|_| PathBuf::from("pisco"));
        let mut cmd = std::process::Command::new(exe);
        cmd.arg("install").arg(&j.app).arg("--json").args(&j.args).env("SW_ROOT", &self.root)
            .stdin(std::process::Stdio::null()).stdout(std::process::Stdio::piped()).stderr(std::process::Stdio::piped());
        // its own group: a cancel stops it and every compiler it started
        #[cfg(unix)] std::os::unix::process::CommandExt::process_group(&mut cmd, 0);
        let mut child = match cmd.spawn() {
            Ok(c) => c,
            Err(e) => { j.push(json!({ "event": "error", "message": format!("pisco: {e}") }).to_string()); let mut i = j.inner.lock().unwrap(); i.state = JobState::Failed; i.ended = Some(0.0); j.cv.notify_all(); return; }
        };
        let pid = child.id();
        {
            let mut i = j.inner.lock().unwrap();
            i.state = JobState::Running; i.pid = Some(pid); i.started = Some(Instant::now());
        }
        j.push(json!({ "event": "job", "id": j.id, "app": j.app, "state": "running" }).to_string());
        // stderr: what a tool printed that pisco did not say itself, as log events
        let err = child.stderr.take().map(|e| { let j = j.clone(); std::thread::spawn(move || {
            for l in BufReader::new(e).lines().map_while(Result::ok) {
                let l = l.strip_prefix("pisco: ").unwrap_or(&l).to_string();
                if !l.trim().is_empty() { j.push(json!({ "event": "log", "text": l, "stderr": true }).to_string()); }
            }
        }) });
        if let Some(out) = child.stdout.take() {
            for l in BufReader::new(out).lines().map_while(Result::ok) { if !l.trim().is_empty() { j.push(l); } }
        }
        let st = child.wait();
        if let Some(t) = err { let _ = t.join(); }
        let cancelled = j.inner.lock().unwrap().cancel;
        // the compilers it started may outlive it: the group is ended before its leftovers are cleaned
        kill_group(pid, true);
        let state = if cancelled {
            let kept = sweep(&self.root, pid);
            j.push(json!({ "event": "cancelled", "id": j.id, "app": j.app, "removed": kept.0, "kept": "what was finished: downloads checked by their sha256, the compiler, compiled pieces in the cache; the app as it was before" }).to_string());
            JobState::Cancelled
        } else if st.is_ok_and(|s| s.success()) { JobState::Done } else {
            sweep(&self.root, pid);
            JobState::Failed
        };
        let mut i = j.inner.lock().unwrap();
        i.state = state; i.ended = i.started.map(|s| s.elapsed().as_secs_f64());
        i.events.push(json!({ "event": "job", "id": j.id, "app": j.app, "state": state.name() }).to_string());
        j.cv.notify_all();
    }
    /// POST /v1/jobs/<id>/cancel. Stopping is safe: a build writes everything under a name of its own and renames it
    /// into place when it is whole, so what is cut short is removed here and what was finished is kept
    fn cancel(&self, j: &Arc<Job>) -> Value {
        let mut i = j.inner.lock().unwrap();
        match i.state {
            JobState::Queued => {
                i.cancel = true; i.state = JobState::Cancelled; i.ended = Some(0.0);
                i.events.push(json!({ "event": "cancelled", "id": j.id, "app": j.app, "removed": [] }).to_string());
                i.events.push(json!({ "event": "job", "id": j.id, "app": j.app, "state": "cancelled" }).to_string());
                j.cv.notify_all();
                self.queue.lock().unwrap().retain(|q| q.id != j.id);
            }
            JobState::Running => {
                i.cancel = true;
                if let Some(pid) = i.pid {
                    kill_group(pid, false);
                    // what does not stop in 5 s is stopped
                    std::thread::spawn(move || { std::thread::sleep(Duration::from_secs(5)); kill_group(pid, true); });
                }
            }
            _ => {}
        }
        json!({ "id": j.id, "app": j.app, "state": i.state.name(), "cancel": i.cancel,
            "safe": "stopping is safe: what was cut short is removed, what was finished is kept, and the app stays as it was before the install" })
    }

    fn in_window(&self, app: &str) -> bool { self.windows.lock().unwrap().contains(app) }
    /// Where the last run of an app in its window printed: <home>/logs/<name>.log
    fn log_of(name: &str) -> PathBuf { store::home().join("logs").join(format!("{name}.log")) }
    /// The app started in a window of its own, as `pisco run <name> --window` in a process of its own: it goes on when the
    /// page that asked, or this server, is gone. Else the status and what to do
    fn window(&self, name: &str) -> Result<std::process::Child, (u16, String)> {
        let img = self.image_of(name).and_then(|d| oci::open(&d).ok()).ok_or((404, format!("{name}: not installed")))?;
        if !img.config["run"]["native"].is_array() { return Err((404, format!("{name}: it is not for the native host (no run.native in its config): its page plays it"))); }
        if kit::native(&self.root).is_none() { return Err((409, kit::NO_NATIVE.to_string())); }
        if self.busy_with(name) { return Err((409, format!("{name}: being installed"))); }
        if !self.windows.lock().unwrap().insert(name.to_string()) { return Err((409, format!("{name} is running already, in a window of its own"))); }
        let start = || -> R<std::process::Child> {
            let log = Self::log_of(name);
            let made = std::fs::create_dir_all(log.parent().unwrap()).and_then(|()| std::fs::File::create(&log)).and_then(|f| Ok((f.try_clone()?, f)));
            let (out, err) = made.map_err(|e| format!("{}: {e}", log.display()))?;
            let mut cmd = std::process::Command::new(std::env::current_exe().unwrap_or_else(|_| PathBuf::from("pisco")));
            cmd.args(["run", name, "--window"]).env("SW_ROOT", &self.root).stdin(std::process::Stdio::null()).stdout(out).stderr(err);
            #[cfg(unix)] std::os::unix::process::CommandExt::process_group(&mut cmd, 0);
            // (CREATE_NO_WINDOW: no console window beside the game's, and not this one's Ctrl-C)
            #[cfg(windows)] std::os::windows::process::CommandExt::creation_flags(&mut cmd, 0x0800_0000);
            cmd.spawn().map_err(|e| format!("pisco: {e}"))
        };
        start().map_err(|e| { self.windows.lock().unwrap().remove(name); (500, e) })
    }
    /// Says that the app runs, then waits, with a line every 15 s, and says how it ended. A page that is gone changes nothing
    fn watch(&self, name: &str, mut child: std::process::Child, w: &mut TcpStream) -> std::io::Result<()> {
        let (began, mut said) = (Instant::now(), Instant::now());
        let mut c = Chunked::begin(w);
        let tell = |v: Value, c: &mut std::io::Result<Chunked>| if let Ok(s) = c { if let Err(e) = s.line(&v.to_string()) { *c = Err(e); } };
        tell(json!({ "event": "run", "app": name, "state": "running" }), &mut c);
        let code = loop {
            match child.try_wait() { Ok(Some(st)) => break st.code(), Ok(None) => {} Err(_) => break None }
            if said.elapsed() >= Duration::from_secs(15) { said = Instant::now(); tell(json!({ "event": "wait" }), &mut c); }
            std::thread::sleep(Duration::from_millis(100));
        };
        self.windows.lock().unwrap().remove(name);
        // what it said last, for one that did not end well
        let log = Self::log_of(name);
        let line = if code == Some(0) { None } else { std::fs::read(&log).ok().and_then(|b| String::from_utf8_lossy(&b).lines().rev().map(str::trim).find(|l| !l.is_empty()).map(|l| l.chars().take(400).collect::<String>())) };
        tell(json!({ "event": "run", "app": name, "state": "ended", "code": code, "seconds": began.elapsed().as_secs_f64(), "line": line, "log": log }), &mut c);
        c?.end()
    }

    /// The catalogue's apps, read at most once a minute (none when it cannot be read)
    fn catalogue_apps(&self) -> Vec<Value> { self.catalogue().ok().and_then(|c| c["apps"].as_array().cloned()).unwrap_or_default() }
    fn catalogue(&self) -> R<Value> {
        let mut c = self.catalogue.lock().unwrap();
        if let Some((t, v)) = &*c { if t.elapsed() < Duration::from_secs(60) { return Ok(v.clone()); } }
        let v = crate::sources::catalogue_index(&self.root)?;
        *c = Some((Instant::now(), v.clone()));
        Ok(v)
    }
    /// The apps whose recipes name a file of this sha256, and the input's id: the catalogue's, then a checkout's recipes
    fn who_wants(&self, sha: &str) -> Vec<(String, String)> {
        let mut found = Vec::new();
        for a in self.catalogue_apps() {
            for i in a["inputs"].as_array().into_iter().flatten() {
                let shas: Vec<&str> = match &i["sha256"] { Value::String(s) => vec![s.as_str()], Value::Array(l) => l.iter().filter_map(|x| x.as_str()).collect(), _ => vec![] };
                if shas.contains(&sha) { if let (Some(n), Some(id)) = (a["name"].as_str(), i["id"].as_str()) { found.push((n.to_string(), id.to_string())); } }
            }
        }
        if found.is_empty() && kit::is_checkout(&self.root) {
            let dir = self.root.join("recipes");
            let mut names: Vec<_> = std::fs::read_dir(&dir).into_iter().flatten().filter_map(|e| e.ok()).map(|e| e.file_name().to_string_lossy().into_owned()).collect();
            names.sort();
            for n in names {
                let Ok(r) = crate::recipe::load_recipe(&dir.join(&n)) else { continue };
                for i in &r.inputs { if let crate::recipe::Pin::Sha256(l) = &i.pin { if l.iter().any(|x| x == sha) { found.push((r.name.clone(), i.id.clone())); } } }
            }
        }
        found
    }
    /// PUT /v1/inputs: a file the person dropped on the page, its bytes in the body, kept in the store's inputs by its
    /// sha256 (where a build looks first); answers which apps' recipes name it. It never leaves this computer
    fn keep_upload(&self, req: &Req, r: &mut BufReader<TcpStream>) -> R<Value> {
        use sha2::{Digest, Sha256};
        if req.header("content-length").is_none() { return Err("Content-Length: the file's size".into()); }
        let dir = store::home().join("inputs/sha256");
        std::fs::create_dir_all(&dir).map_err(|e| format!("{}: {e}", dir.display()))?;
        let tmp = dir.join(format!(".upload{}-{}", std::process::id(), &new_token()?[..8]));
        let res = (|| -> R<(String, u64)> {
            let mut f = std::fs::File::create(&tmp).map_err(|e| format!("{}: {e}", tmp.display()))?;
            let mut h = Sha256::new(); let mut left = req.length; let mut buf = vec![0u8; 1 << 20];
            while left > 0 {
                let n = r.read(&mut buf[..left.min(1 << 20) as usize]).map_err(|e| format!("the upload: {e}"))?;
                if n == 0 { return Err("the upload was cut short".into()); }
                h.update(&buf[..n]); f.write_all(&buf[..n]).map_err(|e| format!("{}: {e}", tmp.display()))?; left -= n as u64;
            }
            Ok((oci::hex(&h.finalize()), req.length))
        })();
        let (sha, size) = match res { Ok(x) => x, Err(e) => { let _ = std::fs::remove_file(&tmp); return Err(e); } };
        let wanted = self.who_wants(&sha);
        // only a file some recipe names is kept: anything else is not PISCO's to keep
        if wanted.is_empty() { let _ = std::fs::remove_file(&tmp); }
        else { std::fs::rename(&tmp, dir.join(&sha)).map_err(|e| format!("{}: {e}", dir.display()))?; }
        Ok(json!({ "sha256": sha, "size": size, "kept": !wanted.is_empty(), "apps": wanted.iter().map(|(a, i)| json!({ "app": a, "input": i })).collect::<Vec<_>>() }))
    }
}
/// The same bytes, in a time that does not depend on where they differ
fn eq_ct(a: &str, b: &str) -> bool { a.len() == b.len() && a.bytes().zip(b.bytes()).fold(0u8, |d, (x, y)| d | (x ^ y)) == 0 && !b.is_empty() }
fn respond_no_corp(w: &mut TcpStream, status: u16, headers: &[(&str, String)], body: &[u8]) -> std::io::Result<()> {
    let mut h = format!("HTTP/1.1 {status} {}\r\nContent-Length: {}\r\nCache-Control: no-store\r\nCross-Origin-Opener-Policy: same-origin\r\nCross-Origin-Embedder-Policy: require-corp\r\n", reason(status), body.len());
    for (k, v) in headers { h.push_str(&format!("{k}: {v}\r\n")); }
    h.push_str("\r\n");
    w.write_all(h.as_bytes())?; w.write_all(body)?; w.flush()
}
/// The process group `pid` started: stopped (SIGTERM), or with `hard` killed (SIGKILL)
#[cfg(unix)]
fn kill_group(pid: u32, hard: bool) { unsafe { libc::kill(-(pid as i32), if hard { libc::SIGKILL } else { libc::SIGTERM }); } }
/// (Windows has no signal that asks: the process and those it started are ended)
#[cfg(windows)]
fn kill_group(pid: u32, _: bool) { let _ = std::process::Command::new("taskkill").args(["/T", "/F", "/PID", &pid.to_string()]).stdout(std::process::Stdio::null()).stderr(std::process::Stdio::null()).status(); }
#[cfg(not(any(unix, windows)))]
fn kill_group(_: u32, _: bool) {}

/// A job's events from its first, then as they come, until it has ended
fn stream(j: &Arc<Job>, w: &mut TcpStream) -> std::io::Result<()> {
    let mut c = Chunked::begin(w)?;
    let mut at = 0;
    loop {
        let (lines, finished) = {
            let mut i = j.inner.lock().unwrap();
            while at >= i.events.len() && matches!(i.state, JobState::Queued | JobState::Running) {
                // a keep-alive for proxies and for a client that wants to know the server is there: an empty line every 15 s
                let (g, t) = j.cv.wait_timeout(i, Duration::from_secs(15)).unwrap();
                i = g;
                if t.timed_out() && at >= i.events.len() { drop(i); c.line(&json!({ "event": "wait" }).to_string())?; i = j.inner.lock().unwrap(); }
            }
            let lines = i.events[at..].to_vec();
            (lines, !matches!(i.state, JobState::Queued | JobState::Running))
        };
        at += lines.len();
        for l in &lines { c.line(l)?; }
        if finished && at >= j.inner.lock().unwrap().events.len() { break; }
    }
    c.end()
}

/// What a stopped build left under names of its own (its process's id), removed; an app put aside to be replaced is
/// put back if the new one is not in its place. Returns what was removed
pub fn sweep(root: &Path, pid: u32) -> (Vec<String>, ()) {
    let mut removed = Vec::new();
    let home = store::home();
    let rm = |p: &Path, removed: &mut Vec<String>| { let ok = if p.is_dir() && !p.is_symlink() { std::fs::remove_dir_all(p).is_ok() } else { std::fs::remove_file(p).is_ok() }; if ok { removed.push(p.display().to_string()); } };
    let names = |d: &Path| -> Vec<(String, PathBuf)> { std::fs::read_dir(d).into_iter().flatten().filter_map(|e| e.ok()).map(|e| (e.file_name().to_string_lossy().into_owned(), e.path())).collect() };
    let p = pid.to_string();
    // the store's tmp/: <name>.<pid> (an image being built or pulled), <name>.<pid>.tmp<pid>, <name>.old<pid> (an app put aside)
    for (n, path) in names(&home.join("tmp")) {
        if let Some(name) = n.strip_suffix(&format!(".old{p}")) {
            let app = store::app_dir(name);
            if !app.exists() { if std::fs::rename(&path, &app).is_ok() { continue; } }
            rm(&path, &mut removed);
        } else if n.ends_with(&format!(".{p}")) || n.ends_with(&format!(".tmp{p}")) { rm(&path, &mut removed); }
    }
    for (n, path) in names(&home.join("inputs/sha256")) { if n == format!(".fetch{p}") || n == format!(".keep{p}") { rm(&path, &mut removed); } }
    for (n, path) in names(&crate::toolchain::folder()) { if n.starts_with(".fetch-") && n.ends_with(&format!("-{p}")) { rm(&path, &mut removed); } }
    // the cache: an entry is <key>.tmp<pid> until it is whole
    let cache = kit::cache(root);
    let tmp = format!(".tmp{p}");
    for (n, path) in names(&cache) {
        if n.ends_with(&tmp) { rm(&path, &mut removed); continue; }
        if path.is_dir() { for (m, q) in names(&path) { if m.ends_with(&tmp) {
            // a lift whose C is whole (only some of it compiled): kept, for the next build of that key to take up
            let keep = crate::build::partial_name(&q.with_file_name(m.trim_end_matches(&tmp)));
            if q.join("lifted").is_file() { let _ = std::fs::remove_dir_all(&keep); if std::fs::rename(&q, &keep).is_ok() { removed.push(format!("{} (its lifted C kept as {}, for the next build)", q.display(), keep.display())); continue; } }
            rm(&q, &mut removed);
        } } }
    }
    let _ = store::gc();
    (removed, ())
}

/// What builds that were stopped (Ctrl-C, a machine turned off) left: every process id named in a leftover that is no
/// longer running is swept. An install or a build does this first
pub fn sweep_dead(root: &Path) {
    let home = store::home();
    let mut dirs = vec![home.join("tmp"), home.join("inputs/sha256"), crate::toolchain::folder()];
    let cache = kit::cache(root);
    dirs.push(cache.clone());
    dirs.extend(std::fs::read_dir(&cache).into_iter().flatten().filter_map(|e| e.ok()).map(|e| e.path()).filter(|p| p.is_dir()));
    let mut pids = std::collections::BTreeSet::new();
    let digits = |s: &str| -> Option<u32> { (!s.is_empty() && s.bytes().all(|b| b.is_ascii_digit())).then(|| s.parse().ok()).flatten() };
    for d in dirs {
        for e in std::fs::read_dir(&d).into_iter().flatten().filter_map(|e| e.ok()) {
            let n = e.file_name().to_string_lossy().into_owned();
            let pid = [".tmp", ".old", ".fetch", ".keep"].iter().find_map(|m| n.rsplit_once(m).and_then(|(_, p)| digits(p)))
                .or_else(|| n.strip_prefix(".fetch-").and_then(|r| r.rsplit_once('-')).and_then(|(_, p)| digits(p)))
                .or_else(|| (d == home.join("tmp")).then(|| n.rsplit_once('.').and_then(|(_, p)| digits(p))).flatten());
            if let Some(p) = pid { pids.insert(p); }
        }
    }
    for p in pids {
        if p == std::process::id() { continue; }
        // a process that is not running: kill(pid, 0) fails with ESRCH
        let dead = crate::build::ended(p as i32);
        if dead { let (removed, _) = sweep(root, p); for r in removed { crate::build::say(&format!("removed what a stopped build left: {r}")); } }
    }
}

/// The installed apps, each with what the catalogue says of it, and the bytes it takes
pub fn apps(root: &Path, catalogue: &[Value]) -> R<Vec<Value>> {
    let native = kit::native(root).is_some();
    let list = store::installed()?;
    let sizes = store::sizes(&list);
    Ok(list.iter().zip(sizes).map(|(a, (all, own))| {
        let c = &a.image.config;
        let listing = catalogue.iter().find(|x| x["name"] == a.name.as_str()).cloned().unwrap_or(Value::Null);
        json!({
            "name": a.name, "display_name": c["about"]["display_name"], "version": c["about"]["version"], "platform": c["platform"], "base": c["base"],
            "display": c["run"]["display"], "abi": c["abi"], "manifest": a.image.manifest_digest, "source": a.annotations["org.pisco.source"],
            "play": format!("/play/{}/?app={}", kit::VERSION, a.name), "bytes": all, "own_bytes": own, "saves": store::home().join("saves").join(&a.name).is_dir(),
            "window": native && c["run"]["native"].is_array(),
            "starts": c["run"]["starts"].as_array().into_iter().flatten().map(|s| json!({ "id": s["id"], "title": s["title"] })).collect::<Vec<_>>(),
            "catalogue": listing,
        })
    }).collect())
}
fn du(p: &Path) -> u64 {
    let Ok(m) = std::fs::symlink_metadata(p) else { return 0 };
    if m.is_dir() { std::fs::read_dir(p).into_iter().flatten().filter_map(|e| e.ok()).map(|e| du(&e.path())).sum() } else { m.len() }
}
/// GET /v1/space: what PISCO keeps on this computer, by what, in bytes; all of it is in one folder
pub fn space(root: &Path) -> Value {
    let home = store::home();
    let apps = du(&home.join("blobs"));
    let cache = kit::cache(root);
    json!({ "home": home, "apps": apps, "compiler": du(&crate::toolchain::folder()), "cache": du(&cache), "inputs": du(&home.join("inputs")), "saves": du(&home.join("saves")),
        "cache_dir": cache, "note": "removing the folder home removes it all, the saves included" })
}

/// The image of an app this server serves: one `pisco open` named by its folder, or the installed one
impl Server {
    pub fn add_image(&self, name: &str, dir: PathBuf) { self.extra.lock().unwrap().insert(name.to_string(), dir); }
    fn image_of(&self, app: &str) -> Option<PathBuf> {
        if let Some(d) = self.extra.lock().unwrap().get(app) { return Some(d.clone()); }
        (store::check_name(app).is_ok() && oci::is_image(&store::app_dir(app))).then(|| store::app_dir(app))
    }
    /// An image ready to be served (its drive.json, its files' places), made once per manifest
    fn served(&self, img: &oci::Image) -> R<Arc<crate::web::Served>> {
        if let Some(s) = self.served.lock().unwrap().get(&img.manifest_digest) { return Ok(s.clone()); }
        let s = Arc::new(crate::web::serve_image(img, &kit::cache(&self.root))?);
        self.files.lock().unwrap().extend(s.files.iter().map(|(k, v)| (k.clone(), v.clone())));
        self.served.lock().unwrap().insert(img.manifest_digest.clone(), s.clone());
        Ok(s)
    }
    /// A file by its sha256: from the images already served, else every image this server has is read for it
    fn file(&self, hex: &str) -> Option<crate::web::Place> {
        if let Some(p) = self.files.lock().unwrap().get(hex) { return Some(p.clone()); }
        let mut names: Vec<String> = store::installed().map(|l| l.into_iter().map(|a| a.name).collect()).unwrap_or_default();
        names.extend(self.extra.lock().unwrap().keys().cloned());
        for n in names {
            if let Some(img) = self.image_of(&n).and_then(|d| oci::open(&d).ok()) { let _ = self.served(&img); }
            if let Some(p) = self.files.lock().unwrap().get(hex) { return Some(p.clone()); }
        }
        None
    }

    /// What is not the API: the tree of an image over HTTP (docs/spec/image.md#an-image-over-http), with the page of
    /// this pisco's version
    ///   /play/<v>/                         the page (web/browser/index.html as tools/web-export.mjs writes it)
    ///   /play/<v>/<path>                   web/<path>
    ///   /images/<app>/<v>/index.json, drive.json, blobs/sha256/<d> (the manifest, the config, the modules)
    ///   /files/sha256/<hex>                a file of a drive
    fn tree(&self, req: &Req, w: &mut TcpStream) -> std::io::Result<bool> {
        if !matches!(req.method.as_str(), "GET" | "HEAD") { error(w, 405, "GET")?; return Ok(req.length == 0); }
        let v = kit::VERSION;
        let parts: Vec<&str> = req.path.trim_start_matches('/').split('/').collect();
        let immutable = "public, max-age=31536000, immutable";
        // the store's pages, when this pisco has them: every address that is not one of pisco's own roots
        if !ROOTS.contains(&parts[0]) { if let Some(dir) = kit::store_pages(&self.root) { self.store(req, w, &dir)?; return Ok(true); } }
        match parts.as_slice() {
            [""] => { let body = format!("PISCO {v} on this computer. The API: /v1/ (docs/spec/local.md); an app: /play/{v}/?app=<name>; the launcher: /launcher/\n"); respond(w, 200, &[("Content-Type", "text/plain; charset=utf-8".into())], body.as_bytes())?; }
            ["play", pv, rest @ ..] if *pv == v => {
                if rest.is_empty() || rest == [""] || rest == ["index.html"] {
                    match crate::web::page_index(&self.root, v) { Ok(b) => self.document(req, w, "index.html", b)?, Err(e) => error(w, 500, &e)? }
                } else {
                    // a file of web/: no part that leaves it
                    if rest.iter().any(|p| p.is_empty() || *p == "." || *p == ".." || p.contains('\\')) { error(w, 404, "not found")?; return Ok(true); }
                    let f = self.root.join("web").join(rest.join("/"));
                    match std::fs::read(&f) { Ok(b) if f.is_file() => self.document(req, w, rest.last().unwrap(), b)?, _ => error(w, 404, "not found")? }
                }
            }
            // the launcher (launcher/README.md): its built pages, of this origin so that it reaches the API and the
            // player as a page of PISCO's own; an address below it with no file is its page (it reads the address)
            ["launcher", rest @ ..] => {
                let Some(dir) = crate::kit::launcher(&self.root) else { error(w, 404, "the launcher is not here: in a checkout, pnpm --filter @pisco-cloud/launcher build in cloud/; a kit carries it when made with --launcher")?; return Ok(true) };
                if rest.iter().any(|p| *p == "." || *p == ".." || p.contains('\\')) { error(w, 404, "not found")?; return Ok(true); }
                let f = dir.join(rest.join("/"));
                // a missing file (a name with a dot: assets/x.js) is a 404; any other address is the page's own
                let last = rest.last().copied().unwrap_or("");
                if !f.is_file() && last.contains('.') { error(w, 404, "not found")?; return Ok(true); }
                let (f, name) = if f.is_file() { (f, if last.is_empty() { "index.html" } else { last }) } else { (dir.join("index.html"), "index.html") };
                match std::fs::read(&f) { Ok(b) => self.document(req, w, name, b)?, Err(_) => error(w, 404, "not found")? }
            }
            ["play", pv, ..] => error(w, 404, &format!("this is pisco {v}: its page is /play/{v}/, and it runs the images of that version only (not {pv})"))?,
            // the catalogue and its pictures, as the site has them, for the store's pages: of this origin, so a page
            // reads them as it does on the web
            ["catalogue", "index.json"] => match self.catalogue() { Ok(c) => self.document(req, w, "index.json", serde_json::to_vec(&c).unwrap_or_default())?, Err(e) => error(w, 502, &e)? },
            ["media", rest @ ..] if !rest.is_empty() && rest.iter().all(|p| segment(p)) => match self.media(&rest.join("/")) {
                Ok(f) => { let len = std::fs::metadata(&f).map(|m| m.len()).unwrap_or(0); self.ranged(req, w, &f, 0, len, crate::web::content_type(rest.last().copied().unwrap_or("")), "no-cache", ALONE)?; }
                Err(e) => error(w, 404, &e)?,
            },
            ["images", app, iv, rest @ ..] => {
                let Some(dir) = self.image_of(app).filter(|_| *iv == v) else { error(w, 404, &format!("no image of {app} for pisco {iv} here (pisco {v}; pisco list)"))?; return Ok(true) };
                let img = match oci::open(&dir) { Ok(i) => i, Err(e) => { error(w, 500, &e)?; return Ok(true) } };
                // (an app that asks Steam: not with another PISCO's page, which would tell it what Steam said)
                if let Err(e) = if kit::asks_steam(&img.config) { kit::only_own_pages(&self.root) } else { Ok(()) } { error(w, 403, &format!("{app}: {e}"))?; return Ok(true); }
                if img.config["abi"] != oci::ABI { error(w, 404, &format!("{app}: built for the host interface {}, and this page is for {}", img.config["abi"], oci::ABI))?; return Ok(true); }
                match rest {
                    ["index.json"] => match std::fs::read(dir.join("index.json")) { Ok(b) => self.document(req, w, "index.json", b)?, Err(e) => error(w, 500, &e.to_string())? },
                    ["drive.json"] => match self.served(&img) { Ok(s) => self.document(req, w, "drive.json", s.drive_json.clone())?, Err(e) => error(w, 500, &e)? },
                    ["blobs", "sha256", d] => {
                        // the manifest, the config and the modules; the file layers are served as files
                        let mut ok = vec![img.manifest_digest.clone(), img.manifest["config"]["digest"].as_str().unwrap_or("").to_string()];
                        ok.extend(img.manifest["layers"].as_array().into_iter().flatten().filter(|l| l["mediaType"] == oci::MODULE).filter_map(|l| l["digest"].as_str().map(String::from)));
                        if !ok.iter().any(|x| x.trim_start_matches("sha256:") == *d) { error(w, 404, "not a blob of this image served here (its file layers are its files: drive.json)")?; return Ok(true); }
                        let f = dir.join("blobs/sha256").join(d);
                        let len = std::fs::metadata(&f).map(|m| m.len()).unwrap_or(0);
                        self.ranged(req, w, &f, 0, len, sniff(&f, 0, len), immutable, &[])?;
                    }
                    _ => error(w, 404, "not found")?,
                }
            }
            ["files", "sha256", hex] if hex.len() == 64 && hex.bytes().all(|b| b.is_ascii_hexdigit() && !b.is_ascii_uppercase()) => match self.file(hex) {
                Some(p) => self.ranged(req, w, &p.blob, p.offset, p.size, sniff(&p.blob, p.offset, p.size), immutable, &[])?,
                None => error(w, 404, "no file of that sha256 in the images here")?,
            },
            _ => error(w, 404, "not found")?,
        }
        Ok(true)
    }
    /// A picture or a recording of the catalogue (/media/<app>/<version>/<name>), fetched once from the store's site
    /// into the cache, where it stays (its address names the version)
    fn media(&self, path: &str) -> R<PathBuf> {
        let f = kit::cache(&self.root).join("media").join(path);
        if f.is_file() { return Ok(f); }
        let Some(origin) = &self.store_origin else { return Err("no store's site here to fetch it from (PISCO_STORE)".into()) };
        let url = format!("{}/media/{path}", origin.trim_end_matches('/'));
        if let Some(d) = f.parent() { std::fs::create_dir_all(d).map_err(|e| format!("{}: {e}", d.display()))?; }
        // a name of this request's own, then renamed: two pages asking at once each write their own
        let nanos = std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).map(|d| d.as_nanos()).unwrap_or(0);
        let part = PathBuf::from(format!("{}.{}.{nanos}.part", f.display(), std::process::id()));
        let o = std::process::Command::new("curl").args(["-fsSL", "--proto", "=https,http", "--max-time", "120", "-o"]).arg(&part).arg(&url).output().map_err(|e| format!("curl: {e}"))?;
        if !o.status.success() { let _ = std::fs::remove_file(&part); return Err(format!("{url}: {}", String::from_utf8_lossy(&o.stderr).trim())); }
        std::fs::rename(&part, &f).map_err(|e| format!("{}: {e}", f.display()))?;
        Ok(f)
    }
    /// The store's built pages (docs/spec/local.md), at the addresses the site's Worker gives them
    /// (cloud/apps/site/src/paths.ts): a page that is not there is the store's 404.html, with status 404
    fn store(&self, req: &Req, w: &mut TcpStream, dir: &Path) -> std::io::Result<()> {
        let Some((key, page)) = store_key(&req.path) else { return error(w, 404, "not found") };
        let f = dir.join(&key);
        let name = key.rsplit('/').next().unwrap_or("index.html");
        // Vite names a file under assets/ by its content: such a name never has other bytes
        let cache = if key.starts_with("assets/") { "public, max-age=31536000, immutable" } else { "no-cache" };
        match std::fs::read(&f) {
            Ok(b) if f.is_file() => self.document_as(req, w, 200, name, b, cache),
            _ if page => match std::fs::read(dir.join("404.html")) { Ok(b) => self.document_as(req, w, 404, "404.html", b, "no-cache"), Err(_) => error(w, 404, "not found") },
            _ => error(w, 404, "not found"),
        }
    }
    /// A document (the page's files, index.json, drive.json): short-lived, compressed when the browser takes gzip
    /// and it is smaller so
    fn document(&self, req: &Req, w: &mut TcpStream, name: &str, body: Vec<u8>) -> std::io::Result<()> { self.document_as(req, w, 200, name, body, "no-cache") }
    fn document_as(&self, req: &Req, w: &mut TcpStream, status: u16, name: &str, body: Vec<u8>, cache: &str) -> std::io::Result<()> {
        let mut h: Vec<(&str, String)> = vec![("Content-Type", crate::web::content_type(name).into()), ("Cache-Control", cache.into()), ("Vary", "Accept-Encoding".into())];
        let gzip = req.header("accept-encoding").is_some_and(|a| a.split(',').any(|e| e.split(';').next().unwrap_or("").trim() == "gzip"));
        let body = if gzip && body.len() > 1024 {
            let key = oci::sha256(&body);
            let z = { let c = self.gz.lock().unwrap().get(&key).cloned(); c }.unwrap_or_else(|| { let z = Arc::new(gzip_bytes(&body)); self.gz.lock().unwrap().insert(key, z.clone()); z });
            if z.len() < body.len() { h.push(("Content-Encoding", "gzip".into())); z.to_vec() } else { body }
        } else { body };
        if req.method == "HEAD" { return respond_head(w, status, &h, body.len() as u64); }
        respond(w, status, &h, &body)
    }
    /// Bytes of a file (all, or a Range of them), read from where they are, in pieces
    #[allow(clippy::too_many_arguments)]
    fn ranged(&self, req: &Req, w: &mut TcpStream, f: &Path, offset: u64, size: u64, ctype: &str, cache: &str, more: &[(&'static str, &str)]) -> std::io::Result<()> {
        use std::io::{Seek, SeekFrom};
        let mut h: Vec<(&str, String)> = vec![("Content-Type", ctype.into()), ("Cache-Control", cache.into()), ("Accept-Ranges", "bytes".into())];
        h.extend(more.iter().map(|(k, v)| (*k, v.to_string())));
        // a file named by its hash: the hash as its validator. Without one a browser keeps no range it was sent
        let tag = cache.ends_with("immutable").then(|| format!("\"{}\"", req.path.rsplit('/').next().unwrap_or("")));
        if let Some(t) = &tag { h.push(("ETag", t.clone())); }
        let same = req.header("if-range").is_none_or(|t| Some(t) == tag.as_deref());   // (a range only of the body it names)
        let (status, from, len) = match req.header("range").filter(|_| same).and_then(|r| range(r, size)) {
            Some(Ok((a, b))) => { h.push(("Content-Range", format!("bytes {a}-{b}/{size}"))); (206, a, b - a + 1) }
            Some(Err(())) => { h.push(("Content-Range", format!("bytes */{size}"))); return respond(w, 416, &h, b""); }
            None => (200, 0, size),
        };
        respond_head(w, status, &h, len)?;
        if req.method == "HEAD" { return Ok(()); }
        let mut file = std::fs::File::open(f)?;
        file.seek(SeekFrom::Start(offset + from))?;
        std::io::copy(&mut file.take(len), w)?;
        w.flush()
    }
}
/// The type of a blob or a file named by its hash (it has no extension): `application/wasm` when its first four bytes
/// are a WebAssembly module's, so that a browser can compile it as it arrives (the site's uploader says the same,
/// cloud/apps/site/scripts/objects.ts); otherwise `application/octet-stream`
fn sniff(f: &Path, offset: u64, size: u64) -> &'static str {
    use std::io::{Read, Seek, SeekFrom};
    let mut magic = [0u8; 4];
    let read = size >= 4 && std::fs::File::open(f).and_then(|mut file| { file.seek(SeekFrom::Start(offset))?; file.read_exact(&mut magic) }).is_ok();
    if read && magic == *b"\0asm" { "application/wasm" } else { "application/octet-stream" }
}
/// A file of the catalogue opened as a page of its own is no page of this origin: it runs nothing and reads nothing here
const ALONE: &[(&str, &str)] = &[("Content-Security-Policy", "sandbox"), ("X-Content-Type-Options", "nosniff")];
/// pisco's own roots: what is not below one of them is the store's, when this pisco has its pages
const ROOTS: &[&str] = &["v1", "play", "images", "files", "net", "launcher", "catalogue", "media"];
/// A segment of an address the site's Worker takes (cloud/apps/site/src/paths.ts): no `..`, no empty one, no `\`
fn segment(s: &str) -> bool { s.bytes().next().is_some_and(|b| b.is_ascii_alphanumeric()) && s.bytes().all(|b| b.is_ascii_alphanumeric() || b"._~+-".contains(&b)) }
/// The store's file for an address, as the site's Worker maps it (cloud/apps/site/src/paths.ts, pageKeyOf), and
/// whether it is a page: `/` is index.html; a last segment with no dot is a page (`/apps/doom` is apps/doom.html);
/// one with a dot is that file. None: a segment the Worker refuses (empty, `..`, `\`)
fn store_key(path: &str) -> Option<(String, bool)> {
    if path == "/" { return Some(("index.html".into(), true)); }
    let parts: Vec<&str> = path.strip_prefix('/')?.split('/').collect();
    if !parts.iter().all(|p| segment(p)) { return None; }
    let page = !parts.last()?.contains('.');
    Some((format!("{}{}", parts.join("/"), if page { ".html" } else { "" }), page))
}
#[cfg(test)]
mod tests {
    use super::{sniff, store_key};
    // a module is application/wasm where it is in its file (a blob, or a file at its offset in a layer); anything
    // else, or too short to say, is application/octet-stream
    #[test]
    fn sniffs_wasm() {
        let dir = std::env::temp_dir().join(format!("pisco-sniff-{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        let f = dir.join("blob");
        std::fs::write(&f, b"tar header\0asm\x01\0\0\0").unwrap();
        assert_eq!(sniff(&f, 10, 8), "application/wasm");
        assert_eq!(sniff(&f, 0, 18), "application/octet-stream");
        assert_eq!(sniff(&f, 10, 3), "application/octet-stream");
        assert_eq!(sniff(&dir.join("none"), 0, 8), "application/octet-stream");
        std::fs::remove_dir_all(&dir).unwrap();
    }
    #[test]
    fn store_keys() {
        let k = |p: &str| store_key(p).map(|(k, page)| format!("{k} {page}"));
        assert_eq!(k("/").as_deref(), Some("index.html true"));
        assert_eq!(k("/apps").as_deref(), Some("apps.html true"));
        assert_eq!(k("/apps/doom").as_deref(), Some("apps/doom.html true"));
        assert_eq!(k("/library").as_deref(), Some("library.html true"));
        assert_eq!(k("/assets/index-1a2b.js").as_deref(), Some("assets/index-1a2b.js false"));
        for bad in ["/../x", "/a/../b", "/a//b", "/apps/", "/a\\b", "/.hidden", "/a b", ""] { assert_eq!(k(bad), None, "{bad}"); }
    }
}
/// `Range: bytes=a-b` (one range) of a body of `size` bytes: (first, last), or Err when it is not satisfiable; None
/// when there is no range to honour (another unit, several ranges)
fn range(r: &str, size: u64) -> Option<Result<(u64, u64), ()>> {
    let spec = r.trim().strip_prefix("bytes=")?;
    if spec.contains(',') { return None; }
    let (a, b) = spec.split_once('-')?;
    let (a, b) = (a.trim(), b.trim());
    let r = if a.is_empty() {
        let n: u64 = b.parse().ok()?;
        if n == 0 || size == 0 { Err(()) } else { Ok((size.saturating_sub(n), size - 1)) }
    } else {
        let a: u64 = a.parse().ok()?;
        let b: u64 = if b.is_empty() { size.saturating_sub(1) } else { b.parse::<u64>().ok()?.min(size.saturating_sub(1)) };
        if a >= size || a > b { Err(()) } else { Ok((a, b)) }
    };
    Some(r)
}
fn gzip_bytes(data: &[u8]) -> Vec<u8> {
    let mut out = vec![0x1f, 0x8b, 8, 0, 0, 0, 0, 0, 0, 0xff];
    out.extend(miniz_oxide::deflate::compress_to_vec(data, 6));
    out.extend(crate::installers::crc32(data).to_le_bytes());
    out.extend((data.len() as u32).to_le_bytes());
    out
}
/// The status line and headers of an answer whose body follows (or not: HEAD)
fn respond_head(w: &mut TcpStream, status: u16, headers: &[(&str, String)], len: u64) -> std::io::Result<()> {
    let mut h = format!("HTTP/1.1 {status} {}\r\nContent-Length: {len}\r\n", reason(status));
    for (k, v) in ISOLATION { h.push_str(&format!("{k}: {v}\r\n")); }
    if !headers.iter().any(|(k, _)| k.eq_ignore_ascii_case("cache-control")) { h.push_str("Cache-Control: no-store\r\n"); }
    for (k, v) in headers { h.push_str(&format!("{k}: {v}\r\n")); }
    h.push_str("\r\n");
    w.write_all(h.as_bytes())?;
    w.flush()
}
