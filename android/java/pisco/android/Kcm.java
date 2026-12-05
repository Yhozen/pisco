// SPDX-License-Identifier: GPL-2.0-or-later
package pisco.android;

import android.os.Parcel;
import android.view.InputDevice;
import android.view.KeyCharacterMap;
import android.view.KeyEvent;
import java.io.BufferedReader;
import java.io.FileReader;
import java.util.ArrayList;
import java.util.List;

/**
 * The virtual keyboard's key character map, read from the image's /system/usr/keychars/Virtual.kcm here (the input
 * service would have) and handed to the framework as the parcel libinput's KeyCharacterMap::readFromParcel reads:
 * name (C string), type, overlay flag, keys {code, label, number, behaviours {1, meta, char, fallback, replace}..., 0},
 * then two empty code maps.
 */
public final class Kcm {
  private Kcm() {}

  static final class Behavior {
    int meta, ch, fallback, replace;
  }

  static final class Key {
    int code, label, number;
    final List<Behavior> behaviors = new ArrayList<>();
  }

  static KeyCharacterMap map;
  static InputDevice device;

  static synchronized InputDevice virtualKeyboard() {
    if (device == null) {
      KeyCharacterMap m;
      try {
        m = load("/system/usr/keychars/Virtual.kcm");
      } catch (Exception e) {
        Fake.log("Virtual.kcm: " + e + "; an empty map instead");
        m = KeyCharacterMap.obtainEmptyMap(KeyCharacterMap.VIRTUAL_KEYBOARD);
      }
      map = m;
      device = new InputDevice(KeyCharacterMap.VIRTUAL_KEYBOARD, 0, 0, "Virtual", 0, 0, "virtual", false,
          InputDevice.SOURCE_KEYBOARD | InputDevice.SOURCE_DPAD, InputDevice.KEYBOARD_TYPE_ALPHABETIC, m,
          false, false, false, false, false);
    }
    return device;
  }

  static KeyCharacterMap load(String path) throws Exception {
    List<Key> keys = new ArrayList<>();
    int type = 1;
    try (BufferedReader r = new BufferedReader(new FileReader(path))) {
      StringBuilder all = new StringBuilder();
      String line;
      while ((line = r.readLine()) != null) {
        int h = commentAt(line);
        all.append(h >= 0 ? line.substring(0, h) : line).append('\n');
      }
      Tok t = new Tok(all.toString());
      while (t.more()) {
        String w = t.word();
        if (w.equals("type")) {
          String ty = t.word();
          type = ty.equals("NUMERIC") ? 1 : ty.equals("PREDICTIVE") ? 2 : ty.equals("ALPHA") ? 3 : ty.equals("FULL") ? 4
              : ty.equals("SPECIAL_FUNCTION") ? 5 : 1;
        } else if (w.equals("key")) {
          Key k = new Key();
          k.code = KeyEvent.keyCodeFromString("KEYCODE_" + t.word());
          t.expect('{');
          while (!t.peek('}')) {
            List<Integer> metas = new ArrayList<>();
            String prop = null;
            do {
              String mods = t.word();
              if (mods.equals("label") || mods.equals("number")) prop = mods;
              else metas.add(meta(mods));
            } while (t.peek(',') && t.skip());
            t.expect(':');
            if (prop != null) {
              int c = t.character();
              if (prop.equals("label")) k.label = c;
              else k.number = c;
              continue;
            }
            Behavior b = new Behavior();
            // Actions: a character or none, and/or fallback KEY, replace KEY.
            for (;;) {
              if (t.peekQuote()) {
                b.ch = t.character();
                continue;
              }
              String act = t.peekWord();
              if (act.equals("none")) {
                t.word();
              } else if (act.equals("fallback")) {
                t.word();
                b.fallback = KeyEvent.keyCodeFromString("KEYCODE_" + t.word());
              } else if (act.equals("replace")) {
                t.word();
                b.replace = KeyEvent.keyCodeFromString("KEYCODE_" + t.word());
              } else {
                break;
              }
            }
            for (int m : metas) {
              Behavior x = new Behavior();
              x.meta = m;
              x.ch = b.ch;
              x.fallback = b.fallback;
              x.replace = b.replace;
              k.behaviors.add(0, x); // the parser prepends: the last declared is tried first
            }
          }
          t.expect('}');
          keys.add(k);
        }
      }
    }
    Parcel p = Parcel.obtain();
    p.writeInt(KeyCharacterMap.VIRTUAL_KEYBOARD); // device id
    p.writeInt(1); // a map follows
    p.writeInt(0); // name: "" as a C string, padded
    p.writeInt(type);
    p.writeInt(0); // no layout overlay
    p.writeInt(keys.size());
    for (Key k : keys) {
      p.writeInt(k.code);
      p.writeInt(k.label);
      p.writeInt(k.number);
      for (Behavior b : k.behaviors) {
        p.writeInt(1);
        p.writeInt(b.meta);
        p.writeInt(b.ch);
        p.writeInt(b.fallback);
        p.writeInt(b.replace);
      }
      p.writeInt(0);
    }
    p.writeInt(0); // keys by scan code
    p.writeInt(0); // keys by usage code
    p.setDataPosition(0);
    KeyCharacterMap m = KeyCharacterMap.CREATOR.createFromParcel(p);
    p.recycle();
    if (m.get(KeyEvent.KEYCODE_A, 0) != 'a') throw new IllegalStateException("parcel not understood");
    return m;
  }

