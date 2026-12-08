// SPDX-License-Identifier: GPL-2.0-or-later
package pisco.android;

import android.app.IActivityManager;
import android.app.IActivityTaskManager;
import android.content.pm.IPackageManager;
import android.os.IBinder;
import android.os.IInterface;
import android.os.IServiceManager;
import android.os.ServiceManager;
import android.util.ArrayMap;
import java.util.Map;

/**
 * Puts the services in ServiceManager's cache and sets its IServiceManager to one of ours, so that no lookup reaches
 * BinderInternal.getContextObject() (which would open /dev/binder).
 */
public final class Services {
  private Services() {}

  static final Map<String, IBinder> all = new ArrayMap<>();

  /** Services that answer with defaults only (name, interface). */
  static final String[][] DEFAULTS = {
    {"power", "android.os.IPowerManager"},
    {"content", "android.content.IContentService"},
    {"appops", "com.android.internal.app.IAppOpsService"},
    {"accessibility", "android.view.accessibility.IAccessibilityManager"},
    {"audio", "android.media.IAudioService"},
    {"uimode", "android.app.IUiModeManager"},
    {"user", "android.os.IUserManager"},
    {"mount", "android.os.storage.IStorageManager"},
    {"permissionmgr", "android.permission.IPermissionManager"},
    {"permission_checker", "android.permission.IPermissionChecker"},
    {"legacy_permission", "android.permission.ILegacyPermissionManager"},
    {"alarm", "android.app.IAlarmManager"},
    {"notification", "android.app.INotificationManager"},
    {"clipboard", "android.content.IClipboard"},
    {"account", "android.accounts.IAccountManager"},
    {"vibrator_manager", "android.os.IVibratorManagerService"},
    {"wifi", "android.net.wifi.IWifiManager"},
    {"location", "android.location.ILocationManager"},
    {"media_session", "android.media.session.ISessionManager"},
    {"media_router", "android.media.IMediaRouterService"},
    {"jobscheduler", "android.app.job.IJobScheduler"},
    {"device_policy", "android.app.admin.IDevicePolicyManager"},
    {"statusbar", "com.android.internal.statusbar.IStatusBarService"},
    {"textservices", "com.android.internal.textservice.ITextServicesManager"},
    {"input", "android.hardware.input.IInputManager"},
    {"input_method", "com.android.internal.view.IInputMethodManager"},
    {"connectivity", "android.net.IConnectivityManager"},
    {"netstats", "android.net.INetworkStatsService"},
    {"batterystats", "com.android.internal.app.IBatteryStats"},
    {"phone", "com.android.internal.telephony.ITelephony"},
    {"isub", "com.android.internal.telephony.ISub"},
    {"telephony.registry", "com.android.internal.telephony.ITelephonyRegistry"},
    {"usagestats", "android.app.usage.IUsageStatsManager"},
    {"device_identifiers", "android.os.IDeviceIdentifiersPolicyService"},
    {"graphicsstats", "android.view.IGraphicsStats"},
    {"package_native", "android.content.pm.IPackageManagerNative"},
    {"sensor_privacy", "android.hardware.ISensorPrivacyManager"},
    {"game", "android.app.IGameManagerService"},
    {"locale", "android.app.ILocaleManager"},
    {"dropbox", "com.android.internal.os.IDropBoxManagerService"},
    {"servicediscovery", "android.net.nsd.INsdManager"},
  };

  static void put(String name, IInterface s) {
    all.put(name, s.asBinder());
  }

  @SuppressWarnings("unchecked")
  static void installApp(Packages pkgs, Activities acts) {
    put("activity", Fake.service(IActivityManager.class, acts.new AM()));
    put("activity_task", Fake.service(IActivityTaskManager.class, acts.new ATM()));
    put("package", Fake.service(IPackageManager.class, pkgs.new Impl()));
  }

  @SuppressWarnings("unchecked")
  static void install() {
    put("window", Windows.service());
    put("display", Screen.service());
    for (Map.Entry<String, Object> e : Impls.all().entrySet()) {
      // Services with some behaviour of ours: name -> impl; the interface comes from DEFAULTS.
      String iface = null;
      for (String[] d : DEFAULTS) if (d[0].equals(e.getKey())) iface = d[1];
      if (iface == null) continue;
      try {
        put(e.getKey(), Fake.service((Class<IInterface>) Class.forName(iface), e.getValue()));
      } catch (ClassNotFoundException x) {
        Fake.log("no interface " + iface);
      }
    }
    for (String[] d : DEFAULTS) {
      if (d[1] == null || all.containsKey(d[0])) continue;
      try {
        put(d[0], Fake.service((Class<IInterface>) Class.forName(d[1]), null));
      } catch (ClassNotFoundException x) {
        Fake.log("no interface " + d[1]);
      }
    }
  }

  /** First of all: from here on no lookup can reach the binder driver. */
  static void installServiceManager() {
    Fake.set(null, ServiceManager.class, "sServiceManager", Fake.service(IServiceManager.class, new SM()));
  }

  /** IServiceManager: the cache, and a log line for each service nobody provides. */
  public static final class SM {
    public IBinder getService(String name) {
      IBinder b = all.get(name);
      if (b == null) Fake.once("no service " + name);
      return b;
    }

    public IBinder checkService(String name) {
      return getService(name);
    }

    public void addService(Object[] a) {
      all.put((String) a[0], (IBinder) a[1]);
    }

    public String[] listServices(int prio) {
      return all.keySet().toArray(new String[0]);
    }

    public boolean isDeclared(String name) {
      return all.containsKey(name);
    }
  }
}
