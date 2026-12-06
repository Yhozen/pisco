// The React Native environment a bundle built for Android expects, in JavaScript: the globals of a bridgeless app
// (timers, the scheduler, TurboModules, the Fabric UI manager), its mounting as a tree laid out by the host and drawn
// as a list of rectangles and texts, and touches as React Native's touch events.
// It runs before the bundle, in the bundle's runtime (Hermes, in the module: main.cpp), and asks it only
// for what JavaScript cannot do: `__pisco` = { log(level, text), now() ms, layout(tree, w, h), draw(ops), screen }.
(function (g) {
  'use strict';
  const host = g.__pisco;
  const screen = host.screen; // { width, height, scale } in dp and pixels per dp
  const log = (level, s) => host.log(level, String(s));

  // ---- microtasks, timers, frames, the scheduler ----
  const micro = [];
  function drainMicro() {
    for (let i = 0; i < micro.length; i++) { try { micro[i](); } catch (e) { report(e); } }
    micro.length = 0;
  }
  const timers = new Map(); let nextTimer = 1;
  function addTimer(fn, ms, args, every) {
    const id = nextTimer++;
    timers.set(id, { at: host.now() + Math.max(0, +ms || 0), fn, args, every: every ? Math.max(1, +ms || 0) : 0 });
    return id;
  }
  g.setTimeout = (fn, ms, ...args) => addTimer(fn, ms, args, false);
  g.setInterval = (fn, ms, ...args) => addTimer(fn, ms, args, true);
  g.clearTimeout = g.clearInterval = (id) => { timers.delete(id); };
  let frames = []; let nextFrame = 1;
  g.requestAnimationFrame = (fn) => { const id = nextFrame++; frames.push({ id, fn }); return id; };
  g.cancelAnimationFrame = (id) => { frames = frames.filter((f) => f.id !== id); };

  const Immediate = 1, UserBlocking = 2, Normal = 3, Low = 4, Idle = 5;
  const timeoutOf = { 1: -1, 2: 250, 3: 5000, 4: 10000, 5: 1073741823 };
  let tasks = []; let taskSeq = 0; let currentPriority = Normal;
  const scheduler = {
    unstable_ImmediatePriority: Immediate, unstable_UserBlockingPriority: UserBlocking, unstable_NormalPriority: Normal,
    unstable_LowPriority: Low, unstable_IdlePriority: Idle,
    unstable_now: () => host.now(),
    unstable_scheduleCallback(priority, callback) {
      const t = { callback, priority, expires: host.now() + timeoutOf[priority], seq: taskSeq++ };
      tasks.push(t); return t;
    },
    unstable_cancelCallback(t) { if (t) t.callback = null; },
    unstable_getCurrentPriorityLevel: () => currentPriority,
    unstable_shouldYield: () => false,
    unstable_requestPaint() {},
  };
  g.nativeRuntimeScheduler = scheduler;
  function runTasks() {
    let ran = 0;
    while (tasks.length) {
      tasks.sort((a, b) => a.expires - b.expires || a.seq - b.seq);
      const t = tasks.shift();
      if (!t.callback) continue;
      const prev = currentPriority; currentPriority = t.priority;
      try {
        const more = t.callback(host.now() >= t.expires);
        if (typeof more === 'function') { t.callback = more; tasks.push(t); }
      } catch (e) { report(e); }
      currentPriority = prev;
      drainMicro();
      if (++ran > 10000) { log(3, 'scheduler: more than 10000 tasks in one turn'); break; }
    }
  }

  // ---- errors and logs ----
  function report(e, fatal) {
    log(fatal ? 4 : 3, (e && e.stack) || (e && e.message) || String(e));
  }
  g.nativeLoggingHook = (msg, level) => log(level | 0, msg);
  g.nativePerformanceNow = () => host.now();
  g.RN$Bridgeless = true;
  g.RN$useAlwaysAvailableJSErrorHandling = true;
  g.RN$handleException = (e, isFatal) => { report(e, isFatal); return true; };
  const callable = new Map();
  g.RN$registerCallableModule = (name, factory) => { callable.set(name, factory); };
  g.__nativeComponentRegistry__hasComponent = (name) => components.has(name);

  // ---- TurboModules ----
  const window = { width: screen.width, height: screen.height, scale: screen.scale, fontScale: 1, densityDpi: Math.round(screen.scale * 160) };
  const noop = () => {};
  const emitter = { addListener: noop, removeListeners: noop };
  const modules = {
    PlatformConstants: {
      getConstants: () => ({
        isTesting: false, isDisableAnimations: false,
        reactNativeVersion: { major: 0, minor: 88, patch: 1, prerelease: null },
        Version: 35, Release: '15', Serial: 'unknown', Fingerprint: 'pisco', Model: 'PISCO', Manufacturer: 'PISCO',
        Brand: 'pisco', ServerHost: '', uiMode: 'normal',
      }),
      getAndroidID: () => '0000000000000000',
    },
    DeviceInfo: { getConstants: () => ({ Dimensions: { window, screen: window }, isIPhoneX_deprecated: false }) },
    SourceCode: { getConstants: () => ({ scriptURL: 'file:///index.android.bundle' }) },
    StatusBarManager: { getConstants: () => ({ HEIGHT: 0, DEFAULT_BACKGROUND_COLOR: 0 }), setColor: noop, setTranslucent: noop, setStyle: noop, setHidden: noop },
    AppState: { getConstants: () => ({ initialAppState: 'active' }), getCurrentAppState: (ok) => ok({ app_state: 'active' }), ...emitter },
    Appearance: { getColorScheme: () => 'light', setColorScheme: noop, ...emitter },
    I18nManager: { getConstants: () => ({ isRTL: false, doLeftAndRightSwapInRTL: true, localeIdentifier: 'en_US' }), allowRTL: noop, forceRTL: noop, swapLeftAndRightInRTL: noop },
    ExceptionsManager: {
      reportFatalException: (m, s) => log(4, m), reportSoftException: (m, s) => log(3, m),
      reportException: (d) => log(d && d.isFatal ? 4 : 3, d && d.message), updateExceptionMessage: noop, dismissRedbox: noop,
    },
    NativeMicrotasksCxx: { queueMicrotask: (cb) => { micro.push(cb); } },
    NativeIdleCallbacksCxx: {
      requestIdleCallback: (cb, opts) => addTimer(() => cb({ didTimeout: false, timeRemaining: () => 50 }), 1, [], false),
      cancelIdleCallback: (id) => { timers.delete(id); },
    },
    NativePerformanceCxx: { now: () => host.now(), markWithResult: () => host.now(), measure: noop, measureWithResult: () => [0, 0], getSimpleMemoryInfo: () => ({}), getReactNativeStartupTiming: () => ({}), getEntries: () => [], getEntriesByName: () => [], getEntriesByType: () => [], clearMarks: noop, clearMeasures: noop, getSupportedPerformanceEntryTypes: () => [] },
    Timing: { createTimer: noop, deleteTimer: noop, setSendIdleEvents: noop },
    DeviceEventManager: { invokeDefaultBackPressHandler: noop },
    AccessibilityInfo: { isReduceMotionEnabled: (ok) => ok(false), isTouchExplorationEnabled: (ok) => ok(false), isAccessibilityServiceEnabled: (ok) => ok(false), isHighTextContrastEnabled: (ok) => ok(false), isGrayscaleEnabled: (ok) => ok(false), isInvertColorsEnabled: (ok) => ok(false), setAccessibilityFocus: noop, announceForAccessibility: noop, getRecommendedTimeoutMillis: (t, ok) => ok(t) },
    // every flag at the bundle's own default: a method that answers nothing
    NativeReactNativeFeatureFlagsCxx: new Proxy({}, { get: (t, k) => (k === 'then' ? undefined : () => undefined) }),
    UIManager: { getConstants: () => ({}), getConstantsForViewManager: () => null, getDefaultEventTypes: () => [] },
    DevSettings: { reload: noop, onFastRefresh: noop, setHotLoadingEnabled: noop, setIsDebuggingRemotely: noop, setProfilingEnabled: noop, toggleElementInspector: noop, addMenuItem: noop, setIsShakeToShowDevMenuEnabled: noop, ...emitter },
    DevMenu: { show: noop, reload: noop, setProfilingEnabled: noop, setHotLoadingEnabled: noop },
    Vibration: { vibrate: noop, vibrateByPattern: noop, cancel: noop },
    ToastAndroid: { getConstants: () => ({ SHORT: 0, LONG: 1, TOP: 0, BOTTOM: 1, CENTER: 2 }), show: noop, showWithGravity: noop, showWithGravityAndOffset: noop },
    Clipboard: { getString: () => Promise.resolve(''), setString: noop },
    LinkingManager: { getInitialURL: () => Promise.resolve(null), canOpenURL: () => Promise.resolve(false), openURL: () => Promise.reject(new Error('no links')), openSettings: noop, sendIntent: noop, ...emitter },
    KeyboardObserver: emitter,
    // the DOM-like reads of the host tree (React Native's Element API): enough for its root and for measuring
    NativeDOMCxx: {
      linkRootNode: (rootTag, handle) => { const r = { tag: -rootTag, rootTag, handle, root: true }; rootNodes.set(rootTag, r); return r; },
      getParentNode: (n) => { const p = n && parentOf.get(n.tag); return p ? p.handle : null; },
      getChildNodes: (n) => ((n && n.root ? roots.get(n.rootTag) : n && latest.get(n.tag) && latest.get(n.tag).children) || []).map((c) => c.handle),
      isConnected: (n) => !!n && (n.root || parentOf.has(n.tag)), compareDocumentPosition: () => 0,
      getTextContent: (n) => { const x = n && latest.get(n.tag); return x ? textOf(x) : ''; },
      getTagName: (n) => 'RN:' + String((n && n.name) || 'View').replace(/^RCT/, ''), getElementById: () => null,
      getBoundingClientRect: (n) => { const l = layoutOf(n); return [l[4], l[5], l[2], l[3]]; },
      getOffset: (n) => { const l = layoutOf(n); return [null, l[0], l[1]]; },
      getScrollPosition: () => [0, 0], getScrollSize: (n) => { const l = layoutOf(n); return [l[2], l[3]]; },
      getInnerSize: (n) => { const l = layoutOf(n); return [l[2], l[3]]; }, getBorderWidth: () => [0, 0, 0, 0],
      measure: (n, cb) => fabric.measure(n, cb), measureInWindow: (n, cb) => fabric.measureInWindow(n, cb),
      measureLayout: (n, rel, fail, ok) => fabric.measureLayout(n, rel, fail, ok),
      hasPointerCapture: () => false, setPointerCapture: noop, releasePointerCapture: noop, setNativeProps: noop,
    },
    ImageLoader: { getConstants: () => ({}), getSize: () => Promise.reject(new Error('no images yet')), getSizeWithHeaders: () => Promise.reject(new Error('no images yet')), prefetchImage: () => Promise.resolve(false), prefetchImageWithMetadata: () => Promise.resolve(false), queryCache: () => Promise.resolve({}), abortRequest: noop },
    Networking: { sendRequest: (q, cb) => cb(0), abortRequest: noop, clearCookies: (cb) => cb(false), ...emitter },
    WebSocketModule: { connect: noop, send: noop, sendBinary: noop, ping: noop, close: noop, ...emitter },
    FileReaderModule: { readAsDataURL: () => Promise.reject(new Error('no blobs')), readAsText: () => Promise.reject(new Error('no blobs')) },
  };
  const missing = new Set();
  g.__turboModuleProxy = (name) => {
    if (Object.prototype.hasOwnProperty.call(modules, name)) return modules[name];
    if (!missing.has(name)) { missing.add(name); log(2, 'TurboModule not provided: ' + name); }
    return null;
  };
  g.nativeModuleProxy = new Proxy({}, { get: (t, name) => (typeof name === 'string' ? g.__turboModuleProxy(name) : undefined) });

  // ---- Expo's JSI globals (expo-modules-core), the few a bundle reads before any module is asked for ----
  class EventEmitter {
    constructor() { this._l = new Map(); }
    addListener(n, f) { const l = this._l.get(n) || []; l.push(f); this._l.set(n, l); return { remove: () => this.removeListener(n, f) }; }
    removeListener(n, f) { const l = this._l.get(n); if (l) this._l.set(n, l.filter((x) => x !== f)); }
    removeAllListeners(n) { this._l.delete(n); }
    emit(n, ...a) { for (const f of this._l.get(n) || []) f(...a); }
    listenerCount(n) { return (this._l.get(n) || []).length; }
    startObserving() {} stopObserving() {}
  }
  class NativeModule extends EventEmitter {}
  class SharedObject extends EventEmitter { release() {} }
  class SharedRef extends SharedObject {}
  // Expo's modules: constants from the app's config (an APK's assets/app.config, given by the host), the rest inert
  const config = host.appConfig || {};
  const expoModules = {
    ExponentConstants: {
      manifest: config, appOwnership: null, executionEnvironment: 'bare', experienceUrl: null, linkingUri: '', isHeadless: false,
      installationId: '00000000-0000-4000-8000-000000000000', sessionId: '00000000-0000-4000-8000-000000000001',
      statusBarHeight: 0, systemFonts: ['sans-serif'], platform: { android: {} }, deviceName: 'PISCO', systemVersion: '15',
      getWebViewUserAgentAsync: () => Promise.resolve(null),
    },
    ExpoAsset: { downloadAsync: (uri) => Promise.resolve(uri) },
    ExpoFetchModule: {},
  };
  g.expo = {
    modules: expoModules, EventEmitter, NativeModule, SharedObject, SharedRef,
    getViewConfig: () => null, reloadAppAsync: () => Promise.resolve(), isRunningOnQuest: false,
    uuidv4: () => '00000000-0000-4000-8000-000000000000',
  };

  // ---- Fabric: the UI manager ----
  // A node: { tag, name, props, children, handle, layout: [x, y, w, h] }. Clones share their children's objects.
  const components = new Set(['RCTView', 'RCTText', 'RCTRawText', 'RCTVirtualText', 'RCTScrollView', 'AndroidHorizontalScrollView', 'AndroidHorizontalScrollContentView', 'RCTImageView', 'AndroidTextInput', 'RCTSafeAreaView', 'RCTModalHostView', 'AndroidProgressBar', 'AndroidSwitch', 'RCTActivityIndicatorView']);
  function merge(props, payload) {
    if (!payload) return props;
    const out = Object.assign({}, props);
    for (const k in payload) { const v = payload[k]; if (v === null || v === undefined) delete out[k]; else out[k] = v; }
    return out;
  }
  const clone = (n, props, children) => ({ tag: n.tag, name: n.name, props: props || n.props, children: children || n.children.slice(), handle: n.handle, layout: null });
  let eventHandler = null; let eventPriority = 0;
  const roots = new Map(); // rootTag -> children
  const rootNodes = new Map(); // rootTag -> the root's node (NativeDOM.linkRootNode)
  const parentOf = new Map(); const latest = new Map(); // tag -> parent node, tag -> newest committed node
  let dirty = false;
  const fabric = {
    createNode: (tag, name, rootTag, props, handle) => ({ tag, name, props: props || {}, children: [], handle, layout: null }),
    cloneNode: (n) => clone(n),
    cloneNodeWithNewChildren: (n) => clone(n, null, []),
    cloneNodeWithNewProps: (n, p) => clone(n, merge(n.props, p)),
    cloneNodeWithNewChildrenAndProps: (n, p) => clone(n, merge(n.props, p), []),
    createChildSet: () => [],
    appendChild: (parent, child) => { parent.children.push(child); },
    appendChildToSet: (set, child) => { set.push(child); },
    completeRoot: (rootTag, set) => {
      roots.set(rootTag, set); dirty = true;
      // each node's parent and its newest clone, for the DOM reads (the responder walks up through them)
      parentOf.clear(); latest.clear();
      const root = rootNodes.get(rootTag) || { tag: -rootTag, rootTag, handle: null, root: true };
      (function walk(n, parent) { parentOf.set(n.tag, parent); latest.set(n.tag, n); for (const c of n.children) walk(c, n); })({ tag: root.tag, children: set, handle: root.handle }, null);
      parentOf.delete(root.tag);
      for (const c of set) parentOf.set(c.tag, root);
    },
    registerEventHandler: (f) => { eventHandler = f; },
    measure: (n, cb) => { const l = layoutOf(n); cb(l[0], l[1], l[2], l[3], l[4], l[5]); },
    measureInWindow: (n, cb) => { const l = layoutOf(n); cb(l[4], l[5], l[2], l[3]); },
    measureLayout: (n, rel, fail, ok) => { const a = layoutOf(n), b = layoutOf(rel); ok(a[4] - b[4], a[5] - b[5], a[2], a[3]); },
    getBoundingClientRect: (n) => { const l = layoutOf(n); return [l[4], l[5], l[2], l[3]]; },
    setIsJSResponder: noop, sendAccessibilityEvent: noop, dispatchCommand: noop, configureNextLayoutAnimation: noop,
    setNativeProps: noop, compareDocumentPosition: () => 0, findShadowNodeByTag_DEPRECATED: () => null,
    unstable_DefaultEventPriority: 0, unstable_DiscreteEventPriority: 1, unstable_ContinuousEventPriority: 2, unstable_IdleEventPriority: 3,
    unstable_getCurrentEventPriority: () => eventPriority,
  };
  g.nativeFabricUIManager = fabric;
  // where a node was put by the last layout (absolute: [x, y, w, h, pageX, pageY]), found by tag
  const placed = new Map();
  const layoutOf = (n) => placed.get(n.tag) || [0, 0, 0, 0, 0, 0];

  // ---- layout and drawing ----
  const FLEX = ['flex', 'flexGrow', 'flexShrink', 'flexBasis', 'flexDirection', 'flexWrap', 'justifyContent', 'alignItems',
    'alignSelf', 'alignContent', 'position', 'top', 'left', 'right', 'bottom', 'start', 'end', 'width', 'height', 'minWidth',
    'minHeight', 'maxWidth', 'maxHeight', 'margin', 'marginTop', 'marginLeft', 'marginRight', 'marginBottom', 'marginHorizontal',
    'marginVertical', 'marginStart', 'marginEnd', 'padding', 'paddingTop', 'paddingLeft', 'paddingRight', 'paddingBottom',
    'paddingHorizontal', 'paddingVertical', 'paddingStart', 'paddingEnd', 'borderWidth', 'borderTopWidth', 'borderLeftWidth',
    'borderRightWidth', 'borderBottomWidth', 'aspectRatio', 'display', 'overflow', 'gap', 'rowGap', 'columnGap'];
  const TEXT = ['fontSize', 'fontWeight', 'fontStyle', 'lineHeight', 'letterSpacing', 'textAlign', 'numberOfLines', 'color'];
  function textOf(n, base) {
    // a Text's runs: its raw texts and its nested texts' (one style for now: the Text's own, then its first run's)
    let s = '';
    for (const c of n.children) {
      if (c.name === 'RCTRawText') s += c.props.text == null ? '' : String(c.props.text);
      else if (c.name === 'RCTVirtualText') s += textOf(c, base);
    }
    return s;
  }
  function textStyle(p) {
    const t = {};
    for (const k of TEXT) if (p[k] !== undefined) t[k] = p[k];
    if (t.fontSize === undefined) t.fontSize = 14;
    if (t.color === undefined) t.color = 0xff000000 | 0;
    return t;
  }
  function toLayoutTree(n) {
    const p = n.props, style = {};
    for (const k of FLEX) if (p[k] !== undefined) style[k] = p[k];
    const t = { node: n, style, children: [], text: null };
    if (n.name === 'RCTText' || n.name === 'RCTParagraph') {
      t.text = Object.assign(textStyle(p), { string: textOf(n) });
    } else {
      for (const c of n.children) t.children.push(toLayoutTree(c));
    }
    return t;
  }
  function frame() {
    if (!dirty) return;
    dirty = false;
    const kids = roots.get(1) || [];
    const root = { node: null, style: { width: screen.width, height: screen.height }, children: kids.map(toLayoutTree), text: null };
    host.layout(root, screen.width, screen.height);
    placed.clear();
    const ops = [];
    ops.push(['clear', 0xffffffff | 0]);
    (function walk(t, ox, oy, alpha) {
      const l = t.l; const x = ox + l[0], y = oy + l[1];
      const n = t.node;
      let a = alpha;
      if (n) {
        placed.set(n.tag, [l[0], l[1], l[2], l[3], x, y]);
        const p = n.props;
        if (p.opacity !== undefined) a *= p.opacity;
        if (p.backgroundColor !== undefined && p.backgroundColor !== 0) ops.push(['rect', x, y, l[2], l[3], p.backgroundColor | 0, p.borderRadius || 0, a]);
        if (p.borderWidth > 0 && p.borderColor !== undefined) ops.push(['border', x, y, l[2], l[3], p.borderColor | 0, p.borderRadius || 0, p.borderWidth, a]);
        if (t.text && t.text.string) {
          const s = t.text, pad = t.pad || [0, 0, 0, 0];
          ops.push(['text', x + pad[0], y + pad[1], l[2] - pad[0] - pad[2], l[3] - pad[1] - pad[3], s.string, s.fontSize, String(s.fontWeight || '400'), s.color | 0, s.textAlign || 'auto', s.lineHeight || 0, a]);
        }
      }
      for (const c of t.children) walk(c, x, y, a);
    })(root, 0, 0, 1);
    host.draw(ops);
  }

  // ---- touches: the host's pointer, hit-tested on the last layout ----
  function hit(tree, x, y) {
    let found = null;
    (function walk(n, ox, oy) {
      const l = placed.get(n.tag);
      if (!l) return;
      const inside = x >= l[4] && y >= l[5] && x < l[4] + l[2] && y < l[5] + l[3];
      const pe = n.props.pointerEvents;
      if (pe === 'none') return;
      if (inside && pe !== 'box-none') found = n;
      if (pe === 'box-only') return;
      for (const c of n.children) walk(c, l[4], l[5]);
    })(tree, 0, 0);
    return found;
  }
  let down = null;
  function touch(kind, x, y) {
    if (!eventHandler) return;
    const kids = roots.get(1) || [];
    let target = down;
    if (kind === 'start') { target = null; for (const k of kids) target = hit(k, x, y) || target; down = target; }
    if (!target) return;
    const t = { identifier: 0, locationX: x - layoutOf(target)[4], locationY: y - layoutOf(target)[5], pageX: x, pageY: y, target: target.tag, timestamp: host.now(), force: 1 };
    const type = { start: 'topTouchStart', move: 'topTouchMove', end: 'topTouchEnd', cancel: 'topTouchCancel' }[kind];
    const ev = Object.assign({}, t, { changedTouches: [t], touches: kind === 'end' || kind === 'cancel' ? [] : [t] });
    eventPriority = kind === 'move' ? 2 : 1;
    try { eventHandler(target.handle, type, ev); } catch (e) { report(e); }
    eventPriority = 0;
    drainMicro();
    if (kind === 'end' || kind === 'cancel') down = null;
  }

  // ---- the host's entry points ----
  g.__piscoStart = (appKey) => {
    const reg = g.RN$AppRegistry;
    if (!reg) { log(4, 'the bundle registered no AppRegistry'); return; }
    reg.runApplication(appKey || 'main', { rootTag: 1, initialProps: {}, fabric: true });
    drainMicro();
  };
  // one turn of the loop: due timers, frame callbacks, scheduler tasks, then a frame if a root changed.
  // Returns the milliseconds until something is due (-1: nothing is).
  g.__piscoTurn = (input) => {
    if (input) for (const e of input) touch(e[0], e[1], e[2]);
    const now = host.now();
    for (const [id, t] of [...timers]) {
      if (t.at > now || !timers.has(id)) continue;
      if (t.every) t.at = now + t.every; else timers.delete(id);
      try { t.fn(...(t.args || [])); } catch (e) { report(e); }
      drainMicro();
    }
    runTasks();
    if (frames.length) { const f = frames; frames = []; for (const x of f) { try { x.fn(now); } catch (e) { report(e); } } drainMicro(); runTasks(); }
    frame();
    if (frames.length || tasks.length || micro.length) return 0;
    let next = -1;
    for (const t of timers.values()) { const d = Math.max(0, t.at - host.now()); if (next < 0 || d < next) next = d; }
    return next;
  };
})(globalThis);
