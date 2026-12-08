// SPDX-License-Identifier: GPL-2.0-or-later
package fx;

class Rec {
    static int fib(int n) { return n < 2 ? n : fib(n - 1) + fib(n - 2); }
    static int ack(int m, int n) { return m == 0 ? n + 1 : (n == 0 ? ack(m - 1, 1) : ack(m - 1, ack(m, n - 1))); }
    static long depth(int n) { return n == 0 ? 0 : 1 + depth(n - 1); }
    static boolean even(int n) { return n == 0 || odd(n - 1); }
    static boolean odd(int n) { return n != 0 && even(n - 1); }

    static void run() {
        Main.p("fib " + fib(20) + " ack " + ack(2, 3) + " depth " + depth(5000) + " even " + even(101) + " " + odd(101));
    }
}
