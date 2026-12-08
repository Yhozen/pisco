// SPDX-License-Identifier: GPL-2.0-or-later
// The dex2c fixture: exercises the bytecode semantics a translator must get right and prints the results line by line.
// Its output on the JVM is the oracle for the wasm module's output.
package fx;

public class Main {
    static void p(String s) { System.out.println(s); }

    public static void main(String[] args) {
        p("== arith");
        Arith.run();
        p("== floats");
        Floats.run();
        p("== arrays");
        Arrays1.run();
        p("== switches");
        Switches.run();
        p("== statics");
        Statics.run();
        p("== objects");
        Shapes.run();
        p("== exceptions");
        Exc.run();
        p("== nulls");
        Nulls.run();
        p("== strings");
        Strs.run();
        p("== recursion");
        Rec.run();
        p("== closures");
        Closures.run();
        p("== misc");
        Misc.run();
        p("== done");
    }
}
