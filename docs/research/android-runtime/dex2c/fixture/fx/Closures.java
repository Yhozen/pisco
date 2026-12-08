// SPDX-License-Identifier: GPL-2.0-or-later
package fx;

interface IntOp { int apply(int x); }

interface Maker { Object make(); }

class Counter {
    private int count;
    private final String label;

    Counter(String label) { this.label = label; }

    class Step {
        final int by;
        Step(int by) { this.by = by; }
        void go() { count += by; }
    }

    String show() { return label + "=" + count; }
}

class Closures {
    static int twice(IntOp op, int x) { return op.apply(op.apply(x)); }
    static int sq(int x) { return x * x; }

    static void run() {
        Counter c = new Counter("ctr");
        Counter.Step s = c.new Step(3);
        s.go(); s.go();
        Main.p("inner " + c.show());
        int k = 5;
        IntOp addK = x -> x + k;
        IntOp square = Closures::sq;
        IntOp anon = new IntOp() { public int apply(int x) { return x - 1; } };
        Main.p("lambda " + twice(addK, 1) + " " + twice(square, 3) + " " + twice(anon, 10) + " " + twice(x -> x * 2, 7));
        Runnable r = () -> Main.p("runnable ran " + k);
        r.run();
        Maker m = () -> new Counter("made");
        Main.p("maker " + ((Counter) m.make()).show());
        String prefix = "pre-";
        IntOp len = x -> (prefix + x).length();
        Main.p("capture " + len.apply(12345));
    }
}
