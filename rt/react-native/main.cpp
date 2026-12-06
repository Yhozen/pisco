// SPDX-License-Identifier: GPL-2.0-or-later
// A React Native app as its Android build ships it (docs/react-native.md): its JavaScript, compiled by Hermes into
// bytecode (an APK's assets/index.android.bundle), run by Hermes itself, built for WebAssembly from the same release
// the app was compiled with. What React Native's native half would give the bundle is env.js, our JavaScript, run
// first; it asks this file for what JavaScript cannot do, through one object, `__pisco`:
//   screen, appConfig   the window (dp, pixels per dp) and the app's config (app.config beside the bundle, as in an
//                       APK's assets/)
//   log(level, text)    a line for the host's log
//   now()               the app's clock in milliseconds
//   layout(tree, w, h)  Yoga's flexbox on a tree of { style, text, children }: each gets l = [x, y, w, h] and pad
//   draw(ops)           a frame: a list of [kind, ...] (clear, rect, border, text), drawn and presented
// Then the loop: touches in, timers and React's work, a frame when the tree changed, and a wait until something is due.
#include <hermes/hermes.h>
#include <jsi/jsi.h>
#include <yoga/Yoga.h>
#include <memory>
#include <string>
#include <vector>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "react-native/rn.h"

using namespace facebook;

extern "C" const unsigned char rn_env_hbc[];   // env.js as Hermes bytecode (env_hbc.c, made by the base's build)
extern "C" const unsigned rn_env_hbc_size;

