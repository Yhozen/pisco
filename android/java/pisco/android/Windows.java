// SPDX-License-Identifier: GPL-2.0-or-later
package pisco.android;

import android.app.WindowConfiguration;
import android.content.res.Configuration;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.PixelFormat;
import android.graphics.Point;
import android.graphics.Rect;
import android.graphics.SurfaceTexture;
import android.os.Bundle;
import android.os.SystemClock;
import android.util.MergedConfiguration;
import android.view.IWindow;
import android.view.IWindowManager;
import android.view.IWindowSession;
import android.view.InputChannel;
import android.view.InsetsState;
import android.view.InsetsVisibilities;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewRootImpl;
import android.view.ViewTreeObserver;
import android.view.WindowLayout;
import android.view.WindowManager;
import android.view.WindowManagerGlobal;
import android.window.ClientWindowFrames;
import java.lang.ref.WeakReference;
import java.util.ArrayList;
import java.util.Collections;
import java.util.Comparator;
import java.util.IdentityHashMap;
import java.util.List;
import java.util.Set;
import java.util.WeakHashMap;

/**
 * The window manager: IWindowManager and IWindowSession, the window list, and the compositor.
 *
 * There is no surface: relayout leaves the SurfaceControl invalid, so ViewRootImpl measures and lays out but never
 * draws. Each window's tree is drawn here, in software, into a Bitmap when ViewRootImpl's pre-draw pass runs (after
 * every layout and invalidation), then all visible windows are composed into the screen and the pixels handed to the
 * host.
 */
public final class Windows {
  static final class Win {
    final IWindow client;
    final ViewRootImpl root;
    final WindowManager.LayoutParams attrs = new WindowManager.LayoutParams();
    final Rect frame = new Rect();
    final Rect lastLogged = new Rect();
    final int order;
    boolean visible;
    Bitmap bitmap;
    InputChannel[] channels;

    Win(IWindow client, ViewRootImpl root, int order) {
      this.client = client;
      this.root = root;
      this.order = order;
    }

    int layer() {
      int t = attrs.type;
      if (t >= WindowManager.LayoutParams.FIRST_SUB_WINDOW && t <= WindowManager.LayoutParams.LAST_SUB_WINDOW) return 2;
      if (t >= WindowManager.LayoutParams.FIRST_SYSTEM_WINDOW) return 3;
      return 1;
    }

    boolean focusable() {
      return visible && (attrs.flags & WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE) == 0;
    }

    boolean touchable() {
      return visible && (attrs.flags & WindowManager.LayoutParams.FLAG_NOT_TOUCHABLE) == 0;
    }
  }

  static final List<Win> windows = new ArrayList<>();
  static int order;
  static Win focused;
  static Bitmap screen;
  static Canvas screenCanvas;
  static boolean composePending;
  static long frames;
  static long firstFrameNs;

  static Rect display() {
    return new Rect(0, 0, Screen.width, Screen.height);
  }

  static Win find(IWindow w) {
    synchronized (windows) {
      for (Win x : windows) if (x.client.asBinder() == w.asBinder()) return x;
    }
    return null;
  }

  @SuppressWarnings("unchecked")
  static ViewRootImpl rootOf(IWindow w) {
    try {
      Object ref = Fake.get(w, w.getClass(), "mViewAncestor");
      return ((WeakReference<ViewRootImpl>) ref).get();
    } catch (RuntimeException e) {
      return null;
    }
  }

  static Class<?> attachInfoClass;

  /** View.AttachInfo is package-private: its fields by reflection. */
  static Object attachInfo(ViewRootImpl r) {
    Object ai = Fake.get(r, ViewRootImpl.class, "mAttachInfo");
    if (attachInfoClass == null) attachInfoClass = ai.getClass();
    return ai;
  }

  static ViewTreeObserver treeObserver(ViewRootImpl r) {
    return (ViewTreeObserver) Fake.get(attachInfo(r), attachInfoClass, "mTreeObserver");
  }

  /** IWindowSession. */
  public static final class Session {
    // addToDisplay, addToDisplayAsUser, addToDisplayWithoutInputChannel: the arguments are told apart by type
    // (IWindow, LayoutParams, int viewVisibility first, InputChannel, InsetsState), as their lists vary by release.
    public int addToDisplayAsUser(Object[] a) {
      return addAny(a);
    }

