// SPDX-License-Identifier: GPL-2.0-or-later
package fx;

class Arrays1 {
    static void run() {
        boolean[] z = new boolean[3]; byte[] b = new byte[4]; char[] c = new char[3]; short[] s = new short[3];
        int[] i = new int[5]; long[] l = new long[2]; float[] f = new float[2]; double[] d = new double[2];
        String[] str = new String[2]; Object[] o = new Object[3];
        z[1] = true; b[0] = (byte) 255; b[3] = 127; c[2] = 'x'; s[1] = (short) -5; i[4] = 42; l[1] = 1L << 40; f[0] = 1.5f; d[1] = 2.25;
        str[0] = "s0"; o[2] = str;
        Main.p("arr " + z[0] + z[1] + " " + b[0] + " " + b[3] + " " + c[2] + " " + (int) c[0] + " " + s[1] + " " + i[4] + " " + l[1]
                + " " + f[0] + " " + d[1] + " " + str[0] + " " + str[1] + " " + (o[2] == str));
        Main.p("len " + z.length + b.length + c.length + s.length + i.length + l.length + f.length + d.length + str.length + o.length);
        int[] lit = { 3, 1, 4, 1, 5, 9, 2, 6, 5, 3, 5, 8, 9, 7, 9 };
        long[] llit = { 1L, -1L, 0x7fffffffffffffffL, 12345678901234L };
        short[] slit = { -1, 2, -300, 32767 };
        byte[] blit = { -128, 0, 127, 5, 6, 7, 8 };
        char[] clit = { 'h', 'e', 'y' };
        double[] dlit = { 0.5, -2.75, 1e100 };
        float[] flit = { 0.25f, -8f };
        boolean[] zlit = { true, false, true };
        int sum = 0; for (int x : lit) sum += x;
        long lsum = 0; for (long x : llit) lsum += x;
        int ssum = 0; for (short x : slit) ssum += x;
        int bsum = 0; for (byte x : blit) bsum = bsum * 3 + x;
        Main.p("fill " + sum + " " + lsum + " " + ssum + " " + bsum + " " + new String(clit) + " " + dlit[2] + " " + flit[1] + " " + zlit[2]);
        int[][] grid = new int[3][4];
        grid[2][3] = 7;
        long[][][] cube = new long[2][3][4];
        cube[1][2][3] = 99;
        int[][] jag = new int[3][];
        jag[1] = new int[] { 1, 2 };
        Main.p("multi " + grid.length + " " + grid[0].length + " " + grid[2][3] + " " + cube[1][2][3] + " " + cube[1].length + " " + (jag[0] == null) + " " + jag[1][1]);
        try { i[5] = 1; Main.p("no"); } catch (ArrayIndexOutOfBoundsException e) { Main.p("oob " + e.getMessage()); }
        try { Main.p("no " + i[-1]); } catch (ArrayIndexOutOfBoundsException e) { Main.p("oob " + e.getMessage()); }
        try { int[] neg = new int[Arith.id(-2)]; Main.p("no " + neg.length); } catch (NegativeArraySizeException e) { Main.p("neg " + e.getMessage()); }
        Object[] cov = new String[2];
        try { cov[0] = "ok"; cov[1] = Integer0.make(); Main.p("no"); } catch (ArrayStoreException e) { Main.p("ase " + cov[0]); }
        Main.p("inst " + (cov instanceof String[]) + " " + (cov instanceof Object[]) + " " + ((Object) i instanceof int[]) + " "
                + ((Object) grid instanceof Object[]) + " " + ((Object) grid instanceof int[][]) + " " + ((Object) i instanceof Object));
        int[] copy = i.clone();
        copy[0] = 11;
        Main.p("clone " + copy[0] + " " + i[0] + " " + copy.length + " " + copy[4]);
        char[] word = new char[5];
        for (int k = 0; k < 5; k++) word[k] = (char) ('a' + k * 2);
        Main.p("chars " + new String(word) + " " + String.valueOf(word, 1, 3));
    }
}

class Integer0 {
    static Object make() { return new Integer0(); }
}
