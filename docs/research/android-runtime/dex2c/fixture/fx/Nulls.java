// SPDX-License-Identifier: GPL-2.0-or-later
package fx;

class Nulls {
    int f;
    int get() { return f; }

    static Nulls none() { return null; }

    static void run() {
        Nulls n = none();
        int caught = 0;
        try { Main.p("no " + n.f); } catch (NullPointerException e) { caught++; }
        try { n.f = 3; } catch (NullPointerException e) { caught++; }
        try { Main.p("no " + n.get()); } catch (NullPointerException e) { caught++; }
        int[] arr = null;
        try { Main.p("no " + arr[0]); } catch (NullPointerException e) { caught++; }
        try { Main.p("no " + arr.length); } catch (NullPointerException e) { caught++; }
        try { synchronized (n) { Main.p("no"); } } catch (NullPointerException e) { caught++; }
        String s = null;
        try { Main.p("no " + s.length()); } catch (NullPointerException e) { caught++; }
        Main.p("npes " + caught);
        Object o = null;
        Main.p("nullops " + (o instanceof String) + " " + ((String) o) + " " + (o == null) + " " + s + " " + ("x" + null));
        Nulls ok = new Nulls();
        synchronized (ok) { ok.f = 9; }
        Main.p("sync " + ok.get() + " " + syncStatic());
    }

    static synchronized int syncStatic() { return 5; }
}
