// SPDX-License-Identifier: GPL-2.0-or-later
package android.app;

/**
 * W3. Robolectric 4.18.1's ShadowUIModeManager has a private lambda taking this API 34 type; at SDK 33 the class is
 * missing, so reflecting over the shadow (the first time UiModeManager initializes) throws NoClassDefFoundError.
 * This stand-in, found on the classpath by Robolectric's sandbox loader, lets reflection resolve it.
 */
public interface UiModeManager$ContrastChangeListener {
  void onContrastChanged(float contrast);
}
