// SPDX-License-Identifier: GPL-2.0-or-later
package fx;

class Switches {
    static String packed(int x) {
        switch (x) {
            case 0: return "zero";
            case 1: return "one";
            case 2: return "two";
            case 3: return "three";
            case 4: return "four";
            case 5: return "five";
            default: return "many";
        }
    }

    static int sparse(int x) {
        switch (x) {
            case -1000000: return 1;
            case -7: return 2;
            case 10: return 3;
            case 1000: return 4;
            case 65536: return 5;
            case Integer.MAX_VALUE: return 6;
            case Integer.MIN_VALUE: return 7;
            default: return 0;
        }
    }

    static int byString(String s) {
        switch (s) {
            case "alpha": return 1;
            case "beta": return 2;
            case "Aa": return 3;
            case "BB": return 4;
            default: return -1;
        }
    }

    static void run() {
        StringBuilder sb = new StringBuilder("packed");
        for (int i = -1; i < 8; i++) sb.append(' ').append(packed(i));
        Main.p(sb.toString());
        int[] keys = { -1000000, -7, 10, 1000, 65536, Integer.MAX_VALUE, Integer.MIN_VALUE, 0, 11 };
        sb = new StringBuilder("sparse");
        for (int k : keys) sb.append(' ').append(sparse(k));
        Main.p(sb.toString());
        Main.p("strsw " + byString("alpha") + byString("beta") + byString("Aa") + byString("BB") + byString("gamma"));
        int fall = 0;
        for (int i = 0; i < 4; i++) {
            switch (i) {
                case 0: fall += 1;
                case 1: fall += 10; break;
                case 2: fall += 100;
                default: fall += 1000;
            }
        }
        Main.p("fall " + fall);
    }
}
