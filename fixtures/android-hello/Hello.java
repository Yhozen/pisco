// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/android-hello: the Android runtime's first program (docs/android.md), run by ART's own dalvikvm on the
// machine: a line of text, a map, and a second thread, joined.
public class Hello {
  public static void main(String[] args) throws Exception {
    java.util.Map<String, Integer> m = new java.util.TreeMap<>();
    m.put("one", 1); m.put("two", 2);
    System.out.println("hello from ART " + System.getProperty("java.vm.version") + " " + m);
    Thread t = new Thread(() -> System.out.println("hello from " + Thread.currentThread().getName()), "a second thread");
    t.start(); t.join();
  }
}
