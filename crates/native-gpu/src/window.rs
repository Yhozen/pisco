// SPDX-License-Identifier: GPL-2.0-or-later
//! The native host's window (SW_WINDOW, docs/native-host.md): a frame shown in it, the keyboard and the mouse out of it.
//!
//! winit's event loop runs on a thread of its own, so a frame that takes long holds back no key. On a Mac it cannot: AppKit
//! tells of a window on the process's first thread only, and that is Node's. There the loop is run a moment at a time,
//! between Node's own jobs (`window_look`). What happens is an event
//! like the GPU's (lib.rs, `take`): `{ what: "window", kind, ... }`, and web/gpu/window.mjs writes it into the app's
//! rings as the page does. The frame is a texture of the size it is shown at (the page's back end made it so): it is
//! drawn here in the middle of the window, black around it, the system's pointer over it when the app shows one.
use crate::{bad, now, Events, Host, Wait, EVENTS, OPENED};
use napi::bindgen_prelude::*;
use napi_derive::napi;
use serde_json::{json, Value};
use std::sync::{atomic::{AtomicU32, AtomicU64, Ordering}, mpsc, Arc, Mutex, OnceLock};
use winit::application::ApplicationHandler;
use winit::dpi::PhysicalSize;
use winit::event::{DeviceEvent, DeviceId, ElementState, MouseButton, MouseScrollDelta, WindowEvent};
use winit::event_loop::{ActiveEventLoop, EventLoop, EventLoopProxy};
use winit::keyboard::{KeyCode, ModifiersState, PhysicalKey};
use winit::window::{CursorGrabMode, Fullscreen, Window, WindowId};

fn say(kind: &str, more: Value) {
    let mut e = json!({ "what": "window", "kind": kind });
    if let (Some(e), Value::Object(m)) = (e.as_object_mut(), more) { e.extend(m); }
    if let Some(ev) = EVENTS.get() { ev.say(e); }
}
impl Events {
    // (a mouse may tell of itself 8000 times a second: what JavaScript has not taken yet is one motion)
    fn moved(&self, dx: i64, dy: i64) {
        if let Some(e) = self.list.lock().unwrap().last_mut().filter(|e| e["kind"] == "move") {
            e["dx"] = json!(e["dx"].as_i64().unwrap_or(0) + dx); e["dy"] = json!(e["dy"].as_i64().unwrap_or(0) + dy); return;
        }
        say("move", json!({ "dx": dx, "dy": dy }));
    }
}

// While winit's grab holds the pointer, an X server tells each raw motion twice, once for the grab and once for the root window
// it was asked of (seen on Xvfb: tests/gfx/window.sh): each is half of it
const TOLD: f64 = if cfg!(target_os = "linux") { 0.5 } else { 1.0 };

/// What JavaScript asks of the window's thread
enum Ask { Full(Option<bool>), Take(bool), Title(String) }
struct Shared { proxy: EventLoopProxy<Ask>, size: Arc<AtomicU64> }
static WINDOW: OnceLock<Shared> = OnceLock::new();
fn ask(a: Ask) { if let Some(w) = WINDOW.get() { let _ = w.proxy.send_event(a); } }

