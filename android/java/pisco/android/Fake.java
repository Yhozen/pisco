// SPDX-License-Identifier: GPL-2.0-or-later
package pisco.android;

import android.content.pm.ParceledListSlice;
import android.os.Binder;
import android.os.IBinder;
import android.os.IInterface;
import java.lang.reflect.Array;
import java.lang.reflect.InvocationHandler;
import java.lang.reflect.InvocationTargetException;
import java.lang.reflect.Method;
import java.lang.reflect.Proxy;
import java.util.ArrayList;
import java.util.Collections;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;

/**
 * A system service in-process: a java.lang.reflect.Proxy implementing the AIDL interface, attached to a Binder so that
 * IFoo.Stub.asInterface(binder) returns the proxy itself and no transaction is ever made.
 *
 * Each call goes to the implementation object's public method of the same name and parameter types, or else to one of
 * the same name taking (Object[]); with neither, the call returns a default (0, false, null, an empty list, or another
 * such service for an AIDL return type) and is logged once.
 */
public final class Fake {
  private Fake() {}

  static final Set<String> logged = Collections.synchronizedSet(new HashSet<>());
  static final Map<Class<?>, Object> defaults = new HashMap<>();
  static boolean verbose = System.getenv("PISCO_VERBOSE") != null;

  public static void log(String s) {
    System.err.println("[pisco] " + s);
  }

  /** Logs s once per process. */
  public static void once(String s) {
    if (logged.add(s)) log(s);
  }

  @SuppressWarnings("unchecked")
  public static <T extends IInterface> T service(Class<T> iface, Object impl) {
    Binder binder = new Binder();
    Handler h = new Handler(iface, impl, binder);
    T proxy = (T) Proxy.newProxyInstance(iface.getClassLoader(), new Class<?>[] {iface}, h);
    binder.attachInterface(proxy, descriptor(iface));
    return proxy;
  }

  static String descriptor(Class<?> iface) {
    try {
      return (String) iface.getField("DESCRIPTOR").get(null);
    } catch (ReflectiveOperationException e) {
      try {
        Class<?> stub = Class.forName(iface.getName() + "$Stub", false, iface.getClassLoader());
        java.lang.reflect.Field f = stub.getDeclaredField("DESCRIPTOR");
        f.setAccessible(true);
        return (String) f.get(null);
      } catch (ReflectiveOperationException e2) {
        return iface.getName();
      }
    }
  }

  static final class Handler implements InvocationHandler {
    final Class<?> iface;
    final Object impl;
    final Binder binder;
    final Map<Method, Method> targets = new HashMap<>();
    final Map<Method, Boolean> arrayForm = new HashMap<>();

    Handler(Class<?> iface, Object impl, Binder binder) {
      this.iface = iface;
      this.impl = impl;
      this.binder = binder;
    }

    @Override
    public Object invoke(Object proxy, Method m, Object[] args) throws Throwable {
      String name = m.getName();
      if (m.getDeclaringClass() == Object.class) {
        switch (name) {
          case "equals": return proxy == args[0];
          case "hashCode": return System.identityHashCode(proxy);
          default: return "Fake[" + iface.getSimpleName() + "]";
        }
      }
      if (name.equals("asBinder") && (args == null || args.length == 0)) return binder;
      Method t;
      synchronized (targets) {
        t = targets.get(m);
        if (t == null && !targets.containsKey(m)) {
          t = find(m);
          targets.put(m, t);
        }
      }
      if (t != null) {
        if (verbose) log(iface.getSimpleName() + "." + name);
        try {
          return arrayForm.get(m) ? t.invoke(impl, new Object[] {args == null ? new Object[0] : args}) : t.invoke(impl, args);
        } catch (InvocationTargetException e) {
          throw e.getCause();
        }
      }
      once("unimplemented " + iface.getSimpleName() + "." + name);
      return defaultValue(m.getReturnType());
    }

    Method find(Method m) {
      if (impl == null) return null;
      for (Class<?> c = impl.getClass(); c != null && c != Object.class; c = c.getSuperclass()) {
        try {
          Method t = c.getDeclaredMethod(m.getName(), m.getParameterTypes());
          t.setAccessible(true);
          arrayForm.put(m, false);
          return t;
        } catch (NoSuchMethodException e) {
          // next
        }
        try {
          Method t = c.getDeclaredMethod(m.getName(), Object[].class);
          t.setAccessible(true);
          arrayForm.put(m, true);
          return t;
        } catch (NoSuchMethodException e) {
          // next
        }
      }
      return null;
    }
  }

