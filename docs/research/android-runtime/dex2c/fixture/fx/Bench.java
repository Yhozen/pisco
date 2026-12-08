// SPDX-License-Identifier: GPL-2.0-or-later
// Benchmarks shaped like a media player's Java: a start-code scan and a CRC32 over a 16 MB buffer, and an
// object-heavy loop with virtual and interface calls. Prints a checksum line (compared) and a time line per run.
package fx;

interface Sink { void accept(Packet p); }

abstract class Packet {
    final int size; final long pts;
    Packet(int size, long pts) { this.size = size; this.pts = pts; }
    abstract int weight();
}

final class VideoPacket extends Packet {
    final boolean key;
    VideoPacket(int size, long pts, boolean key) { super(size, pts); this.key = key; }
    int weight() { return key ? size * 2 : size; }
}

final class AudioPacket extends Packet {
    AudioPacket(int size, long pts) { super(size, pts); }
    int weight() { return size + 1; }
}

final class Stats implements Sink {
    long bytes, weight, lastPts; int count;
    public void accept(Packet p) { bytes += p.size; weight += p.weight(); lastPts = p.pts; count++; }
}

final class Dropper implements Sink {
    int dropped;
    public void accept(Packet p) { if (p.weight() > 1000) dropped++; }
}

public class Bench {
    static int[] crcTable = new int[256];
    static {
        for (int n = 0; n < 256; n++) {
            int c = n;
            for (int k = 0; k < 8; k++) c = (c & 1) != 0 ? 0xEDB88320 ^ (c >>> 1) : c >>> 1;
            crcTable[n] = c;
        }
    }

    static byte[] makeBuffer(int size) {
        byte[] buf = new byte[size];
        int x = 12345;
        for (int i = 0; i < size; i++) {
            x = x * 1103515245 + 12345;
            buf[i] = (byte) (x >>> 24);
        }
        for (int i = 0; i + 4 < size; i += 4099) { buf[i] = 0; buf[i + 1] = 0; buf[i + 2] = 1; }
        return buf;
    }

    static int scanStartCodes(byte[] b) {
        int count = 0, n = b.length - 2;
        for (int i = 0; i < n; i++) {
            if (b[i] == 0 && b[i + 1] == 0 && b[i + 2] == 1) { count++; i += 2; }
        }
        return count;
    }

    static int crc32(byte[] b) {
        int[] t = crcTable;
        int c = 0xFFFFFFFF;
        for (int i = 0; i < b.length; i++) c = t[(c ^ b[i]) & 0xff] ^ (c >>> 8);
        return ~c;
    }

    static long objects(int n) {
        Sink[] sinks = { new Stats(), new Dropper() };
        Stats st = (Stats) sinks[0];
        for (int i = 0; i < n; i++) {
            Packet p = (i % 5 == 0) ? new AudioPacket(i & 1023, i * 33L) : new VideoPacket(i & 2047, i * 40L, (i & 31) == 0);
            for (Sink s : sinks) s.accept(p);
        }
        return st.bytes ^ st.weight ^ st.lastPts ^ st.count ^ ((Dropper) sinks[1]).dropped;
    }

    public static void main(String[] args) {
        int rounds = args.length > 0 ? parse(args[0]) : 5;
        byte[] buf = makeBuffer(16 << 20);
        for (int r = 0; r < rounds; r++) {
            long t0 = System.nanoTime();
            int sc = scanStartCodes(buf);
            long t1 = System.nanoTime();
            int crc = crc32(buf);
            long t2 = System.nanoTime();
            long ob = objects(2000000);
            long t3 = System.nanoTime();
            System.out.println("check scan=" + sc + " crc=" + crc + " obj=" + ob);
            System.out.println("time " + r + " scan_us=" + (t1 - t0) / 1000 + " crc_us=" + (t2 - t1) / 1000 + " obj_us=" + (t3 - t2) / 1000);
        }
    }

    static int parse(String s) {
        int v = 0;
        for (int i = 0; i < s.length(); i++) v = v * 10 + (s.charAt(i) - '0');
        return v;
    }
}
