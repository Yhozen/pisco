// SPDX-License-Identifier: GPL-2.0-or-later
package pisco.android;

import android.app.ActivityManager;
import android.app.ContentProviderHolder;
import android.app.IActivityClientController;
import android.app.IApplicationThread;
import android.app.servertransaction.ActivityLifecycleItem;
import android.app.servertransaction.ClientTransaction;
import android.app.servertransaction.ClientTransactionItem;
import android.app.servertransaction.DestroyActivityItem;
import android.app.servertransaction.LaunchActivityItem;
import android.app.servertransaction.PauseActivityItem;
import android.app.servertransaction.ResumeActivityItem;
import android.app.servertransaction.StopActivityItem;
import android.content.ComponentName;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.content.pm.ProviderInfoList;
import android.content.pm.ResolveInfo;
import android.content.res.CompatibilityInfo;
import android.content.res.Configuration;
import android.os.Binder;
import android.os.Bundle;
import android.os.IBinder;
import android.os.Process;
import java.util.ArrayList;
import java.util.List;

/**
 * The activity manager and the activity task manager, as far as one process needs them: attaching the app (it gets
 * bindApplication back, as from system_server), a back stack of activities driven by the same client transactions
 * system_server sends, and content providers (settings only).
 */
public final class Activities {
  final Packages pkgs;
  IApplicationThread app;
  final List<Rec> stack = new ArrayList<>();

  static final class Rec {
    final IBinder token = new Binder();
    final Intent intent;
    final ActivityInfo info;
    IBinder resultTo;
    String resultWho;
    int requestCode;

    Rec(Intent intent, ActivityInfo info) {
      this.intent = intent;
      this.info = info;
    }
  }

  Activities(Packages pkgs) {
    this.pkgs = pkgs;
  }

  void schedule(Rec r, ClientTransactionItem callback, ActivityLifecycleItem state) {
    ClientTransaction t = ClientTransaction.obtain(app, r.token);
    if (callback != null) t.addCallback(callback);
    if (state != null) t.setLifecycleStateRequest(state);
    try {
      app.scheduleTransaction(t);
    } catch (android.os.RemoteException e) {
      throw new RuntimeException(e);
    }
  }

  Rec find(IBinder token) {
    for (Rec r : stack) if (r.token == token) return r;
    return null;
  }

  /** Starts an activity of the app on top of the stack. */
  int launch(Intent intent, IBinder resultTo, String resultWho, int requestCode) {
    ActivityInfo info = null;
    if (intent.getComponent() != null) {
      info = pkgs.activity(intent.getComponent(), 0x80 /* GET_META_DATA */);
    } else {
      List<ResolveInfo> l = pkgs.resolveActivities(intent, intent.getType(), 0x80);
      if (!l.isEmpty()) info = l.get(0).activityInfo;
    }
    if (info == null) {
      Fake.log("startActivity: nothing handles " + intent);
      return ActivityManager.START_INTENT_NOT_RESOLVED;
    }
    intent = new Intent(intent);
    intent.setComponent(new ComponentName(info.packageName, info.name));
    Rec prev = stack.isEmpty() ? null : stack.get(stack.size() - 1);
    Rec r = new Rec(intent, info);
    r.resultTo = resultTo;
    r.resultWho = resultWho;
    r.requestCode = requestCode;
    stack.add(r);
    Fake.log("launch " + info.name);
    if (prev != null) schedule(prev, null, PauseActivityItem.obtain(false, true, 0, false, false));
    Configuration cfg = Screen.config();
    LaunchActivityItem item = (LaunchActivityItem) Fake.callByType(null, LaunchActivityItem.class, "obtain",
        intent, System.identityHashCode(r), info, cfg, new Configuration(),
        CompatibilityInfo.DEFAULT_COMPATIBILITY_INFO, ActivityManager.PROCESS_STATE_TOP,
        true, new Binder(), clientController, new Binder());
    schedule(r, item, ResumeActivityItem.obtain(true));
    if (prev != null) schedule(prev, null, StopActivityItem.obtain(0));
    return ActivityManager.START_SUCCESS;
  }

  boolean finish(IBinder token, int resultCode, Intent data) {
    Rec r = find(token);
    if (r == null) return false;
    boolean top = stack.get(stack.size() - 1) == r;
    stack.remove(r);
    schedule(r, null, DestroyActivityItem.obtain(true, 0));
    if (top && !stack.isEmpty()) {
      Rec next = stack.get(stack.size() - 1);
      if (r.resultTo == next.token) {
        android.app.ResultInfo ri = new android.app.ResultInfo(r.resultWho, r.requestCode, resultCode, data);
        java.util.List<android.app.ResultInfo> l = new ArrayList<>();
        l.add(ri);
        schedule(next, (ClientTransactionItem) Fake.callByType(null, android.app.servertransaction.ActivityResultItem.class, "obtain", l), null);
      }
      schedule(next, null, ResumeActivityItem.obtain(false));
    }
    if (stack.isEmpty()) Fake.log("last activity finished");
    return true;
  }