type Made = std::result::Result<(Arc<Window>, wgpu::Surface<'static>), String>;
struct App { instance: wgpu::Instance, title: String, start: Option<(u32, u32)>, tell: Option<mpsc::Sender<Made>>, size: Arc<AtomicU64>, window: Option<Arc<Window>>,
    focused: bool, taken: bool, rest: (f64, f64), wheel: f64, held: ModifiersState }
impl App {
    // The mouse is the app's: it moves nothing else, and its pointer is not seen. A window that is not in front has none
    fn take(&mut self, on: bool) {
        let Some(w) = &self.window else { return };
        if on == self.taken { return; }
        if on && w.set_cursor_grab(CursorGrabMode::Locked).or_else(|_| w.set_cursor_grab(CursorGrabMode::Confined)).is_err() { return; }
        if !on { let _ = w.set_cursor_grab(CursorGrabMode::None); }
        w.set_cursor_visible(!on); self.taken = on; self.rest = (0.0, 0.0); say("taken", json!({ "on": on }));
    }
    fn full(&mut self, on: Option<bool>) {
        let Some(w) = &self.window else { return };
        let on = on.unwrap_or(w.fullscreen().is_none());
        // (a key let go while a Mac moves the window to its own space is never told: all are let go first)
        if cfg!(target_os = "macos") { say("focus", json!({ "on": false })); }
        w.set_fullscreen(on.then_some(Fullscreen::Borderless(None)));
        if on && self.focused { self.take(true); }
    }
    // A Mac's own keys, which the app is not told: Command+Q closes, Control+Command+F is full screen or not (F11 is the system's)
    fn own(&mut self, k: KeyCode, down: bool) -> bool {
        if !cfg!(target_os = "macos") || !self.held.super_key() { return false; }
        match k {
            KeyCode::KeyQ => { if down { say("close", json!({})); } true }
            KeyCode::KeyF if self.held.control_key() => { if down { self.full(None); } true }
            _ => false,
        }
    }
}
impl ApplicationHandler<Ask> for App {
    fn resumed(&mut self, on: &ActiveEventLoop) {
        let Some(tell) = self.tell.take() else { return };
        let full = self.start.is_none(); let a = Window::default_attributes().with_title(&self.title);
        // (one that begins in full screen: three quarters of the screen, once F11 makes a window of it)
        let m = on.primary_monitor().or_else(|| on.available_monitors().next()).map(|m| m.size());
        let (w, h) = self.start.or(m.map(|m| (m.width * 3 / 4, m.height * 3 / 4))).unwrap_or((1280, 720));
        // (in full screen neither the Dock nor the menu bar comes over the game)
        #[cfg(target_os = "macos")] let a = winit::platform::macos::WindowAttributesExtMacOS::with_borderless_game(a, true);
        let a = a.with_inner_size(PhysicalSize::new(w, h)).with_fullscreen(full.then_some(Fullscreen::Borderless(None)));
        let made = on.create_window(a).map_err(|e| e.to_string()).and_then(|w| {
            let w = Arc::new(w); let s = self.instance.create_surface(w.clone()).map_err(|e| e.to_string())?; Ok((w, s))
        });
        if let Ok((w, _)) = &made {
            let s = w.inner_size(); self.size.store((s.width as u64) << 32 | s.height as u64, Ordering::Release);
            w.focus_window(); self.window = Some(w.clone());
        } else { on.exit(); }
        let _ = tell.send(made);
    }
    fn user_event(&mut self, _: &ActiveEventLoop, a: Ask) {
        match a { Ask::Full(on) => self.full(on), Ask::Take(on) => self.take(on && self.focused), Ask::Title(t) => if let Some(w) = &self.window { w.set_title(&t); } }
    }
    fn window_event(&mut self, _: &ActiveEventLoop, _: WindowId, e: WindowEvent) {
        match e {
            WindowEvent::Resized(s) => { self.size.store((s.width as u64) << 32 | s.height as u64, Ordering::Release); say("size", json!({ "width": s.width, "height": s.height })); }
            WindowEvent::CloseRequested => say("close", json!({})),
            // (in full screen the mouse is the app's at once; in a window with the first click into it)
            WindowEvent::Focused(on) => { self.focused = on; let full = self.window.as_ref().is_some_and(|w| w.fullscreen().is_some()); self.take(on && full); say("focus", json!({ "on": on })); }
            WindowEvent::KeyboardInput { event, is_synthetic: false, .. } => {
                let PhysicalKey::Code(k) = event.physical_key else { return }; let down = event.state == ElementState::Pressed;
                if k == KeyCode::F11 { if down && !event.repeat { self.full(None); } return; }   // (as in PISCO Play: launcher/shell)
                if event.repeat || self.own(k, down) { return; }
                // (winit's names are KeyboardEvent.code's, but for these)
                let code = match k { KeyCode::SuperLeft => "MetaLeft".into(), KeyCode::SuperRight => "MetaRight".into(), k => format!("{k:?}") };
                say("key", json!({ "code": code, "down": down }));
            }
            WindowEvent::ModifiersChanged(m) => self.held = m.state(),
            WindowEvent::MouseInput { state, button, .. } => {
                let down = state == ElementState::Pressed;
                if !self.taken { if down { self.take(true); } return; }
                // MouseEvent.button's numbers
                let b = match button { MouseButton::Left => 0, MouseButton::Middle => 1, MouseButton::Right => 2, MouseButton::Back => 3, MouseButton::Forward => 4, MouseButton::Other(_) => return };
                say("button", json!({ "button": b, "down": down }));
            }
            WindowEvent::MouseWheel { delta, .. } if self.taken => {
                self.wheel += match delta { MouseScrollDelta::LineDelta(_, y) => y as f64, MouseScrollDelta::PixelDelta(p) => p.y / 100.0 };
                let whole = self.wheel.trunc(); if whole != 0.0 { self.wheel -= whole; say("wheel", json!({ "notches": whole })); }
            }
            _ => {}
        }
    }
    fn device_event(&mut self, _: &ActiveEventLoop, _: DeviceId, e: DeviceEvent) {
        let DeviceEvent::MouseMotion { delta: (x, y) } = e else { return };
        if !self.taken || !self.focused { return; }
        self.rest.0 += x * TOLD; self.rest.1 += y * TOLD; let (dx, dy) = (self.rest.0.trunc(), self.rest.1.trunc());
        if dx != 0.0 || dy != 0.0 { self.rest.0 -= dx; self.rest.1 -= dy; if let Some(ev) = EVENTS.get() { ev.moved(dx as i64, dy as i64); } }
    }
}

/// The surface, and what draws a frame into it
pub struct Screen { surface: wgpu::Surface<'static>, adapter: wgpu::Adapter, _window: Arc<Window>, shown: Option<(u32, u32)>, draw: Option<Draw> }
struct Draw { pipeline: wgpu::RenderPipeline, layout: wgpu::BindGroupLayout, place: wgpu::Buffer, group: Option<(wgpu::Texture, wgpu::BindGroup)> }

/// The window's loop, begun: on a thread of its own
#[cfg(not(target_os = "macos"))]
fn begin(mut app: App) -> Result<EventLoopProxy<Ask>> {
    let (up, proxy) = mpsc::channel();
    std::thread::Builder::new().name("window".into()).spawn(move || {
        let mut b = EventLoop::<Ask>::with_user_event();
        #[cfg(windows)] winit::platform::windows::EventLoopBuilderExtWindows::with_any_thread(&mut b, true);
        #[cfg(target_os = "linux")] winit::platform::x11::EventLoopBuilderExtX11::with_any_thread(&mut b, true);
        match b.build() {
            Ok(l) => { let _ = up.send(Ok(l.create_proxy())); let _ = l.run_app(&mut app); }
            Err(e) => { let _ = up.send(Err(e.to_string())); }
        }
    }).map_err(|e| Error::from_reason(e.to_string()))?;
    proxy.recv().map_err(|_| Error::from_reason("the window's thread ended"))?.map_err(Error::from_reason)
}
/// And on this thread, a Mac's first: kept here, and looked after by `window_look`
#[cfg(target_os = "macos")]
fn begin(app: App) -> Result<EventLoopProxy<Ask>> {
    use winit::platform::macos::EventLoopBuilderExtMacOS;
    if pthread_main_np() != 1 { return bad("a window on a Mac is opened from the process's first thread"); }
    // (no menu: its Quit ends the process before the app has heard of it. Command+Q is in `own`)
    let l = EventLoop::<Ask>::with_user_event().with_default_menu(false).build().map_err(|e| Error::from_reason(e.to_string()))?;
    let proxy = l.create_proxy(); LOOP.with(|x| *x.borrow_mut() = Some((l, app)));
    // (while the game runs its screen does not go dark, and the system does not slow it down to save power)
    use objc2_foundation::{NSActivityOptions as Is, NSProcessInfo, NSString};
    let told = NSProcessInfo::processInfo().beginActivityWithOptions_reason(Is::UserInitiated | Is::LatencyCritical | Is::IdleDisplaySleepDisabled, &NSString::from_str("a game is played"));
    std::mem::forget(told);   // (until the process ends)
    window_look(); Ok(proxy)   // (the first look starts the loop, which makes the window)
}
#[cfg(target_os = "macos")]
unsafe extern "C" { safe fn pthread_main_np() -> i32; }
#[cfg(target_os = "macos")]
thread_local! { static LOOP: std::cell::RefCell<Option<(EventLoop<Ask>, App)>> = const { std::cell::RefCell::new(None) }; }
/// On a Mac: what has happened to the window since the last look, told. JavaScript looks every few milliseconds. (While a
/// person drags the window's edge, AppKit does not come back from it until the button is let go.) Elsewhere: nothing
#[napi]
pub fn window_look() {
    #[cfg(target_os = "macos")]
    LOOP.with(|x| if let Ok(mut x) = x.try_borrow_mut() { if let Some((l, app)) = x.as_mut() { winit::platform::pump_events::EventLoopExtPumpEvents::pump_app_events(l, Some(std::time::Duration::ZERO), app); } });
}

/// A window: `{ title, width, height }`, or full screen when it has no size. After `open`. Returns
/// `{ width, height, screen: [w, h], hz }`: its picture's size, its screen's, and the times a second that shows one.
#[napi]
pub fn window_open(options: String) -> Result<String> {
    let o: Value = serde_json::from_str(&options).map_err(|e| Error::from_reason(e.to_string()))?;
    if WINDOW.get().is_some() { return bad("there is a window already"); }
    let Some((instance, adapter)) = OPENED.with(|a| a.borrow().as_ref().map(|a| (a.instance.clone(), a.adapter.clone()))) else { return bad("no adapter") };
    let size = Arc::new(AtomicU64::new(0)); let (tell, made) = mpsc::channel();
    let n = |k: &str| o[k].as_u64().filter(|n| *n > 0).map(|n| n as u32);
    let app = App { instance, title: o["title"].as_str().unwrap_or("PISCO").into(), start: n("width").zip(n("height")), tell: Some(tell), size: size.clone(), window: None, focused: false, taken: false, rest: (0.0, 0.0), wheel: 0.0, held: ModifiersState::empty() };
    let proxy = begin(app)?;
    let (window, surface) = made.recv().map_err(|_| Error::from_reason("the window's loop ended"))?.map_err(Error::from_reason)?;
    let _ = WINDOW.set(Shared { proxy, size });
    let s = window.inner_size(); let m = window.current_monitor().or_else(|| window.primary_monitor());
    let screen = m.as_ref().map(|m| m.size()).unwrap_or(s); let hz = m.and_then(|m| m.refresh_rate_millihertz()).map_or(60, |h| (h + 500) / 1000);
    *SCREEN.lock().unwrap() = Some(Screen { surface, adapter, _window: window, shown: None, draw: None });
    Ok(json!({ "width": s.width, "height": s.height, "screen": [screen.width, screen.height], "hz": hz }).to_string())
}
static SCREEN: Mutex<Option<Screen>> = Mutex::new(None);
static SHOWN: AtomicU32 = AtomicU32::new(0);
/// When frames were shown, in ms from the first call of `window_times`, for a debug run (web/gpu/debug-run.mjs). None: nobody asked
static TIMES: Mutex<Option<(std::time::Instant, Vec<f64>)>> = Mutex::new(None);

/// `full`: full screen or not (null: the other one); `take`: the mouse is the app's or free; `title`
#[napi]
pub fn window_ask(what: String, value: Value) -> Result<()> {
    match what.as_str() {
        "full" => ask(Ask::Full(value.as_bool())), "take" => ask(Ask::Take(value.as_bool().unwrap_or(false))), "title" => ask(Ask::Title(value.as_str().unwrap_or("").into())),
        _ => return bad(format!("a window has no {what}")),
    }
    Ok(())
}

const DRAW: &str = r#"
struct Place { size: vec2f, pointer: vec2f, scale: f32, shown: f32, at: vec2f }
@group(0) @binding(0) var<uniform> place: Place;
@group(0) @binding(1) var frame: texture_2d<f32>;
@vertex fn vs(@builtin(vertex_index) i: u32) -> @builtin(position) vec4f { return vec4f(f32(i32(i & 1u) * 4 - 1), f32(i32(i >> 1u) * 4 - 1), 0.0, 1.0); }
// the arrow web/browser/main.js draws, in its own pixels: how far a point is from its edge, less than 0 inside
const ARROW = array<vec2f, 7>(vec2f(1.0, 1.0), vec2f(1.0, 23.0), vec2f(6.0, 18.0), vec2f(10.0, 27.0), vec2f(14.0, 25.0), vec2f(10.0, 17.0), vec2f(17.0, 17.0));
fn arrow(p: vec2f) -> f32 {
  var v = ARROW; var d = 1e9; var s = 1.0;
  for (var i = 0; i < 7; i++) {
    let a = v[i]; let b = v[(i + 6) % 7]; let e = b - a; let w = p - a;
    let q = w - e * clamp(dot(w, e) / dot(e, e), 0.0, 1.0); d = min(d, dot(q, q));
    let c = vec3<bool>((p.y >= a.y), (p.y < b.y), (e.x * w.y > e.y * w.x));
    if (all(c) || !any(c)) { s = -s; }
  }
  return s * sqrt(d);
}
@fragment fn fs(@builtin(position) at: vec4f) -> @location(0) vec4f {
  let p = at.xy - place.at; var c = vec3f(0.0);
  if (all(p >= vec2f(0.0)) && all(p < place.size)) { c = textureLoad(frame, vec2i(p), 0).rgb; }
  if (place.shown > 0.0) {
    let d = arrow((p - place.pointer) / place.scale) * place.scale; let line = 0.75 * place.scale;
    c = mix(c, mix(vec3f(1.0), vec3f(0.0), clamp(d + line + 0.5, 0.0, 1.0)), clamp(line + 0.5 - d, 0.0, 1.0));
  }
  return vec4f(c, 1.0);
}"#;

impl Screen {
    /// `texture` in the middle of the window; `pointer`: where in it (0 to 1 each way), when there is one, and its size
    fn show(&mut self, h: &Host, texture: &wgpu::Texture, pointer: Option<(f32, f32, f32)>) -> Result<bool> {
        let size = WINDOW.get().map_or(0, |w| w.size.load(Ordering::Acquire)); let (w, ht) = ((size >> 32) as u32, size as u32);
        if w == 0 || ht == 0 { return Ok(false); }   // (minimised)
        let mut fresh = false;
        let t = loop {
            if self.shown != Some((w, ht)) {
                let caps = self.surface.get_capabilities(&self.adapter); let Some(mut c) = self.surface.get_default_config(&self.adapter, w, ht) else { return bad("this GPU shows nothing in this window") };
                // the frame's bytes are the display's (sRGB encoded already), so no format that encodes them again
                c.format = [wgpu::TextureFormat::Bgra8Unorm, wgpu::TextureFormat::Rgba8Unorm].into_iter().find(|f| caps.formats.contains(f)).unwrap_or(c.format);
                // the newest frame at each refresh, none torn, and no wait here: the app keeps its own time (rt/clock.c). In a
                // window of a Windows desktop none tears however it is shown, and with Mailbox NVIDIA's Vulkan driver had no image
                // free for 280 ms after every 12 frames or so (an RTX 5080 beside an Intel GPU; none of that in full screen).
                // Metal has no Mailbox, and what it shows at once may tear. A Mac shows each frame in turn: in vkQuake 95 % of them
                // then came within 17 ms of the last at 60 Hz, 22 ms before. An app faster than its screen waits there
                let [a, b] = if cfg!(target_os = "macos") { [wgpu::PresentMode::Fifo; 2] } else if cfg!(windows) && self._window.fullscreen().is_none() { [wgpu::PresentMode::Immediate, wgpu::PresentMode::Mailbox] } else { [wgpu::PresentMode::Mailbox, wgpu::PresentMode::Immediate] };
                c.present_mode = [a, b].into_iter().find(|m| caps.present_modes.contains(m)).unwrap_or(wgpu::PresentMode::Fifo);
                if self.draw.is_none() { say("shows", json!({ "format": format!("{:?}", c.format), "mode": format!("{:?}", c.present_mode) })); self.draw = Some(Draw::new(&h.device, c.format)); }
                self.surface.configure(&h.device, &c); self.shown = Some((w, ht));
            }
            match self.surface.get_current_texture() {
                wgpu::CurrentSurfaceTexture::Success(t) => break t,
                wgpu::CurrentSurfaceTexture::Suboptimal(t) => { self.shown = None; break t; }   // (made again for the next frame)
                wgpu::CurrentSurfaceTexture::Outdated | wgpu::CurrentSurfaceTexture::Lost if !fresh => { fresh = true; self.shown = None; }
                _ => return Ok(false),
            }
        };
        let d = self.draw.as_mut().unwrap(); let (tw, th) = (texture.width(), texture.height());
        let at = [((w as i64 - tw as i64) / 2) as f32, ((ht as i64 - th as i64) / 2) as f32];
        let (px, py, scale) = pointer.unwrap_or((0.0, 0.0, 1.0));
        let place = [tw as f32, th as f32, px * tw as f32, py * th as f32, scale, if pointer.is_some() { 1.0 } else { 0.0 }, at[0], at[1]];
        h.queue.write_buffer(&d.place, 0, &place.iter().flat_map(|f| f.to_le_bytes()).collect::<Vec<_>>());
        if d.group.as_ref().is_none_or(|(t, _)| t != texture) {
            let v = texture.create_view(&Default::default());
            d.group = Some((texture.clone(), h.device.create_bind_group(&wgpu::BindGroupDescriptor { label: Some("window"), layout: &d.layout, entries: &[
                wgpu::BindGroupEntry { binding: 0, resource: d.place.as_entire_binding() }, wgpu::BindGroupEntry { binding: 1, resource: wgpu::BindingResource::TextureView(&v) }] })));
        }
        let to = t.texture.create_view(&Default::default()); let mut e = h.device.create_command_encoder(&Default::default());
        {
            let mut p = e.begin_render_pass(&wgpu::RenderPassDescriptor { label: Some("window"), color_attachments: &[Some(wgpu::RenderPassColorAttachment { view: &to, depth_slice: None, resolve_target: None,
                ops: wgpu::Operations { load: wgpu::LoadOp::Clear(wgpu::Color::BLACK), store: wgpu::StoreOp::Store } })], ..Default::default() });
            p.set_pipeline(&d.pipeline); p.set_bind_group(0, &d.group.as_ref().unwrap().1, &[]); p.draw(0..3, 0..1);
        }
        // (waited for as every other submission is: an answer asked for after it, `done`, comes with it. After the last frame of a
        // run nothing else is sent that would bring it, and the process stayed for ever)
        let sent = h.queue.submit([e.finish()]); h.queue.present(t); let _ = h.waits.send(sent.map_or(Wait::Look, Wait::For));
        Ok(true)
    }
}
impl Draw {
    fn new(d: &wgpu::Device, format: wgpu::TextureFormat) -> Draw {
        let module = d.create_shader_module(wgpu::ShaderModuleDescriptor { label: Some("window"), source: wgpu::ShaderSource::Wgsl(DRAW.into()) });
        let pipeline = d.create_render_pipeline(&wgpu::RenderPipelineDescriptor { label: Some("window"), layout: None,
            vertex: wgpu::VertexState { module: &module, entry_point: Some("vs"), compilation_options: Default::default(), buffers: &[] },
            fragment: Some(wgpu::FragmentState { module: &module, entry_point: Some("fs"), compilation_options: Default::default(), targets: &[Some(format.into())] }),
            primitive: Default::default(), depth_stencil: None, multisample: Default::default(), multiview_mask: None, cache: None });
        let place = d.create_buffer(&wgpu::BufferDescriptor { label: Some("window"), size: 32, usage: wgpu::BufferUsages::UNIFORM | wgpu::BufferUsages::COPY_DST, mapped_at_creation: false });
        Draw { layout: pipeline.get_bind_group_layout(0), pipeline, place, group: None }
    }
}

/// A frame in the window: its texture, and the pointer (x, y of 0 to 1 in the frame, its size; none when the size is
/// 0). A window that shows nothing now (it is minimised) takes none
#[napi]
pub fn window_show(texture: u32, x: f64, y: f64, scale: f64) -> Result<()> {
    now(move |h| {
        let mut s = SCREEN.lock().unwrap(); let Some(s) = s.as_mut() else { return bad("no window") };
        if s.show(h, h.texture(texture)?, (scale > 0.0).then_some((x as f32, y as f32, scale as f32)))? { SHOWN.fetch_add(1, Ordering::Relaxed); if let Some((from, l)) = TIMES.lock().unwrap().as_mut() { l.push(from.elapsed().as_secs_f64() * 1e3); } } Ok(())
    })
}
/// When each frame since the last call was shown, in ms from the first call, which begins it
#[napi]
pub fn window_times() -> Float64Array {
    let mut t = TIMES.lock().unwrap(); let l = match t.as_mut() { Some((_, l)) => std::mem::take(l), None => { *t = Some((std::time::Instant::now(), vec![])); vec![] } }; l.into()
}
/// The frames shown so far
#[napi]
pub fn window_shown() -> u32 { SHOWN.load(Ordering::Relaxed) }