  /** What an unimplemented method returns. */
  public static Object defaultValue(Class<?> t) {
    if (t == void.class) return null;
    if (t == boolean.class) return false;
    if (t == int.class) return 0;
    if (t == long.class) return 0L;
    if (t == float.class) return 0f;
    if (t == double.class) return 0d;
    if (t == byte.class) return (byte) 0;
    if (t == short.class) return (short) 0;
    if (t == char.class) return (char) 0;
    if (t.isArray()) return Array.newInstance(t.getComponentType(), 0);
    if (t == List.class) return new ArrayList<>();
    if (t == Map.class) return new HashMap<>();
    if (t == ParceledListSlice.class) return ParceledListSlice.emptyList();
    if (IInterface.class.isAssignableFrom(t) && t.isInterface()) {
      synchronized (defaults) {
        Object o = defaults.get(t);
        if (o == null) {
          @SuppressWarnings("unchecked")
          Class<? extends IInterface> i = (Class<? extends IInterface>) t;
          o = service(i, null);
          defaults.put(t, o);
        }
        return o;
      }
    }
    return null;
  }

  // ---- Reflection helpers. ----

  /**
   * Calls the method named name (the overload with the most parameters) with arguments matched by type: each value
   * goes to the first remaining parameter it is assignable to, in order; other parameters get defaultValue (or null).
   */
  public static Object callByType(Object target, Class<?> cls, String name, Object... values) {
    Method best = null;
    for (Method m : cls.getDeclaredMethods()) {
      if (m.getName().equals(name) && (best == null || m.getParameterCount() > best.getParameterCount())) best = m;
    }
    if (best == null) throw new IllegalArgumentException("no method " + cls.getName() + "." + name);
    best.setAccessible(true);
    Object[] args = fill(best.getParameterTypes(), values);
    try {
      return best.invoke(target, args);
    } catch (InvocationTargetException e) {
      throw new RuntimeException(e.getCause());
    } catch (IllegalAccessException e) {
      throw new RuntimeException(e);
    }
  }

  /** Values matched to parameter types as callByType does; a value of class Skip leaves a parameter at its default. */
  static Object[] fill(Class<?>[] types, Object[] values) {
    Object[] args = new Object[types.length];
    boolean[] set = new boolean[types.length];
    for (Object v : values) {
      for (int i = 0; i < types.length; i++) {
        if (set[i]) continue;
        if (v instanceof Skip ? ((Skip) v).type == types[i] : assignable(types[i], v)) {
          if (!(v instanceof Skip)) args[i] = v;
          set[i] = true;
          break;
        }
      }
    }
    for (int i = 0; i < types.length; i++) {
      if (!set[i] && types[i].isPrimitive()) args[i] = defaultValue(types[i]);
    }
    return args;
  }

  /** Marks a parameter of this type as taken (left at its default) in callByType. */
  public static final class Skip {
    final Class<?> type;

    public Skip(Class<?> type) {
      this.type = type;
    }
  }

  static boolean assignable(Class<?> t, Object v) {
    if (v == null) return false;
    if (t.isPrimitive()) {
      Class<?> c = v.getClass();
      return (t == int.class && c == Integer.class) || (t == long.class && c == Long.class)
          || (t == boolean.class && c == Boolean.class) || (t == float.class && c == Float.class)
          || (t == double.class && c == Double.class);
    }
    return t.isInstance(v);
  }

  public static Object get(Object target, Class<?> cls, String field) {
    try {
      java.lang.reflect.Field f = cls.getDeclaredField(field);
      f.setAccessible(true);
      return f.get(target);
    } catch (ReflectiveOperationException e) {
      throw new RuntimeException(e);
    }
  }

  public static void set(Object target, Class<?> cls, String field, Object value) {
    try {
      java.lang.reflect.Field f = cls.getDeclaredField(field);
      f.setAccessible(true);
      f.set(target, value);
    } catch (ReflectiveOperationException e) {
      throw new RuntimeException(e);
    }
  }

  public static Object call(Object target, Class<?> cls, String name, Class<?>[] types, Object... args) {
    try {
      Method m = cls.getDeclaredMethod(name, types);
      m.setAccessible(true);
      return m.invoke(target, args);
    } catch (InvocationTargetException e) {
      throw new RuntimeException(e.getCause());
    } catch (ReflectiveOperationException e) {
      throw new RuntimeException(e);
    }
  }

  /** The n-th (from 0) argument that is an instance of c, or null. */
  @SuppressWarnings("unchecked")
  public static <T> T arg(Object[] a, Class<T> c, int n) {
    for (Object o : a) {
      if (c.isInstance(o) && n-- == 0) return (T) o;
    }
    return null;
  }

  public static IBinder binder(IInterface i) {
    return i.asBinder();
  }
}
