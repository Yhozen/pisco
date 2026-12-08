// SPDX-License-Identifier: GPL-2.0-or-later
package fx;

class MyEx extends Exception {
    final int code;
    MyEx(String m, int code) { super(m); this.code = code; }
}

class Exc {
    static StringBuilder trail = new StringBuilder();

    static int deep(int n) throws MyEx {
        trail.append('d').append(n);
        if (n == 0) throw new MyEx("bottom", 7);
        try {
            return deep(n - 1) + 1;
        } finally {
            trail.append('f').append(n);
        }
    }

    static int tryFinallyReturn() {
        int x = 1;
        try { x = 2; return x; } finally { x = 3; trail.append("[fin x=").append(x).append(']'); }
    }

    static String nested(int k) {
        try {
            try {
                if (k == 0) throw new IllegalArgumentException("iae");
                if (k == 1) throw new IllegalStateException("ise");
                if (k == 2) return "plain" + (10 / (k - 2));
                return "none";
            } catch (IllegalArgumentException e) {
                return "inner " + e.getMessage();
            } finally {
                trail.append("<f").append(k).append('>');
            }
        } catch (RuntimeException e) {
            return "outer " + e.getMessage();
        }
    }

    static void rethrow() throws MyEx {
        try {
            deep(2);
        } catch (MyEx e) {
            throw new MyEx("wrapped " + e.getMessage(), e.code + 1);
        }
    }

    static void run() {
        try {
            deep(3);
        } catch (MyEx e) {
            Main.p("caught " + e.getMessage() + " code " + e.code + " trail " + trail);
        }
        trail.setLength(0);
        Main.p("tfr " + tryFinallyReturn() + " " + trail);
        trail.setLength(0);
        Main.p("nested " + nested(0) + " | " + nested(1) + " | " + nested(2) + " | " + nested(3) + " trail " + trail);
        try { rethrow(); } catch (MyEx e) { Main.p("rethrow " + e.getMessage() + " " + e.code); }
        try { throw new Error("err"); } catch (Throwable t) { Main.p("throwable " + t.getMessage() + " " + (t instanceof Error)); }
        int loops = 0;
        for (int i = 0; i < 5; i++) {
            try {
                if (i % 2 == 0) throw new RuntimeException("r" + i);
                loops += 10;
            } catch (RuntimeException e) {
                loops += 1;
                continue;
            } finally {
                loops += 100;
            }
            loops += 1000;
        }
        Main.p("loops " + loops);
        try { thrower(null); } catch (NullPointerException e) { Main.p("npe from throw null"); }
        Exception ex = new MyEx(null, 0);
        Main.p("nullmsg " + ex.getMessage() + " " + (ex instanceof Exception));
    }

    static void thrower(RuntimeException e) { throw e; }
}
