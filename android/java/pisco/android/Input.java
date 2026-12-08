// SPDX-License-Identifier: GPL-2.0-or-later
package pisco.android;

import android.os.SystemClock;
import android.view.InputDevice;
import android.view.KeyCharacterMap;
import android.view.KeyEvent;
import android.view.MotionEvent;
import java.util.List;

/**
 * Input from the host: polled on the main looper, given to the window under the touch (or the focused window, for
 * keys) through ViewRootImpl.dispatchInputEvent, so the framework's input stages run as for an event from the
 * input dispatcher. Text goes to the input method (Ime).
 */
public final class Input {
  private Input() {}

  static final int POLL_MS = 16;
  static Windows.Win touchTarget;
  static long downTime;
  static final int[] ints = new int[4];
  /** Modifier keys held, as the input reader tracks them. */
  static int metaState;

  static int modifier(int code) {
    switch (code) {
      case KeyEvent.KEYCODE_SHIFT_LEFT: return KeyEvent.META_SHIFT_LEFT_ON;
      case KeyEvent.KEYCODE_SHIFT_RIGHT: return KeyEvent.META_SHIFT_RIGHT_ON;
      case KeyEvent.KEYCODE_ALT_LEFT: return KeyEvent.META_ALT_LEFT_ON;
      case KeyEvent.KEYCODE_ALT_RIGHT: return KeyEvent.META_ALT_RIGHT_ON;
      case KeyEvent.KEYCODE_CTRL_LEFT: return KeyEvent.META_CTRL_LEFT_ON;
      case KeyEvent.KEYCODE_CTRL_RIGHT: return KeyEvent.META_CTRL_RIGHT_ON;
      case KeyEvent.KEYCODE_META_LEFT: return KeyEvent.META_META_LEFT_ON;
      case KeyEvent.KEYCODE_META_RIGHT: return KeyEvent.META_META_RIGHT_ON;
      default: return 0;
    }
  }

  static int normalized() {
    return KeyEvent.normalizeMetaState(metaState);
  }
  static final float[] xy = new float[2];

  static void begin() {
    Main.handler().post(Input::pump);
  }

  static void pump() {
    String text;
    while ((text = Host.poll(ints, xy)) != null) {
      try {
        deliver(ints[0], ints[1], xy[0], xy[1], ints[2], ints[3], text);
      } catch (RuntimeException e) {
        Fake.log("input: " + e);
      }
    }
    Main.handler().postDelayed(Input::pump, POLL_MS);
  }

  static void deliver(int type, int action, float x, float y, int keycode, int meta, String text) {
    long now = SystemClock.uptimeMillis();
    if (type == Host.EV_TOUCH) {
      if (action == MotionEvent.ACTION_DOWN) {
        touchTarget = null;
        List<Windows.Win> l = Windows.sorted();
        for (int i = l.size() - 1; i >= 0; i--) {
          Windows.Win w = l.get(i);
          if (w.touchable() && w.root != null && w.frame.contains((int) x, (int) y)) {
            touchTarget = w;
            break;
          }
          // A modal window takes the touches outside it too.
          if (w.touchable() && (w.attrs.flags & android.view.WindowManager.LayoutParams.FLAG_NOT_TOUCH_MODAL) == 0
              && w.layer() >= 1 && w.attrs.type != android.view.WindowManager.LayoutParams.TYPE_TOAST) {
            touchTarget = w;
            break;
          }
        }
        downTime = now;
      }
      Windows.Win w = touchTarget;
      if (w == null) return;
      MotionEvent e = MotionEvent.obtain(downTime, now, action, x - w.frame.left, y - w.frame.top, 0);
      e.setSource(InputDevice.SOURCE_TOUCHSCREEN);
      w.root.dispatchInputEvent(e);
      if (action == MotionEvent.ACTION_UP) touchTarget = null;
    } else if (type == Host.EV_KEY) {
      Windows.Win w = Windows.focused;
      int m = modifier(keycode);
      if (m != 0) metaState = action == KeyEvent.ACTION_DOWN ? metaState | m : metaState & ~m;
      if (w == null || w.root == null) return;
      KeyEvent e = new KeyEvent(now, now, action, keycode, 0, meta | normalized(), KeyCharacterMap.VIRTUAL_KEYBOARD, 0,
          KeyEvent.FLAG_FROM_SYSTEM, InputDevice.SOURCE_KEYBOARD);
      w.root.dispatchInputEvent(e);
    } else if (type == Host.EV_TEXT) {
      // After the key events before it, which ViewRootImpl has queued on this looper.
      Main.handler().post(() -> Ime.commit(text));
    }
  }

  /** IInputManager. */
  public static final class Manager {
    public int[] getInputDeviceIds() {
      return new int[] {KeyCharacterMap.VIRTUAL_KEYBOARD};
    }

    public InputDevice getInputDevice(int id) {
      return id == KeyCharacterMap.VIRTUAL_KEYBOARD ? Kcm.virtualKeyboard() : null;
    }

    public boolean injectInputEvent(Object[] a) {
      Main.handler().post(() -> {
        android.view.InputEvent ev = (android.view.InputEvent) a[0];
        Windows.Win w = Windows.focused;
        if (w != null && w.root != null) w.root.dispatchInputEvent(ev);
      });
      return true;
    }
  }
}
