package org.cairnport.launcher;

import android.content.Context;
import android.content.SharedPreferences;
import android.os.Environment;
import android.system.ErrnoException;
import android.system.Os;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.*;
import java.text.SimpleDateFormat;
import java.util.*;
import java.util.regex.*;

/** Where everything is, the settings shared with the game, and the copies of the saved games. */
final class Game {
    static final String FOLDER = "folder", FPS = "fps", SIZE = "size", QUALITY = "quality", PICTURE = "picture", LOG = "performance_log";
    static final int SMOOTH_PLUS = 2;                           // the picture mode of a player who chose none
    static SharedPreferences prefs(Context c) { return c.getSharedPreferences("cairn", Context.MODE_PRIVATE); }      // the second screen's settings are in here too (Companion.java)
    static File result(Context c) { return App.game(c); }
    static File kit(Context c) { return new File(c.getFilesDir(), "kit"); }
    static File work(Context c) { return new File(c.getFilesDir(), "work"); }
    static File external(Context c) { return c.getExternalFilesDir(null); }

    static boolean isCairn(File f) { return new File(f, "GameAssembly.dll").isFile() && new File(f, "Cairn_Data/StreamingAssets").isDirectory(); }
    static File folder(Context c) { String s = prefs(c).getString(FOLDER, null); return s == null ? null : new File(s); }
    static boolean ready(Context c) { return new File(result(c), "made.txt").isFile(); }
    /** The converted game was made by another version of this launcher. */
    static boolean outdated(Context c) { return ready(c) && !text(new File(result(c), "made.txt")).trim().equals(asset(c, "version.txt").trim()); }

    static String text(File f) { try { return new String(Files.readAllBytes(f.toPath()), StandardCharsets.UTF_8); } catch (IOException e) { return ""; } }
    static void write(File f, String s) throws IOException {
        File t = new File(f.getPath() + ".new"); Files.write(t.toPath(), s.getBytes(StandardCharsets.UTF_8)); Files.move(t.toPath(), f.toPath(), StandardCopyOption.REPLACE_EXISTING);
    }
    static String asset(Context c, String name) {
        try (InputStream i = c.getAssets().open(name)) { ByteArrayOutputStream o = new ByteArrayOutputStream(); copy(i, o); return o.toString("UTF-8"); } catch (IOException e) { return ""; }
    }
    static void copy(InputStream i, OutputStream o) throws IOException { byte[] b = new byte[1 << 17]; for (int n; (n = i.read(b)) > 0; ) o.write(b, 0, n); }

    /** What the game's native side reads when it starts. The engine's room for the data path is small, so it gets a short link. */
    static void prepare(Context c) throws IOException {
        File link = new File(c.getFilesDir(), "s");
        try { try { Os.remove(link.getPath()); } catch (ErrnoException e) { /* there was none */ } Os.symlink(new File(folder(c), "Cairn_Data/StreamingAssets").getPath(), link.getPath()); }
        catch (ErrnoException e) { throw new IOException(e); }
        SharedPreferences p = prefs(c);
        write(new File(external(c), "env.txt"), "CAIRN_STREAMING=" + link + "\nCAIRN_FPS=" + p.getInt(FPS, 60) + "\nCAIRN_SIZE=" + p.getString(SIZE, "1280x720") + "\nCAIRN_QUALITY=" + p.getInt(QUALITY, 0) + "\nCAIRN_PICTURE=" + p.getInt(PICTURE, SMOOTH_PLUS) + "\nCAIRN_LOG=" + (p.getBoolean(LOG, false) ? 1 : 0) + "\n" + asset(c, "extra_env.txt"));
    }

