// SPDX-License-Identifier: GPL-2.0-or-later
//! The relay a page's machine makes its network through (docs/player.md#the-network; web/net-ws.mjs is the page's
//! side, tools/net-relay.mjs the same for tools/serve.mjs): TCP connections and lookups made from this computer for
//! a page of this server's own origin.
//!   GET /net/tcp?host=<a.b.c.d>&port=<n>  a WebSocket: "open" once connected, then the bytes read (binary), "end" when
//!                                         the other side has no more; the page's bytes written, its "end", "pause"
//!                                         and "resume"; a close closes the connection
//!   GET /net/lookup?name=<name>           the IPv4 addresses, as a JSON list (404: no such name)
use std::io::{BufReader, Read, Write};
use std::net::{Shutdown, SocketAddr, TcpStream, ToSocketAddrs};
use std::sync::{Arc, Condvar, Mutex};
use std::time::Duration;

/// A host's IPv4 addresses (this computer's resolver), or None: no such name
pub fn lookup(name: &str) -> Option<Vec<String>> {
    if name.is_empty() || name.len() > 253 { return None; }
    let v: Vec<String> = (name, 0).to_socket_addrs().ok()?.filter_map(|a| match a { SocketAddr::V4(a) => Some(a.ip().to_string()), _ => None }).collect();
    if v.is_empty() { None } else { Some(v) }
}

/// A WebSocket frame from this side: fin, its opcode, unmasked
fn frame(op: u8, data: &[u8]) -> Vec<u8> {
    let n = data.len();
    let mut f = vec![0x80 | op];
    if n < 126 { f.push(n as u8); } else if n < 65536 { f.push(126); f.extend_from_slice(&(n as u16).to_be_bytes()); } else { f.push(127); f.extend_from_slice(&(n as u64).to_be_bytes()); }
    f.extend_from_slice(data);
    f
}

type Page = Arc<Mutex<TcpStream>>;
fn send(p: &Page, op: u8, d: &[u8]) { let _ = p.lock().unwrap().write_all(&frame(op, d)); }
fn close(p: &Page, code: u16) { send(p, 8, &code.to_be_bytes()); let _ = p.lock().unwrap().shutdown(Shutdown::Both); }

/// The WebSocket at /net/tcp: the handshake answered, then the bytes both ways until either side closes. `key` is the
/// request's Sec-WebSocket-Key; host and port are checked by the caller
pub fn tcp(key: &str, host: &str, port: u16, r: &mut BufReader<TcpStream>, w: &TcpStream) -> std::io::Result<()> {
    let accept = base64(&sha1(format!("{key}258EAFA5-E914-47DA-95CA-C5AB0DC85B11").as_bytes()));
    let page = Arc::new(Mutex::new(w.try_clone()?));
    page.lock().unwrap().write_all(format!("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: {accept}\r\n\r\n").as_bytes())?;
    r.get_ref().set_read_timeout(None)?;   // (a connection may be idle for long)
    let addr: SocketAddr = match format!("{host}:{port}").parse() { Ok(a) => a, Err(_) => { close(&page, 1008); return Ok(()) } };
    let remote = match TcpStream::connect_timeout(&addr, Duration::from_secs(20)) { Ok(s) => s, Err(_) => { close(&page, 1011); return Ok(()) } };
    let _ = remote.set_nodelay(true);
    send(&page, 1, b"open");
    // the other side's bytes to the page (held while the page says "pause")
    let held = Arc::new((Mutex::new(false), Condvar::new()));
    let (p2, h2, mut from) = (page.clone(), held.clone(), remote.try_clone()?);
    let reader = std::thread::spawn(move || {
        let mut b = vec![0u8; 64 << 10];
        loop {
            { let (m, cv) = &*h2; let mut g = m.lock().unwrap(); while *g { g = cv.wait(g).unwrap(); } }
            match from.read(&mut b) {
                Ok(0) => { send(&p2, 1, b"end"); return; }
                Ok(n) => send(&p2, 2, &b[..n]),
                Err(_) => { close(&p2, 1011); return; }
            }
        }
    });
    // the page's frames (masked, as a client's are) to the other side
    let mut to = remote.try_clone()?;
    let mut parts: Vec<u8> = Vec::new(); let mut kind = 2u8;
    let end = loop {
        let mut h = [0u8; 2]; if r.read_exact(&mut h).is_err() { break 1000; }
        let (fin, op, masked) = (h[0] & 0x80 != 0, h[0] & 15, h[1] & 0x80 != 0);
        let mut n = (h[1] & 127) as u64;
        if n == 126 { let mut x = [0u8; 2]; if r.read_exact(&mut x).is_err() { break 1000; } n = u16::from_be_bytes(x) as u64; }
        else if n == 127 { let mut x = [0u8; 8]; if r.read_exact(&mut x).is_err() { break 1000; } n = u64::from_be_bytes(x); }
        if !masked || n > 16 << 20 { break 1002; }
        let mut mask = [0u8; 4]; if r.read_exact(&mut mask).is_err() { break 1000; }
        let mut d = vec![0u8; n as usize]; if r.read_exact(&mut d).is_err() { break 1000; }
        for (i, x) in d.iter_mut().enumerate() { *x ^= mask[i & 3]; }
        match op {
            8 => break 1000,
            9 => { send(&page, 10, &d); continue; }
            10 => continue,
            1 | 2 => kind = op,   // (a message's first frame says its kind; the rest continue it)
            _ => {}
        }
        parts.extend_from_slice(&d); if !fin { continue; }
        let all = std::mem::take(&mut parts);
        if kind == 2 { if to.write_all(&all).is_err() { break 1011; } continue; }
        let (m, cv) = &*held;
        match all.as_slice() {
            b"end" => { let _ = to.shutdown(Shutdown::Write); }
            b"pause" => *m.lock().unwrap() = true,
            b"resume" => { *m.lock().unwrap() = false; cv.notify_all(); }
            _ => {}
        }
    };
    let _ = remote.shutdown(Shutdown::Both);
    { let (m, cv) = &*held; *m.lock().unwrap() = false; cv.notify_all(); }
    let _ = reader.join();
    close(&page, end);
    Ok(())
}