    public int addToDisplay(Object[] a) {
      return addAny(a);
    }

    public int addToDisplayWithoutInputChannel(Object[] a) {
      return addAny(a);
    }

    int addAny(Object[] a) {
      return add(Fake.arg(a, IWindow.class, 0), Fake.arg(a, WindowManager.LayoutParams.class, 0),
          Fake.arg(a, Integer.class, 0), Fake.arg(a, InputChannel.class, 0), Fake.arg(a, InsetsState.class, 0));
    }

    int add(IWindow window, WindowManager.LayoutParams attrs, int viewVisibility, InputChannel outInputChannel,
        InsetsState outInsetsState) {
      ViewRootImpl root = rootOf(window);
      Win w = new Win(window, root, order++);
      w.attrs.copyFrom(attrs);
      w.visible = viewVisibility == View.VISIBLE;
      if (outInputChannel != null) {
        // A real pair, so ViewRootImpl's receiver has a channel; events are given to ViewRootImpl directly.
        w.channels = InputChannel.openInputChannelPair(String.valueOf(attrs.getTitle()));
        w.channels[1].copyTo(outInputChannel);
      }
      if (outInsetsState != null) outInsetsState.setDisplayFrame(display());
      synchronized (windows) {
        windows.add(w);
      }
      if (root != null) {
        treeObserver(root).addOnPreDrawListener(new Drawer(w));
      }
      Fake.log("window added: " + attrs.getTitle() + " type " + attrs.type);
      return WindowManagerGlobal.ADD_OKAY | WindowManagerGlobal.ADD_FLAG_APP_VISIBLE
          | WindowManagerGlobal.ADD_FLAG_IN_TOUCH_MODE;
    }

    // relayout(IWindow, LayoutParams, int requestedWidth, int requestedHeight, int viewVisibility, int flags, ...,
    // ClientWindowFrames, MergedConfiguration, SurfaceControl, InsetsState, ...).
    public int relayout(Object[] a) {
      IWindow window = Fake.arg(a, IWindow.class, 0);
      WindowManager.LayoutParams attrs = Fake.arg(a, WindowManager.LayoutParams.class, 0);
      int requestedWidth = Fake.arg(a, Integer.class, 0);
      int requestedHeight = Fake.arg(a, Integer.class, 1);
      int viewVisibility = Fake.arg(a, Integer.class, 2);
      ClientWindowFrames outFrames = Fake.arg(a, ClientWindowFrames.class, 0);
      MergedConfiguration outConfig = Fake.arg(a, MergedConfiguration.class, 0);
      InsetsState outInsetsState = Fake.arg(a, InsetsState.class, 0);
      Win w = find(window);
      if (w == null) return 0;
      if (attrs != null) w.attrs.copyFrom(attrs);
      boolean wasVisible = w.visible;
      w.visible = viewVisibility == View.VISIBLE;
      InsetsState state = new InsetsState();
      state.setDisplayFrame(display());
      Rect attached = null;
      if (w.layer() == 2) {
        Win parent = parentOf(w);
        if (parent != null) attached = parent.frame;
      }
      ClientWindowFrames frames = outFrames != null ? outFrames : new ClientWindowFrames();
      // The parent's frame for a sub-window; none otherwise (ViewRootImpl may leave an empty Rect here).
      frames.attachedFrame = attached == null ? null : new Rect(attached);
      new WindowLayout().computeFrames(w.attrs, state, display(), display(),
          WindowConfiguration.WINDOWING_MODE_FULLSCREEN, requestedWidth, requestedHeight, new InsetsVisibilities(),
          1f, frames);
      w.frame.set(frames.frame);
      if (Fake.verbose || !w.frame.equals(w.lastLogged)) {
        Fake.log("relayout " + w.attrs.getTitle() + " " + requestedWidth + "x" + requestedHeight + " -> " + w.frame
            + (w.visible ? " visible" : " hidden"));
        w.lastLogged.set(w.frame);
      }
      if (outConfig != null) outConfig.setConfiguration(Screen.config(), new Configuration());
      if (outInsetsState != null) outInsetsState.set(state, true);
      if (w.visible != wasVisible) {
        updateFocus();
        compose();
      }
      return 0;
    }

