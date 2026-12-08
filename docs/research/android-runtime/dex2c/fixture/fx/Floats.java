// SPDX-License-Identifier: GPL-2.0-or-later
package fx;

class Floats {
    static float fid(float x) { return x; }
    static double did(double x) { return x; }

    static void run() {
        float f = 0.1f, g = 3f;
        double d = 0.1, e = 3.0;
        Main.p("fops " + (f + g) + " " + (f * g) + " " + (g / f) + " " + (g % 0.7f) + " " + (-f));
        Main.p("dops " + (d + e) + " " + (d * e) + " " + (e / d) + " " + (e % 0.7) + " " + (1.0 / 3) + " " + (2.0 / 3));
        double z = did(0.0);
        Main.p("dspecial " + (1 / z) + " " + (-1 / z) + " " + (z / z) + " " + (-z) + " " + (0.0 == -0.0));
        double[] vals = { 1.0, 100.0, 1e7, 9999999.0, 1e-3, 1e-4, 123456789.0, 1e20, 1e21, 1e-300, Double.MIN_VALUE,
                Double.MAX_VALUE, 4.35, 0.3, 2.0E-3, 5e-324, 1.7976931348623157E308, 12345.678, -1.5e-10, 3.141592653589793 };
        StringBuilder sb = new StringBuilder("dstr");
        for (double v : vals) sb.append(' ').append(v);
        Main.p(sb.toString());
        float[] fv = { 1.0f, 0.1f, 1e7f, 1e-3f, 1e-4f, 3.4028235e38f, 1.4e-45f, 1.17549435E-38f, 123456.7f, 16777217f, 0.33333334f, 2.5e-5f };
        sb = new StringBuilder("fstr");
        for (float v : fv) sb.append(' ').append(v);
        Main.p(sb.toString());
        double nan = z / z;
        float fnan = (float) nan;
        Main.p("nancmp " + (nan < 1) + " " + (nan > 1) + " " + (nan == nan) + " " + (nan != nan) + " " + (nan <= nan) + " "
                + (fnan < 1f) + " " + (fnan >= 1f) + " " + (fnan != fnan) + " " + fcmpl(fnan) + " " + fcmpg(fnan) + " " + dcmp(nan));
        Main.p("f2i " + (int) did(1e20) + " " + (int) did(-1e20) + " " + (int) nan + " " + (long) did(1e30) + " " + (long) did(-1e30)
                + " " + (long) nan + " " + (int) fid(-0.9f) + " " + (int) fid(2.9f) + " " + (long) fid(3e18f) + " " + (int) fid(fnan)
                + " " + (int) (char) fid(70000.5f) + " " + (byte) did(300.7) + " " + (short) did(-40000.2));
        Main.p("i2f " + (float) Integer.MAX_VALUE + " " + (double) Long.MAX_VALUE + " " + (float) 16777217 + " " + (double) (1L << 53 | 1)
                + " " + (float) (1L << 60) + " " + (float) did(1e40) + " " + (double) fid(0.1f) + " " + (float) did(0.1));
        float facc = 0; double dacc = 0;
        for (int i = 1; i <= 1000; i++) { facc += 1.0f / i; dacc += 1.0 / (i * (double) i); }
        Main.p("sums " + facc + " " + dacc);
        Main.p("bits " + Float.floatToRawIntBits(1.5f) + " " + Double.doubleToRawLongBits(-2.25) + " " + Float.intBitsToFloat(0x3fc00000)
                + " " + Double.longBitsToDouble(0x400921fb54442d18L));
    }

    static int fcmpl(float x) { return x < 1f ? 1 : 0; }
    static int fcmpg(float x) { return x > 1f ? 1 : 0; }
    static int dcmp(double x) { return x >= 0 ? 1 : (x < 0 ? -1 : 7); }
}