  static int commentAt(String line) {
    boolean q = false;
    for (int i = 0; i < line.length(); i++) {
      char c = line.charAt(i);
      if (c == '\'' && (i == 0 || line.charAt(i - 1) != '\\')) q = !q;
      if (c == '#' && !q) return i;
    }
    return -1;
  }

  static int meta(String mods) {
    int m = 0;
    for (String s : mods.split("\\+")) {
      switch (s) {
        case "base": break;
        case "shift": m |= KeyEvent.META_SHIFT_ON; break;
        case "lshift": m |= KeyEvent.META_SHIFT_LEFT_ON; break;
        case "rshift": m |= KeyEvent.META_SHIFT_RIGHT_ON; break;
        case "alt": m |= KeyEvent.META_ALT_ON; break;
        case "lalt": m |= KeyEvent.META_ALT_LEFT_ON; break;
        case "ralt": m |= KeyEvent.META_ALT_RIGHT_ON; break;
        case "ctrl": m |= KeyEvent.META_CTRL_ON; break;
        case "lctrl": m |= KeyEvent.META_CTRL_LEFT_ON; break;
        case "rctrl": m |= KeyEvent.META_CTRL_RIGHT_ON; break;
        case "meta": m |= KeyEvent.META_META_ON; break;
        case "lmeta": m |= KeyEvent.META_META_LEFT_ON; break;
        case "rmeta": m |= KeyEvent.META_META_RIGHT_ON; break;
        case "sym": m |= KeyEvent.META_SYM_ON; break;
        case "fn": m |= KeyEvent.META_FUNCTION_ON; break;
        case "capslock": m |= KeyEvent.META_CAPS_LOCK_ON; break;
        case "numlock": m |= KeyEvent.META_NUM_LOCK_ON; break;
        case "scrolllock": m |= KeyEvent.META_SCROLL_LOCK_ON; break;
        default: throw new IllegalArgumentException("modifier " + s);
      }
    }
    return m;
  }

  /** A tokenizer for the .kcm format: words, punctuation, quoted characters. */
  static final class Tok {
    final String s;
    int i;

    Tok(String s) {
      this.s = s;
    }

    void ws() {
      while (i < s.length() && Character.isWhitespace(s.charAt(i))) i++;
    }

    boolean more() {
      ws();
      return i < s.length();
    }

    boolean peek(char c) {
      ws();
      return i < s.length() && s.charAt(i) == c;
    }

    boolean peekQuote() {
      return peek('\'');
    }

    boolean skip() {
      i++;
      return true;
    }

    void expect(char c) {
      if (!peek(c)) throw new IllegalStateException("expected " + c + " at " + i);
      i++;
    }

    String word() {
      ws();
      int b = i;
      while (i < s.length() && (Character.isLetterOrDigit(s.charAt(i)) || s.charAt(i) == '_' || s.charAt(i) == '+')) i++;
      if (b == i) throw new IllegalStateException("word expected at " + i);
      return s.substring(b, i);
    }

    String peekWord() {
      int save = i;
      try {
        return word();
      } catch (IllegalStateException e) {
        return "";
      } finally {
        i = save;
      }
    }

    int character() {
      expect('\'');
      char c = s.charAt(i++);
      int v = c;
      if (c == '\\') {
        char e = s.charAt(i++);
        switch (e) {
          case 'n': v = '\n'; break;
          case 't': v = '\t'; break;
          case '\\': v = '\\'; break;
          case '\'': v = '\''; break;
          case '"': v = '"'; break;
          case 'u': v = Integer.parseInt(s.substring(i, i + 4), 16); i += 4; break;
          default: v = e;
        }
      }
      expect('\'');
      return v;
    }
  }
}