    public void remove(IWindow window) {
      Win w = find(window);
      if (w == null) return;
      synchronized (windows) {
        windows.remove(w);
      }
      if (w.channels != null) {
        w.channels[0].dispose();
      }
      Fake.log("window removed: " + w.attrs.getTitle());
      updateFocus();
      compose();
    }

    public void finishDrawing(Object[] a) {}

    public boolean performHapticFeedback(Object[] a) {
      return false;
    }

    public boolean outOfMemory(IWindow w) {
      return false;
    }
  }

  static Win parentOf(Win w) {
    android.os.IBinder token = w.attrs.token;
    synchronized (windows) {
      for (Win x : windows) if (x.client.asBinder() == token) return x;
      // Sub-windows of an activity's window carry the window's token: fall back to the topmost app window.
      for (int i = windows.size() - 1; i >= 0; i--) if (windows.get(i).layer() == 1) return windows.get(i);
    }
    return null;
  }

  static List<Win> sorted() {
    List<Win> l;
    synchronized (windows) {
      l = new ArrayList<>(windows);
    }
    l.sort(Comparator.<Win>comparingInt(Win::layer).thenComparingInt(x -> x.order));
    return l;
  }

  /** The topmost focusable visible window gets focus. */
  static void updateFocus() {
    List<Win> l = sorted();
    Win f = null;
    for (int i = l.size() - 1; i >= 0; i--) {
      if (l.get(i).focusable()) {
        f = l.get(i);
        break;
      }
    }
    if (f == focused) return;
    Win old = focused;
    focused = f;
    if (old != null && old.root != null) old.root.windowFocusChanged(false);
    if (f != null && f.root != null) f.root.windowFocusChanged(true);
  }

  /** Runs after each layout of a window: draws it, then the screen. Returns true: ViewRootImpl's own draw no-ops. */
  static final class Drawer implements ViewTreeObserver.OnPreDrawListener {
    final Win w;

    Drawer(Win w) {
      this.w = w;
    }

