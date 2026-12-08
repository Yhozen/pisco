// SPDX-License-Identifier: GPL-2.0-or-later
package pisco.android;

import android.app.WindowConfiguration;
import android.content.res.Configuration;
import android.graphics.Rect;
import android.hardware.display.IDisplayManager;
import android.os.LocaleList;
import android.util.DisplayMetrics;
import android.view.Display;
import android.view.DisplayInfo;
import android.view.Surface;
import java.util.Locale;

/** The one display: its size and density come from the host; the display manager service and the configuration. */
public final class Screen {
  private Screen() {}

  static int width, height, dpi;

  static void init() {
    int[] s = Host.screen();
    width = s[0];
    height = s[1];
    dpi = s[2];
    // DisplayMetrics reads the density from ro.sf.lcd_density once; the host's wins.
    try {
      for (String f : new String[] {"DENSITY_DEVICE", "DENSITY_DEVICE_STABLE"}) {
        java.lang.reflect.Field fl = DisplayMetrics.class.getDeclaredField(f);
        fl.setAccessible(true);
        fl.setInt(null, dpi);
      }
    } catch (ReflectiveOperationException e) {
      Fake.log("density not set: " + e);
    }
  }

  static int dp(int px) {
    return px * DisplayMetrics.DENSITY_DEFAULT / dpi;
  }

  public static DisplayInfo info() {
    DisplayInfo i = new DisplayInfo();
    i.layerStack = 0;
    i.flags = Display.FLAG_SECURE | Display.FLAG_SUPPORTS_PROTECTED_BUFFERS | Display.FLAG_TRUSTED;
    i.type = Display.TYPE_INTERNAL;
    i.displayId = Display.DEFAULT_DISPLAY;
    i.name = "PISCO";
    i.uniqueId = "local:0";
    i.appWidth = i.logicalWidth = i.largestNominalAppWidth = width;
    i.appHeight = i.logicalHeight = i.largestNominalAppHeight = height;
    i.smallestNominalAppWidth = Math.min(width, height);
    i.smallestNominalAppHeight = Math.min(width, height);
    i.largestNominalAppWidth = Math.max(width, height);
    i.largestNominalAppHeight = Math.max(width, height);
    i.rotation = Surface.ROTATION_0;
    i.modeId = i.defaultModeId = 1;
    i.supportedModes = new Display.Mode[] {new Display.Mode(1, width, height, 60f)};
    i.supportedColorModes = new int[] {0};
    i.userDisabledHdrTypes = new int[0];
    i.logicalDensityDpi = dpi;
    i.physicalXDpi = i.physicalYDpi = dpi;
    i.appVsyncOffsetNanos = 0;
    i.presentationDeadlineNanos = 16_666_666;
    i.state = Display.STATE_ON;
    i.ownerUid = 0;
    i.brightnessMinimum = 0f;
    i.brightnessMaximum = 1f;
    i.brightnessDefault = 0.5f;
    return i;
  }

  /** The global configuration, as the window manager would compute it for this display. */
  public static Configuration config() {
    Configuration c = new Configuration();
    c.setToDefaults();
    int wdp = dp(width), hdp = dp(height);
    c.screenWidthDp = wdp;
    c.screenHeightDp = hdp;
    c.smallestScreenWidthDp = Math.min(wdp, hdp);
    c.densityDpi = dpi;
    c.orientation = width > height ? Configuration.ORIENTATION_LANDSCAPE : Configuration.ORIENTATION_PORTRAIT;
    int layout = Configuration.SCREENLAYOUT_SIZE_XLARGE | Configuration.SCREENLAYOUT_LONG_YES;
    layout = Configuration.reduceScreenLayout(layout, Math.max(wdp, hdp), Math.min(wdp, hdp));
    c.screenLayout = layout | Configuration.SCREENLAYOUT_LAYOUTDIR_LTR | Configuration.SCREENLAYOUT_ROUND_NO;
    c.uiMode = Configuration.UI_MODE_TYPE_NORMAL | Configuration.UI_MODE_NIGHT_NO;
    c.touchscreen = Configuration.TOUCHSCREEN_FINGER;
    c.keyboard = Configuration.KEYBOARD_NOKEYS;
    c.keyboardHidden = Configuration.KEYBOARDHIDDEN_YES;
    c.hardKeyboardHidden = Configuration.HARDKEYBOARDHIDDEN_YES;
    c.navigation = Configuration.NAVIGATION_NONAV;
    c.navigationHidden = Configuration.NAVIGATIONHIDDEN_YES;
    c.fontScale = 1f;
    c.setLocales(new LocaleList(Locale.US));
    c.colorMode = Configuration.COLOR_MODE_WIDE_COLOR_GAMUT_NO | Configuration.COLOR_MODE_HDR_NO;
    Rect r = new Rect(0, 0, width, height);
    WindowConfiguration w = c.windowConfiguration;
    w.setBounds(r);
    w.setAppBounds(r);
    w.setMaxBounds(r);
    w.setWindowingMode(WindowConfiguration.WINDOWING_MODE_FULLSCREEN);
    w.setDisplayWindowingMode(WindowConfiguration.WINDOWING_MODE_FULLSCREEN);
    w.setRotation(Surface.ROTATION_0);
    c.seq = 1;
    return c;
  }

  /** IDisplayManager. */
  public static final class DisplayManager {
    public DisplayInfo getDisplayInfo(int id) {
      return id == Display.DEFAULT_DISPLAY ? info() : null;
    }

    public int[] getDisplayIds(boolean includeDisabled) {
      return new int[] {Display.DEFAULT_DISPLAY};
    }

    public int[] getDisplayIds() {
      return new int[] {Display.DEFAULT_DISPLAY};
    }

    public int getPreferredWideGamutColorSpaceId() {
      return android.graphics.ColorSpace.Named.SRGB.ordinal();
    }

    public float getBrightness(int id) {
      return 0.5f;
    }
  }

  static IDisplayManager service() {
    return Fake.service(IDisplayManager.class, new DisplayManager());
  }
}