namespace {

struct Bytes : jsi::Buffer {
  std::vector<uint8_t> b;
  size_t size() const override { return b.size(); }
  const uint8_t *data() const override { return b.data(); }
};
std::shared_ptr<Bytes> read_file(const char *path) {
  int64_t n = rn_file_size(path);
  if (n < 0) return nullptr;
  auto r = std::make_shared<Bytes>();
  r->b.resize((size_t)n);
  if (n && !rn_file_read(path, r->b.data(), (uint64_t)n)) return nullptr;
  return r;
}

// ---- layout: Yoga ----
struct TextInfo { std::string s; float size, line_height; int bold; };
YGConfigRef ygc;
std::vector<std::unique_ptr<TextInfo>> texts;

YGSize measure_text(YGNodeConstRef node, float width, YGMeasureMode wm, float, YGMeasureMode) {
  auto *t = (TextInfo *)YGNodeGetContext(node);
  float w, h;
  rn_text_measure(t->s.data(), (uint32_t)t->s.size(), t->size, t->bold, wm == YGMeasureModeUndefined ? -1.f : width,
                  t->line_height, &w, &h);
  if (wm == YGMeasureModeExactly) w = width;
  else if (wm == YGMeasureModeAtMost && w > width) w = width;
  return { w, h };
}

YGEdge edge_of(const std::string &s) {
  if (s == "Top") return YGEdgeTop; if (s == "Bottom") return YGEdgeBottom; if (s == "Left") return YGEdgeLeft;
  if (s == "Right") return YGEdgeRight; if (s == "Start") return YGEdgeStart; if (s == "End") return YGEdgeEnd;
  if (s == "Horizontal") return YGEdgeHorizontal; if (s == "Vertical") return YGEdgeVertical; return YGEdgeAll;
}
YGAlign align_of(const std::string &s) {
  if (s == "flex-start" || s == "start") return YGAlignFlexStart; if (s == "center") return YGAlignCenter;
  if (s == "flex-end" || s == "end") return YGAlignFlexEnd; if (s == "stretch") return YGAlignStretch;
  if (s == "baseline") return YGAlignBaseline; if (s == "space-between") return YGAlignSpaceBetween;
  if (s == "space-around") return YGAlignSpaceAround; if (s == "space-evenly") return YGAlignSpaceEvenly; return YGAlignAuto;
}
YGJustify justify_of(const std::string &s) {
  if (s == "center") return YGJustifyCenter; if (s == "flex-end" || s == "end") return YGJustifyFlexEnd;
  if (s == "space-between") return YGJustifySpaceBetween; if (s == "space-around") return YGJustifySpaceAround;
  if (s == "space-evenly") return YGJustifySpaceEvenly; return YGJustifyFlexStart;
}

// a length: a number (dp), "auto", or "N%"
enum Kind { Num, Pct, Auto, None };
Kind length(jsi::Runtime &rt, const jsi::Value &v, float &out) {
  if (v.isNumber()) { out = (float)v.getNumber(); return Num; }
  if (v.isString()) {
    std::string s = v.getString(rt).utf8(rt);
    if (s == "auto") return Auto;
    if (!s.empty() && s.back() == '%') { out = strtof(s.c_str(), nullptr); return Pct; }
    out = strtof(s.c_str(), nullptr); return Num;
  }
  return None;
}

void style(jsi::Runtime &rt, YGNodeRef n, const std::string &k, const jsi::Value &v) {
  float f = 0; Kind kind;
  auto str = [&]() { return v.isString() ? v.getString(rt).utf8(rt) : std::string(); };
  if (k == "flexDirection") { auto s = str(); YGNodeStyleSetFlexDirection(n, s == "row" ? YGFlexDirectionRow : s == "row-reverse" ? YGFlexDirectionRowReverse : s == "column-reverse" ? YGFlexDirectionColumnReverse : YGFlexDirectionColumn); }
  else if (k == "justifyContent") YGNodeStyleSetJustifyContent(n, justify_of(str()));
  else if (k == "alignItems") YGNodeStyleSetAlignItems(n, align_of(str()));
  else if (k == "alignSelf") YGNodeStyleSetAlignSelf(n, align_of(str()));
  else if (k == "alignContent") YGNodeStyleSetAlignContent(n, align_of(str()));
  else if (k == "flexWrap") { auto s = str(); YGNodeStyleSetFlexWrap(n, s == "wrap" ? YGWrapWrap : s == "wrap-reverse" ? YGWrapWrapReverse : YGWrapNoWrap); }
  else if (k == "position") YGNodeStyleSetPositionType(n, str() == "absolute" ? YGPositionTypeAbsolute : str() == "static" ? YGPositionTypeStatic : YGPositionTypeRelative);
  else if (k == "display") YGNodeStyleSetDisplay(n, str() == "none" ? YGDisplayNone : YGDisplayFlex);
  else if (k == "overflow") YGNodeStyleSetOverflow(n, str() == "hidden" ? YGOverflowHidden : str() == "scroll" ? YGOverflowScroll : YGOverflowVisible);
  else if (k == "flex" && v.isNumber()) YGNodeStyleSetFlex(n, (float)v.getNumber());
  else if (k == "flexGrow" && v.isNumber()) YGNodeStyleSetFlexGrow(n, (float)v.getNumber());
  else if (k == "flexShrink" && v.isNumber()) YGNodeStyleSetFlexShrink(n, (float)v.getNumber());
  else if (k == "aspectRatio" && v.isNumber()) YGNodeStyleSetAspectRatio(n, (float)v.getNumber());
  else if (k == "flexBasis") { kind = length(rt, v, f); if (kind == Num) YGNodeStyleSetFlexBasis(n, f); else if (kind == Pct) YGNodeStyleSetFlexBasisPercent(n, f); else if (kind == Auto) YGNodeStyleSetFlexBasisAuto(n); }
  else if (k == "width" || k == "height") {
    bool w = k == "width"; kind = length(rt, v, f);
    if (kind == Num) (w ? YGNodeStyleSetWidth : YGNodeStyleSetHeight)(n, f);
    else if (kind == Pct) (w ? YGNodeStyleSetWidthPercent : YGNodeStyleSetHeightPercent)(n, f);
    else if (kind == Auto) (w ? YGNodeStyleSetWidthAuto : YGNodeStyleSetHeightAuto)(n);
  } else if (k == "minWidth" || k == "minHeight" || k == "maxWidth" || k == "maxHeight") {
    kind = length(rt, v, f);
    if (kind == Num) (k == "minWidth" ? YGNodeStyleSetMinWidth : k == "minHeight" ? YGNodeStyleSetMinHeight : k == "maxWidth" ? YGNodeStyleSetMaxWidth : YGNodeStyleSetMaxHeight)(n, f);
    else if (kind == Pct) (k == "minWidth" ? YGNodeStyleSetMinWidthPercent : k == "minHeight" ? YGNodeStyleSetMinHeightPercent : k == "maxWidth" ? YGNodeStyleSetMaxWidthPercent : YGNodeStyleSetMaxHeightPercent)(n, f);
  } else if (k.rfind("margin", 0) == 0) {
    YGEdge e = edge_of(k.substr(6)); kind = length(rt, v, f);
    if (kind == Num) YGNodeStyleSetMargin(n, e, f); else if (kind == Pct) YGNodeStyleSetMarginPercent(n, e, f); else if (kind == Auto) YGNodeStyleSetMarginAuto(n, e);
  } else if (k.rfind("padding", 0) == 0) {
    YGEdge e = edge_of(k.substr(7)); kind = length(rt, v, f);
    if (kind == Num) YGNodeStyleSetPadding(n, e, f); else if (kind == Pct) YGNodeStyleSetPaddingPercent(n, e, f);
  } else if (k.rfind("border", 0) == 0 && k.size() >= 11 && k.compare(k.size() - 5, 5, "Width") == 0 && v.isNumber()) {
    YGNodeStyleSetBorder(n, edge_of(k.substr(6, k.size() - 11)), (float)v.getNumber());
  } else if (k == "top" || k == "left" || k == "right" || k == "bottom" || k == "start" || k == "end") {
    std::string e = k; e[0] = (char)(e[0] - 32); kind = length(rt, v, f);
    if (kind == Num) YGNodeStyleSetPosition(n, edge_of(e), f); else if (kind == Pct) YGNodeStyleSetPositionPercent(n, edge_of(e), f);
  } else if ((k == "gap" || k == "rowGap" || k == "columnGap") && v.isNumber()) {
    YGNodeStyleSetGap(n, k == "rowGap" ? YGGutterRow : k == "columnGap" ? YGGutterColumn : YGGutterAll, (float)v.getNumber());
  }
}

YGNodeRef build(jsi::Runtime &rt, const jsi::Object &t) {
  YGNodeRef n = YGNodeNewWithConfig(ygc);
  jsi::Object st = t.getPropertyAsObject(rt, "style");
  jsi::Array names = st.getPropertyNames(rt);
  for (size_t i = 0, c = names.size(rt); i < c; i++) {
    std::string k = names.getValueAtIndex(rt, i).getString(rt).utf8(rt);
    style(rt, n, k, st.getProperty(rt, k.c_str()));
  }
  jsi::Value text = t.getProperty(rt, "text");
  if (text.isObject()) {
    jsi::Object tx = text.getObject(rt);
    auto info = std::make_unique<TextInfo>();
    info->s = tx.getProperty(rt, "string").getString(rt).utf8(rt);
    info->size = (float)tx.getProperty(rt, "fontSize").asNumber();
    jsi::Value lh = tx.getProperty(rt, "lineHeight"); info->line_height = lh.isNumber() ? (float)lh.getNumber() : 0.f;
    jsi::Value fw = tx.getProperty(rt, "fontWeight");
    std::string w = fw.isString() ? fw.getString(rt).utf8(rt) : fw.isNumber() ? std::to_string((int)fw.getNumber()) : "400";
    info->bold = w == "bold" || (w.size() == 3 && w >= "600");
    YGNodeSetContext(n, info.get());
    YGNodeSetMeasureFunc(n, measure_text);
    texts.push_back(std::move(info));
  } else {
    jsi::Array kids = t.getPropertyAsObject(rt, "children").getArray(rt);
    for (size_t i = 0, c = kids.size(rt); i < c; i++) YGNodeInsertChild(n, build(rt, kids.getValueAtIndex(rt, i).getObject(rt)), i);
  }
  return n;
}
void read_back(jsi::Runtime &rt, jsi::Object &t, YGNodeRef n) {
  t.setProperty(rt, "l", jsi::Array::createWithElements(rt, YGNodeLayoutGetLeft(n), YGNodeLayoutGetTop(n), YGNodeLayoutGetWidth(n), YGNodeLayoutGetHeight(n)));
  t.setProperty(rt, "pad", jsi::Array::createWithElements(rt,
    YGNodeLayoutGetPadding(n, YGEdgeLeft) + YGNodeLayoutGetBorder(n, YGEdgeLeft), YGNodeLayoutGetPadding(n, YGEdgeTop) + YGNodeLayoutGetBorder(n, YGEdgeTop),
    YGNodeLayoutGetPadding(n, YGEdgeRight) + YGNodeLayoutGetBorder(n, YGEdgeRight), YGNodeLayoutGetPadding(n, YGEdgeBottom) + YGNodeLayoutGetBorder(n, YGEdgeBottom)));
  if (YGNodeHasMeasureFunc(n)) return;
  jsi::Array kids = t.getPropertyAsObject(rt, "children").getArray(rt);
  for (size_t i = 0, c = kids.size(rt); i < c; i++) { jsi::Object k = kids.getValueAtIndex(rt, i).getObject(rt); read_back(rt, k, YGNodeGetChild(n, i)); }
}

// ---- drawing ----
double t_start, t_touch = -1;   // when main began; when the touches the next frame answers were read
unsigned frames_drawn; bool trace;
uint32_t colour(const jsi::Value &v) { return v.isNumber() ? (uint32_t)(int64_t)v.getNumber() : 0; }
void draw(jsi::Runtime &rt, const jsi::Array &ops) {
  float d[12];
  for (size_t i = 0, c = ops.size(rt); i < c; i++) {
    jsi::Array op = ops.getValueAtIndex(rt, i).getObject(rt).getArray(rt);
    std::string kind = op.getValueAtIndex(rt, 0).getString(rt).utf8(rt);
    size_t m = op.size(rt);
    auto num = [&](size_t k) { jsi::Value v = op.getValueAtIndex(rt, k); return v.isNumber() ? (float)v.getNumber() : 0.f; };
    if (kind == "clear") rn_frame_begin(colour(op.getValueAtIndex(rt, 1)));
    else if (kind == "rect" && m >= 8) {
      for (int k = 1; k < 5; k++) d[k] = num(k);
      rn_rect(d[1], d[2], d[3], d[4], colour(op.getValueAtIndex(rt, 5)), num(6), num(7));
    } else if (kind == "border" && m >= 9) {
      for (int k = 1; k < 5; k++) d[k] = num(k);
      rn_border(d[1], d[2], d[3], d[4], colour(op.getValueAtIndex(rt, 5)), num(6), num(7), num(8));
    } else if (kind == "text" && m >= 12) {
      std::string s = op.getValueAtIndex(rt, 5).getString(rt).utf8(rt);
      std::string w = op.getValueAtIndex(rt, 7).getString(rt).utf8(rt), al = op.getValueAtIndex(rt, 9).getString(rt).utf8(rt);
      int bold = w == "bold" || (w.size() == 3 && w >= "600");
      int align = al == "center" ? 1 : al == "right" ? 2 : 0;
      rn_text(num(1), num(2), num(3), num(4), s.data(), (uint32_t)s.size(), num(6), bold, colour(op.getValueAtIndex(rt, 8)), align, num(10), num(11));
    }
  }
  // (said before it is presented: SW_EXIT_FRAMES may end the process there)
  char line[96]; int len = 0;
  if (!frames_drawn++) len = snprintf(line, sizeof line, "the first frame, %.0f ms after the module started", rn_now_ms() - t_start);
  else if (t_touch >= 0 && trace) len = snprintf(line, sizeof line, "a frame %.1f ms after the touch", rn_now_ms() - t_touch);
  if (len > 0) rn_log(1, line, (uint32_t)len);
  t_touch = -1;
  rn_frame_end();
}

void log_string(int level, const std::string &s) { rn_log(level, s.data(), (uint32_t)s.size()); }

jsi::Function fn(jsi::Runtime &rt, const char *name, unsigned argc, jsi::HostFunctionType f) {
  return jsi::Function::createFromHostFunction(rt, jsi::PropNameID::forAscii(rt, name), argc, std::move(f));
}

void install(jsi::Runtime &rt) {
  float w, h, scale; rn_screen(&w, &h, &scale);
  jsi::Object p(rt);
  jsi::Object screen(rt);
  screen.setProperty(rt, "width", w); screen.setProperty(rt, "height", h); screen.setProperty(rt, "scale", scale);
  p.setProperty(rt, "screen", screen);
  if (auto cfg = read_file("app.config")) {
    std::string s(cfg->b.begin(), cfg->b.end());
    jsi::Function parse = rt.global().getPropertyAsObject(rt, "JSON").getPropertyAsFunction(rt, "parse");
    p.setProperty(rt, "appConfig", parse.call(rt, jsi::String::createFromUtf8(rt, s)));
  }
  p.setProperty(rt, "log", fn(rt, "log", 2, [](jsi::Runtime &rt, const jsi::Value &, const jsi::Value *a, size_t n) {
    log_string(n > 0 && a[0].isNumber() ? (int)a[0].getNumber() : 1, n > 1 ? a[1].toString(rt).utf8(rt) : std::string());
    return jsi::Value::undefined();
  }));
  p.setProperty(rt, "now", fn(rt, "now", 0, [](jsi::Runtime &, const jsi::Value &, const jsi::Value *, size_t) {
    return jsi::Value(rn_now_ms());
  }));
  p.setProperty(rt, "layout", fn(rt, "layout", 3, [](jsi::Runtime &rt, const jsi::Value &, const jsi::Value *a, size_t n) {
    if (n < 3) return jsi::Value::undefined();
    jsi::Object t = a[0].getObject(rt);
    YGNodeRef root = build(rt, t);
    YGNodeCalculateLayout(root, (float)a[1].getNumber(), (float)a[2].getNumber(), YGDirectionLTR);
    read_back(rt, t, root);
    YGNodeFreeRecursive(root);
    texts.clear();
    return jsi::Value::undefined();
  }));
  p.setProperty(rt, "draw", fn(rt, "draw", 1, [](jsi::Runtime &rt, const jsi::Value &, const jsi::Value *a, size_t n) {
    if (n > 0) draw(rt, a[0].getObject(rt).getArray(rt));
    return jsi::Value::undefined();
  }));
  rt.global().setProperty(rt, "__pisco", p);
}

void run(jsi::Runtime &rt, std::shared_ptr<const jsi::Buffer> code, const char *name) {
  try { rt.evaluateJavaScript(std::move(code), name); }
  catch (const jsi::JSError &e) { log_string(4, std::string(name) + ": " + e.getMessage() + "\n" + e.getStack()); }
  catch (const jsi::JSIException &e) { log_string(4, std::string(name) + ": " + e.what()); }
}

} // namespace

