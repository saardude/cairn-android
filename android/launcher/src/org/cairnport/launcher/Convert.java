package org.cairnport.launcher;

import android.app.*;
import android.content.Context;
import android.content.Intent;
import android.os.IBinder;
import android.os.PowerManager;
import android.util.Log;
import java.io.*;
import java.net.HttpURLConnection;
import java.net.URL;
import java.util.*;
import java.util.zip.*;
import org.json.*;

/** Runs the conversion (tools/recomp/convert.py) in the background, also with the screen off. The state is static: the launcher's screen looks at it. */
public class Convert extends Service {
    static volatile boolean running, finished;
    static volatile String error, phase = "";
    static volatile float done;
    static volatile long started, stepped;
    private static volatile Process process;
    private static volatile boolean cancelled;

    private static final Object[][] STEPS = {      // name, where it starts and ends in the whole, what the player reads
        { "kit", 0f, .01f, "Unpacking the tools" }, { "check", .01f, .02f, "Checking your copy of Cairn" }, { "download", .02f, .03f, "Getting Unity's Android files from Unity" },
        { "unity", .03f, .035f, "Unpacking Unity's files" }, { "translate", .035f, .24f, "Translating the game code" }, { "write", .24f, .31f, "Writing the translation" },
        { "sound", .31f, .33f, "Translating the sound code" }, { "compile", .33f, .97f, "Building it for this device" }, { "link", .97f, 1f, "Putting the game together" } };
    private void step(String name, float part) {
        for (Object[] s : STEPS) if (s[0].equals(name)) {
            phase = (String) s[3]; float d = (float) s[1] + ((float) s[2] - (float) s[1]) * Math.max(0, Math.min(1, part));
            if ((int) (d * 100) != (int) (done * 100)) ((NotificationManager) getSystemService(NOTIFICATION_SERVICE)).notify(1, note(phase, (int) (d * 100)));
            done = d;
        }
    }
    private Notification note(String text, int percent) {
        ((NotificationManager) getSystemService(NOTIFICATION_SERVICE)).createNotificationChannel(new NotificationChannel("convert", "Setting up Cairn", NotificationManager.IMPORTANCE_LOW));
        return new Notification.Builder(this, "convert").setSmallIcon(android.R.drawable.stat_sys_download).setContentTitle("Setting up Cairn: " + percent + "%").setContentText(text).setProgress(100, percent, false).setOngoing(true)
            .setOnlyAlertOnce(true).setContentIntent(PendingIntent.getActivity(this, 0, new Intent(this, LauncherActivity.class), PendingIntent.FLAG_IMMUTABLE)).build();
    }

    static void begin(Context c) { if (!running) { running = true; finished = cancelled = false; error = null; done = 0; phase = "Starting"; started = System.currentTimeMillis(); c.startForegroundService(new Intent(c, Convert.class)); } }
    static void cancel() { cancelled = true; endPrograms(); }
    /** The converter starts others, which would go on without it. They belong to this app, so it may end them. */
    private static void endPrograms() {
        Process p = process; if (p != null) p.destroyForcibly();
        for (int round = 0; round < 3; round++) for (String n : Objects.requireNonNull(new File("/proc").list())) if (n.matches("\\d+")) {
            String line = Game.text(new File("/proc/" + n + "/cmdline")); if (line.contains("libpythonmain.so") || line.contains("libzig.so")) android.os.Process.killProcess(Integer.parseInt(n));
        }
    }

