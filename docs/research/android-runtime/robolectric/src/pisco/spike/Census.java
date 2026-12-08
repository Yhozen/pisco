// SPDX-License-Identifier: GPL-2.0-or-later
package pisco.spike;

import java.io.InputStream;
import java.io.PrintStream;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.TreeMap;
import java.util.zip.ZipEntry;
import java.util.zip.ZipFile;
import org.objectweb.asm.ClassReader;
import org.objectweb.asm.ClassVisitor;
import org.objectweb.asm.MethodVisitor;
import org.objectweb.asm.Opcodes;

/**
 * Class-load census. Args: class-load.log android-all.jar android-all-instrumented.jar app.jar shadows-framework.jar.
 * Prints counts and sizes; writes framework-loaded.txt and framework-natives.txt next to the log.
 */
public final class Census {
  static Map<String, Long> entries(String jar) throws Exception {
    Map<String, Long> m = new HashMap<>();
    try (ZipFile z = new ZipFile(jar)) {
      for (var e = z.entries(); e.hasMoreElements(); ) {
        ZipEntry ze = e.nextElement();
        String n = ze.getName();
        if (n.endsWith(".class") && !n.startsWith("META-INF/")) m.put(n.substring(0, n.length() - 6).replace('/', '.'), ze.getSize());
      }
    }
    return m;
  }

  static String pkg(String c, int depth) {
    String[] p = c.split("\\.");
    StringBuilder s = new StringBuilder();
    for (int i = 0; i < Math.min(depth, p.length - 1); i++) s.append(i == 0 ? "" : ".").append(p[i]);
    return s.toString();
  }

  static long sum(Set<String> names, Map<String, Long> sizes) {
    long t = 0;
    for (String n : names) t += sizes.getOrDefault(n, 0L);
    return t;
  }

