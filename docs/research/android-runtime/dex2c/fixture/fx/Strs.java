// SPDX-License-Identifier: GPL-2.0-or-later
package fx;

class Strs {
    static String hex(int v) {
        char[] digits = "0123456789abcdef".toCharArray();
        char[] out = new char[8];
        for (int i = 7; i >= 0; i--) { out[i] = digits[v & 15]; v >>>= 4; }
        return new String(out);
    }

    static void run() {
        String a = "hello", b = "hel" + "lo", c = new StringBuilder("hel").append(Arith.id(1) == 1 ? "lo" : "x").toString();
        // (with a constant "lo", d8 --release folds the builder into the literal "hello" and a == c turns true)
        Main.p("ident " + (a == b) + " " + (a == c) + " " + a.equals(c) + " " + (a == Other.HELLO) + " " + a.hashCode() + " " + "".hashCode());
        Main.p("concat " + 1 + 2L + 'c' + 1.5f + 2.5 + true + null + (Object) "o" + -0.0);
        String u = "é中😀";
        StringBuilder sb = new StringBuilder("utf16");
        for (int i = 0; i < u.length(); i++) sb.append(' ').append((int) u.charAt(i));
        Main.p(sb.toString() + " len " + u.length() + " hash " + u.hashCode());
        Main.p("hex " + hex(0xdeadbeef) + " " + hex(-1) + " " + hex(255));
        String s = "";
        for (int i = 0; i < 5; i++) s += i;
        Main.p("built " + s + " " + s.length() + " " + s.charAt(3) + " " + s.isEmpty() + " " + "".isEmpty());
        Main.p("valueof " + String.valueOf(12) + String.valueOf('z') + String.valueOf(true) + String.valueOf(-7L) + String.valueOf(0.5));
        Main.p("ints " + Integer.MIN_VALUE + " " + Long.MIN_VALUE + " " + Integer.MAX_VALUE + " " + 0 + " " + -0);
    }
}

class Other {
    static final String HELLO = "hello";
}
