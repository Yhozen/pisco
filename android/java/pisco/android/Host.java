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

  // Video the host decodes (pisco_host.h; registered by the launcher's media.c): -1 if the host decodes none.
  static native int videoOpen(String mime, int width, int height);
  /** An access unit, len bytes at off in a direct buffer. */
  static native void videoQueue(int id, java.nio.ByteBuffer data, int off, int len, long ptsUs);
  /** The frame for ptsUs as RGBA into a direct buffer of width x height x 4 bytes: false if none yet. */
  static native boolean videoFrame(int id, long ptsUs, java.nio.ByteBuffer rgba);
  static native void videoFlush(int id);
  static native void videoClose(int id);
  /** The video the host decodes: 1 H.264, 2 HEVC. */
  static native int videoCodecs();

  // AAC the host decodes: -1 if it decodes none. csd: the AudioSpecificConfig, len bytes of a direct buffer, or null.
  static native int adecOpen(int rate, int channels, java.nio.ByteBuffer csd, int len);
  /** A raw AAC frame, len bytes at off in a direct buffer. */
  static native void adecQueue(int id, java.nio.ByteBuffer data, int off, int len, long ptsUs);
  /** Up to cap bytes of the 16-bit PCM decoded so far into a direct buffer: the bytes, 0 if none yet. */
  static native int adecPcm(int id, java.nio.ByteBuffer pcm, int cap);
  static native void adecFlush(int id);
  static native void adecClose(int id);
}
