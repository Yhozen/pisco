// SPDX-License-Identifier: GPL-2.0-or-later
package pisco.android;

import android.content.ComponentName;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.pm.ActivityInfo;
import android.content.pm.ApplicationInfo;
import android.content.pm.IPackageManager;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.content.pm.PackageParser;
import android.content.pm.ParceledListSlice;
import android.content.pm.ProviderInfo;
import android.content.pm.ResolveInfo;
import android.content.pm.ServiceInfo;
import android.content.pm.pkg.FrameworkPackageUserState;
import java.io.File;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

/**
 * The package manager: one installed package, the app, parsed from its APK by the framework's own PackageParser,
 * certificates included (the signature the app checks is the APK's real one).
 */
public final class Packages {
  final String apk;
  final PackageParser.Package pkg;
  final String name;
  final int uid;
  final ApplicationInfo appInfo;

  Packages(String apkPath, int uid) throws Exception {
    this.apk = apkPath;
    this.uid = uid;
    File f = new File(apkPath);
    PackageParser pp = new PackageParser();
    pkg = pp.parsePackage(f, 0);
    PackageParser.collectCertificates(pkg, false);
    name = pkg.packageName;
    ApplicationInfo ai = pkg.applicationInfo;
    String dir = f.getParent();
    ai.uid = uid;
    ai.sourceDir = ai.publicSourceDir = apkPath;
    ai.setCodePath(dir);
    ai.setBaseCodePath(apkPath);
    ai.setResourcePath(apkPath);
    ai.setBaseResourcePath(apkPath);
    ai.nativeLibraryRootDir = dir + "/lib";
    ai.nativeLibraryDir = dir + "/lib/x86_64";
    ai.primaryCpuAbi = "x86_64";
    ai.dataDir = ai.credentialProtectedDataDir = "/data/user/0/" + name;
    ai.deviceProtectedDataDir = "/data/user_de/0/" + name;
    ai.seInfo = "default";
    ai.flags |= ApplicationInfo.FLAG_INSTALLED;
    ai.enabled = true;
    if (ai.processName == null) ai.processName = name;
    appInfo = PackageParser.generateApplicationInfo(pkg, 0, FrameworkPackageUserState.DEFAULT, 0);
    android.content.pm.Signature[] sigs = packageInfo(PackageManager.GET_SIGNATURES).signatures;
    if (sigs != null && sigs.length > 0) {
      byte[] d = java.security.MessageDigest.getInstance("SHA-1").digest(sigs[0].toByteArray());
      StringBuilder h = new StringBuilder();
      for (byte b : d) h.append(String.format("%02X:", b));
      Fake.log("signing certificate SHA-1 " + h.substring(0, h.length() - 1));
    }
  }

  FrameworkPackageUserState state() {
    return FrameworkPackageUserState.DEFAULT;
  }

  PackageInfo packageInfo(long flags) {
    PackageInfo pi = PackageParser.generatePackageInfo(pkg, new int[0], (int) flags, 0L, 0L, Collections.emptySet(), state(), 0);
    if (pi != null) pi.applicationInfo = applicationInfo(flags);
    return pi;
  }

  ApplicationInfo applicationInfo(long flags) {
    ApplicationInfo ai = new ApplicationInfo(appInfo);
    if ((flags & PackageManager.GET_META_DATA) == 0) ai.metaData = null;
    return ai;
  }

  /** The launcher activity's component. */
  ComponentName launcher() {
    for (PackageParser.Activity a : pkg.activities) {
      for (PackageParser.ActivityIntentInfo ii : a.intents) {
        if (ii.hasAction(Intent.ACTION_MAIN) && ii.hasCategory(Intent.CATEGORY_LAUNCHER)) return a.getComponentName();
      }
    }
    for (PackageParser.Activity a : pkg.activities) {
      for (PackageParser.ActivityIntentInfo ii : a.intents) {
        if (ii.hasAction(Intent.ACTION_MAIN) && ii.hasCategory(Intent.CATEGORY_LEANBACK_LAUNCHER)) return a.getComponentName();
      }
    }
    return null;
  }

  ActivityInfo activity(ComponentName c, long flags) {
    if (c == null || !name.equals(c.getPackageName())) return null;
    for (PackageParser.Activity a : pkg.activities) {
      if (a.className.equals(c.getClassName())) {
        ActivityInfo i = PackageParser.generateActivityInfo(a, (int) flags, state(), 0);
        i.applicationInfo = applicationInfo(flags);
        return i;
      }
    }
    // Activity aliases resolve to their target.
    return null;
  }

  ServiceInfo service(ComponentName c, long flags) {
    if (c == null || !name.equals(c.getPackageName())) return null;
    for (PackageParser.Service s : pkg.services) {
      if (s.className.equals(c.getClassName())) {
        ServiceInfo i = PackageParser.generateServiceInfo(s, (int) flags, state(), 0);
        i.applicationInfo = applicationInfo(flags);
        return i;
      }
    }
    return null;
  }

  List<ProviderInfo> providers() {
    List<ProviderInfo> l = new ArrayList<>();
    for (PackageParser.Provider p : pkg.providers) {
      ProviderInfo i = PackageParser.generateProviderInfo(p, PackageManager.GET_META_DATA, state(), 0);
      i.applicationInfo = applicationInfo(PackageManager.GET_META_DATA);
      l.add(i);
    }
    return l;
  }

