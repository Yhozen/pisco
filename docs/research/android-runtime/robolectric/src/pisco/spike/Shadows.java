// SPDX-License-Identifier: GPL-2.0-or-later
package pisco.spike;

import android.content.Context;
import android.util.AttributeSet;
import org.robolectric.annotation.Implementation;
import org.robolectric.annotation.Implements;

/**
 * Workarounds, each the smallest that got the app past one stop. Numbered as in results.md.
 * Most stand in for the app's native (bionic) libraries, which cannot load in a desktop JVM.
 */
public final class Shadows {
  private Shadows() {}

  /**
   * W1. pl.droidsonroids.gif.GifImageView's constructor decodes its GIF through GifInfoHandle, whose static
   * initializer extracts libpl_droidsonroids_gif.so from the APK (ReLinker) and System.load()s it. Keep the
   * ImageView super-constructor, skip the GIF part: the view stays an empty ImageView.
   */
  @Implements(className = "pl.droidsonroids.gif.GifImageView", isInAndroidSdk = false)
  public static class GifImageView extends org.robolectric.shadows.ShadowView {
    @Implementation protected void __constructor__(Context c, AttributeSet a) {}
    @Implementation protected void __constructor__(Context c, AttributeSet a, int s) {}
    @Implementation protected void __constructor__(Context c, AttributeSet a, int s, int r) {}
  }

  /** Calls the app made into its own native libraries, in order (method and argument summary). */
  public static final java.util.List<String> NATIVE_CALLS = java.util.Collections.synchronizedList(new java.util.ArrayList<>());

  static Object called(String m, Object... args) {
    StringBuilder s = new StringBuilder(m).append('(');
    for (int i = 0; i < args.length; i++) {
      Object a = args[i];
      String v = a == null ? "null" : a instanceof String ? "String[" + ((String) a).length() + "]" : a.getClass().getSimpleName();
      s.append(i == 0 ? "" : ", ").append(v);
    }
    NATIVE_CALLS.add(s.append(')').toString());
    return null;
  }

  /*
   * W2. The app's own native library (its licence and string-decoding code) is loaded by a class of the app's in its
   * static initializer, which the launcher activity's onCreate touches first. The stand-in used is a shadow of that
   * class (@Implements(className = "<the class>", isInAndroidSdk = false)): an empty __staticInitializer__ and each
   * native returning called(name, args...) (null; void for the void ones), named in Harness's @Config. It names the
   * app's classes and natives, so it is not kept here: add one for the app at hand.
   */
}
