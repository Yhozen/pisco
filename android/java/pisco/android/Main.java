// SPDX-License-Identifier: GPL-2.0-or-later
package pisco.android;

import android.app.ActivityThread;
import android.graphics.Typeface;
import android.os.Handler;
import android.os.IBinder;
import android.os.IInterface;
import android.os.Looper;
import android.os.Process;
import android.os.ServiceManager;
import android.util.ArrayMap;
import android.view.ThreadedRenderer;
import java.util.Map;

/**
 * The process's Java entry: pisco.android.Main APK [ACTIVITY]. Prepares what zygote and system_server would have
 * (fonts, the system services in-process), then runs the framework's own ActivityThread.main(). The fake activity
 * manager answers its attachApplication with bindApplication and launches the activity.
 */
public final class Main {
  private Main() {}

  static long startNs;
  static String activity;
  static float animatorScale = 1f;
  static Packages packages;
  static Activities activities;
  static Handler handler;

  static Handler handler() {
    if (handler == null) handler = new Handler(Looper.getMainLooper());
    return handler;
  }

  public static void main(String[] args) throws Exception {
    startNs = System.nanoTime();
    if (args.length < 1) {
      System.err.println("usage: pisco.android.Main APK [ACTIVITY]");
      System.exit(2);
    }
    String apk = args[0];
    activity = args.length > 1 ? args[1] : null;
    String s = System.getenv("PISCO_ANIMATOR_SCALE");
    if (s != null) animatorScale = Float.parseFloat(s);

    Services.installServiceManager();
    Screen.init();
    Services.install();
    // What zygote's preload would have done.
    Typeface.loadPreinstalledSystemFontMap();
    // No GPU: every window draws in software.
    ThreadedRenderer.sRendererEnabled = false;
    // RuntimeInit.commonInit: the uncaught exception handlers, the time zone, the HTTP user agent.
    Fake.call(null, Class.forName("com.android.internal.os.RuntimeInit"), "commonInit", new Class<?>[0]);

    packages = new Packages(apk, Process.myUid());
    activities = new Activities(packages);
    Services.installApp(packages, activities);
    Fake.log(String.format("services ready %.0f ms; package %s", (System.nanoTime() - startNs) / 1e6, packages.name));

    // For timed runs: PISCO_RUN_MS ends the process that long after start.
    String run = System.getenv("PISCO_RUN_MS");
    if (run != null) {
      Thread t = new Thread(() -> {
        try {
          Thread.sleep(Long.parseLong(run));
        } catch (InterruptedException e) {
          // exit anyway
        }
        Fake.log("PISCO_RUN_MS reached, " + Windows.frames + " frames");
        System.exit(0);
      }, "pisco-timer");
      t.setDaemon(true);
      t.start();
    }
    ActivityThread.main(new String[0]);
  }
}