int main(int argc, char **argv) {
  // the app's bundle: the image's run.exe (the app's folder is the bundle's: an APK's assets/), or argv[1]
  const char *bundle_path = argc > 1 && argv[1][0] ? argv[1] : "index.android.bundle";
  double t0 = t_start = rn_now_ms();
  trace = getenv("SW_TRACE") != nullptr;
  ygc = YGConfigNew();
  float sw, sh, scale; rn_screen(&sw, &sh, &scale);
  YGConfigSetPointScaleFactor(ygc, scale);

  auto runtime = facebook::hermes::makeHermesRuntime(::hermes::vm::RuntimeConfig::Builder()
      .withMicrotaskQueue(true)
      .withES6Proxy(true)
      .withEnableHermesInternal(true)
      .withGCConfig(::hermes::vm::GCConfig::Builder().withInitHeapSize(8 << 20).withMaxHeapSize(512u << 20).build())
      .build());
  jsi::Runtime &rt = *runtime;
  install(rt);

  auto env = std::make_shared<Bytes>(); env->b.assign(rn_env_hbc, rn_env_hbc + rn_env_hbc_size);
  run(rt, env, "env.js");
  auto bundle = read_file(bundle_path);
  if (!bundle) rn_fatal("the bundle is not in the app's files");
  // Hermes bytecode: its magic number, then its version, which must be this Hermes's
  uint64_t magic = 0; uint32_t version = 0;
  if (bundle->b.size() >= 12) { memcpy(&magic, bundle->b.data(), 8); memcpy(&version, bundle->b.data() + 8, 4); }
  if (magic != 0x1F1903C103BC1FC6ull) rn_fatal("the bundle is not Hermes bytecode");
  if (version != 99) rn_fatal("the bundle is Hermes bytecode of another version than this base's (99: hermes 260318099.0.5)");
  double t1 = rn_now_ms();
  run(rt, bundle, bundle_path);
  rt.drainMicrotasks();
  double t2 = rn_now_ms();
  char line[160];
  int len = snprintf(line, sizeof line, "the bundle (%zu bytes) ran in %.0f ms; Hermes, env.js and reading the bundle took %.0f ms", bundle->b.size(), t2 - t1, t1 - t0);
  rn_log(1, line, (uint32_t)len);
  bundle.reset();

  jsi::Function start = rt.global().getPropertyAsFunction(rt, "__piscoStart");
  jsi::Function turn = rt.global().getPropertyAsFunction(rt, "__piscoTurn");
  try { start.call(rt, "main"); } catch (const jsi::JSIException &e) { log_string(4, std::string("runApplication: ") + e.what()); }
  rt.drainMicrotasks();
  for (;;) {
    jsi::Value input = jsi::Value::null();
    float x, y; int kind;
    std::vector<jsi::Value> events;
    while ((kind = rn_poll(&x, &y)))
      events.push_back(jsi::Array::createWithElements(rt, kind == 1 ? "start" : kind == 2 ? "move" : "end", x, y));
    if (!events.empty()) {
      t_touch = rn_now_ms();   // (the latest: a finger held down draws nothing until it lifts)
      jsi::Array a(rt, events.size());
      for (size_t i = 0; i < events.size(); i++) a.setValueAtIndex(rt, i, std::move(events[i]));
      input = std::move(a);
    }
    double next = -1;
    try { jsi::Value r = turn.call(rt, input); next = r.isNumber() ? r.getNumber() : -1; }
    catch (const jsi::JSIException &e) { log_string(3, std::string("turn: ") + e.what()); }
    rt.drainMicrotasks();
    if (next != 0) rn_wait(next < 0 ? -1 : next);
  }
}
