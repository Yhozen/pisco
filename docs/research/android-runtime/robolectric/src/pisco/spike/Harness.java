// SPDX-License-Identifier: GPL-2.0-or-later
package pisco.spike;

import android.app.Activity;
import android.app.Application;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.os.Looper;
import android.view.View;
import android.view.ViewGroup;
import android.widget.TextView;
import java.io.FileOutputStream;
import java.io.PrintStream;
import java.io.PrintWriter;
import java.io.StringWriter;
import java.nio.file.Files;
import java.nio.file.Path;
import java.time.Duration;
import java.util.ArrayList;
import java.util.List;
import org.junit.Test;
import org.junit.runner.JUnitCore;
import org.junit.runner.Request;
import org.junit.runner.Result;
import org.junit.runner.RunWith;
import org.junit.runner.notification.Failure;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.GraphicsMode;
import org.robolectric.annotation.LooperMode;
import org.robolectric.shadows.ShadowLooper;

/**
 * Drives an app's launcher activity (the property spike.activity) under Robolectric, one lifecycle step at a time, and records how far it got.
 * Run through main(): it installs the network dead end before anything else starts.
 */
@RunWith(Runner.class)
@Config(sdk = 33, qualifiers = "w960dp-h540dp-land-mdpi", shadows = {ShadowContextLog.class, Shadows.GifImageView.class})
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@LooperMode(LooperMode.Mode.PAUSED)
public class Harness {
  static Path out() { return Path.of(System.getProperty("spike.out", "out")); }

  static final List<String> steps = new ArrayList<>();

  static void log(String s) {
    System.out.println("[spike] " + s);
    steps.add(s);
  }

  static String chain(Throwable t) {
    StringWriter w = new StringWriter();
    t.printStackTrace(new PrintWriter(w));
    return w.toString();
  }

  interface Step { void run() throws Throwable; }

  /** Runs one step; returns false (and records the exception chain) if it threw. */
  static boolean step(String name, Step s) {
    try {
      s.run();
      log("OK   " + name);
      return true;
    } catch (Throwable t) {
      log("FAIL " + name + ": " + t);
      try { Files.writeString(out().resolve("fail-" + name.replaceAll("\\W", "_") + ".txt"), chain(t)); } catch (Exception e) { }
      return false;
    }
  }

  static void idle(int seconds) throws InterruptedException {
    for (int i = 0; i < seconds * 4; i++) {
      ShadowLooper.idleMainLooper();
      ShadowLooper.idleMainLooper(250, java.util.concurrent.TimeUnit.MILLISECONDS);
      Thread.sleep(250); // real background threads (executors) run meanwhile
    }
    ShadowLooper.idleMainLooper();
  }

  @Test
  public void app() throws Exception {
    Files.createDirectories(out());
    Application app = RuntimeEnvironment.getApplication();
    log("OK   Application created and onCreate ran: " + app.getClass().getName());
    @SuppressWarnings("unchecked")
    Class<? extends Activity> main = (Class<? extends Activity>) Class.forName(System.getProperty("spike.activity"));
    ActivityController<? extends Activity>[] c = new ActivityController[1];
    boolean ok = step("buildActivity", () -> c[0] = Robolectric.buildActivity(main));
    ok = ok && step("create", () -> c[0].create());
    ok = ok && step("start", () -> c[0].start());
    ok = ok && step("postCreate", () -> c[0].postCreate(null));
    ok = ok && step("resume", () -> c[0].resume());
    ok = ok && step("visible", () -> c[0].visible());
    step("idle main looper", () -> idle(Integer.getInteger("spike.idleSeconds", 8)));
    if (c[0] != null && c[0].get() != null) {
      Activity a = c[0].get();
      step("view tree", () -> dumpTree(a));
      step("screenshot", () -> screenshot(a));
    }
    StringBuilder sb = new StringBuilder();
    ShadowContextLog.ASKED.forEach((k, v) -> sb.append(k).append(' ').append(v).append('\n'));
    Files.writeString(out().resolve("system-services.txt"), sb.toString());
    Files.writeString(out().resolve("app-native-calls.txt"), String.join("\n", Shadows.NATIVE_CALLS) + "\n");
    Files.writeString(out().resolve("steps.txt"), String.join("\n", steps) + "\n");
  }

  static void dumpTree(Activity a) throws Exception {
    View root = a.getWindow().getDecorView();
    try (PrintStream p = new PrintStream(new FileOutputStream(out().resolve("view-tree.txt").toFile()))) {
      walk(root, 0, p);
    }
  }

  static void walk(View v, int depth, PrintStream p) {
    StringBuilder s = new StringBuilder("  ".repeat(depth));
    s.append(v.getClass().getName());
    if (v.getId() != View.NO_ID) {
      try { s.append(" id=").append(v.getResources().getResourceEntryName(v.getId())); } catch (Exception e) { s.append(" id=0x").append(Integer.toHexString(v.getId())); }
    }
    s.append(' ').append(v.getVisibility() == View.VISIBLE ? "VISIBLE" : v.getVisibility() == View.INVISIBLE ? "INVISIBLE" : "GONE");
    s.append(' ').append(v.getWidth()).append('x').append(v.getHeight()).append('@').append(v.getLeft()).append(',').append(v.getTop());
    if (v instanceof TextView) s.append(" text=\"").append(((TextView) v).getText()).append('"');
    if (v.getContentDescription() != null) s.append(" desc=\"").append(v.getContentDescription()).append('"');
    p.println(s);
    if (v instanceof ViewGroup) {
      ViewGroup g = (ViewGroup) v;
      for (int i = 0; i < g.getChildCount(); i++) walk(g.getChildAt(i), depth + 1, p);
    }
  }

  static void screenshot(Activity a) throws Exception {
    View root = a.getWindow().getDecorView();
    int w = root.getWidth(), h = root.getHeight();
    if (w == 0 || h == 0) { w = 960; h = 540; root.measure(View.MeasureSpec.makeMeasureSpec(w, View.MeasureSpec.EXACTLY), View.MeasureSpec.makeMeasureSpec(h, View.MeasureSpec.EXACTLY)); root.layout(0, 0, w, h); }
    Bitmap b = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888);
    root.draw(new Canvas(b));
    try (FileOutputStream f = new FileOutputStream(out().resolve("screen.png").toFile())) {
      b.compress(Bitmap.CompressFormat.PNG, 100, f);
    }
  }

  public static void main(String[] args) throws Exception {
    DeadNet.install();
    Files.createDirectories(out());
    Result r = new JUnitCore().run(Request.method(Harness.class, "app"));
    StringBuilder sb = new StringBuilder("ok=" + r.wasSuccessful() + " run=" + r.getRunCount() + " failures=" + r.getFailureCount() + "\n");
    for (Failure f : r.getFailures()) sb.append(f.getTrace()).append('\n');
    Files.writeString(out().resolve("junit.txt"), sb.toString());
    Files.writeString(out().resolve("net-uris.txt"), String.join("\n", DeadNet.URIS) + "\n");
    Files.writeString(out().resolve("net-hosts.txt"), String.join("\n", DeadNet.HOSTS) + "\n");
    System.out.println(sb);
    System.out.println("[spike] proxy URIs asked: " + DeadNet.URIS);
    System.out.println("[spike] hosts looked up: " + DeadNet.HOSTS);
    System.exit(0);
  }
}
