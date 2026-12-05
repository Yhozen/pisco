// SPDX-License-Identifier: GPL-2.0-or-later
package pisco.android;

import android.view.View;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputConnection;
import com.android.internal.inputmethod.InputBindResult;

/**
 * The input method, as a soft keyboard would act: text from the host is committed through the focused editor's own
 * InputConnection (the one the framework's IME connection wraps), on the main thread.
 */
public final class Ime {
  private Ime() {}

  static void commit(String text) {
    Windows.Win w = Windows.focused;
    View root = w == null || w.root == null ? null : w.root.getView();
    View v = root == null ? null : root.findFocus();
    if (v == null || !v.onCheckIsTextEditor()) {
      Fake.log("text, but no editor has focus: " + text);
      return;
    }
    InputConnection ic = v.onCreateInputConnection(new EditorInfo());
    if (ic == null) {
      Fake.log("text, but the editor gives no input connection");
      return;
    }
    ic.beginBatchEdit();
    ic.commitText(text, 1);
    ic.endBatchEdit();
  }

  /** IInputMethodManager: there is no IME process; the app's own connection is used (commit above). */
  public static final class Manager {
    public InputBindResult startInputOrWindowGainedFocus(Object[] a) {
      return InputBindResult.NO_IME;
    }

    public boolean showSoftInput(Object[] a) {
      return true;
    }

    public boolean hideSoftInput(Object[] a) {
      return true;
    }
  }
}
