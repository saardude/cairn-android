package org.cairnport.launcher;

import android.Manifest;
import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.StateListDrawable;
import android.net.Uri;
import android.os.*;
import android.provider.Settings;
import android.view.*;
import android.widget.*;
import java.io.File;
import java.util.*;

/** Setup, settings and the start button. Works by touch and with the controller: every choice is a button that can take the focus. */
public class LauncherActivity extends Activity {
    private static final int BACK = 0xff16201f, PANEL = 0xff22302e, EDGE = 0xff0b1110, BUTTON = 0xff2d3f3b, TEXT = 0xffefe8d6, SOFT = 0xffc6d0c9, ACCENT = 0xffe3b768, WARN = 0xfff08a76, GOOD = 0xffa8dcbb;
    private static final String[] PAGES = { "Play", "Setup", "Settings", "Saves", "About" };
    private final Handler ui = new Handler(Looper.getMainLooper());
    private LinearLayout tabs, body; private ScrollView scroll;
    private int page = -1; private boolean wasRunning; private File browsing;
    private TextView phase, left; private ProgressBar bar;

    // ---- small pieces
    private int px(float dp) { return Math.round(dp * getResources().getDisplayMetrics().density); }
    private GradientDrawable shape(int colour, int edge, int width) { GradientDrawable d = new GradientDrawable(); d.setColor(colour); d.setCornerRadius(px(8)); d.setStroke(px(width), edge); return d; }
    private StateListDrawable states(int colour) {
        StateListDrawable s = new StateListDrawable(); s.addState(new int[] { android.R.attr.state_pressed }, shape(0xff3c534e, ACCENT, 3)); s.addState(new int[] { android.R.attr.state_focused }, shape(colour, colour == ACCENT ? TEXT : ACCENT, 3));
        s.addState(new int[0], shape(colour, EDGE, 2)); return s;
    }
    private static final Typeface NORMAL = Typeface.create("sans-serif-condensed-medium", Typeface.NORMAL), BOLD = Typeface.create("sans-serif-condensed", Typeface.BOLD);
    private TextView words(String s, float size, int colour, boolean bold) { TextView t = new TextView(this); t.setText(s); t.setTextSize(size); t.setTextColor(colour); t.setTypeface(bold ? BOLD : NORMAL); t.setLineSpacing(0, 1.12f); return t; }
    private void say(String s, int colour) { TextView t = words(s, 17, colour, false); t.setPadding(0, px(2), 0, px(10)); t.setMaxWidth(px(620)); body.addView(t); }
    private void head(String s) { TextView t = words(s, 21, TEXT, true); t.setPadding(0, px(12), 0, px(4)); body.addView(t); }
    private Button button(String s, int colour, Runnable r) {
        Button b = new Button(this); b.setText(s); b.setAllCaps(false); b.setTextSize(18); b.setTypeface(BOLD); b.setTextColor(colour == ACCENT ? EDGE : TEXT); b.setBackground(states(colour)); b.setStateListAnimator(null);
        b.setPadding(px(18), px(8), px(18), px(8)); b.setMinHeight(px(48)); b.setMinimumHeight(px(48)); b.setOnClickListener(v -> r.run()); return b;
    }
    private Button add(String s, int colour, Runnable r) { Button b = button(s, colour, r); LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(-2, -2); p.setMargins(0, px(4), 0, px(8)); body.addView(b, p); return b; }
    /** One setting: its name and a row of choices, the current one lit. */
    private void choice(String name, String note, String[] labels, int now, java.util.function.IntConsumer set) {
        head(name); if (note != null) say(note, SOFT);
        LinearLayout row = new LinearLayout(this); LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(-2, -2); p.setMargins(0, 0, px(8), px(4));
        for (int i = 0; i < labels.length; i++) {
            int k = i; Button b = button(labels[i], i == now ? ACCENT : BUTTON, () -> { set.accept(k); int at = scroll.getScrollY(); show(page); scroll.post(() -> scroll.scrollTo(0, at)); again(name + k); }); b.setTag(name + i); row.addView(b, p);
        }
        body.addView(row);
    }
    private void again(String tag) { View v = body.findViewWithTag(tag); if (v != null && !v.isInTouchMode()) v.requestFocus(); }
    private void sure(String title, String text, String yes, Runnable r) { new AlertDialog.Builder(this).setTitle(title).setMessage(text).setPositiveButton(yes, (d, w) -> r.run()).setNegativeButton("Cancel", null).show(); }
    private void trouble(Exception e) { new AlertDialog.Builder(this).setTitle("That did not work").setMessage(e.getMessage() == null ? e.toString() : e.getMessage()).setPositiveButton("OK", null).show(); }

