// SPDX-License-Identifier: GPL-2.0-or-later
package pisco.android;

import android.app.AppOpsManager;
import android.app.SyncNotedAppOp;
import android.content.pm.UserInfo;
import android.content.res.Configuration;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/** The small services: what each answers that differs from the defaults. Keyed by service name. */
final class Impls {
  private Impls() {}

  static Map<String, Object> all() {
    Map<String, Object> m = new HashMap<>();
    m.put("power", new Power());
    m.put("appops", new AppOps());
    m.put("user", new User());
    m.put("uimode", new UiMode());
    m.put("mount", new Storage());
    m.put("input", new Input.Manager());
    m.put("input_method", new Ime.Manager());
    m.put("connectivity", new Net.Connectivity());
    return m;
  }

  public static final class Power {
    public boolean isInteractive() {
      return true;
    }

    public boolean isScreenOn() {
      return true;
    }
  }

  public static final class AppOps {
    SyncNotedAppOp allowed(int op, String tag, String pkg) {
      return new SyncNotedAppOp(AppOpsManager.MODE_ALLOWED, op, tag, pkg);
    }

    public SyncNotedAppOp noteOperation(Object[] a) {
      return allowed((Integer) a[0], (String) a[3], (String) a[2]);
    }

    public SyncNotedAppOp startOperation(Object[] a) {
      return allowed((Integer) a[1], (String) a[4], (String) a[3]);
    }

    public SyncNotedAppOp noteProxyOperation(Object[] a) {
      return allowed((Integer) a[0], null, null);
    }

    public SyncNotedAppOp startProxyOperation(Object[] a) {
      return allowed((Integer) a[1], null, null);
    }
  }

  public static final class User {
    UserInfo owner() {
      UserInfo u = new UserInfo(0, "Owner", UserInfo.FLAG_PRIMARY | UserInfo.FLAG_ADMIN | UserInfo.FLAG_FULL);
      u.userType = "android.os.usertype.full.SYSTEM";
      return u;
    }

    public boolean isUserUnlockingOrUnlocked(int u) {
      return true;
    }

    public boolean isUserUnlocked(int u) {
      return true;
    }

    public boolean isUserRunning(int u) {
      return true;
    }

    public UserInfo getUserInfo(int u) {
      return owner();
    }

    public List<UserInfo> getUsers(Object[] a) {
      List<UserInfo> l = new ArrayList<>();
      l.add(owner());
      return l;
    }

    public int getProfileParentId(int u) {
      return u;
    }

    public boolean isUserAdmin(int u) {
      return true;
    }
  }

  public static final class UiMode {
    public int getCurrentModeType() {
      return Configuration.UI_MODE_TYPE_NORMAL;
    }

    public int getNightMode() {
      return 1; // MODE_NIGHT_NO
    }
  }

  public static final class Storage {
    public boolean isUserKeyUnlocked(int u) {
      return true;
    }

    public void mkdirs(String pkg, String path) {
      new java.io.File(path).mkdirs();
    }

    public android.os.storage.StorageVolume[] getVolumeList(Object[] a) {
      return new android.os.storage.StorageVolume[0];
    }
  }
}
