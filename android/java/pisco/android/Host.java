// SPDX-License-Identifier: GPL-2.0-or-later
package pisco.android;

import android.graphics.Bitmap;

/** The host interface (launcher/pisco_host.h); the launcher registers these natives. */
public final class Host {
  private Host() {}

  public static final int EV_TOUCH = 1, EV_KEY = 2, EV_TEXT = 3;

  static native int init();
  /** {width, height, dpi}. */
  public static native int[] screen();
  /** An ARGB_8888 bitmap's pixels to the host. */
  public static native void present(Bitmap b);
  /** The next event or null: ints {type, action, keycode, meta}, xy {x, y}; returns the event's text. */
  public static native String poll(int[] ints, float[] xy);
  public static native int eventFd();
  public static native void log(int priority, String tag, String msg);
  public static native long timeNs();
}