    // ---- the frame
    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);
        LinearLayout all = new LinearLayout(this); all.setBackgroundColor(BACK);
        tabs = new LinearLayout(this); tabs.setOrientation(LinearLayout.VERTICAL); tabs.setPadding(px(16), px(16), px(16), px(16)); tabs.setBackgroundColor(EDGE);
        TextView t = words("Cairn", 32, TEXT, true); t.setPadding(px(6), 0, 0, px(12)); tabs.addView(t);
        for (int i = 0; i < PAGES.length; i++) { int k = i; Button b = button(PAGES[i], PANEL, () -> { browsing = null; show(k); }); b.setGravity(Gravity.CENTER_VERTICAL | Gravity.START); LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(-1, -2); p.setMargins(0, 0, 0, px(6)); tabs.addView(b, p); }
        tabs.addView(new View(this), new LinearLayout.LayoutParams(1, 0, 1)); TextView by = words("Recomp built by\nSaardude", 14, SOFT, false); by.setPadding(px(6), 0, 0, 0); tabs.addView(by);
        all.addView(tabs, new LinearLayout.LayoutParams(px(168), -1));
        body = new LinearLayout(this); body.setOrientation(LinearLayout.VERTICAL); body.setPadding(px(28), px(18), px(28), px(24));
        scroll = new ScrollView(this); scroll.addView(body); all.addView(scroll, new LinearLayout.LayoutParams(0, -1, 1));
        setContentView(all);
    }
    @Override protected void onResume() {
        super.onResume(); if (page < 0) page = Game.ready(this) && !Convert.running ? 0 : 1; show(page); ui.post(tick);
        new Thread(() -> { try { Game.backUp(this); } catch (Exception e) { android.util.Log.w("Cairn", "saves", e); } }).start();
    }
    @Override protected void onPause() { ui.removeCallbacks(tick); super.onPause(); }
    @Override public void onBackPressed() { if (browsing != null) { browsing = null; show(1); } else if (page > 0 && Game.ready(this)) show(0); else super.onBackPressed(); }
    private final Runnable tick = new Runnable() { public void run() {
        if (Convert.running != wasRunning) { if (!Convert.running && Convert.finished) page = 0; if (browsing == null || Convert.running) show(page); }
        if (Convert.running && phase != null) progress();
        ui.postDelayed(this, 500);
    } };
    private void progress() {
        bar.setProgress((int) (Convert.done * 1000)); phase.setText(Convert.phase + "  (" + (int) (Convert.done * 100) + "%)");
        long gone = System.currentTimeMillis() - Convert.started; int minutes = (int) (gone / 60000);
        left.setText(minutes < 1 ? "Just started" : minutes + (minutes == 1 ? " minute" : " minutes") + " so far. You can turn the screen off or use other apps, but don't play anything heavy.");
    }
    private void show(int p) {
        page = p; phase = null; wasRunning = Convert.running; body.removeAllViews(); scroll.scrollTo(0, 0);
        for (int i = 0; i < PAGES.length; i++) { Button b = (Button) tabs.getChildAt(i + 1); b.setBackground(states(i == p ? ACCENT : PANEL)); b.setTextColor(i == p ? EDGE : TEXT); }
        if (p == 0) play(); if (p == 1) { if (browsing != null) browse(); else setup(); } if (p == 2) settings(); if (p == 3) saves(); if (p == 4) about();
    }

    // ---- pages
    private void play() {
        TextView t = words("Climb Mount Kami", 28, TEXT, true); body.addView(t);
        if (!Game.ready(this)) { say("Cairn is not set up on this device yet.", SOFT); add("Set up", ACCENT, () -> show(1)).requestFocus(); return; }
        if (Convert.running) { say("Setup is still running.", SOFT); add("See how far it is", ACCENT, () -> show(1)); return; }
        if (!access()) { say("Android no longer lets this app read your Cairn folder.", WARN); add("Go to setup", ACCENT, () -> show(1)); return; }
        if (Game.folder(this) == null || !Game.isCairn(Game.folder(this))) { say("Your Cairn folder can't be found:\n" + Game.folder(this) + "\nIs the SD card in? If you moved the folder, choose it again.", WARN); add("Go to setup", ACCENT, () -> show(1)); return; }
        if (Game.outdated(this)) { say("An update for the game is ready. It usually takes less than a minute and leaves your saves alone.", GOOD); add("Update", BUTTON, this::convert); }
        Button b = add("Play", ACCENT, this::start); b.setTextSize(26); b.setPadding(px(64), px(14), px(64), px(14)); b.requestFocus();
        say("The first half minute after loading a save can stutter.", SOFT);
    }
    private void start() {
        try { Game.prepare(this); startActivity(new Intent().setClassName(this, "org.cairnport.game.GameActivity")); } catch (Exception e) { trouble(e); }
    }

    private boolean access() { return Environment.isExternalStorageManager(); }
    private void setup() {
        if (Convert.running) {
            head("Setting up Cairn"); phase = words("", 19, ACCENT, true); body.addView(phase);
            bar = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal); bar.setMax(1000); bar.setProgressTintList(android.content.res.ColorStateList.valueOf(ACCENT)); LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(px(560), px(20)); p.setMargins(0, px(8), 0, px(8)); body.addView(bar, p);
            left = words("", 17, SOFT, false); left.setMaxWidth(px(620)); left.setPadding(0, 0, 0, px(12)); body.addView(left); progress();
            say("Keep the device plugged in. It gets warm and the fan will be loud.", SOFT); add("Stop", BUTTON, () -> sure("Stop setting up?", "It goes on where it was when you start it again.", "Stop", Convert::cancel)); return;
        }
        File f = Game.folder(this); boolean have = f != null && access() && Game.isCairn(f);
        if (Convert.error != null) { head("Setup stopped"); say(Convert.error, WARN); }
        head("1. Copy Cairn to this device");
        say("You need Cairn for Windows from Steam, version 1.1.638. On your PC, right-click Cairn in Steam, choose Manage, then Browse local files. Copy the whole Cairn folder (12 GB) to this device or its SD card, over USB or with the card in the PC.", SOFT);
        head("2. Let the launcher read it"); if (access()) say("Allowed.", GOOD);
        else { say("Android asks you to allow access to all files. The game reads its data straight from your folder, so it needs no second copy.", SOFT); add("Allow", ACCENT, () -> startActivity(new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION, Uri.parse("package:" + getPackageName())))).requestFocus(); }
        head("3. Choose the folder"); if (have) say(f.getPath(), GOOD); else if (f != null && access()) say("Cairn is no longer in " + f, WARN);
        if (access()) { Button b = add(have ? "Choose another" : "Choose folder", have ? BUTTON : ACCENT, () -> { browsing = Environment.getExternalStorageDirectory(); found = null; look(); show(1); }); if (!have) b.requestFocus(); }
        head("4. Build the game");
        say(Game.ready(this) && !Game.outdated(this) ? "Done. Your copy is ready to play." : Game.ready(this) ? "This version of the launcher changes how the game is built. Most updates take less than a minute; a few build everything again, which takes about half an hour." : "The launcher turns your copy into one that runs on this device. This takes about half an hour the first time and needs 4.5 GB of free storage while it runs. It also downloads 10 MB of Unity's Android files from Unity.", Game.ready(this) && !Game.outdated(this) ? GOOD : SOFT);
        if (have) { boolean again = Game.ready(this) && !Game.outdated(this); Button b = add(again ? "Build again" : Game.ready(this) ? "Update" : "Start", again ? BUTTON : ACCENT, this::convert); if (!again) b.requestFocus(); }
    }
    private void convert() {
        if (Build.VERSION.SDK_INT >= 33 && checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED) requestPermissions(new String[] { Manifest.permission.POST_NOTIFICATIONS }, 1);
        Convert.begin(this); show(1);
    }

    // ---- choosing the folder
    private volatile List<File> found;
    private static void search(File f, int depth, List<File> to) {
        if (Game.isCairn(f)) { to.add(f); return; } if (depth == 0) return;
        File[] l = f.listFiles(); if (l != null) for (File x : l) if (x.isDirectory() && !x.getName().startsWith(".") && !x.getName().equals("Android")) search(x, depth - 1, to);
    }
    private List<File> roots() { List<File> r = new ArrayList<>(); r.add(Environment.getExternalStorageDirectory()); File[] l = new File("/storage").listFiles(); if (l != null) for (File x : l) if (x.getName().matches("[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}|[0-9A-Fa-f-]{36}")) r.add(x); for (android.os.storage.StorageVolume v : getSystemService(android.os.storage.StorageManager.class).getStorageVolumes()) if (v.getDirectory() != null && !r.contains(v.getDirectory())) r.add(v.getDirectory()); return r; }
    private void look() { new Thread(() -> { List<File> l = new ArrayList<>(); for (File r : roots()) search(r, 5, l); found = l; ui.post(() -> { if (browsing != null) show(1); }); }).start(); }
    private void take(File f) { Game.prefs(this).edit().putString(Game.FOLDER, f.getPath()).apply(); browsing = null; Convert.error = null; show(1); }
    private void browse() {
        List<File> l = found; head("Found on this device"); if (l == null) say("Looking...", SOFT); else if (l.isEmpty()) say("No Cairn folder found. You can look for it below.", SOFT);
        if (l != null) for (File f : l) add(f.getPath(), ACCENT, () -> take(f)).requestFocus();
        head("Or look yourself: " + browsing); LinearLayout row = new LinearLayout(this); LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(-2, -2); p.setMargins(0, 0, px(8), px(8));
        for (File r : roots()) row.addView(button(r.equals(Environment.getExternalStorageDirectory()) ? "Internal storage" : "SD card", BUTTON, () -> { browsing = r; show(1); }), p); row.addView(button("Cancel", BUTTON, () -> { browsing = null; show(1); }), p); body.addView(row);
        if (Game.isCairn(browsing)) add("Use this folder", ACCENT, () -> take(browsing));
        File up = browsing.getParentFile(); if (!roots().contains(browsing) && up != null) add("Up one folder", BUTTON, () -> { browsing = up; show(1); });
        File[] in = browsing.listFiles(f -> f.isDirectory() && !f.getName().startsWith(".")); if (in == null) { say("This folder can't be read.", WARN); return; }
        Arrays.sort(in, Comparator.comparing(f -> f.getName().toLowerCase(Locale.ROOT))); for (File f : in) add(f.getName(), PANEL, () -> { browsing = f; show(1); });
    }

    // ---- settings
    private static final String[] SIZES = { "1280x720", "1600x900", "1920x1080" }; private static final int[] LIMITS = { 60, 50, 40, 30 }, SHAKE = { 0, 50, 100 };
    private void put(String... pairs) { try { Game.set(this, pairs); } catch (Exception e) { trouble(e); } }
    private static int index(int[] l, int v) { for (int i = 0; i < l.length; i++) if (l[i] == v) return i; return -1; }
    private boolean second() { for (Display d : getSystemService(android.hardware.display.DisplayManager.class).getDisplays(android.hardware.display.DisplayManager.DISPLAY_CATEGORY_PRESENTATION)) if (d.getDisplayId() != Display.DEFAULT_DISPLAY) return true; return false; }
    private void settings() {
        SharedPreferences p = Game.prefs(this); boolean made = Game.hasConfiguration(this);
        String size = made ? Game.get(this, "resolutionWidth", 1280) + "x" + Game.get(this, "resolutionHeight", 720) : p.getString(Game.SIZE, SIZES[0]);
        say("Changes apply the next time you start Cairn. Picture size, detail and vibration are also in the game's own menu.", SOFT);
        choice("Picture size", "1280 x 720 is what this port is tuned for.", new String[] { "1280 x 720", "1600 x 900", "1920 x 1080" }, Arrays.asList(SIZES).indexOf(size), i -> { p.edit().putString(Game.SIZE, SIZES[i]).apply(); String[] wh = SIZES[i].split("x"); put("resolutionWidth", wh[0], "resolutionHeight", wh[1]); });
        choice("Detail", null, new String[] { "Low", "Medium", "High" }, made ? Game.get(this, "quality", 0) : p.getInt(Game.QUALITY, 0), i -> { p.edit().putInt(Game.QUALITY, i).apply(); put("quality", "" + i); });
        choice("Picture", "Smooth+ is recommended: the smoothest to play, with the grass, trees and black outlines, and the 3D picture at 90%. Smooth is drawn at full size, with less grass and no outlines. Original is the game's own picture. Walls keep their full detail in all three. The second screen changes it while you play.", new String[] { "Original", "Smooth", "Smooth+" }, p.getInt(Game.PICTURE, Game.SMOOTH_PLUS), i -> p.edit().putInt(Game.PICTURE, i).apply());
        choice("Frame rate limit", "A lower limit saves battery and heat.", new String[] { "60", "50", "40", "30" }, index(LIMITS, p.getInt(Game.FPS, 60)), i -> p.edit().putInt(Game.FPS, LIMITS[i]).apply());
        if (made) choice("Vibration", null, new String[] { "Off", "Half", "Full" }, index(SHAKE, Game.get(this, "vibrationIntensity", 100)), i -> put("vibrationIntensity", "" + SHAKE[i]));
        String[] yes = { "On", "Off" };
        if (second()) {
            choice("Second screen", "Shows your condition, bag, route and camp on the lower screen.", yes, p.getBoolean("second_screen", true) ? 0 : 1, i -> p.edit().putBoolean("second_screen", i == 0).apply());
            choice("Clear upper screen", "Hides the bars on the upper screen that the lower one already shows.", yes, p.getBoolean("second_screen_clean", false) ? 0 : 1, i -> p.edit().putBoolean("second_screen_clean", i == 0).apply());
        }
        choice("Performance log", "For reporting a problem. Writes frame times, load and temperature to a file on this device. Nothing is sent anywhere.", yes, p.getBoolean(Game.LOG, false) ? 0 : 1, i -> p.edit().putBoolean(Game.LOG, i == 0).apply());
        add("Copy the log to Documents/Cairn log", BUTTON, () -> { try { new AlertDialog.Builder(this).setTitle("Copied").setMessage(Game.report(this).getPath()).setPositiveButton("OK", null).show(); } catch (Exception e) { trouble(e); } });
    }

    // ---- saves
    private void saves() {
        say("The game saves on this device only; there is no Steam Cloud. Android deletes an app's saves when you uninstall it, so the launcher keeps the ten latest copies in Documents/Cairn saves.", SOFT);
        if (!access()) { say("Copies start once you allow file access in Setup.", WARN); return; }
        File[] l = Game.backups(); head(l.length == 0 ? "No copies yet" : "Copies"); if (l.length == 0) say("The first one is made when you come back here after playing.", SOFT);
        for (File f : l) add("Put back  " + f.getName().replace('.', ':'), BUTTON, () -> sure("Put back this save?", "Your current save is copied first. Close Cairn before you do this.", "Put back", () -> { try { endGame(); Game.restore(this, f); show(3); Toast.makeText(this, "Done", Toast.LENGTH_SHORT).show(); } catch (Exception e) { trouble(e); } }));
    }
    private void endGame() { for (android.app.ActivityManager.RunningAppProcessInfo i : getSystemService(android.app.ActivityManager.class).getRunningAppProcesses()) if (i.processName.endsWith(":game")) android.os.Process.killProcess(i.pid); }

    private void about() {
        TextView t = words("Unofficial Android port", 24, TEXT, true); body.addView(t);
        say("Cairn is made by The Game Bakers. This port is not made or supported by them. It contains nothing of the game: it only works with your own copy, and what it makes from it stays on this device. Please don't share the built game.", SOFT);
        head("Recomp built by Saardude"); String link = Game.asset(this, "repository.txt").trim();     // empty until the source is on GitHub
        if (!link.isEmpty()) { say(link.replace("https://", ""), SOFT); add("Open on GitHub", BUTTON, () -> { try { startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(link))); } catch (Exception e) { trouble(e); } }); }
        head("What is in this app"); say(Game.asset(this, "notices.txt"), SOFT); add("Licences", BUTTON, this::licences); say("Version " + Game.asset(this, "version.txt").trim(), SOFT);
    }
    private void licences() {
        try {
            String[] l = getAssets().list("licences"); String[] names = new String[l.length]; for (int i = 0; i < l.length; i++) names[i] = l[i].replace(".txt", "").replace('-', ' ');
            new AlertDialog.Builder(this).setTitle("Licences").setItems(names, (d, w) -> new AlertDialog.Builder(this).setTitle(names[w])      // a list of lines: one of them is half a megabyte
                .setAdapter(new ArrayAdapter<>(this, android.R.layout.simple_list_item_1, Game.asset(this, "licences/" + l[w]).split("\n")) { @Override public View getView(int i, View v, ViewGroup g) { TextView t = (TextView) super.getView(i, v, g); t.setTextSize(13); t.setMinHeight(0); t.setMinimumHeight(0); t.setPadding(px(24), 0, px(24), 0); return t; } }, null)
                .setPositiveButton("Close", null).show()).setPositiveButton("Close", null).show();
        } catch (Exception e) { trouble(e); }
    }
}
