// SPDX-License-Identifier: GPL-2.0-or-later
package fx;

interface Named {
    String name();
    default String describe() { return "I am " + name(); }
}

interface Scaled extends Named {
    int scale(int k);
}

abstract class Shape implements Named {
    protected int id;
    static int made;
    Shape(int id) { this.id = id; made++; }
    abstract long area();
    public String name() { return "shape" + id; }
    public String toString() { return name() + "[" + area() + "]"; }
    private int secret() { return id * 1000; }
    int callSecret() { return secret(); }
}

class Circle extends Shape {
    int r;
    Circle(int id, int r) { super(id); this.r = r; }
    long area() { return 3L * r * r; }
    public String name() { return "circle" + id; }
}

class Square extends Shape implements Scaled {
    int side;
    Square(int id, int side) { super(id); this.side = side; }
    long area() { return (long) side * side; }
    public int scale(int k) { side *= k; return side; }
    public String describe() { return "square! " + super.describe(); }
}

final class Tiny extends Square {
    byte b; char c; short s; long l; double d; float f; boolean z; Object o;
    Tiny() { super(9, 1); b = -2; c = 'T'; s = -300; l = -5L; d = 0.5; f = 0.25f; z = true; o = this; }
    long area() { return super.area() + 1; }
    public String name() { return "tiny"; }
}

class Shapes {
    static void run() {
        Shape[] shapes = { new Circle(1, 2), new Square(2, 3), new Tiny() };
        StringBuilder sb = new StringBuilder("virt");
        for (Shape s : shapes) sb.append(' ').append(s);
        Main.p(sb.toString());
        sb = new StringBuilder("iface");
        for (Shape s : shapes) {
            Named n = s;
            sb.append(' ').append(n.describe());
            if (s instanceof Scaled) sb.append(" scaled=").append(((Scaled) s).scale(2));
        }
        Main.p(sb.toString());
        Main.p("made " + Shape.made + " secret " + shapes[1].callSecret());
        Tiny t = (Tiny) shapes[2];
        Main.p("fields " + t.b + " " + t.c + " " + t.s + " " + t.l + " " + t.d + " " + t.f + " " + t.z + " " + (t.o == t) + " " + t.side + " " + t.id);
        Object o = shapes[0];
        Main.p("instof " + (o instanceof Shape) + " " + (o instanceof Circle) + " " + (o instanceof Square) + " " + (o instanceof Named)
                + " " + (o instanceof Scaled) + " " + (shapes[2] instanceof Scaled) + " " + (o instanceof Object));
        try { Square sq = (Square) o; Main.p("no " + sq); } catch (ClassCastException e) { Main.p("cce caught"); }
        try { Scaled sc = (Scaled) o; Main.p("no " + sc); } catch (ClassCastException e) { Main.p("cce2 caught"); }
        Object str = "text";
        Main.p("objeq " + o.equals(o) + " " + o.equals(shapes[1]) + " " + str.equals("text") + " " + str.toString() + " " + (str.hashCode() == "text".hashCode()));
        Named[] ns = new Named[3];
        for (int i = 0; i < 3; i++) ns[i] = shapes[i];
        int[] after = { 1, 2, 3 };
        sb = new StringBuilder("named");
        for (Named n : ns) sb.append(' ').append(n.name());
        Main.p(sb.toString() + " " + after[2] + " " + (ns instanceof Object[]) + " " + ((Object) ns instanceof Shape[]));
        long total = 0;
        for (int i = 0; i < 1000; i++) total += shapes[i % 3].area();
        Main.p("total " + total);
    }
}
