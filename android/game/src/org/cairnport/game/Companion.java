package org.cairnport.game;

import android.app.Activity;
import android.app.Presentation;
import android.content.Context;
import android.content.SharedPreferences;
import android.graphics.Bitmap;
import android.hardware.display.DisplayManager;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;
import android.view.Display;
import android.view.Window;
import android.view.WindowManager;
import java.nio.charset.StandardCharsets;
import java.util.HashMap;
import java.util.Map;
import java.util.concurrent.ConcurrentLinkedQueue;

/**
 * The second screen of devices that have one: a window with an ordinary view (CompanionView) that shows what runtime/companion_android.c reads from the
 * running game. The window never takes the focus, so the controller stays with the game. Without a second screen nothing here does anything.
 */
final class Companion implements DisplayManager.DisplayListener {
    static final String PREFS = "cairn", ON = "second_screen", QUIET = "second_screen_quiet", CLEAN = "second_screen_clean", LEVEL = "picture";
    static final int WANT = 1, BAG = 2, ROUTE = 4, CAMP = 8, CLEAN_TOP = 16, PICTURE = 32;   // as in companion_android.c
    static final int QUICK = 1, SORT = 2, SHAKE = 3, ITEM = 4, CAMP_ACTION = 5, PICTURE_LEVEL = 6;

    private static native byte[] read(int flags, int ms);
    private static native void tap(int kind, int a, int b);
    private static native float[] path();
    private static native int[] icon(int uid);

    private final Activity activity;
    private final DisplayManager displays;
    private final Handler ui = new Handler(Looper.getMainLooper());
    final SharedPreferences prefs;
    private final ConcurrentLinkedQueue<int[]> taps = new ConcurrentLinkedQueue<>();
    private final ConcurrentLinkedQueue<Integer> icons = new ConcurrentLinkedQueue<>();
    private volatile int flags;                                         // what the page on show needs; 0: nothing is shown
    private Presentation window;
    private volatile CompanionView view;
    private boolean resumed;

    Companion(Activity a) {
        activity = a;
        prefs = a.getSharedPreferences(PREFS, Context.MODE_PRIVATE);
        displays = (DisplayManager) a.getSystemService(Context.DISPLAY_SERVICE);
        displays.registerDisplayListener(this, ui);
        Thread t = new Thread(this::follow, "Companion");
        t.setDaemon(true);
        t.start();
    }

    /** Looked up every time: the number of the second screen can change while the game runs. */
    static Display second(Context c) {
        DisplayManager m = (DisplayManager) c.getSystemService(Context.DISPLAY_SERVICE);
        for (Display d : m.getDisplays(DisplayManager.DISPLAY_CATEGORY_PRESENTATION)) if (d.getDisplayId() != Display.DEFAULT_DISPLAY) return d;
        return null;
    }
    boolean on() { return prefs.getBoolean(ON, true); }

    void resume() { resumed = true; refresh(); }
    void pause() { resumed = false; refresh(); }
    void destroy() { resumed = false; refresh(); displays.unregisterDisplayListener(this); }
    @Override public void onDisplayAdded(int id) { refresh(); }
    @Override public void onDisplayChanged(int id) { }
    @Override public void onDisplayRemoved(int id) { refresh(); }

    private void refresh() {
        Display d = resumed ? second(activity) : null;
        if (window != null && (d == null || window.getDisplay().getDisplayId() != d.getDisplayId() || !window.isShowing())) {
            flags = 0; view = null;
            try { window.dismiss(); } catch (RuntimeException e) { Log.w("Unity", "second screen", e); }
            window = null;
        }
        if (d == null || window != null) return;
        try {
            Panel p = new Panel(activity, d, this);
            p.show();
            window = p; view = p.view;
            Log.i("Unity", "second screen: " + d.getName() + " " + p.view.getWidth() + " x " + p.view.getHeight());
        } catch (WindowManager.InvalidDisplayException e) { Log.w("Unity", "second screen is gone", e); }
    }

    private static final class Panel extends Presentation {
        final CompanionView view;
        Panel(Context c, Display d, Companion owner) {
            super(c, d, android.R.style.Theme_DeviceDefault_NoActionBar_Fullscreen);
            view = new CompanionView(getContext(), owner);
        }
        @Override protected void onCreate(Bundle b) {
            super.onCreate(b);
            Window w = getWindow();
            w.addFlags(WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE | WindowManager.LayoutParams.FLAG_HARDWARE_ACCELERATED | WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON | WindowManager.LayoutParams.FLAG_LAYOUT_NO_LIMITS);
            setCancelable(false);
            setContentView(view);
            view.setSystemUiVisibility(android.view.View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY | android.view.View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | android.view.View.SYSTEM_UI_FLAG_FULLSCREEN | android.view.View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION);
        }
    }

    // ---- asked by the view
    void need(int f) { flags = f; }
    void act(int kind, int a, int b) { taps.add(new int[] { kind, a, b }); }
    void picture(int uid) { icons.add(uid); }

    /** Everything native happens on this thread. */
    private void follow() {
        try {
            while (!GameActivity.loaded()) Thread.sleep(500);
            System.loadLibrary("il2cpp");
            int drawing = 0, tries = 0;
            String lastPath = null;
            for (;;) {
                int f = flags;
                if (f == 0) { taps.clear(); icons.clear(); drawing = 0; Thread.sleep(200); continue; }
                for (int[] t; (t = taps.poll()) != null; ) tap(t[0], t[1], t[2]);
                byte[] raw = read(f, drawing != 0 || !icons.isEmpty() ? 30 : 100);
                CompanionView v = view;
                if (v == null) continue;
                if (raw != null) {
                    Map<String, String> m = new HashMap<>();
                    StringBuilder items = new StringBuilder();
                    for (String l : new String(raw, StandardCharsets.UTF_8).split("\n")) {
                        int e = l.indexOf('=');
                        if (e < 0) continue;
                        if (l.startsWith("item=")) items.append(l, 5, l.length()).append('\n'); else m.put(l.substring(0, e), l.substring(e + 1));
                    }
                    m.put("items", items.toString());
                    ui.post(() -> v.update(m));
                    String p = m.get("path");
                    if (p != null && !p.equals(lastPath)) { float[] line = path(); lastPath = p; ui.post(() -> v.route(line)); }
                }
                if (drawing == 0 && !icons.isEmpty()) { drawing = icons.poll(); tries = 0; }
                if (drawing != 0) {
                    int[] px = icon(drawing);
                    if (px != null) {
                        final int uid = drawing;
                        Bitmap b = px[0] > 0 ? Bitmap.createBitmap(px, 2, px[0], px[0], px[1], Bitmap.Config.ARGB_8888) : null;
                        ui.post(() -> v.picture(uid, b));
                        drawing = 0;
                    } else if (++tries > 100) drawing = 0;
                }
            }
        } catch (Throwable e) {
            Log.w("Unity", "the second screen is off", e);
        }
    }
}