    /** Copies what the game measured to where the player's own apps and a cable can reach it. */
    static File report(Context c) throws IOException {
        File to = new File(Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DOCUMENTS), "Cairn log"); int n = 0;
        if (!to.isDirectory() && !to.mkdirs()) throw new IOException("cannot make " + to);
        for (String s : new String[] { "performance.txt", "log.txt" }) { File f = new File(external(c), s); if (f.isFile()) { Files.copy(f.toPath(), new File(to, s).toPath(), StandardCopyOption.REPLACE_EXISTING); n++; } }
        if (n == 0) throw new IOException("There is nothing yet: play first."); return to;
    }

    // ---- the game's own settings file, once the game has made it: what is set here also shows in the game's menu, and the other way round
    private static File configuration(Context c) { return new File(external(c), "user/TheGameBakers/Cairn_RETAIL/PERSISTENT/PLAYER/CONFIGURATION.TXT"); }
    private static Matcher find(String s, String key) { return Pattern.compile("(?m)^( +" + key + ": )(-?\\d+)").matcher(s); }
    static boolean hasConfiguration(Context c) { return configuration(c).isFile(); }
    /** The first match is the entry for this device's GPU; the ones after it are the game's unused fallback. */
    static int get(Context c, String key, int otherwise) { Matcher m = find(text(configuration(c)), key); return m.find() ? Integer.parseInt(m.group(2)) : otherwise; }
    static void set(Context c, String... pairs) throws IOException {
        if (!hasConfiguration(c)) return;
        String s = text(configuration(c));
        for (int i = 0; i < pairs.length; i += 2) { Matcher m = find(s, pairs[i]); if (m.find()) s = s.substring(0, m.start(2)) + pairs[i + 1] + s.substring(m.end(2)); if (pairs[i].equals("quality")) s = s.replaceFirst("customQuality: true", "customQuality: false"); }
        write(configuration(c), s);
    }

    // ---- saved games: Android deletes an app's folder together with the app, so copies are kept in Documents
    static File saves(Context c) { return new File(external(c), "user"); }
    static File copies() { return new File(Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DOCUMENTS), "Cairn saves"); }
    private static long newest(File f) { long t = f.isFile() ? f.lastModified() : 0; File[] l = f.listFiles(); if (l != null) for (File x : l) t = Math.max(t, newest(x)); return t; }
    private static final Pattern NAME = Pattern.compile("\\d{4}-\\d\\d-\\d\\d \\d\\d\\.\\d\\d\\.\\d\\d");
    static File[] backups() { File[] l = copies().listFiles(f -> f.isDirectory() && NAME.matcher(f.getName()).matches()); if (l == null) l = new File[0]; Arrays.sort(l, Comparator.comparing(File::getName).reversed()); return l; }
    static String name(long t) { return new SimpleDateFormat("yyyy-MM-dd HH.mm.ss", Locale.ROOT).format(new Date(t)); }
    /** Copies the saves if they changed since the last copy; the ten latest stay. */
    static synchronized void backUp(Context c) throws IOException {
        if (!Environment.isExternalStorageManager() || !new File(saves(c), "TheGameBakers").isDirectory()) return;
        long t = newest(saves(c)); File to = new File(copies(), name(t)); if (t == 0 || to.exists()) return;
        File half = new File(copies(), "unfinished"); delete(half); tree(saves(c), half); if (!half.renameTo(to)) throw new IOException("the copy could not be put in place");
        File[] all = backups(); for (int i = 10; i < all.length; i++) delete(all[i]);
    }
    static synchronized void restore(Context c, File from) throws IOException {
        backUp(c); File half = new File(external(c), "user.new"), old = new File(external(c), "user.old"); delete(half); delete(old); tree(from, half);
        if (saves(c).exists() && !saves(c).renameTo(old) || !half.renameTo(saves(c))) throw new IOException("the saves could not be put in place"); delete(old);
    }
    static void tree(File from, File to) throws IOException {
        if (from.isDirectory()) { if (!to.isDirectory() && !to.mkdirs()) throw new IOException("cannot make " + to); for (File f : Objects.requireNonNull(from.listFiles())) tree(f, new File(to, f.getName())); }
        else { Files.copy(from.toPath(), to.toPath(), StandardCopyOption.REPLACE_EXISTING); to.setLastModified(from.lastModified()); }
    }
    static void delete(File f) { if (!Files.isSymbolicLink(f.toPath())) { File[] l = f.listFiles(); if (l != null) for (File x : l) delete(x); } f.delete(); }
    static long size(File f) { if (f.isFile()) return f.length(); long n = 0; File[] l = f.listFiles(); if (l != null) for (File x : l) n += size(x); return n; }
}