  public static void main(String[] a) throws Exception {
    Path log = Path.of(a[0]);
    Set<String> sandbox = new HashSet<>(), all = new HashSet<>();
    for (String line : Files.readAllLines(log)) {
      int i = line.indexOf("] ");
      int s = line.indexOf(" source: ");
      if (i < 0 || s < 0) continue;
      String name = line.substring(line.lastIndexOf("] ", s) + 2, s).trim();
      all.add(name);
      if (line.contains("__JVM_DefineClass__")) sandbox.add(name); // Robolectric defines sandbox classes itself
    }
    Map<String, Long> aa = entries(a[1]), aai = entries(a[2]), app = entries(a[3]), sh = entries(a[4]);
    PrintStream o = System.out;
    o.printf("classes in the class-load log: %d (by the Robolectric sandbox loader: %d)%n", all.size(), sandbox.size());

    Set<String> fw = new HashSet<>(sandbox); fw.retainAll(aa.keySet());
    Set<String> both = new HashSet<>(aa.keySet()); both.retainAll(app.keySet());
    o.printf("%nandroid-all (framework): loaded %d of %d classes (%.1f%%)%n", fw.size(), aa.size(), 100.0 * fw.size() / aa.size());
    o.printf("  class-file bytes, original jar:     loaded %,d of %,d (%.1f%%)%n", sum(fw, aa), sum(aa.keySet(), aa), 100.0 * sum(fw, aa) / sum(aa.keySet(), aa));
    o.printf("  class-file bytes, instrumented jar: loaded %,d of %,d%n", sum(fw, aai), sum(aai.keySet(), aai));
    o.printf("  names present in both android-all and the app jar: %d%n", both.size());

    Map<String, long[]> byPkg = new TreeMap<>(), totPkg = new TreeMap<>();
    for (String c : aa.keySet()) { long[] t = totPkg.computeIfAbsent(pkg(c, 2), k -> new long[2]); t[0]++; t[1] += aa.get(c); }
    for (String c : fw) { long[] t = byPkg.computeIfAbsent(pkg(c, 2), k -> new long[2]); t[0]++; t[1] += aa.get(c); }
    o.printf("%n  by package (first two components): loaded classes / jar classes, loaded bytes / jar bytes%n");
    List<Map.Entry<String, long[]>> l = new ArrayList<>(byPkg.entrySet());
    l.sort((x, y) -> Long.compare(y.getValue()[0], x.getValue()[0]));
    for (var e : l) { long[] t = totPkg.get(e.getKey()); o.printf("  %-28s %6d / %6d  %,12d / %,12d%n", e.getKey(), e.getValue()[0], t[0], e.getValue()[1], t[1]); }
    Map<String, long[]> fine = new TreeMap<>();
    for (String c : fw) { long[] t = fine.computeIfAbsent(pkg(c, 9), k -> new long[2]); t[0]++; t[1] += aa.get(c); }
    List<Map.Entry<String, long[]>> f = new ArrayList<>(fine.entrySet());
    f.sort((x, y) -> Long.compare(y.getValue()[0], x.getValue()[0]));
    o.printf("%n  top 30 full packages by loaded classes%n");
    for (int i = 0; i < Math.min(30, f.size()); i++) o.printf("  %-45s %6d  %,12d%n", f.get(i).getKey(), f.get(i).getValue()[0], f.get(i).getValue()[1]);

    Set<String> ap = new HashSet<>(sandbox); ap.retainAll(app.keySet()); ap.removeAll(aa.keySet());
    Set<String> apAll = new HashSet<>(app.keySet()); apAll.removeAll(aa.keySet());
    o.printf("%napp jar: loaded %d of %d classes (%.1f%%), bytes %,d of %,d%n", ap.size(), apAll.size(), 100.0 * ap.size() / apAll.size(), sum(ap, app), sum(apAll, app));
    Map<String, Integer> apPkg = new TreeMap<>();
    for (String c : ap) apPkg.merge(pkg(c, 2), 1, Integer::sum);
    o.printf("  by package: %s%n", apPkg);

    Set<String> shl = new HashSet<>(all); shl.retainAll(sh.keySet());
    o.printf("%nRobolectric shadows-framework: loaded %d of %d classes%n", shl.size(), sh.size());
    long jdk = all.stream().filter(c -> c.startsWith("java.") || c.startsWith("javax.") || c.startsWith("jdk.") || c.startsWith("sun.")).count();
    o.printf("JDK classes (java./javax./jdk./sun., all loaders, includes Robolectric's own use): %d%n", jdk);
    Set<String> other = new HashSet<>(sandbox); other.removeAll(aa.keySet()); other.removeAll(app.keySet()); other.removeAll(sh.keySet());
    o.printf("other classes in the sandbox loader (Robolectric internals, harness, generated): %d%n", other.size());

    // Native methods, read from the original (uninstrumented) android-all.
    List<String> natives = new ArrayList<>();
    int[] classesWith = {0}, jarNatives = {0}, jarClassesWith = {0};
    try (ZipFile z = new ZipFile(a[1])) {
      for (String c : aa.keySet()) {
        ZipEntry ze = z.getEntry(c.replace('.', '/') + ".class");
        byte[] b;
        try (InputStream in = z.getInputStream(ze)) { b = in.readAllBytes(); }
        List<String> mine = new ArrayList<>();
        new ClassReader(b).accept(new ClassVisitor(Opcodes.ASM9) {
          @Override public MethodVisitor visitMethod(int acc, String n, String d, String s, String[] e) {
            if ((acc & Opcodes.ACC_NATIVE) != 0) mine.add(c + "." + n + d);
            return null;
          }
        }, ClassReader.SKIP_CODE);
        jarNatives[0] += mine.size();
        if (!mine.isEmpty()) jarClassesWith[0]++;
        if (fw.contains(c) && !mine.isEmpty()) { classesWith[0]++; natives.addAll(mine); }
      }
    }
    natives.sort(null);
    o.printf("%nnative methods: loaded framework classes declaring natives: %d, natives in them: %d%n", classesWith[0], natives.size());
    o.printf("  whole android-all: %d classes declare %d natives%n", jarClassesWith[0], jarNatives[0]);
    Map<String, Integer> natPkg = new TreeMap<>();
    for (String n : natives) natPkg.merge(pkg(n.substring(0, n.indexOf('(')), 9).replaceAll("\\.[^.]*$", ""), 1, Integer::sum);
    o.printf("  natives by class package: %s%n", natPkg);
    Files.write(log.resolveSibling("framework-natives.txt"), natives);
    List<String> fl = new ArrayList<>(fw); fl.sort(null);
    Files.write(log.resolveSibling("framework-loaded.txt"), fl);
    List<String> al = new ArrayList<>(ap); al.sort(null);
    Files.write(log.resolveSibling("app-loaded.txt"), al);
    List<String> sl = new ArrayList<>(shl); sl.sort(null);
    Files.write(log.resolveSibling("shadows-loaded.txt"), sl);
  }
}
