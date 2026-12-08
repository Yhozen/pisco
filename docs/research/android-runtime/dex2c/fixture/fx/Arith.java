// SPDX-License-Identifier: GPL-2.0-or-later
package fx;

class Arith {
    static int zero() { return 0; }
    static int id(int x) { return x; }
    static long idl(long x) { return x; }

    static void run() {
        int a = 7, b = -3, mn = Integer.MIN_VALUE, mx = Integer.MAX_VALUE;
        Main.p("add " + (a + b) + " " + (mx + 1) + " " + (mn - 1));
        Main.p("mul " + (a * b) + " " + (mx * mx) + " " + (mn * -1));
        Main.p("div " + (a / b) + " " + (-a / 2) + " " + (mn / id(-1)) + " " + (a % b) + " " + (-a % 3) + " " + (mn % id(-1)));
        Main.p("lit " + (a / 2) + " " + (a % 4) + " " + (a * 1000) + " " + (300 - a) + " " + (a & 0x7fff) + " " + (a ^ 99));
        try { Main.p("divz " + (a / zero())); } catch (ArithmeticException e) { Main.p("divz caught " + e.getMessage()); }
        try { Main.p("remz " + (a % zero())); } catch (ArithmeticException e) { Main.p("remz caught " + e.getMessage()); }
        try { Main.p("ldivz " + (5L / (long) zero())); } catch (ArithmeticException e) { Main.p("ldivz caught " + e.getMessage()); }
        int s = id(33), s2 = id(-1);
        Main.p("shift " + (1 << s) + " " + (-1 >> s) + " " + (-1 >>> 28) + " " + (-16 >> 2) + " " + (1 << s2) + " " + (mn >>> s2));
        long la = 0x123456789abcdefL, lmn = Long.MIN_VALUE;
        Main.p("long " + (la + la) + " " + (la * 31) + " " + (la / 1000) + " " + (la % 1000) + " " + (-la / 7));
        Main.p("lmin " + (lmn / idl(-1)) + " " + (lmn % idl(-1)) + " " + (lmn - 1) + " " + (Long.MAX_VALUE + 1));
        long ls = id(65);
        Main.p("lshift " + (1L << ls) + " " + (-1L >>> 60) + " " + (lmn >> 63) + " " + (la << 40) + " " + (1L << id(-1)));
        Main.p("lbits " + (la & 0xff00ff00ff00L) + " " + (la | 1) + " " + (la ^ -1L) + " " + (~la));
        Main.p("lcmp " + cmp(1L, 2L) + " " + cmp(lmn, Long.MAX_VALUE) + " " + cmp(5L, 5L));
        byte by = (byte) 200; short sh = (short) 70000; char ch = (char) -1;
        Main.p("narrow " + by + " " + sh + " " + (int) ch + " " + (byte) -129 + " " + (short) mn + " " + (int) (char) 65601);
        by += 100; ch += 2; sh *= 3;
        Main.p("compound " + by + " " + (int) ch + " " + sh);
        Main.p("i2l " + (long) mn + " " + (int) la + " " + (int) 0x80000000L + " " + (long) (a * b));
        Main.p("neg " + (-mn) + " " + (-lmn) + " " + (~a) + " " + (-(long) a));
        int acc = 0;
        for (int i = 0; i < 100; i++) acc = acc * 31 + i;
        Main.p("loop " + acc);
        boolean t = a > b, f = a < b;
        Main.p("bool " + t + " " + f + " " + (t & f) + " " + (t | f) + " " + (t ^ f) + " " + !t);
        char c2 = 'A'; c2++;
        Main.p("char " + c2 + " " + (char) (c2 + 1) + " " + (c2 + 1));
    }

    static int cmp(long x, long y) { return x < y ? -1 : (x == y ? 0 : 1); }
}
