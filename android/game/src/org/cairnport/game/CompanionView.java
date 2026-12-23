package org.cairnport.game;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BlurMaskFilter;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.DashPathEffect;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.graphics.Typeface;
import android.text.Layout;
import android.text.StaticLayout;
import android.text.TextPaint;
import android.view.MotionEvent;
import android.view.View;
import java.util.ArrayList;
import java.util.Collections;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/** What the second screen shows, drawn for 1240 x 1080 and scaled. Four pages that follow the game by themselves, and a few settings. */
final class CompanionView extends View {
    private static final int W = 1240, H = 1080, BAR = 132;
    private static final int BACK = 0xff16201f, PANEL = 0xff22302e, EDGE = 0xff0b1110, BUTTON = 0xff2d3f3b, TEXT = 0xffefe8d6, SOFT = 0xffc6d0c9, MUTED = 0xffa9b7af, ACCENT = 0xffe3b768,
        WARN = 0xffe0614a, WARN_TEXT = 0xfff08a76, GOOD = 0xffa8dcbb, WATER = 0xff93bfdd, WARMTH = 0xffd98d55, LINE = 0xff34474a, OFF_TEXT = 0xff6f7f79;
    private static final int CLIMB = 0, BAG = 1, ROUTE = 2, CAMP = 3, SETTINGS = 4, OFF = 5;
    private static final String[] TABS = { "Climb", "Bag", "Route", "Camp" };
    private static final String[] SKY = { "", "Clear", "Light rain", "Heavy rain", "Thunder far off", "Rain, thunder far off", "Thunderstorm", "Fog", "Some cloud", "Heavy cloud" };
    private static final String[] BOT = { "Ready", "Busy", "Waiting for your call", "Can fetch a piton", "Playing a message", "Has a message", "Waiting for a message", "Receiving a message", "Broken" };