    @Override public IBinder onBind(Intent i) { return null; }
    @Override public int onStartCommand(Intent i, int flags, int id) {
        startForeground(1, note("Starting", 0));
        if (!running) { stopSelf(); return START_NOT_STICKY; }          // started again by the system without the app
        PowerManager.WakeLock awake = ((PowerManager) getSystemService(POWER_SERVICE)).newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "cairn:convert"); awake.acquire(4 * 3600 * 1000L);
        new Thread(() -> {
            try { convert(); finished = true; }
            catch (Exception e) { Log.w("Cairn", "conversion", e); error = cancelled ? "Stopped. It goes on where it was when you start it again." : e.getMessage() == null ? e.toString() : e.getMessage(); }
            finally { running = false; awake.release(); stopForeground(true); stopSelf(); }
        }, "Convert").start();
        return START_NOT_STICKY;
    }

    private void convert() throws Exception {
        File kit = Game.kit(this), work = Game.work(this); work.mkdirs();
        long need = new File(work, "obj/complete").isFile() ? 1500L << 20 : 4500L << 20;
        if (getFilesDir().getUsableSpace() + Game.size(work) < need) throw new IOException("Setting up needs about " + (need >> 20) / 1000f + " GB of free internal storage.");
        step("kit", 0); unpack(kit); fetch(kit, work);
        String libs = getApplicationInfo().nativeLibraryDir;
        ProcessBuilder b = new ProcessBuilder(libs + "/libpythonmain.so", kit + "/tools/convert.py", kit.getPath(), Game.folder(this).getPath(), work.getPath(), Game.result(this).getPath(), Game.external(this).getPath(), libs + "/libzig.so");
        File tmp = new File(work, "tmp"); Game.delete(tmp); tmp.mkdirs();
        Map<String, String> e = b.environment(); e.put("TMPDIR", tmp.getPath()); e.put("HOME", tmp.getPath()); e.put("LD_LIBRARY_PATH", libs); e.put("PYTHONHOME", kit + "/py"); e.put("PYTHONDONTWRITEBYTECODE", "1");
        process = b.redirectErrorStream(true).start(); String stop = null, last = "";
        try (BufferedReader r = new BufferedReader(new InputStreamReader(process.getInputStream()))) {
            for (String l; (l = r.readLine()) != null; ) {
                if (l.startsWith("@")) { String[] p = l.substring(1).split(" "); step(p[0], Float.parseFloat(p[1]) / Math.max(1, Float.parseFloat(p[2]))); }
                else { Log.i("Cairn", l); if (l.startsWith("! ")) stop = l.substring(2); else if (stop != null) stop += "\n" + l; last = l; }
            }
        }
        int code = process.waitFor(); process = null;
        if (cancelled) throw new IOException("stopped");
        if (code != 0) throw new IOException(stop != null ? stop : "The converter ended unexpectedly (" + code + "). Close other apps and try again. " + last);
    }

    private void unpack(File kit) throws IOException {
        String version = Game.asset(this, "version.txt"); if (Game.text(new File(kit, "version.txt")).equals(version)) return;
        Game.delete(kit); long all = Long.parseLong(Game.asset(this, "kit_files.txt").trim()), n = 0;
        try (ZipInputStream z = new ZipInputStream(new BufferedInputStream(getAssets().open("kit.zip"), 1 << 17))) {
            for (ZipEntry e; (e = z.getNextEntry()) != null; step("kit", ++n / (float) all)) {
                File f = new File(kit, e.getName()); if (!f.getCanonicalPath().startsWith(kit.getCanonicalPath() + "/")) throw new IOException("bad name in kit");
                f.getParentFile().mkdirs(); try (OutputStream o = new FileOutputStream(f)) { Game.copy(z, o); }
                if (e.getName().endsWith(".jar")) f.setReadOnly();
            }
        }
        Game.write(new File(kit, "version.txt"), version);
    }

    /** 10 MB of Unity's own 503 MB installer. The converter checks what comes out of it. */
    private void fetch(File kit, File work) throws IOException, JSONException {
        JSONObject u = new JSONObject(Game.text(new File(kit, "unity.json"))); JSONArray r = u.getJSONArray("ranges"); long all = 0, got = 0;
        for (int i = 0; i < r.length(); i++) all += r.getJSONArray(i).getLong(1) - r.getJSONArray(i).getLong(0);
        for (int i = 0; i < r.length(); i++) {
            long a = r.getJSONArray(i).getLong(0), z = r.getJSONArray(i).getLong(1); File f = new File(work, "unity_" + i + ".bin"), t = new File(work, "unity.part");
            if (f.length() != z - a) {
                HttpURLConnection h = (HttpURLConnection) new URL(u.getString("url")).openConnection(); h.setConnectTimeout(20000); h.setReadTimeout(30000); h.setRequestProperty("Range", "bytes=" + a + "-" + (z - 1));
                try {
                    if (h.getResponseCode() != 206) throw new IOException("Unity's server did not give the file (" + h.getResponseCode() + ").");
                    try (InputStream in = h.getInputStream(); OutputStream o = new FileOutputStream(t)) { byte[] b = new byte[1 << 16]; for (int n; (n = in.read(b)) > 0; ) { if (cancelled) throw new IOException("stopped"); o.write(b, 0, n); got += n; step("download", got / (float) all); } }
                } catch (java.net.UnknownHostException | java.net.SocketException | java.net.SocketTimeoutException e) { throw new IOException("Unity's server cannot be reached. This step needs the internet: 10 MB, once."); }
                finally { h.disconnect(); }
                if (t.length() != z - a || !t.renameTo(f)) throw new IOException("The download from Unity broke off. Try again.");
            } else got += z - a;
        }
    }
}