  // ---- IActivityManager ----
  public final class AM {
    public void attachApplication(IApplicationThread t, long startSeq) throws Exception {
      app = t;
      Bundle core = new Bundle();
      Fake.callByType(t, IApplicationThread.class, "bindApplication",
          pkgs.name, pkgs.applicationInfo(0x80 | 0x400), new Fake.Skip(String.class), new Fake.Skip(String.class),
          ProviderInfoList.fromList(pkgs.providers()),
          Screen.config(), CompatibilityInfo.DEFAULT_COMPATIBILITY_INFO, new Fake.Skip(Bundle.class), core,
          "unknown", new long[0]);
      Input.begin();
      // The launcher activity, as the home screen's tap would start it.
      Main.handler().post(() -> {
        Intent i = new Intent(Intent.ACTION_MAIN);
        i.addCategory(Intent.CATEGORY_LAUNCHER);
        i.setComponent(Main.activity != null ? new ComponentName(pkgs.name, Main.activity) : pkgs.launcher());
        i.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        launch(i, null, null, -1);
      });
    }

    public ContentProviderHolder getContentProvider(Object[] a) {
      String name = (String) a[2];
      if ("settings".equals(name)) return SettingsProvider.holder();
      Fake.once("no content provider " + name);
      return null;
    }

    public ContentProviderHolder getContentProviderExternal(Object[] a) {
      return getContentProvider(new Object[] {null, null, a[0]});
    }

    public List<ActivityManager.RunningAppProcessInfo> getRunningAppProcesses() {
      ActivityManager.RunningAppProcessInfo i =
          new ActivityManager.RunningAppProcessInfo(pkgs.name, Process.myPid(), new String[] {pkgs.name});
      i.uid = Process.myUid();
      i.importance = ActivityManager.RunningAppProcessInfo.IMPORTANCE_FOREGROUND;
      List<ActivityManager.RunningAppProcessInfo> l = new ArrayList<>();
      l.add(i);
      return l;
    }

    public void getMemoryInfo(ActivityManager.MemoryInfo m) {
      m.totalMem = 2L << 30;
      m.availMem = 1L << 30;
      m.threshold = 128L << 20;
      m.lowMemory = false;
    }

    public Configuration getConfiguration() {
      return Screen.config();
    }

    public int checkPermission(Object[] a) {
      return 0;
    }

    public void handleApplicationCrash(Object[] a) {
      Object info = a[1];
      Fake.log("application crash: " + (info == null ? "?" : Fake.get(info, android.app.ApplicationErrorReport.CrashInfo.class, "stackTrace")));
    }

    public boolean isUserAMonkey() {
      return false;
    }

    public int getCurrentUserId() {
      return 0;
    }
  }

  // ---- IActivityTaskManager ----
  final IActivityClientController clientController = Fake.service(IActivityClientController.class, new Client());

  public final class ATM {
    public IActivityClientController getActivityClientController() {
      return clientController;
    }

    public int startActivity(Object[] a) {
      // (caller, callingPackage, callingFeatureId, intent, resolvedType, resultTo, resultWho, requestCode, ...)
      return launch((Intent) a[3], (IBinder) a[5], (String) a[6], (Integer) a[7]);
    }

    public int startActivities(Object[] a) {
      Intent[] intents = (Intent[]) a[3];
      int r = 0;
      for (Intent i : intents) r = launch(i, null, null, -1);
      return r;
    }

    public Configuration getConfiguration() {
      return Screen.config();
    }
  }

  // ---- IActivityClientController ----
  public final class Client {
    public boolean finishActivity(IBinder token, int resultCode, Intent data, int finishTask) {
      return finish(token, resultCode, data);
    }

    public boolean isTopOfTask(IBinder token) {
      return !stack.isEmpty() && stack.get(stack.size() - 1).token == token;
    }

    public int getTaskForActivity(IBinder token, boolean onlyRoot) {
      return 1;
    }

    public boolean moveActivityTaskToBack(IBinder token, boolean nonRoot) {
      return true;
    }

    public ComponentName getCallingActivity(IBinder token) {
      return null;
    }

    public String getCallingPackage(IBinder token) {
      Rec r = find(token);
      return r != null && r.resultTo != null ? pkgs.name : null;
    }

    public int getDisplayId(IBinder token) {
      return 0;
    }

    public void finishActivityAffinity(IBinder token) {
      for (Rec r : new ArrayList<>(stack)) finish(r.token, 0, null);
    }
  }
}
