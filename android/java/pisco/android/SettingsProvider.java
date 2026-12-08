// SPDX-License-Identifier: GPL-2.0-or-later
package pisco.android;

import android.app.ContentProviderHolder;
import android.content.IContentProvider;
import android.content.pm.ApplicationInfo;
import android.content.pm.ProviderInfo;
import android.os.Bundle;
import android.provider.Settings;
import java.util.HashMap;
import java.util.Map;

/** The settings provider (Settings.System, Secure, Global) as a content provider answering call(): a fixed table. */
public final class SettingsProvider {
  private SettingsProvider() {}

  static final Map<String, String> values = new HashMap<>();

  static {
    values.put("secure/android_id", "5049534f00000001");
    values.put("secure/default_input_method", "pisco/.Ime");
    values.put("secure/enabled_input_methods", "pisco/.Ime");
    values.put("global/device_provisioned", "1");
    values.put("secure/user_setup_complete", "1");
    values.put("global/development_settings_enabled", "0");
    values.put("global/adb_enabled", "0");
    values.put("system/time_12_24", "24");
    values.put("global/auto_time", "1");
  }

  static ContentProviderHolder holder;

  static synchronized ContentProviderHolder holder() {
    if (holder == null) {
      ProviderInfo pi = new ProviderInfo();
      pi.authority = Settings.AUTHORITY;
      pi.packageName = "com.android.providers.settings";
      pi.name = "com.android.providers.settings.SettingsProvider";
      pi.applicationInfo = new ApplicationInfo();
      pi.applicationInfo.packageName = pi.packageName;
      pi.applicationInfo.uid = 1000;
      pi.exported = true;
      holder = new ContentProviderHolder(pi);
      holder.provider = Fake.service(IContentProvider.class, new Impl());
      holder.noReleaseNeeded = true;
    }
    return holder;
  }

  public static final class Impl {
    public Bundle call(Object[] a) {
      // call(AttributionSource, authority, method, arg, extras), or (authority, method, arg, extras).
      int o = a.length == 5 ? 2 : 1;
      String method = (String) a[o];
      String arg = (String) a[o + 1];
      Bundle b = new Bundle();
      if (method != null && method.startsWith("GET_")) {
        String key = method.substring(4).toLowerCase(java.util.Locale.ROOT) + "/" + arg;
        String v = values.get(key);
        if (v == null) Fake.once("setting not set: " + key);
        b.putString(Settings.NameValueTable.VALUE, v);
        return b;
      }
      if (method != null && method.startsWith("PUT_")) {
        String key = method.substring(4).toLowerCase(java.util.Locale.ROOT) + "/" + arg;
        Bundle extras = (Bundle) a[o + 2];
        values.put(key, extras == null ? null : extras.getString(Settings.NameValueTable.VALUE));
        return b;
      }
      if (method != null && method.startsWith("LIST_")) {
        // DeviceConfig and friends: name -> value for a prefix; none are set.
        b.putSerializable(Settings.NameValueTable.VALUE, new HashMap<String, String>());
        return b;
      }
      Fake.once("settings call " + method);
      return b;
    }
  }
}