/// SHA-1 (FIPS 180-4): only for the WebSocket handshake's accept key
fn sha1(data: &[u8]) -> [u8; 20] {
    let mut h: [u32; 5] = [0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0];
    let mut m = data.to_vec(); let bits = (data.len() as u64) * 8;
    m.push(0x80); while m.len() % 64 != 56 { m.push(0); } m.extend_from_slice(&bits.to_be_bytes());
    for c in m.chunks(64) {
        let mut w = [0u32; 80];
        for i in 0..16 { w[i] = u32::from_be_bytes([c[4 * i], c[4 * i + 1], c[4 * i + 2], c[4 * i + 3]]); }
        for i in 16..80 { w[i] = (w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16]).rotate_left(1); }
        let (mut a, mut b, mut cc, mut d, mut e) = (h[0], h[1], h[2], h[3], h[4]);
        for (i, wi) in w.iter().enumerate() {
            let (f, k) = match i { 0..=19 => ((b & cc) | (!b & d), 0x5A827999), 20..=39 => (b ^ cc ^ d, 0x6ED9EBA1), 40..=59 => ((b & cc) | (b & d) | (cc & d), 0x8F1BBCDC), _ => (b ^ cc ^ d, 0xCA62C1D6u32) };
            let t = a.rotate_left(5).wrapping_add(f).wrapping_add(e).wrapping_add(k).wrapping_add(*wi);
            e = d; d = cc; cc = b.rotate_left(30); b = a; a = t;
        }
        h[0] = h[0].wrapping_add(a); h[1] = h[1].wrapping_add(b); h[2] = h[2].wrapping_add(cc); h[3] = h[3].wrapping_add(d); h[4] = h[4].wrapping_add(e);
    }
    let mut out = [0u8; 20]; for i in 0..5 { out[4 * i..4 * i + 4].copy_from_slice(&h[i].to_be_bytes()); } out
}
fn base64(b: &[u8]) -> String {
    const A: &[u8; 64] = b"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    let mut s = String::new();
    for c in b.chunks(3) {
        let n = (c[0] as u32) << 16 | (*c.get(1).unwrap_or(&0) as u32) << 8 | *c.get(2).unwrap_or(&0) as u32;
        for i in 0..4 { s.push(if i <= c.len() { A[(n >> (18 - 6 * i) & 63) as usize] as char } else { '=' }); }
    }
    s
}

#[cfg(test)]
mod tests {
    #[test]
    fn accept_key() {   // RFC 6455's example
        assert_eq!(super::base64(&super::sha1(b"dGhlIHNhbXBsZSBub25jZQ==258EAFA5-E914-47DA-95CA-C5AB0DC85B11")), "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=");
    }
}