  /** The app's activities matching the intent (explicit, or by its intent filters). */
  List<ResolveInfo> resolveActivities(Intent intent, String type, long flags) {
    List<ResolveInfo> out = new ArrayList<>();
    ComponentName c = intent.getComponent();
    for (PackageParser.Activity a : pkg.activities) {
      if (c != null) {
        if (!c.getPackageName().equals(name) || !c.getClassName().equals(a.className)) continue;
        out.add(resolve(a, null, flags));
        continue;
      }
      if (intent.getPackage() != null && !intent.getPackage().equals(name)) continue;
      for (PackageParser.ActivityIntentInfo ii : a.intents) {
        int m = ii.match(intent.getAction(), type, intent.getScheme(), intent.getData(), intent.getCategories(), "pisco");
        if (m >= 0) {
          out.add(resolve(a, ii, flags));
          break;
        }
      }
    }
    return out;
  }

  ResolveInfo resolve(PackageParser.Activity a, IntentFilter f, long flags) {
    ResolveInfo r = new ResolveInfo();
    r.activityInfo = PackageParser.generateActivityInfo(a, (int) flags, state(), 0);
    r.activityInfo.applicationInfo = applicationInfo(flags);
    r.filter = f;
    r.match = IntentFilter.MATCH_CATEGORY_EMPTY;
    return r;
  }

  /** IPackageManager. Unlisted methods return defaults: permission checks 0 (granted), features false. */
  public final class Impl {
    public PackageInfo getPackageInfo(Object[] a) {
      String p = (String) a[0];
      return name.equals(p) ? packageInfo(((Number) a[1]).longValue()) : null;
    }

    public ApplicationInfo getApplicationInfo(Object[] a) {
      String p = (String) a[0];
      return name.equals(p) ? applicationInfo(((Number) a[1]).longValue()) : null;
    }

    public ActivityInfo getActivityInfo(Object[] a) {
      return activity((ComponentName) a[0], ((Number) a[1]).longValue());
    }

    public ActivityInfo getReceiverInfo(Object[] a) {
      ComponentName c = (ComponentName) a[0];
      for (PackageParser.Activity r : pkg.receivers) {
        if (c != null && name.equals(c.getPackageName()) && r.className.equals(c.getClassName())) {
          ActivityInfo i = PackageParser.generateActivityInfo(r, ((Number) a[1]).intValue(), state(), 0);
          i.applicationInfo = applicationInfo(0);
          return i;
        }
      }
      return null;
    }

    public ServiceInfo getServiceInfo(Object[] a) {
      return service((ComponentName) a[0], ((Number) a[1]).longValue());
    }

    public ProviderInfo getProviderInfo(Object[] a) {
      ComponentName c = (ComponentName) a[0];
      for (ProviderInfo p : providers()) {
        if (c != null && p.name.equals(c.getClassName())) return p;
      }
      return null;
    }

    public ProviderInfo resolveContentProvider(Object[] a) {
      String auth = (String) a[0];
      for (ProviderInfo p : providers()) {
        if (p.authority != null && java.util.Arrays.asList(p.authority.split(";")).contains(auth)) return p;
      }
      return null;
    }

    public ResolveInfo resolveIntent(Object[] a) {
      List<ResolveInfo> l = resolveActivities((Intent) a[0], (String) a[1], ((Number) a[2]).longValue());
      return l.isEmpty() ? null : l.get(0);
    }

    public ParceledListSlice<ResolveInfo> queryIntentActivities(Object[] a) {
      return new ParceledListSlice<>(resolveActivities((Intent) a[0], (String) a[1], ((Number) a[2]).longValue()));
    }

    public String[] getPackagesForUid(int u) {
      return u == uid ? new String[] {name} : null;
    }

    public String getNameForUid(int u) {
      return u == uid ? name : null;
    }

    public int getPackageUid(Object[] a) {
      return name.equals(a[0]) ? uid : -1;
    }

    public boolean isPackageAvailable(String p, int user) {
      return name.equals(p);
    }

    public ParceledListSlice<PackageInfo> getInstalledPackages(Object[] a) {
      return new ParceledListSlice<>(Collections.singletonList(packageInfo(((Number) a[0]).longValue())));
    }

    public ParceledListSlice<ApplicationInfo> getInstalledApplications(Object[] a) {
      return new ParceledListSlice<>(Collections.singletonList(applicationInfo(((Number) a[0]).longValue())));
    }

    public boolean hasSystemFeature(String f, int version) {
      return "android.hardware.touchscreen".equals(f) || "android.hardware.screen.landscape".equals(f)
          || "android.software.app_widgets".equals(f) || "android.hardware.wifi".equals(f);
    }

    public String getInstallerPackageName(String p) {
      return null;
    }

    public int getComponentEnabledSetting(Object[] a) {
      return PackageManager.COMPONENT_ENABLED_STATE_DEFAULT;
    }

    public int getApplicationEnabledSetting(Object[] a) {
      return PackageManager.COMPONENT_ENABLED_STATE_DEFAULT;
    }

    public int checkPermission(Object[] a) {
      return PackageManager.PERMISSION_GRANTED;
    }

    public int checkUidPermission(Object[] a) {
      return PackageManager.PERMISSION_GRANTED;
    }

    public boolean isSafeMode() {
      return false;
    }
  }
}