    @Override
    public boolean onPreDraw() {
      if (!w.visible) return true;
      View v = w.root.getView();
      if (v == null) return true;
      int width = w.frame.width(), height = w.frame.height();
      if (width <= 0 || height <= 0) return true;
      if (w.bitmap == null || w.bitmap.getWidth() != width || w.bitmap.getHeight() != height) {
        w.bitmap = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888);
        w.bitmap.setDensity(Screen.dpi);
      }
      w.bitmap.eraseColor(Color.TRANSPARENT);
      Canvas c = new Canvas(w.bitmap);
      c.setDensity(Screen.dpi);
      Fake.set(attachInfo(w.root), attachInfoClass, "mDrawingTime", SystemClock.uptimeMillis());
      surfaceViews(v);
      v.draw(c);
      treeObserver(w.root).dispatchOnDraw();
      compose();
      return true;
    }
  }

  /**
   * SurfaceViews, which get their surface from the window's (there is none here: see above). Each shown one is given
   * a surface of its own, a SurfaceTexture's (an in-process buffer queue; a player's codec, ours, draws the video under
   * the windows instead: Media.drawVideo), and its holder's callbacks are told, as they are added. And it clears its
   * area to transparent as it draws (the hole the video shows through), as once its surface has drawn.
   */
  private static final WeakHashMap<SurfaceView, Set<SurfaceHolder.Callback>> told = new WeakHashMap<>();
  private static final List<SurfaceTexture> textures = new ArrayList<>();

  @SuppressWarnings("unchecked")
  static void surfaceViews(View v) {
    if (v instanceof SurfaceView) {
      SurfaceView sv = (SurfaceView) v;
      Fake.set(sv, SurfaceView.class, "mDrawFinished", true);
      int width = sv.getWidth(), height = sv.getHeight();
      // Its own updates (a pre-draw listener, which marks it framed, then destroys its surface: the window has
      // none) are stopped, at each pass (attached again, it adds the listener again); the surface comes at the next
      // pass (one under way still calls the listener). If it destroys it all the same, it gets another.
      sv.getViewTreeObserver().removeOnPreDrawListener((ViewTreeObserver.OnPreDrawListener) Fake.get(sv, SurfaceView.class, "mDrawListener"));
      Fake.set(sv, SurfaceView.class, "mHaveFrame", false);
      if (!told.containsKey(sv)) {
        told.put(sv, Collections.newSetFromMap(new IdentityHashMap<>()));
        Main.handler().post(sv::invalidate);
      } else if (sv.isShown() && width > 0 && height > 0) {
        Surface s = (Surface) Fake.get(sv, SurfaceView.class, "mSurface");
        if (!s.isValid()) {
          told.get(sv).clear();
          SurfaceTexture t = new SurfaceTexture(false);
          t.setDefaultBufferSize(width, height);
          textures.add(t);
          s.transferFrom(new Surface(t));
          Fake.set(sv, SurfaceView.class, "mSurfaceCreated", true);
          Fake.set(sv, SurfaceView.class, "mSurfaceWidth", width);
          Fake.set(sv, SurfaceView.class, "mSurfaceHeight", height);
          Fake.log("surface given: " + sv.getClass().getName() + " " + width + "x" + height);
        }
        Set<SurfaceHolder.Callback> done = told.get(sv);
        ArrayList<SurfaceHolder.Callback> cbs = (ArrayList<SurfaceHolder.Callback>) Fake.get(sv, SurfaceView.class, "mCallbacks");
        for (SurfaceHolder.Callback cb : new ArrayList<>(cbs)) {
          if (!done.add(cb)) continue;
          cb.surfaceCreated(sv.getHolder());
          cb.surfaceChanged(sv.getHolder(), PixelFormat.RGBA_8888, width, height);
        }
      }
    }
    if (v instanceof ViewGroup) {
      ViewGroup g = (ViewGroup) v;
      for (int i = 0; i < g.getChildCount(); i++) surfaceViews(g.getChildAt(i));
    }
  }

  /** Composes the visible windows at the end of this looper turn (once, however many windows drew). */
  static void compose() {
    if (composePending) return;
    composePending = true;
    Main.handler().post(Windows::composeNow);
  }

  static void composeNow() {
    composePending = false;
    if (screen == null) {
      screen = Bitmap.createBitmap(Screen.width, Screen.height, Bitmap.Config.ARGB_8888);
      screen.setDensity(Screen.dpi);
      screenCanvas = new Canvas(screen);
    }
    long t0 = System.nanoTime();
    screenCanvas.drawColor(Color.BLACK);
    Media.drawVideo(screenCanvas);   // (a video a MediaCodec renders: under the windows, through a SurfaceView's hole)
    for (Win w : sorted()) {
      if (!w.visible || w.bitmap == null) continue;
      if ((w.attrs.flags & WindowManager.LayoutParams.FLAG_DIM_BEHIND) != 0) {
        screenCanvas.drawColor(Color.argb((int) (w.attrs.dimAmount * 255), 0, 0, 0));
      }
      screenCanvas.drawBitmap(w.bitmap, w.frame.left, w.frame.top, null);
    }
    Host.present(screen);
    Media.composed(System.nanoTime() - t0);
    if (frames++ == 0) {
      firstFrameNs = System.nanoTime();
      Fake.log(String.format("first frame %.0f ms after start", (firstFrameNs - Main.startNs) / 1e6));
    }
  }

  /** IWindowManager. */
  public static final class Manager {
    final IWindowSession session = Fake.service(IWindowSession.class, new Session());

    public IWindowSession openSession(Object[] a) {
      return session;
    }

    public float getCurrentAnimatorScale() {
      return Main.animatorScale;
    }

    public float getAnimationScale(int which) {
      return Main.animatorScale;
    }

    public void getInitialDisplaySize(int d, Point p) {
      p.set(Screen.width, Screen.height);
    }

    public void getBaseDisplaySize(int d, Point p) {
      p.set(Screen.width, Screen.height);
    }

    public int getInitialDisplayDensity(int d) {
      return Screen.dpi;
    }

    public int getBaseDisplayDensity(int d) {
      return Screen.dpi;
    }

    public boolean getWindowInsets(WindowManager.LayoutParams attrs, int d, InsetsState out) {
      out.setDisplayFrame(display());
      return false;
    }

    public Configuration attachWindowContextToDisplayArea(Object[] a) {
      return Screen.config();
    }

    public int getWindowingMode(int d) {
      return WindowConfiguration.WINDOWING_MODE_FULLSCREEN;
    }

    public boolean isInTouchMode() {
      return true;
    }
  }

  static IWindowManager service() {
    return Fake.service(IWindowManager.class, new Manager());
  }
}
