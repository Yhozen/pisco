// SPDX-License-Identifier: GPL-2.0-or-later
package fx;

class Statics {
    static StringBuilder log = new StringBuilder();
    static final int CONST = 42;
    static final String SCONST = "const";
    static final long LCONST = 1L << 50;
    static final double DCONST = 2.5;
    static int counter;
    static String nothing;

    static void run() {
        log.append("start;");
        int x = A.a;
        log.append("A.a=").append(x).append(';');
        int y = C.c;
        log.append("C.c=").append(y).append(';');
        D.touch();
        D.touch();
        new E();
        log.append("E.e=").append(E.e).append(';');
        Main.p(log.toString());
        Main.p("consts " + CONST + " " + SCONST + " " + LCONST + " " + DCONST + " " + counter + " " + nothing + " " + Holder.ARR.length + " " + Holder.ARR[2]);
        counter += 5; counter++;
        Main.p("counter " + counter);
        try { Main.p("no " + Bad.v); } catch (ExceptionInInitializerError e) { Main.p("eiie " + (e.getCause() instanceof IllegalStateException) + " " + e.getCause().getMessage()); }
        Main.p("iface " + K.NAME.length() + " " + K.computed);
    }
}

class A {
    static int a;
    static { Statics.log.append("A<clinit>;"); a = B.b + 1; }
}

class B {
    static int b;
    static { Statics.log.append("B<clinit>;"); b = 10; }
}

class C extends B {
    static int c = b * 2;
    static { Statics.log.append("C<clinit>;"); }
}

class D {
    static { Statics.log.append("D<clinit>;"); }
    static void touch() { Statics.log.append("D.touch;"); }
}

class E {
    static int e;
    static { Statics.log.append("E<clinit>;"); e = 5; }
    E() { e++; Statics.log.append("E<init>;"); }
}

class Holder {
    static final int[] ARR = { 10, 20, 30 };
}

class Bad {
    static int v = boom();
    static int boom() { throw new IllegalStateException("bad init"); }
}

interface K {
    String NAME = "kname";
    int computed = Arith.id(77);
}
