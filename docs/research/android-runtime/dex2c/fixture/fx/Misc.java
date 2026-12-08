// SPDX-License-Identifier: GPL-2.0-or-later
package fx;

interface Many { long sum(int a, long b, int c, double d, int e, float f, Object g); }

class Misc implements Many {
    static boolean sz; static byte sb; static char sc; static short ss; static long sl; static float sf; static double sd;
    static Object so;
    int base = 3;

    static long manyStatic(int a, long b, int c, double d, int e, float f, Object g) {
        return a + b + c + (long) d + e + (long) f + (g == null ? 0 : 1);
    }
    private long manyDirect(int a, long b, int c, double d, int e, float f, Object g) { return manyStatic(a, b, c, d, e, f, g) * base; }
    long manyVirtual(int a, long b, int c, double d, int e, float f, Object g) { return manyDirect(a, b, c, d, e, f, g) + 1; }
    public long sum(int a, long b, int c, double d, int e, float f, Object g) { return manyVirtual(a, b, c, d, e, f, g) - 1; }

    static int ops(int x, int y) {
        int r = 100 - x;           // rsub
        r += y * 7; r -= x / 3; r *= 3; r /= 2; r %= 1000; r &= 0xfff; r |= 0x10; r ^= y; r <<= 2; r >>= 1; r >>>= 1;
        r += x << y; r += x >> y; r += x >>> y; r += -x; r += ~y; r += x % y; r += x / y;
        r += (short) (r * 1000) + (byte) r + (char) r;
        r += 1000 - y + (1000 * x) + (x & 255) + (x | 256) + (x ^ 511) + x % 7 + x / 77;
        return r;
    }

    static long lops(long x, long y, int s) {
        long r = x | y; r ^= x; r &= ~y; r += x << s; r += x >> s; r += x >>> s; r -= -y; r *= 3; r /= 7; r %= 100000;
        r |= y; r ^= 12345; r = r - (x - y); r = r + (x * y); r = r + (x / (y | 1)) + (x % (y | 1));
        return r;
    }

    static double fops(float a, float b, double c, double d) {
        float f = a - b; f *= b; f /= a; f -= 1.5f; f = f * a - b / a + a % b; f = -f;
        double g = c - d; g *= d; g /= c; g -= 2.5; g = g * c - d / c + c % d; g = -g + f;
        return g + (double) (a + b) + (c > d ? 1 : 0) + (a < b ? 2 : 0) + (c <= d ? 4 : 0) + (a >= b ? 8 : 0);
    }

    static void run() {
        Misc m = new Misc();
        Many many = m;
        Main.p("many " + manyStatic(1, 2L, 3, 4.5, 5, 6.5f, null) + " " + m.manyVirtual(1, 2L, 3, 4.5, 5, 6.5f, m) + " "
                + many.sum(10, 20L, 30, 40.0, 50, 60f, "x"));
        sz = !sz; sb += 130; sc += 'a'; ss -= 40000; sl += 1L << 40; sf += 0.75f; sd -= 1e-3; so = m;
        sl++; sl--; sl *= 3; ss++; sb--; sc++;
        Main.p("statics " + sz + " " + sb + " " + (int) sc + " " + ss + " " + sl + " " + sf + " " + sd + " " + (so == m));
        StringBuilder r = new StringBuilder("ops");
        int[][] pairs = { { 17, 3 }, { -17, 5 }, { 123456, 31 }, { Integer.MIN_VALUE, 7 }, { 0, 1 } };
        for (int[] p : pairs) r.append(' ').append(ops(p[0], p[1]));
        Main.p(r.toString());
        r = new StringBuilder("lops");
        r.append(' ').append(lops(123456789012L, 98765L, 7)).append(' ').append(lops(-5L, Long.MAX_VALUE, 63)).append(' ')
                .append(lops(Long.MIN_VALUE, -1L, 1));
        Main.p(r.toString());
        Main.p("fops " + fops(1.25f, -3.5f, 1e10, 3.25) + " " + fops(-0.5f, 0.125f, -7.0, 1e-5));
        long[] la = new long[4]; double[] da = new double[4]; float[] fa = new float[4]; short[] sa = new short[4]; boolean[] za = new boolean[4];
        for (int i = 0; i < 4; i++) { la[i] = (long) i * i * 1000000007L; da[i] = i / 3.0; fa[i] = i / 7f; sa[i] = (short) (i * 20000); za[i] = (i & 1) == 0; }
        long ls = 0; double ds = 0; float fs = 0; int ssum = 0; int zc = 0;
        for (int i = 0; i < 4; i++) { ls += la[i]; ds += da[i]; fs += fa[i]; ssum += sa[i]; if (za[i]) zc++; }
        Main.p("arrs " + ls + " " + ds + " " + fs + " " + ssum + " " + zc);
        int gt = 0;
        for (int i = -3; i < 4; i++) { if (i > 1) gt++; if (i <= -2) gt += 10; if (i >= 2) gt += 100; if (i < 0) gt += 1000; if (i != 0) gt += 10000; }
        Main.p("cmp " + gt);
    }
}
