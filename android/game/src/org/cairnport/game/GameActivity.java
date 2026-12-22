package org.cairnport.game;

import android.media.AudioAttributes;
import android.os.Build;
import android.os.Bundle;
import android.os.CombinedVibration;
import android.os.VibrationEffect;
import android.os.Vibrator;
import android.os.VibratorManager;
import android.view.Display;
import android.view.InputDevice;
import android.view.WindowManager;
import java.io.BufferedReader;
import java.io.FileReader;

/** Unity's player, always asking for Vulkan: the game's Windows shaders include Vulkan versions but no OpenGL ES ones. */
public class GameActivity extends PlayerActivity {
    @Override String arguments() { getExternalFilesDir(null); return "-force-vulkan"; }

    /** Frames wait for the screen's next tick: at 60 Hz one that takes 17 ms is shown after 33, at 120 Hz after 25. */
    private void fastScreen() {
        Display d = getWindowManager().getDefaultDisplay();
        Display.Mode now = d.getMode(), best = now;
        for (Display.Mode m : d.getSupportedModes())
            if (m.getPhysicalWidth() == now.getPhysicalWidth() && m.getPhysicalHeight() == now.getPhysicalHeight() && m.getRefreshRate() > best.getRefreshRate()) best = m;
        WindowManager.LayoutParams a = getWindow().getAttributes();
        a.preferredDisplayModeId = best.getModeId();
        getWindow().setAttributes(a);
        android.util.Log.i("Unity", "screen: " + now.getRefreshRate() + " Hz, asking for " + best.getRefreshRate());
    }

    // ---- vibration: runtime/rumble_android.c says how strong, this plays it on the controller, or on the device if the controller has no motor
    private static native int rumble(int last, int ms);
    private static final int RENEW = 400, LENGTH = 700;         // a level that stays is played again before it runs out; if the game hangs, it stops
    private static volatile boolean visible;
    private static boolean started;
    private Companion companion;                                // the second screen, on devices that have one

    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);
        fastScreen();
        companion = new Companion(this);
        if (started) return;
        started = true;
        Thread t = new Thread(this::vibrate, "Rumble");
        t.setDaemon(true);
        t.start();
    }
    @Override protected void onResume() { super.onResume(); visible = true; companion.resume(); }
    @Override protected void onPause() { visible = false; companion.pause(); super.onPause(); }
    @Override protected void onDestroy() { companion.destroy(); super.onDestroy(); }

    /** The game code changes the engine while it is being loaded, so only the engine may load it. */
    static boolean loaded() throws Exception {
        try (BufferedReader r = new BufferedReader(new FileReader("/proc/self/maps"))) {
            for (String l; (l = r.readLine()) != null; ) if (l.endsWith("/libil2cpp.so")) return true;
        }
        return false;
    }
    private void vibrate() {
        try {
            while (!loaded()) Thread.sleep(500);
            System.loadLibrary("il2cpp");
            InputDevice pad = null;
            for (int last = 0; ; ) {
                int v = rumble(last, last == 0 ? 60000 : RENEW);
                if (!visible) v = 0;
                if (v != 0 && last == 0) pad = padWithMotor();
                if (v != 0) play(pad, v >> 8, v & 255); else if (last != 0) stop(pad);
                if (!visible) Thread.sleep(100);                // otherwise a level the game left on would spin this loop
                last = v;
                Thread.sleep(25);
            }
        } catch (Throwable e) {
            android.util.Log.w("Unity", "vibration is off", e);
        }
    }
    private static InputDevice padWithMotor() {
        for (int id : InputDevice.getDeviceIds()) {
            InputDevice d = InputDevice.getDevice(id);
            if (d != null && d.supportsSource(InputDevice.SOURCE_GAMEPAD) && d.getVibrator().hasVibrator()) return d;
        }
        return null;
    }
    private void play(InputDevice pad, int low, int high) {
        if (pad != null && Build.VERSION.SDK_INT >= 31) {
            VibratorManager m = pad.getVibratorManager();
            int[] ids = m.getVibratorIds();
            if (ids.length >= 2) {                              // the first motor is the heavy one
                CombinedVibration.ParallelCombination c = CombinedVibration.startParallel();
                if (low > 0) c.addVibrator(ids[0], VibrationEffect.createOneShot(LENGTH, low));
                if (high > 0) c.addVibrator(ids[1], VibrationEffect.createOneShot(LENGTH, high));
                m.vibrate(c.combine());
                return;
            }
        }
        Vibrator one = motor(pad);
        int level = Math.min(255, Math.max(low, high * 3 / 4));
        if (level == 0) return;
        if (!one.hasAmplitudeControl()) {                       // on or off only: leave the faint ones out
            if (level < 64) { one.cancel(); return; }
            level = VibrationEffect.DEFAULT_AMPLITUDE;
        }
        one.vibrate(VibrationEffect.createOneShot(LENGTH, level), new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_GAME).build());
    }
    private void stop(InputDevice pad) {
        if (pad != null && Build.VERSION.SDK_INT >= 31) pad.getVibratorManager().cancel();
        motor(pad).cancel();
    }
    private Vibrator motor(InputDevice pad) { return pad != null ? pad.getVibrator() : (Vibrator) getSystemService(VIBRATOR_SERVICE); }
}