    private final Companion owner;
    private final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG), line = new Paint(Paint.ANTI_ALIAS_FLAG), image = new Paint(Paint.FILTER_BITMAP_FLAG | Paint.ANTI_ALIAS_FLAG);
    private final TextPaint type = new TextPaint(Paint.ANTI_ALIAS_FLAG);
    private final Typeface normal = Typeface.create("sans-serif-condensed-medium", Typeface.NORMAL), bold = Typeface.create("sans-serif-condensed", Typeface.BOLD);
    private Map<String, String> now = new HashMap<>();
    private int page = CLIMB, follows = -1;                                     // follows: the page the game last asked for
    private float scale = 1, left, top;

    /** A place to tap. Those with a long press need half a second, so a stray thumb does nothing. */
    private static final class Spot { RectF r; Runnable run; boolean hold; String id; }
    private final List<Spot> spots = new ArrayList<>();
    private String pressed, told; private long toldAt; private float heldFor;
    private final Runnable holding = this::grow;

    CompanionView(Context c, Companion owner) { super(c); this.owner = owner; setBackgroundColor(BACK); line.setStyle(Paint.Style.STROKE); line.setStrokeCap(Paint.Cap.ROUND); line.setStrokeJoin(Paint.Join.ROUND); show(owner.on() ? CLIMB : OFF); }

    // ---------------------------------------------------------------- from the game
    void update(Map<String, String> m) {
        if (m.equals(now)) return;
        now = m;
        int fits = num("camp", 0) == 1 ? CAMP : num("far", 0) == 1 ? ROUTE : num("menu", 0) == 1 ? BAG : CLIMB;
        if (fits != follows) { follows = fits; if (page < SETTINGS) show(fits); }
        invalidate();
    }
    private void show(int p) {
        page = p;
        owner.need(p == OFF ? 0 : Companion.WANT | (p == BAG ? Companion.BAG : 0) | (p == ROUTE ? Companion.ROUTE : 0) | (p == CAMP ? Companion.CAMP : 0) | (clean() ? Companion.CLEAN_TOP : 0) | (p == SETTINGS ? Companion.PICTURE : 0));
        invalidate();
    }
    private String str(String k) { return now.get(k); }
    private int num(String k, int other) { try { String s = now.get(k); return s == null ? other : Integer.parseInt(s.trim()); } catch (NumberFormatException e) { return other; } }
    private float real(String k, float other) { try { String s = now.get(k); return s == null ? other : Float.parseFloat(s); } catch (NumberFormatException e) { return other; } }
    private boolean flag(String k, int i) { String s = now.get(k); return s != null && i < s.length() && s.charAt(i) == '1'; }
    private boolean clean() { return owner.prefs.getBoolean(Companion.CLEAN, false); }
    private boolean quiet() { return owner.prefs.getBoolean(Companion.QUIET, false); }

    // ---------------------------------------------------------------- touching
    @Override public boolean onTouchEvent(MotionEvent e) {
        float x = (e.getX() - left) / scale, y = (e.getY() - top) / scale;
        switch (e.getActionMasked()) {
            case MotionEvent.ACTION_DOWN:
                pressed = null;
                for (Spot s : spots) if (s.r.contains(x, y)) pressed = s.id;             // the last one drawn is on top
                Spot s = spot(pressed);
                heldFor = 0;
                if (s != null && s.hold) postDelayed(holding, 16);
                if (page == ROUTE && s == null) { dragX = x; dragY = y; dragging = true; }
                break;
            case MotionEvent.ACTION_MOVE:
                if (dragging) { panX += x - dragX; panY += y - dragY; dragX = x; dragY = y; break; }
                Spot m = spot(pressed);
                if (m != null && !m.r.contains(x, y)) { pressed = null; break; }
                return true;
            case MotionEvent.ACTION_UP:
                Spot u = spot(pressed);
                pressed = null; dragging = false;
                if (u != null && !u.hold && u.r.contains(x, y)) u.run.run();
                else if (u != null && u.hold && heldFor < 1) tell("Hold to use");
                break;
            case MotionEvent.ACTION_CANCEL: pressed = null; dragging = false; break;
            default: return true;
        }
        invalidate();
        return true;
    }
    private Spot spot(String id) { if (id != null) for (Spot s : spots) if (s.id.equals(id)) return s; return null; }
    private void grow() {
        Spot s = spot(pressed);
        if (s == null || !s.hold) return;
        heldFor += 16 / 550f;
        if (heldFor >= 1) { pressed = null; s.run.run(); } else postDelayed(holding, 16);
        invalidate();
    }
    private void tell(String t) { told = t; toldAt = System.currentTimeMillis(); postInvalidateDelayed(1600); }
    private void tap(String id, RectF r, boolean hold, Runnable run) { Spot s = new Spot(); s.id = id; s.r = new RectF(r); s.hold = hold; s.run = run; spots.add(s); }

    // ---------------------------------------------------------------- drawing
    private Canvas c;
    @Override protected void onSizeChanged(int w, int h, int ow, int oh) { scale = Math.min(w / (float) W, h / (float) H); left = (w - W * scale) / 2; top = (h - H * scale) / 2; }
    @Override protected void onDraw(Canvas canvas) {
        c = canvas; spots.clear(); if (page == OFF) c.drawColor(0xff000000);
        c.save(); c.translate(left, top); c.scale(scale, scale);
        if (page == OFF) { RectF r = new RectF(W / 2f - 260, H / 2f - 64, W / 2f + 260, H / 2f + 64); fill.setColor(down("on") ? PANEL : 0xff0c1211); c.drawRoundRect(r, 14, 14, fill); text("Turn on the companion", W / 2f, H / 2f + 14, 38, OFF_TEXT, true, 1); tap("on", r, false, () -> { owner.prefs.edit().putBoolean(Companion.ON, true).apply(); now = new HashMap<>(); show(Math.max(0, follows)); }); c.restore(); return; }
        if (page == SETTINGS) settings();
        else if (num("game", 0) == 0) { text("Cairn", W / 2f, 430, 96, TEXT, true, 1); text("This screen wakes up when you are on the mountain.", W / 2f, 510, 38, MUTED, false, 1); }
        else if (page == BAG) bag(); else if (page == ROUTE) route(); else if (page == CAMP) camp(); else climb();
        bar();
        if (told != null && System.currentTimeMillis() - toldAt < 1500) {
            float w = width(told, 40, true) + 80; RectF r = new RectF(W / 2f - w / 2, 820, W / 2f + w / 2, 912); box(r, EDGE, ACCENT); text(told, W / 2f, 880, 40, TEXT, true, 1);
        }
        c.restore();
    }
    private void bar() {
        float y = H - BAR, gear = 136, w = (W - gear) / 4;
        for (int i = 0; i < 4; i++) {
            final int p = i; RectF r = new RectF(i * w, y, (i + 1) * w, H); boolean on = page == i;
            fill.setColor(on ? ACCENT : down("tab" + i) ? BUTTON : PANEL); c.drawRect(r, fill); text(TABS[i], r.centerX(), y + 82, 42, on ? EDGE : TEXT, true, 1); tap("tab" + i, r, false, () -> show(p));
        }
        RectF r = new RectF(4 * w, y, W, H); boolean on = page == SETTINGS; fill.setColor(on ? ACCENT : down("gear") ? BUTTON : PANEL); c.drawRect(r, fill);
        fill.setColor(on ? EDGE : TEXT); for (int i = -1; i <= 1; i++) c.drawCircle(r.centerX() + i * 26, r.centerY(), 8, fill);
        tap("gear", r, false, () -> show(page == SETTINGS ? Math.max(0, follows) : SETTINGS));
        fill.setColor(EDGE); c.drawRect(0, y, W, y + 4, fill); for (int i = 1; i <= 4; i++) c.drawRect(i * w - 2, y, i * w + 2, H, fill);
    }
    private boolean down(String id) { return id.equals(pressed); }
    private void box(RectF r, int colour, int edge) { fill.setColor(colour); c.drawRoundRect(r, 14, 14, fill); line.setPathEffect(null); line.setColor(edge); line.setStrokeWidth(4); c.drawRoundRect(r.left + 2, r.top + 2, r.right - 2, r.bottom - 2, 13, 13, line); }
    private float width(String s, float size, boolean b) { type.setTypeface(b ? bold : normal); type.setTextSize(size); return type.measureText(s); }
    /** align: 0 left, 1 centre, 2 right */
    private void text(String s, float x, float y, float size, int colour, boolean b, int align) {
        type.setTypeface(b ? bold : normal); type.setTextSize(size); type.setColor(colour); type.setTextAlign(align == 0 ? Paint.Align.LEFT : align == 1 ? Paint.Align.CENTER : Paint.Align.RIGHT); c.drawText(s, x, y, type);
    }
    private void fit(String s, float x, float y, float size, int colour, boolean b, int align, float most) { while (size > 26 && width(s, size, b) > most) size -= 2; text(s, x, y, size, colour, b, align); }
    private void paragraph(String s, float x, float y, float w, float size, int colour, int lines) {
        type.setTypeface(normal); type.setTextSize(size); type.setColor(colour); type.setTextAlign(Paint.Align.LEFT);
        StaticLayout l = StaticLayout.Builder.obtain(s, 0, s.length(), type, (int) w).setMaxLines(lines).setEllipsize(android.text.TextUtils.TruncateAt.END).setAlignment(Layout.Alignment.ALIGN_NORMAL).build();
        c.save(); c.translate(x, y); l.draw(c); c.restore();
    }
    private void button(String id, RectF r, String label, String sub, boolean can, boolean lit, boolean hold, Runnable run) {
        boolean d = down(id); box(r, lit ? ACCENT : d && can ? 0xff3c534e : can ? BUTTON : 0xff1c2827, EDGE);
        if (d && hold && can) { fill.setColor(ACCENT); c.save(); c.clipRect(r.left, r.bottom - r.height() * heldFor, r.right, r.bottom); c.drawRoundRect(r, 14, 14, fill); c.restore(); }
        int col = lit ? EDGE : can ? TEXT : OFF_TEXT; float y = r.centerY();
        if (sub == null) fit(label, r.centerX(), y + 14, 40, col, true, 1, r.width() - 24); else { fit(label, r.centerX(), y - 4, 40, col, true, 1, r.width() - 24); fit(sub, r.centerX(), y + 38, 32, lit ? EDGE : can ? SOFT : OFF_TEXT, false, 1, r.width() - 24); }
        if (can) tap(id, r, hold, run);
    }

    // ---- Climb
    private static final Path PITON = new Path(), FLASK = new Path(), CHALK = new Path(), LAMP = new Path(), REST = new Path(), SAVE = new Path();
    static {                                                                    // on a 48 x 48 square
        PITON.moveTo(20, 6); PITON.lineTo(32, 6); PITON.lineTo(32, 14); PITON.lineTo(20, 14); PITON.close(); PITON.moveTo(26, 14); PITON.lineTo(26, 40); PITON.lineTo(22, 44); PITON.lineTo(22, 14); PITON.moveTo(32, 9); PITON.cubicTo(43, 9, 43, 22, 32, 22);
        FLASK.addRect(19, 5, 29, 11, Path.Direction.CW); FLASK.moveTo(18, 14); FLASK.lineTo(30, 14); FLASK.lineTo(34, 21); FLASK.lineTo(34, 43); FLASK.lineTo(14, 43); FLASK.lineTo(14, 21); FLASK.close(); FLASK.moveTo(14, 28); FLASK.lineTo(34, 28);
        CHALK.moveTo(14, 18); CHALK.lineTo(34, 18); CHALK.lineTo(37, 38); CHALK.cubicTo(37, 46, 11, 46, 11, 38); CHALK.close(); CHALK.moveTo(20, 11); CHALK.lineTo(18, 7); CHALK.moveTo(26, 10); CHALK.lineTo(26, 5); CHALK.moveTo(32, 11); CHALK.lineTo(35, 7);
        LAMP.addRect(10, 20, 28, 32, Path.Direction.CW); LAMP.moveTo(28, 20); LAMP.lineTo(36, 15); LAMP.lineTo(36, 37); LAMP.lineTo(28, 32); LAMP.moveTo(41, 20); LAMP.lineTo(45, 18); LAMP.moveTo(42, 26); LAMP.lineTo(46, 26); LAMP.moveTo(41, 32); LAMP.lineTo(45, 34);
        REST.moveTo(24, 4); REST.lineTo(24, 16); REST.addCircle(24, 22, 5, Path.Direction.CW); REST.moveTo(12, 30); REST.cubicTo(16, 38, 32, 38, 36, 30); REST.moveTo(16, 34); REST.lineTo(12, 44); REST.moveTo(32, 34); REST.lineTo(38, 44);
        SAVE.moveTo(10, 40); SAVE.lineTo(38, 40); SAVE.moveTo(14, 40); SAVE.lineTo(17, 32); SAVE.lineTo(31, 32); SAVE.lineTo(34, 40); SAVE.moveTo(18, 32); SAVE.lineTo(20, 24); SAVE.lineTo(28, 24); SAVE.lineTo(30, 32); SAVE.moveTo(24, 24); SAVE.lineTo(24, 7); SAVE.lineTo(33, 11); SAVE.lineTo(24, 15);
    }
    private int[] quick(int type) {                                             // allowed now, how many left (-1: not counted)
        String s = str("quick"); if (s != null) { String[] p = s.split(","); if (type <= p.length) { String[] q = p[type - 1].split(":"); return new int[] { q[0].charAt(0) - '0', Integer.parseInt(q[1]) }; } } return new int[] { 0, -1 };
    }
    private void action(float x, float y, float h, int type, Path icon, String label, String unit, boolean hold) {
        int[] q = quick(type); boolean can = q[0] == 1; String id = "q" + type; RectF r = new RectF(x, y, x + 220, y + h); boolean d = down(id);
        box(r, d && can ? 0xff3c534e : can ? BUTTON : 0xff1c2827, EDGE);
        if (d && hold && can) { fill.setColor(ACCENT); c.save(); c.clipRect(r.left, r.bottom - h * heldFor, r.right, r.bottom); c.drawRoundRect(r, 14, 14, fill); c.restore(); }
        int col = can ? TEXT : OFF_TEXT; float mid = r.centerX(), up = r.centerY() - 100;
        c.save(); c.translate(mid - 48, up); c.scale(2, 2); line.setPathEffect(null); line.setColor(col); line.setStrokeWidth(3); c.drawPath(icon, line); c.restore();
        text(label, mid, up + 146, 42, col, true, 1);
        if (unit != null && q[1] >= 0) text(q[1] + " " + unit, mid, up + 188, 34, can ? SOFT : OFF_TEXT, false, 1);
        if (can) tap(id, r, hold, () -> owner.act(Companion.QUICK, type, 0));
    }
    private void climb() {
        float h = (H - BAR - 56 - 40) / 3f, x2 = W - 28 - 220;
        action(28, 28, h, 1, PITON, "Piton", "left", false); action(28, 28 + h + 20, h, 2, FLASK, "Drink", "sips", false); action(28, 28 + 2 * (h + 20), h, 3, CHALK, "Chalk", "left", false);
        action(x2, 28, h, 4, LAMP, "Light", null, false); action(x2, 28 + h + 20, h, 6, REST, "Rest", null, false); action(x2, 28 + 2 * (h + 20), h, 7, SAVE, "Save", "markers", true);
        float a = 272, b = W - 272; sky(new RectF(a, 28, b, 178)); vitals(new RectF(a, 198, b, 516)); hands(new RectF(a, 536, b, 774)); rope(new RectF(a, 794, b, H - BAR - 28));
    }
    private void sky(RectF r) {
        box(r, PANEL, EDGE); String t = str("time"); text(t == null ? "--:--" : t, r.left + 28, r.centerY() + 32, 92, TEXT, true, 0);
        int k = num("sky", 0); String name = k > 0 && k < SKY.length ? SKY[k] : ""; float bx = r.right - 92, by = r.bottom - 34;
        float room = bx - 88 - r.left - 28 - 215; fit(name, bx - 88, r.centerY() - 4, 36, TEXT, true, 2, room); int d = num("day", -1); if (d >= 0) text("day " + (d + 1), bx - 88, r.centerY() + 38, 34, MUTED, false, 2);
        float v = real("baro", -1); if (v < 0) return;                          // the game's own barometer: its needle, no forecast in words
        RectF arc = new RectF(bx - 66, by - 66, bx + 66, by + 66); line.setPathEffect(null); line.setStrokeWidth(8);
        for (int i = 0; i < 9; i++) { line.setColor(i < 3 ? WARN : i < 6 ? MUTED : ACCENT); c.drawArc(arc, 194 + i * 17, 9, false, line); }
        double g = Math.toRadians(196 + 148 * Math.min(1, v)); line.setColor(TEXT); line.setStrokeWidth(7); c.drawLine(bx, by, bx + (float) Math.cos(g) * 52, by + (float) Math.sin(g) * 52, line); fill.setColor(TEXT); c.drawCircle(bx, by, 10, fill);
    }
    private static final String[] VITAL = { "hp", "food", "water", "warm" }, VITAL_NAME = { "Health", "Food", "Water", "Warmth" };
    private static final int[] VITAL_COLOUR = { TEXT, ACCENT, WATER, WARMTH };
    private void vitals(RectF r) {
        box(r, PANEL, EDGE); float row = (r.height() - 40) / 4;
        for (int i = 0; i < 4; i++) {
            float y = r.top + 20 + row * i + row / 2, v = Math.max(0, Math.min(1, real(VITAL[i], 0))); boolean low = flag("warn", i) || flag("crit", i), faint = quiet() && !low;
            text(VITAL_NAME[i], r.left + 28, y + 13, 38, faint ? OFF_TEXT : TEXT, true, 0); RectF b = new RectF(r.left + 184, y - 18, r.right - 130, y + 18); fill.setColor(EDGE); c.drawRoundRect(b, 6, 6, fill);
            fill.setColor(low ? WARN : VITAL_COLOUR[i]); fill.setAlpha(faint ? 90 : 255); if (v > .005f) c.drawRoundRect(b.left + 5, b.top + 5, b.left + 5 + (b.width() - 10) * v, b.bottom - 5, 3, 3, fill); fill.setAlpha(255);
            text(low ? flag("crit", i) ? "very low" : "low" : Math.round(v * 100) + "%", r.right - 28, y + 12, low && flag("crit", i) ? 30 : 34, low ? WARN_TEXT : faint ? OFF_TEXT : SOFT, low, 2);
        }
    }
    private boolean looking;                                                    // the fingers, when they are only shown on asking
    private void hands(RectF r) {
        if (quiet() && !looking && num("tape", 0) == 0) { button("look", r, "Check fingers", null, true, false, false, () -> { looking = true; postDelayed(() -> { looking = false; invalidate(); }, 5000); }); return; }
        box(r, PANEL, EDGE); String s = str("fingers"); if (s == null) return; String[] f = s.split(","); if (f.length < 10) return;
        int[] order = { 4, 3, 2, 1, 0, 9, 8, 7, 6, 5 }, tall = { 92, 116, 132, 118, 84, 84, 118, 132, 116, 92 }; float[] at = new float[10]; float step = Math.min(58, (r.width() - 84) / 10), wide = step - 10;
        for (int i = 0; i < 10; i++) at[i] = i < 5 ? r.left + 24 + i * step : r.right - 24 - wide - (9 - i) * step;
        int[] hurt = new int[2], taped = new int[2];
        for (int i = 0; i < 10; i++) {
            String[] p = f[order[i]].split(":"); float v = Float.parseFloat(p[0]); boolean tape = p[1].equals("1"); if (v < 0) continue;
            RectF q = new RectF(at[i], r.top + 164 - tall[i], at[i] + wide, r.top + 164); Path shape = new Path(); shape.addRoundRect(q, new float[] { 24, 24, 24, 24, 8, 8, 8, 8 }, Path.Direction.CW);
            c.save(); c.clipPath(shape); fill.setColor(tape ? TEXT : 0xff6b3a30); c.drawRect(q, fill);
            if (!tape) { fill.setColor(v < .34f ? WARN : v < .67f ? 0xffd98d55 : 0xffc98f6b); c.drawRect(q.left, q.bottom - q.height() * v, q.right, q.bottom, fill); }
            else { line.setColor(0xff8d8571); line.setStrokeWidth(4); for (float y = q.top - 10; y < q.bottom + 20; y += 17) c.drawLine(q.left, y + 12, q.right, y, line); }
            c.restore(); line.setColor(EDGE); line.setStrokeWidth(4); c.drawPath(shape, line); int side = i < 5 ? 0 : 1; if (tape) taped[side]++; else if (v < .67f) hurt[side]++;
        }
        for (int k = 0; k < 2; k++) { String t = (k == 0 ? "Left" : "Right") + (hurt[k] > 0 ? ": " + hurt[k] + " hurt" : taped[k] > 0 ? "" : ": fine") + (taped[k] > 0 ? (hurt[k] > 0 ? ", " : ": ") + taped[k] + " taped" : ""); text(t, k == 0 ? r.left + 24 + step * 2.5f : r.right - 24 - step * 2.5f, r.bottom - 26, 34, hurt[k] > 0 ? WARN_TEXT : SOFT, false, 1); }
    }
    private void rope(RectF r) {
        box(r, PANEL, EDGE); float y = r.centerY(); String m = str("rope");
        line.setColor(m == null ? OFF_TEXT : WARN); line.setStrokeWidth(7); line.setPathEffect(null); c.drawOval(r.left + 34, y - 26, r.left + 78, y + 6, line); c.drawArc(r.left + 36, y - 22, r.left + 76, y + 28, 10, 160, false, line); c.drawLine(r.left + 68, y + 16, r.left + 78, y + 32, line);
        if (m == null) text("No rope", r.left + 104, y + 14, 40, MUTED, true, 0); else { text(m + " m", r.left + 104, y + 8, 54, real("rope", 0) < 5 ? WARN_TEXT : TEXT, true, 0); text("rope left", r.left + 104, y + 44, 32, MUTED, false, 0); }
        int b = num("bot", -1), p = num("placed", 0); if (b >= 0 && b < BOT.length) { text("Climbot", r.right - 28, y - 8, 36, b == 0 ? GOOD : b == 8 ? WARN_TEXT : ACCENT, true, 2); fit(p > 0 && b == 0 ? p + (p == 1 ? " piton in the wall" : " pitons in the wall") : BOT[b], r.right - 28, y + 34, 34, SOFT, false, 2, 330); }
    }

    // ---- Bag
    private static final class Item { int uid, count, kind; float x, y, turn, w, h; String name, about, can = ""; }
    private final Map<Integer, Bitmap> pictures = new HashMap<>(); private final Map<Integer, Integer> asked = new HashMap<>();       // by kind of item
    private int chosen = -1;
    void picture(int uid, Bitmap b) { Integer kind = asked.get(uid); if (kind != null) { pictures.put(kind, b); invalidate(); } }
    private List<Item> items() {
        List<Item> l = new ArrayList<>(); String s = str("items"); if (s == null) return l;
        for (String t : s.split("\n")) { String[] p = t.split("\\|", -1); if (p.length < 11) continue; try { Item i = new Item(); i.uid = Integer.parseInt(p[0]); i.x = Float.parseFloat(p[1]); i.y = Float.parseFloat(p[2]); i.turn = Float.parseFloat(p[3]); i.w = Float.parseFloat(p[4]); i.h = Float.parseFloat(p[5]); i.count = Integer.parseInt(p[6]); i.kind = Integer.parseInt(p[7]); i.name = plain(p[8]); i.about = plain(p[9]); i.can = p[10]; l.add(i); } catch (NumberFormatException e) { /* half a line */ } }
        return l;
    }
    private static String plain(String s) { return s.replaceAll("<[^>]*>", "").trim(); }
    private void bag() {
        List<Item> l = items(); String[] g = str("bag") == null ? null : str("bag").split(","); String[] rows = str("rows") == null ? new String[0] : str("rows").split(",");
        if (g == null || g.length < 6) { text("The bag cannot be read right now", W / 2f, 480, 40, MUTED, false, 1); return; }
        int w = Integer.parseInt(g[0]), h = Integer.parseInt(g[1]), used = Integer.parseInt(g[2]), all = Integer.parseInt(g[3]);
        text("Backpack", 28, 78, 52, TEXT, true, 0); text(all > 0 ? Math.min(100, Math.round(used * 100f / all)) + "% full" : "", 660, 78, 36, MUTED, false, 2);
        int row0 = Integer.parseInt(g[4]), row1 = Math.min(row0 + Integer.parseInt(g[5]), rows.length), col0 = w, col1 = 0; for (int y = row0; y < row1; y++) { String[] e = rows[y].split(":"); col0 = Math.min(col0, Integer.parseInt(e[0])); col1 = Math.max(col1, Integer.parseInt(e[1]) + 1); }
        RectF area = new RectF(28, 104, 660, H - BAR - 28); float across = Math.max(1, col1 - col0) + 1.6f, high = Math.max(1, row1 - row0) + 1, cell = Math.min(area.width() / across, area.height() / high), ox = area.centerX() - (col0 + col1) * cell / 2, oy = area.centerY() + (row0 + row1) * cell / 2;     // rows count from the bottom
        fill.setColor(0xff4a2f27); line.setPathEffect(null); line.setColor(0xff33201b); line.setStrokeWidth(2);
        for (int y = row0; y < row1; y++) { String[] e = rows[y].split(":"); int from = Integer.parseInt(e[0]), to = Integer.parseInt(e[1]); for (int x = from; x <= to; x++) { RectF q = new RectF(ox + x * cell, oy - (y + 1) * cell, ox + (x + 1) * cell, oy - y * cell); c.drawRect(q, fill); if (cell > 14) c.drawRect(q, line); } }
        Item sel = null; for (Item i : l) if (i.uid == chosen) sel = i; if (sel == null && !l.isEmpty()) { sel = l.get(0); chosen = sel.uid; }
        for (Item i : l) {
            float cx = ox + i.x * cell, cy = oy - i.y * cell, iw = i.w * cell, ih = i.h * cell; RectF q = new RectF(-iw / 2, -ih / 2, iw / 2, ih / 2); Bitmap b = pictures.get(i.kind);
            if (!pictures.containsKey(i.kind) && !asked.containsValue(i.kind)) { asked.put(i.uid, i.kind); owner.picture(i.uid); }
            c.save(); c.translate(cx, cy); c.rotate(-i.turn);
            if (i == sel) { fill.setColor(0x55e3b768); c.drawRoundRect(q.left - 5, q.top - 5, q.right + 5, q.bottom + 5, 12, 12, fill); line.setColor(ACCENT); line.setStrokeWidth(4); c.drawRoundRect(q.left - 5, q.top - 5, q.right + 5, q.bottom + 5, 12, 12, line); }
            if (b != null) { float z = Math.min(iw / b.getWidth(), ih / b.getHeight()); c.drawBitmap(b, null, new RectF(-b.getWidth() * z / 2, -b.getHeight() * z / 2, b.getWidth() * z / 2, b.getHeight() * z / 2), image); } else { fill.setColor(0xff8fa39b); c.drawRoundRect(q, 10, 10, fill); }
            c.restore();
            double t = Math.toRadians(i.turn); float bw = (float) (Math.abs(iw * Math.cos(t)) + Math.abs(ih * Math.sin(t))), bh = (float) (Math.abs(iw * Math.sin(t)) + Math.abs(ih * Math.cos(t))); bw = Math.max(bw, 64); bh = Math.max(bh, 64); final int uid = i.uid;
            tap("item" + uid, new RectF(cx - bw / 2, cy - bh / 2, cx + bw / 2, cy + bh / 2), false, () -> chosen = uid);
        }
        float x = 696, r = W - 28; boolean open = num("bagopen", 0) == 1; RectF info = new RectF(x, 28, r, 512); box(info, PANEL, EDGE);
        if (sel != null) { fit(sel.name, x + 28, 90, 48, TEXT, true, 0, r - x - 56); if (sel.count > 1) text(sel.count + " parts", x + 28, 136, 34, MUTED, false, 0); paragraph(sel.about, x + 28, sel.count > 1 ? 156 : 116, r - x - 56, 34, SOFT, 8); } else paragraph("The bag is empty.", x + 28, 60, r - x - 56, 40, MUTED, 2);
        float half = (r - x - 20) / 2, y = 532;
        if (!open) { button("open", new RectF(x, y, r, y + 144), "Open the backpack", quick(5)[0] == 1 ? "to use, sort or shake" : "not possible right now", quick(5)[0] == 1, quick(5)[0] == 1, false, () -> owner.act(Companion.QUICK, 5, 0)); return; }
        int n = 0;
        if (sel != null) for (String a : sel.can.split(",")) { int p = a.indexOf(':'); if (p < 0 || n == 4) continue; int which = Integer.parseInt(a.substring(0, p)); String name = verb(a.substring(p + 1)); if (name == null) continue; boolean gone = name.equals("Throw away"); final int uid = sel.uid; RectF q = new RectF(x + (n % 2) * (half + 20), y + (n / 2) * 134, x + (n % 2) * (half + 20) + half, y + (n / 2) * 134 + 118); button("do" + which, q, name, gone ? "hold" : null, true, n == 0 && !gone, gone, () -> owner.act(Companion.ITEM, uid, which)); n++; }
        y = H - BAR - 28 - 118; button("sort", new RectF(x, y, x + half, y + 118), "Sort", null, true, false, false, () -> owner.act(Companion.SORT, 0, 0)); button("shake", new RectF(x + half + 20, y, r, y + 118), "Shake", null, true, false, false, () -> owner.act(Companion.SHAKE, 0, 0));
    }
    private static String verb(String k) {
        switch (k) {
            case "InventoryUseItemAction": return "Use"; case "InventoryDestroyAction": return "Throw away"; case "InventoryCollectCompostAction": return "Take compost"; case "InventoryGivePitonsAction": return "Give pitons"; case "InventoryEquipCustomItemAction": return "Wear";
            case "InventoryTransferToFlaskAction": return "Fill the flask"; case "InventoryTransferFromFlaskAction": return "Pour out"; case "InventoryTransferGearAction": return "Hand over"; case "InventoryTransferAllGearAction": return "Hand over all"; case "InventoryOpenReadablesAction": return "Read"; case "InventoryOpenCharmsAction": return "Charms";
            default: return null;
        }
    }

    // ---- Route
    private static final class Piece { int type; float[] p, saves, falls; boolean current; }
    private final List<Piece> pieces = new ArrayList<>();
    private boolean whole, dragging; private float panX, panY, dragX, dragY, zoom = 1;
    void route(float[] v) {
        pieces.clear();
        for (int o = 0; v != null && o + 6 <= v.length; ) { Piece q = new Piece(); q.type = (int) v[o]; int n = (int) v[o + 2], s = (int) v[o + 3], f = (int) v[o + 4]; q.current = v[o + 5] == 1; o += 6; if (o + n * 6 + (s + f) * 3 > v.length) break; q.p = java.util.Arrays.copyOfRange(v, o, o += n * 6); q.saves = java.util.Arrays.copyOfRange(v, o, o += s * 3); q.falls = java.util.Arrays.copyOfRange(v, o, o += f * 3); if (n > 0) pieces.add(q); }
        invalidate();
    }
    private void route() {
        RectF map = new RectF(28, 28, 28 + 764, H - BAR - 28); box(map, 0xff1c2928, EDGE); float x = 820, r = W - 28;
        List<Piece> show = new ArrayList<>(); int last = -1; for (int i = 0; i < pieces.size(); i++) if (pieces.get(i).type != 1) last = i;
        if (whole) show.addAll(pieces); else if (last >= 0) { int from = last; while (from > 0 && pieces.get(from - 1).type != 1) from--; for (int i = from; i < pieces.size(); i++) if (i <= last || pieces.get(i).current) show.add(pieces.get(i)); }
        float climbed = 0, lo = 1e9f, hi = -1e9f; int saves = 0, falls = 0; double fx = 0, fz = 0;
        for (Piece q : show) { saves += q.saves.length / 3; falls += q.falls.length / 3; for (int i = 0; i + 5 < q.p.length; i += 6) { float y = q.p[i + 1]; lo = Math.min(lo, y); hi = Math.max(hi, y); if (i > 0 && q.type != 1 && y > q.p[i - 5]) climbed += y - q.p[i - 5]; if (q.type == 0) { fx += q.p[i + 3]; fz += q.p[i + 5]; } } }
        if (show.isEmpty()) { text("No climb recorded yet", map.centerX(), map.centerY(), 40, MUTED, false, 1); }
        else {
            double len = Math.hypot(fx, fz); if (len < 1e-3) { fx = 0; fz = 1; len = 1; } double rx = fz / len, rz = -fx / len;       // to the right of someone who faces the wall
            float a = 1e9f, b = -1e9f; for (Piece q : show) for (int i = 0; i + 5 < q.p.length; i += 6) { float s = (float) (q.p[i] * rx + q.p[i + 2] * rz); a = Math.min(a, s); b = Math.max(b, s); }
            float w = Math.max(b - a, 8), h = Math.max(hi - lo, 8), z = Math.min((map.width() - 190) / w, (map.height() - 130) / h) * zoom, mx = map.centerX() + 30 + panX, my = map.centerY() + panY, ca = (a + b) / 2, cy = (lo + hi) / 2;
            c.save(); c.clipRect(map.left + 4, map.top + 4, map.right - 4, map.bottom - 4); float step = 1; for (float s : new float[] { 1, 2, 5, 10, 20, 50, 100, 200, 500, 1000 }) { step = s; if (s * z >= 90) break; }
            line.setPathEffect(null); line.setStrokeWidth(3); int first = (int) Math.floor((cy - map.height() / z - lo) / step), end = (int) Math.ceil((cy + map.height() / z - lo) / step);
            for (int k = first; k <= end; k++) { float y = my - (lo + k * step - cy) * z; if (y < map.top + 20 || y > map.bottom - 6) continue; line.setColor(0x80344743); c.drawLine(map.left + 110, y, map.right, y, line); text(k == 0 ? "0 m" : (k > 0 ? "+" : "") + Math.round(k * step), map.left + 20, y + 11, 32, MUTED, false, 0); }
            for (int pass = 0; pass < 2; pass++) for (Piece q : show) {
                Path p = new Path(); for (int i = 0; i + 5 < q.p.length; i += 6) { float px = mx + ((float) (q.p[i] * rx + q.p[i + 2] * rz) - ca) * z, py = my - (q.p[i + 1] - cy) * z; if (i == 0) p.moveTo(px, py); else p.lineTo(px, py); }
                line.setPathEffect(q.type == 0 || pass == 0 ? null : new DashPathEffect(new float[] { 6, 14 }, 0)); line.setColor(pass == 0 ? EDGE : q.type == 0 ? WARN : q.type == 1 ? MUTED : WATER); line.setStrokeWidth(pass == 0 ? 18 : 9); if (pass == 1 || q.type == 0) c.drawPath(p, line);
            }
            line.setPathEffect(null);
            for (Piece q : show) {
                for (int i = 0; i + 2 < q.saves.length; i += 3) { float px = mx + ((float) (q.saves[i] * rx + q.saves[i + 2] * rz) - ca) * z, py = my - (q.saves[i + 1] - cy) * z; Path t = new Path(); t.moveTo(px - 22, py + 14); t.lineTo(px, py - 24); t.lineTo(px + 22, py + 14); t.close(); fill.setColor(ACCENT); c.drawPath(t, fill); line.setColor(EDGE); line.setStrokeWidth(5); c.drawPath(t, line); }
                for (int i = 0; i + 2 < q.falls.length; i += 3) { float px = mx + ((float) (q.falls[i] * rx + q.falls[i + 2] * rz) - ca) * z, py = my - (q.falls[i + 1] - cy) * z; line.setColor(0xffffab9c); line.setStrokeWidth(7); c.drawLine(px - 14, py - 14, px + 14, py + 14, line); c.drawLine(px + 14, py - 14, px - 14, py + 14, line); }
            }
            Piece e = show.get(show.size() - 1); int i = e.p.length - 6; float px = mx + ((float) (e.p[i] * rx + e.p[i + 2] * rz) - ca) * z, py = my - (e.p[i + 1] - cy) * z; fill.setColor(EDGE); c.drawCircle(px, py, 23, fill); fill.setColor(TEXT); c.drawCircle(px, py, 17, fill); text("You", px + 34, py + 12, 34, TEXT, true, 0);
            c.restore();
        }
        RectF facts = new RectF(x, 28, r, 460); box(facts, PANEL, EDGE); text(whole ? "All so far" : "This climb", x + 28, 92, 46, TEXT, true, 0);
        String[][] f = { { "Climbed", Math.round(climbed) + " m" }, { "Height", show.isEmpty() ? "-" : Math.round(hi - lo) + " m" }, { "Falls", "" + falls }, { "Saves", "" + saves } };
        for (int i = 0; i < 4; i++) { float y = 164 + i * 78; text(f[i][0], x + 28, y, 36, MUTED, false, 0); text(f[i][1], r - 28, y, 38, TEXT, true, 2); if (i < 3) { fill.setColor(LINE); c.drawRect(x + 28, y + 24, r - 28, y + 27, fill); } }
        float half = (r - x - 20) / 2; button("in", new RectF(x + half + 20, 480, r, 598), "+", null, true, false, false, () -> { zoom = Math.min(12, zoom * 1.6f); panX *= 1.6f; panY *= 1.6f; }); button("out", new RectF(x, 480, x + half, 598), "\u2212", null, zoom > 1, false, false, () -> { zoom = Math.max(1, zoom / 1.6f); panX /= 1.6f; panY /= 1.6f; if (zoom == 1) panX = panY = 0; });
        button("centre", new RectF(x, 618, r, 736), "Centre", null, zoom != 1 || panX != 0 || panY != 0, false, false, () -> { zoom = 1; panX = panY = 0; });
        button("whole", new RectF(x, H - BAR - 28 - 144, r, H - BAR - 28), whole ? "Show this climb" : "Show it all", null, true, false, false, () -> { whole = !whole; zoom = 1; panX = panY = 0; });
    }

    // ---- Camp
    private boolean can(int action) { return flag("cando", action - 1); }
    private void camp() {
        boolean in = num("camp", 0) == 1; RectF a = new RectF(28, 28, 620, 178), b = new RectF(28, 198, 620, 516), f = new RectF(28, 536, 620, 774); sky(a); vitals(b); hands(f);
        RectF s = new RectF(28, 794, 620, H - BAR - 28); box(s, PANEL, EDGE); int broken = Math.max(0, num("broken", 0)); text(Math.max(0, quick(1)[1]) + " pitons", s.left + 28, s.centerY() - 4, 38, TEXT, true, 0); text(broken == 0 ? "none broken" : broken + " broken", s.left + 28, s.centerY() + 38, 32, broken > 0 ? WARN_TEXT : MUTED, false, 0);
        text(Math.max(0, num("tapes", 0)) + " tape", s.right - 28, s.centerY() - 4, 38, TEXT, true, 2); text(Math.max(0, num("markers", 0)) + " markers", s.right - 28, s.centerY() + 38, 32, MUTED, false, 2);
        float x = 648, r = W - 28, half = (r - x - 20) / 2;
        if (!in) { RectF e = new RectF(x, 28, r, H - BAR - 28); box(e, PANEL, EDGE); text("Camp", x + 28, 96, 52, TEXT, true, 0); paragraph("When you set up a bivouac, cooking, sleeping, taping and repairs are one tap away here.\n\nOn the way there, this page shows what you will want to look after.", x + 28, 124, r - x - 56, 38, SOFT, 12); return; }
        Object[][] l = { { 4, "Cook", "" }, { 5, "Sleep", "" }, { 6, "Tape fingers", num("tape", 0) == 1 ? "a finger needs it" : "" }, { 1, "Climbot", broken > 0 ? broken + " to repair" : "repairs" }, { 7, "Make medicine", "" }, { 9, "Backpack", "" }, { 10, "Weather", "" }, { 11, "Wait", "" }, { 8, "Save", "" }, { 3, "Break camp", "hold" } };
        float h = (H - BAR - 56 - 80) / 5f;
        for (int i = 0; i < l.length; i++) { final int act = (Integer) l[i][0]; String sub = (String) l[i][2]; boolean ok = can(act), hold = act == 3; RectF q = new RectF(x + (i % 2) * (half + 20), 28 + (i / 2) * (h + 20), x + (i % 2) * (half + 20) + half, 28 + (i / 2) * (h + 20) + h); button("camp" + act, q, (String) l[i][1], sub.isEmpty() ? null : sub, ok, ok && act == 6 && num("tape", 0) == 1, hold, () -> owner.act(Companion.CAMP_ACTION, act, 0)); }
    }

    // ---- Settings
    private static final String[] LEVELS = { "Original", "Smooth", "Smooth+" }, ABOUT = { "The game's own Low", "Sharp, less grass", "Recommended, all scenery" };
    private void settings() {
        text("Settings", 48, 84, 56, TEXT, true, 0); float w = W - 48;
        toggle("quiet", new RectF(48, 112, w, 244), "Always show everything", quiet() ? "Off: full bars fade, fingers only when you ask, like the game" : "All bars and fingers stay in view", !quiet(), () -> owner.prefs.edit().putBoolean(Companion.QUIET, !quiet()).apply());
        toggle("clean", new RectF(48, 258, w, 390), "Clean upper screen", clean() ? "Health bars and rope length are only down here" : "The game keeps its own bars as well", clean(), () -> { owner.prefs.edit().putBoolean(Companion.CLEAN, !clean()).apply(); show(SETTINGS); });
        toggle("off", new RectF(48, 404, w, 536), "Second screen on", "Off leaves this screen black, with one button to turn it back on", true, () -> { owner.prefs.edit().putBoolean(Companion.ON, false).apply(); show(OFF); });
        int level = num("picture", 2); String fps = now.get("picture_fps");
        text("Picture", 48, 602, 44, TEXT, true, 0);
        if (fps != null) text(fps + " fps", w, 602, 36, SOFT, false, 2);
        float gap = 16, each = (W - 96 - 2 * gap) / 3;
        for (int i = 0; i < 3; i++) { final int l = i; float x = 48 + i * (each + gap); button("level" + i, new RectF(x, 624, x + each, 756), LEVELS[i], ABOUT[i], true, level == i, false, () -> { owner.prefs.edit().putInt(Companion.LEVEL, l).apply(); owner.act(Companion.PICTURE_LEVEL, l, 0); }); }
        fit("Greyed out buttons are what the game would refuse too. Save, Throw away and Break camp need a long press.", 48, 818, 30, MUTED, false, 0, W - 96);
    }
    private void toggle(String id, RectF r, String label, String sub, boolean on, Runnable run) {
        box(r, down(id) ? 0xff3c534e : PANEL, EDGE); text(label, r.left + 32, r.centerY() - 6, 44, TEXT, true, 0); text(sub, r.left + 32, r.centerY() + 44, 34, SOFT, false, 0);
        RectF s = new RectF(r.right - 172, r.centerY() - 36, r.right - 32, r.centerY() + 36); fill.setColor(on ? ACCENT : EDGE); c.drawRoundRect(s, 36, 36, fill); fill.setColor(on ? EDGE : MUTED); c.drawCircle(on ? s.right - 36 : s.left + 36, s.centerY(), 26, fill); tap(id, r, false, run);
    }
}
