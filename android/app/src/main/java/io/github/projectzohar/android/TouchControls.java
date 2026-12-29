package io.github.projectzohar.android;

import android.animation.ValueAnimator;
import android.content.Context;
import android.graphics.Canvas;
import android.graphics.DashPathEffect;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RadialGradient;
import android.graphics.RectF;
import android.graphics.Shader;
import android.graphics.Typeface;
import android.view.HapticFeedbackConstants;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewConfiguration;

import org.libsdl.app.ZoharPadBridge;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/**
 * The gamepad on the screen, over the game's picture: a directional pad, two sticks and their buttons (L3 and
 * R3), the four face buttons, the shoulder buttons and triggers, Select and Start, and at the top a small Zohar that opens
 * the program's settings over the game. Drawn as instruments of the game's world: dark blue glass,
 * pale cyan light in broken rings and brackets, the gold of the Zohar.
 *
 * While the settings are open only the Zohar shows, and a finger anywhere works the settings: a touch
 * is a click, a finger moved up or down turns the list as a wheel does, one moved sideways drags (a
 * slider).
 *
 * When no finger was on the screen for a time that the player chooses (setFadeAfter), or a controller is used
 * (controllerUsed), the controls fade out. They stay
 * where they are: a touch brings them back, and one that lands on a control works it at once, but for the Zohar.
 *
 * The player moves the parts, makes them larger, smaller or fainter and takes away those not needed on a screen of its
 * own (startEdit), which the launcher's settings and those over a game open. TouchLayout keeps what was chosen.
 *
 * With floating sticks (setFloatingSticks) a stick comes to the finger that lands beside every other control.
 */
public final class TouchControls extends View {
    private static final int CYAN = 0x8FE0FF, DEEP = 0x061026, LIT = 0x1B4C8C, GOLD = 0xE8C36A;
    private static final float SLOWED_LINE = 3f; // the height of a line under the monitor's figures, in units

    private static final int KIND_BUTTON = 0, KIND_DPAD = 1, KIND_STICK = 2, KIND_TRIGGER = 3, KIND_MENU = 4, KIND_MONITOR = 5;

    private static final class Control {
        int kind;
        float cx, cy, r;      // place and reach, in pixels
        float w, h;           // a plate's size (0 for a round control)
        boolean right;        // a plate of the right hand: its slant mirrors
        int keycode;          // a button's key
        int axis;             // a stick's first axis, a trigger's axis
        String label;         // a plate's text
        int symbol;           // a face button's sign: 1 triangle, 2 circle, 3 cross, 4 square
        int pointer = -1;     // the finger on it
        float dx, dy;         // a stick's place, -1 to 1
        int held;             // a directional pad's held directions (bits: up 1, down 2, left 4, right 8)
        float ox, oy, or, ow, oh; // place in its part, reach and size when the part is at size 1
        Part part;            // the part it belongs to; the monitor has none
        boolean away;         // a floating stick that is where the finger came down
    }

    /** What the player moves and resizes as one: a control, or the four face buttons together. */
    private static final class Part {
        String id;
        float baseX, baseY;   // where it is by default, in pixels
        float wantedX, wantedY; // where the player put it
        float x, y, size = 1f;  // where it is: the same, but all of it on the screen
        float opacity = 1f;   // 0: not to be seen, but there
        boolean hidden;       // taken away by the player
        float halfW, halfH;   // half its width and height at size 1
        final List<Control> controls = new ArrayList<>();
    }

    private final List<Part> mParts = new ArrayList<>();
    /** Without a game behind it, on the launcher: only for moving the controls. */
    private final boolean mPreview;

    private final List<Control> mControls = new ArrayList<>();
    private boolean mMenuOpen;
    private boolean mPanelsOpen;  // the program shows panels of its own over the game: free touches are theirs
    private boolean mFloating;    // a stick comes to where the finger lands
    private float mOpacity = 1f;  // of what is being drawn: argb() counts it in
    private final Paint mFill = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint mLine = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint mText = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Path mPath = new Path();
    private final RectF mRect = new RectF();
    private float mUnit;
    private final float mSlop;

    // A finger on the settings: where it came down, where it was last, and what it has become.
    private static final int FINGER_NONE = 0, FINGER_DOWN = 1, FINGER_SCROLL = 2, FINGER_DRAG = 3;
    private int mFinger = FINGER_NONE;
    private int mFingerId; // the first one that came down; the others do nothing

    // The fading: how long after the last touch (0: never), how much of the controls shows (1: all), and what moves it.
    private static final int FADE_OUT_MS = 700, FADE_IN_MS = 120;
    private long mFadeAfterMs;
    private float mShown = 1f, mFadeTo = 1f;
    private boolean mFigures; // the game runs: its figures have come
    private ValueAnimator mFade;
    private final Runnable mFadeOut = this::fadeOut;
    private float mDownX, mDownY, mLastX, mLastY;

    // The monitor: the last second's figures, and whether it shows all of them or the pictures a second only.
    private float mFps, mGpuMs;
    private int mCpu, mMemory;
    private boolean mMonitorWide;
    // What makes the whole phone slower at the moment: lines under the figures.
    private String[] mSlowedBy = {};
    private Control mMonitor;

    public TouchControls(Context context, boolean preview) {
        super(context);
        mPreview = preview;
        mLine.setStyle(Paint.Style.STROKE);
        mLine.setStrokeJoin(Paint.Join.ROUND);
        mLine.setStrokeCap(Paint.Cap.BUTT);
        mText.setTypeface(Typeface.create("sans-serif-condensed", Typeface.BOLD));
        mText.setTextAlign(Paint.Align.CENTER);
        mSlop = ViewConfiguration.get(context).getScaledTouchSlop() * 1.5f;
        // The gamepad is made known to the program before the first touch: a press that arrives together
        // with the gamepad itself stays held in the program.
        if (!preview)
            postDelayed(ZoharPadBridge::add, 3000);
    }

    /** The seconds without a touch after which the controls fade out, 0 for never. */
    public void setFadeAfter(int seconds) {
        mFadeAfterMs = Math.max(0, seconds) * 1000L;
        wake();
    }

    /** The program shows its panels or a page over the game (true): a finger beside every control works them. */
    public void setPanelsOpen(boolean open) {
        mPanelsOpen = open;
    }

    /** Whether a stick comes to the finger (true) or stays where it is. */
    public void setFloatingSticks(boolean on) {
        if (mFloating == on)
            return;
        releaseAll();
        mFloating = on;
        invalidate();
    }

    /** Shows the controls and counts anew to when they fade. */
    private void wake() {
        removeCallbacks(mFadeOut);
        fadeTo(1f, FADE_IN_MS);
        if (mFadeAfterMs > 0 && !mPreview)
            postDelayed(mFadeOut, mFadeAfterMs);
    }

    private void fadeOut() {
        if (busy())
            postDelayed(mFadeOut, mFadeAfterMs);
        else
            fadeTo(0f, FADE_OUT_MS);
    }

    /** A finger that rests on a control, the settings and the screen for moving the controls keep them. */
    private boolean busy() {
        boolean busy = mMenuOpen || mEditing;
        for (Control c : mControls)
            busy |= c.pointer != -1;
        return busy;
    }

    /** The player uses a controller: the controls are in the way and go at once, until the next touch. */
    public void controllerUsed() {
        if (mFadeTo == 0f || busy())
            return;
        removeCallbacks(mFadeOut);
        fadeTo(0f, FADE_OUT_MS);
    }

    private void fadeTo(float shown, int ms) {
        // A finger that moves asks for it with every picture: begun anew each time it would never get on.
        if (mFadeTo == shown)
            return;
        mFadeTo = shown;
        if (mFade != null)
            mFade.cancel();
        mFade = ValueAnimator.ofFloat(mShown, shown);
        mFade.setDuration(ms);
        mFade.addUpdateListener(a -> {
            mShown = (float) a.getAnimatedValue();
            invalidate();
        });
        mFade.start();
    }

    /** Ends what a finger does on the settings, with the mouse's button let go. */
    private void dropFinger() {
        if (mFinger == FINGER_DRAG)
            ZoharPadBridge.pointerButton(false, mLastX, mLastY);
        mFinger = FINGER_NONE;
    }

    /** The program's settings over the game are open (true) or closed. */
    public void setMenuOpen(boolean open) {
        if (mMenuOpen == open)
            return;
        mMenuOpen = open;
        releaseAll();
        dropFinger();
        wake();
        invalidate();
    }

    /** The figures of the last second: pictures a second, the processor's percent, the card's time, memory. */
    public void setFigures(float fps, int cpu, float gpuMs, int memory, String[] slowedBy) {
        if (slowedBy.length != mSlowedBy.length) {
            mSlowedBy = slowedBy;
            layoutMonitor();
        }
        mSlowedBy = slowedBy;
        mFps = fps;
        mCpu = cpu;
        mGpuMs = gpuMs;
        mMemory = memory;
        // The start can take longer than the controls stay: they are there again when the game begins.
        if (!mFigures)
            wake();
        mFigures = true;
        invalidate();
    }

    /** Back in the program the controls are there, wherever they were in their fading. */
    @Override
    protected void onWindowVisibilityChanged(int visibility) {
        super.onWindowVisibilityChanged(visibility);
        if (visibility == VISIBLE)
            wake();
    }

    private void layoutMonitor() {
        if (mMonitor == null)
            return;
        final float u = mUnit;
        mMonitor.w = (mMonitorWide ? 27f : mSlowedBy.length > 0 ? 20f : 15f) * u;
        mMonitor.h = ((mMonitorWide ? 19.5f : 5.4f) + SLOWED_LINE * mSlowedBy.length) * u;
        // Beside the button for the settings, wherever the player put it: to its right, or to its left near the edge.
        final Part menu = part("menu");
        final float mx = menu != null ? menu.x : getWidth() * 0.5f, my = menu != null ? menu.y : 6.6f * u;
        final float away = (menu != null ? menu.halfW * menu.size : 5.6f * u) + 3.4f * u + mMonitor.w / 2;
        mMonitor.cx = mx + away + mMonitor.w / 2 <= getWidth() ? mx + away : mx - away;
        mMonitor.cy = Math.max(1.6f * u, Math.min(getHeight() - 1.6f * u - mMonitor.h, my - 5f * u)) + mMonitor.h / 2;
        mMonitor.r = Math.max(mMonitor.w, mMonitor.h);
    }

    private Control add(int kind, float cx, float cy, float r) {
        Control c = new Control();
        c.kind = kind;
        c.cx = cx;
        c.cy = cy;
        c.r = r;
        mControls.add(c);
        return c;
    }

    private void face(float cx, float cy, float r, int keycode, int symbol) {
        Control c = add(KIND_BUTTON, cx, cy, r);
        c.keycode = keycode;
        c.symbol = symbol;
    }

    private void plate(int kind, float cx, float cy, float w, float h, boolean right, int keycode, int axis,
            String label) {
        Control c = add(kind, cx, cy, Math.max(w, h) * 0.58f);
        c.w = w;
        c.h = h;
        c.right = right;
        c.keycode = keycode;
        c.axis = axis;
        c.label = label;
    }

    @Override
    protected void onSizeChanged(int w, int h, int oldw, int oldh) {
        releaseAll();
        mControls.clear();
        mParts.clear();
        mSelected = null;
        mPanelPlaced = false;
        final float u = Math.min(w, h) / 100f;
        mUnit = u;
        // Left hand: the directional pad at the edge, the left stick below it and toward the middle.
        add(KIND_DPAD, 18f * u, 45f * u, 14f * u);
        part("dpad", 1);
        add(KIND_STICK, 45f * u, 79f * u, 13f * u).axis = 0;
        part("left-stick", 1);
        // Right hand: the face buttons at the edge, the right stick below them and toward the middle.
        final float fx = w - 19.5f * u, fy = 45f * u, step = 10.6f * u, r = 6.8f * u;
        face(fx, fy - step, r, KeyEvent.KEYCODE_BUTTON_Y, 1);
        face(fx + step, fy, r, KeyEvent.KEYCODE_BUTTON_B, 2);
        face(fx, fy + step, r, KeyEvent.KEYCODE_BUTTON_A, 3);
        face(fx - step, fy, r, KeyEvent.KEYCODE_BUTTON_X, 4);
        part("face", 4);
        add(KIND_STICK, w - 45f * u, 79f * u, 13f * u).axis = 2;
        part("right-stick", 1);
        // The buttons of the sticks at the edges, under the directional pad and the face buttons: beside the picture on
        // a wide screen, and clear of the sticks on one that is nearly square.
        round(17f * u, 73f * u, 5.8f * u, KeyEvent.KEYCODE_BUTTON_THUMBL, "L3");
        part("l3", 1);
        round(w - 17f * u, 73f * u, 5.8f * u, KeyEvent.KEYCODE_BUTTON_THUMBR, "R3");
        part("r3", 1);
        // The shoulders in a column at each upper corner: the trigger above, the button below.
        final float pw = 20f * u, ph = 9.2f * u;
        plate(KIND_TRIGGER, 12f * u, 6.6f * u, pw, ph, false, 0, 4, "L2");
        part("l2", 1);
        plate(KIND_BUTTON, 12f * u, 17.6f * u, pw, ph, false, KeyEvent.KEYCODE_BUTTON_L1, 0, "L1");
        part("l1", 1);
        plate(KIND_TRIGGER, w - 12f * u, 6.6f * u, pw, ph, true, 0, 5, "R2");
        part("r2", 1);
        plate(KIND_BUTTON, w - 12f * u, 17.6f * u, pw, ph, true, KeyEvent.KEYCODE_BUTTON_R1, 0, "R1");
        part("r1", 1);
        // Select and Start in the lower corners.
        plate(KIND_BUTTON, 11f * u, 93f * u, 18f * u, 7.6f * u, false, KeyEvent.KEYCODE_BUTTON_SELECT, 0, "SELECT");
        part("select", 1);
        plate(KIND_BUTTON, w - 11f * u, 93f * u, 18f * u, 7.6f * u, true, KeyEvent.KEYCODE_BUTTON_START, 0, "START");
        part("start", 1);
        // The Zohar at the top: the program's settings.
        add(KIND_MENU, 0.5f * w, 6.6f * u, 5.6f * u);
        part("menu", 1);
        // Where the player put them: while they are being moved, where they are on the screen now.
        placeAll(mEditing && mDraft != null ? mDraft : TouchLayout.load(getContext()));
        // The monitor beside it: a touch opens it out or folds it.
        mMonitor = add(KIND_MONITOR, 0, 0, 0);
        layoutMonitor();
        layoutPanel();
        if (mEditing)
            keepSystemGestures(true);
    }

    private void round(float cx, float cy, float r, int keycode, String label) {
        final Control c = add(KIND_BUTTON, cx, cy, r);
        c.keycode = keycode;
        c.label = label;
    }

    /** Makes a part of the controls added last. */
    private void part(String id, int count) {
        final Part p = new Part();
        p.id = id;
        p.controls.addAll(mControls.subList(mControls.size() - count, mControls.size()));
        float left = Float.MAX_VALUE, top = Float.MAX_VALUE, right = -Float.MAX_VALUE, bottom = -Float.MAX_VALUE;
        for (Control c : p.controls) {
            final float rx = c.w > 0 ? c.w / 2 : c.r, ry = c.h > 0 ? c.h / 2 : c.r;
            left = Math.min(left, c.cx - rx);
            right = Math.max(right, c.cx + rx);
            top = Math.min(top, c.cy - ry);
            bottom = Math.max(bottom, c.cy + ry);
        }
        p.x = p.wantedX = p.baseX = (left + right) / 2;
        p.y = p.wantedY = p.baseY = (top + bottom) / 2;
        p.halfW = (right - left) / 2;
        p.halfH = (bottom - top) / 2;
        for (Control c : p.controls) {
            c.ox = c.cx - p.baseX;
            c.oy = c.cy - p.baseY;
            c.or = c.r;
            c.ow = c.w;
            c.oh = c.h;
            c.part = p;
        }
        mParts.add(p);
    }

    private Part part(String id) {
        for (Part p : mParts) {
            if (p.id.equals(id))
                return p;
        }
        return null;
    }

    /** Puts a part's controls where the part is, all of it on the screen. */
    private void place(Part p) {
        final float w = getWidth(), h = getHeight(), rx = p.halfW * p.size, ry = p.halfH * p.size;
        p.x = 2 * rx >= w ? w / 2 : Math.max(rx, Math.min(w - rx, p.wantedX));
        p.y = 2 * ry >= h ? h / 2 : Math.max(ry, Math.min(h - ry, p.wantedY));
        for (Control c : p.controls) {
            c.cx = p.x + c.ox * p.size;
            c.cy = p.y + c.oy * p.size;
            c.r = c.or * p.size;
            c.w = c.ow * p.size;
            c.h = c.oh * p.size;
        }
        if ("menu".equals(p.id))
            layoutMonitor();
    }

    private void placeAll(Map<String, TouchLayout.Place> places) {
        for (Part p : mParts) {
            final TouchLayout.Place at = places.get(p.id);
            if (at == null)
                continue;
            p.size = Math.max(TouchLayout.SMALLEST, Math.min(TouchLayout.LARGEST, at.size));
            p.opacity = Math.max(leastOpacity(p), Math.min(1f, at.opacity));
            p.hidden = at.hidden && canHide(p);
            p.wantedX = (at.side == 'L' ? 0f : at.side == 'R' ? getWidth() : getWidth() / 2f) + at.x * mUnit;
            p.wantedY = at.y * mUnit;
            place(p);
        }
    }

    /** The way to the settings stays: without it a player could not get the other controls back during a game. */
    private static boolean canHide(Part p) {
        return !"menu".equals(p.id);
    }

    private static float leastOpacity(Part p) {
        return canHide(p) ? 0f : 0.2f;
    }

    /** The places of the parts that are not as they are by default. */
    private Map<String, TouchLayout.Place> places() {
        final Map<String, TouchLayout.Place> all = new HashMap<>();
        final float w = getWidth();
        for (Part p : mParts) {
            if (Math.hypot(p.x - p.baseX, p.y - p.baseY) < 0.05f * mUnit && Math.abs(p.size - 1f) < 0.005f
                    && p.opacity > 0.995f && !p.hidden)
                continue;
            final TouchLayout.Place at = new TouchLayout.Place();
            at.side = Math.abs(p.x - w / 2) < w * 0.1f ? 'C' : p.x < w / 2 ? 'L' : 'R';
            at.x = (p.x - (at.side == 'L' ? 0f : at.side == 'R' ? w : w / 2)) / mUnit;
            at.y = p.y / mUnit;
            at.size = p.size;
            at.opacity = p.opacity;
            at.hidden = p.hidden;
            all.put(p.id, at);
        }
        return all;
    }

    // ---- Moving and resizing the controls ----

    private static final int PANEL_SMALLER = 0, PANEL_LARGER = 1, PANEL_FAINTER = 2, PANEL_CLEARER = 3, PANEL_HIDE = 4,
            PANEL_RESET = 5, PANEL_CANCEL = 6, PANEL_SAVE = 7;

    private boolean mEditing;
    private Map<String, TouchLayout.Place> mDraft; // the places on the screen now, kept over a change of its size
    private Runnable mEditDone;
    private Part mSelected;
    private final RectF mPanel = new RectF();
    private final RectF[] mPanelButtons = {new RectF(), new RectF(), new RectF(), new RectF(), new RectF(), new RectF(),
            new RectF(), new RectF()};
    private int mPanelHeld = -1;
    private boolean mPanelDragged;         // the finger is on the panel beside its buttons
    private boolean mPanelPlaced;          // the player put it where it is: it stays there
    private int mDragPointer = -1;
    private boolean mDragging;             // the finger has moved far enough to mean it
    private boolean mBeside;               // one finger is down where nothing is, and has not moved
    private Part mChosenBefore;            // the part that was chosen when the finger came down
    private float mDragX, mDragY;          // from the finger to the middle of the part
    private float mPinchFrom, mPinchSize;  // the fingers' distance and the part's size when the second came down

    private long mBackAt;                  // when Back was pressed and only gave its warning

    /** A finger that drags a control in from the edge is no Back gesture. */
    private void keepSystemGestures(boolean away) {
        setSystemGestureExclusionRects(away ? java.util.Collections.singletonList(new android.graphics.Rect(0, 0, getWidth(), getHeight()))
                : java.util.Collections.emptyList());
    }

    /** Shows the screen on which the controls are moved. done runs once when it ends, saved or not. */
    public void startEdit(Runnable done) {
        if (mEditing)
            return;
        releaseAll();
        dropFinger();
        mEditing = true;
        mEditDone = done;
        mSelected = null;
        mDraft = mParts.isEmpty() ? null : places();
        mPanelHeld = mDragPointer = -1;
        mPinchFrom = 0f;
        mBackAt = 0;
        mPanelDragged = mPanelPlaced = false;
        layoutPanel();
        keepSystemGestures(true);
        invalidate();
    }

    public boolean editing() {
        return mEditing;
    }

    /** Back leaves without saving. When something was changed it says so first, and leaves when it comes again soon. */
    public void backFromEdit() {
        final long now = android.os.SystemClock.uptimeMillis();
        final boolean changed = !TouchLayout.write(places()).equals(TouchLayout.write(TouchLayout.load(getContext())));
        if (changed && (mBackAt == 0 || now - mBackAt > 3500)) {
            mBackAt = now;
            android.widget.Toast.makeText(getContext(), R.string.touch_back_again, android.widget.Toast.LENGTH_SHORT).show();
            return;
        }
        endEdit(false);
    }

    public void endEdit(boolean save) {
        if (!mEditing)
            return;
        if (save && !TouchLayout.save(getContext(), places()))
            android.widget.Toast.makeText(getContext(), R.string.touch_not_saved, android.widget.Toast.LENGTH_LONG).show();
        mEditing = false;
        wake();
        keepSystemGestures(false);
        mDraft = null;
        mSelected = null;
        if (!save)
            resetPlaces(TouchLayout.load(getContext()));
        layoutMonitor();
        invalidate();
        final Runnable done = mEditDone;
        mEditDone = null;
        if (done != null)
            done.run();
    }

    private void resetPlaces(Map<String, TouchLayout.Place> places) {
        for (Part p : mParts) {
            p.wantedX = p.baseX;
            p.wantedY = p.baseY;
            p.size = p.opacity = 1f;
            p.hidden = false;
            place(p);
        }
        placeAll(places);
    }

    /**
     * The panel, two rows of buttons under two lines of text: size and opacity, then what else there is. In the middle
     * of the screen, where no control is by default. Once the player has put one there, where it covers the least of the
     * controls. On a small screen that can still be one: the panel can be dragged too, and then stays where it was put.
     */
    private void layoutPanel() {
        if (mPanelPlaced)
            return;
        final float u = mUnit, w = 74f * u, h = 37f * u;
        final float[] across = {0.5f, 0.3f, 0.7f}, down = {0.44f, 0.8f, 0.2f};
        float least = Float.MAX_VALUE;
        for (float dy : down) {
            for (float dx : across) {
                final float cx = Math.max(w / 2 + u, Math.min(getWidth() - w / 2 - u, getWidth() * dx));
                final float cy = Math.max(h / 2 + u, Math.min(getHeight() - h / 2 - u, getHeight() * dy));
                float covered = 0f;
                for (Part p : mParts) {
                    final float rx = p.halfW * p.size, ry = p.halfH * p.size;
                    final float ox = Math.min(cx + w / 2, p.x + rx) - Math.max(cx - w / 2, p.x - rx);
                    final float oy = Math.min(cy + h / 2, p.y + ry) - Math.max(cy - h / 2, p.y - ry);
                    if (ox > 0 && oy > 0)
                        covered += ox * oy;
                }
                if (covered < least - 1f) {
                    least = covered;
                    mPanel.set(cx - w / 2, cy - h / 2, cx + w / 2, cy + h / 2);
                }
            }
        }
        layoutPanelButtons();
    }

    private void layoutPanelButtons() {
        final float u = mUnit, gap = 1.6f * u, bh = 8.6f * u;
        final float bottom = mPanel.bottom - 2f * u, left = mPanel.left + 2f * u, right = mPanel.right - 2f * u;
        final float top2 = bottom - bh, top1 = top2 - gap - bh, step = 9.5f * u;
        // Size on the left half and opacity on the right: less, the figure, more.
        final float half = (right - left - 3f * u) / 2;
        for (int i = 0; i < 2; i++) {
            final float from = left + i * (half + 3f * u);
            mPanelButtons[PANEL_SMALLER + 2 * i].set(from, top1, from + step, top1 + bh);
            mPanelButtons[PANEL_LARGER + 2 * i].set(from + half - step, top1, from + half, top1 + bh);
        }
        final float fourth = (right - left - 3 * gap) / 4;
        for (int i = 0; i < 4; i++)
            mPanelButtons[PANEL_HIDE + i].set(left + i * (fourth + gap), top2, left + i * (fourth + gap) + fourth, top2 + bh);
    }

    /** What the panel's buttons change: the chosen part, or all of them while none is. */
    private List<Part> chosen() {
        return mSelected != null ? java.util.Collections.singletonList(mSelected) : mParts;
    }

    /** The size or opacity of what is chosen in percent, "\u2013" where the parts differ. */
    private String shared(boolean opacity) {
        int percent = -1;
        for (Part p : chosen()) {
            // The least of the way to the settings is no difference that the player made.
            if (opacity && mSelected == null && !canHide(p))
                continue;
            final int of = Math.round((opacity ? p.opacity : p.size) * 100f);
            if (percent >= 0 && of != percent)
                return "\u2013";
            percent = of;
        }
        return percent < 0 ? "\u2013" : percent + " %";
    }

    private static float tenth(float value, float more) {
        return Math.round(value * 10f + more) / 10f;
    }

    private void resize(Part p, float size) {
        p.size = Math.max(TouchLayout.SMALLEST, Math.min(TouchLayout.LARGEST, size));
        place(p);
    }

    private void pressPanel(int button) {
        switch (button) {
        case PANEL_SMALLER:
        case PANEL_LARGER:
            for (Part p : chosen())
                resize(p, tenth(p.size, button == PANEL_LARGER ? 1f : -1f));
            break;
        case PANEL_FAINTER:
        case PANEL_CLEARER:
            for (Part p : chosen())
                p.opacity = Math.max(leastOpacity(p), Math.min(1f, tenth(p.opacity, button == PANEL_CLEARER ? 1f : -1f)));
            break;
        case PANEL_HIDE:
            if (mSelected != null && canHide(mSelected))
                mSelected.hidden = !mSelected.hidden;
            break;
        case PANEL_RESET:
            resetPlaces(new HashMap<>());
            mSelected = null;
            layoutPanel();
            break;
        case PANEL_CANCEL:
            endEdit(false);
            return;
        case PANEL_SAVE:
            endEdit(true);
            return;
        default:
            break;
        }
        mDraft = places();
    }

    /** The part under a finger: the smallest of those that lie over each other. */
    private Part partAt(float x, float y) {
        Part best = null;
        final float more = 1.5f * mUnit;
        for (Part p : mParts) {
            if (Math.abs(x - p.x) > p.halfW * p.size + more || Math.abs(y - p.y) > p.halfH * p.size + more)
                continue;
            if (best == null || p.halfW * p.halfH * p.size * p.size < best.halfW * best.halfH * best.size * best.size)
                best = p;
        }
        return best;
    }

    private static float fingersApart(MotionEvent event) {
        return (float) Math.hypot(event.getX(0) - event.getX(1), event.getY(0) - event.getY(1));
    }

    private void grab(MotionEvent event, int index) {
        mDragPointer = event.getPointerId(index);
        mDragX = mSelected.x - event.getX(index);
        mDragY = mSelected.y - event.getY(index);
    }

    private boolean editTouch(MotionEvent event) {
        final int index = event.getActionIndex();
        final float x = event.getX(index), y = event.getY(index);
        switch (event.getActionMasked()) {
        case MotionEvent.ACTION_DOWN:
            mPanelHeld = mDragPointer = -1;
            mPinchFrom = 0f;
            mBeside = false;
            for (int i = 0; i < mPanelButtons.length; i++) {
                if (mPanelButtons[i].contains(x, y))
                    mPanelHeld = i;
            }
            // The chosen part lies over the panel, and the panel over the others.
            mPanelDragged = mPanelHeld < 0 && mPanel.contains(x, y) && (mSelected == null || partAt(x, y) != mSelected);
            if (mPanelDragged) {
                mDragX = mPanel.left - x;
                mDragY = mPanel.top - y;
            } else if (mPanelHeld < 0) {
                final Part p = partAt(x, y);
                mChosenBefore = mSelected;
                mDragging = false;
                mDownX = x;
                mDownY = y;
                if (p != null) {
                    performHapticFeedback(HapticFeedbackConstants.VIRTUAL_KEY);
                    mSelected = p;
                    grab(event, index);
                }
                mBeside = p == null;
            }
            break;
        case MotionEvent.ACTION_POINTER_DOWN:
            mBeside = false;
            // Two fingers resize the part between them, or else the one that was chosen: the first finger may have come
            // down on another one beside it.
            if (event.getPointerCount() == 2 && mPanelHeld < 0 && !mPanelDragged) {
                if (!mDragging) {
                    final Part between = partAt((event.getX(0) + event.getX(1)) / 2, (event.getY(0) + event.getY(1)) / 2);
                    if (between != null)
                        mSelected = between;
                    else if (mChosenBefore != null)
                        mSelected = mChosenBefore;
                }
                mDragPointer = -1;
                if (mSelected != null) {
                    mPinchFrom = Math.max(1f, fingersApart(event));
                    mPinchSize = mSelected.size;
                }
            }
            break;
        case MotionEvent.ACTION_MOVE:
            if (mPanelDragged) {
                final float px = Math.max(0f, Math.min(getWidth() - mPanel.width(), event.getX(0) + mDragX));
                final float py = Math.max(0f, Math.min(getHeight() - mPanel.height(), event.getY(0) + mDragY));
                if (mPanelPlaced || Math.hypot(px - mPanel.left, py - mPanel.top) > mSlop) {
                    mPanelPlaced = true;
                    mPanel.offsetTo(px, py);
                    layoutPanelButtons();
                }
            } else if (mPinchFrom > 0f && event.getPointerCount() >= 2 && mSelected != null) {
                resize(mSelected, mPinchSize * fingersApart(event) / mPinchFrom);
            } else if (mDragPointer >= 0 && mSelected != null) {
                final int at = event.findPointerIndex(mDragPointer);
                if (at >= 0 && !mDragging && Math.hypot(event.getX(at) - mDownX, event.getY(at) - mDownY) > mSlop) {
                    mDragging = true;
                    grab(event, at);
                }
                if (at >= 0 && mDragging) {
                    mSelected.wantedX = event.getX(at) + mDragX;
                    mSelected.wantedY = event.getY(at) + mDragY;
                    place(mSelected);
                    mSelected.wantedX = mSelected.x;
                    mSelected.wantedY = mSelected.y;
                }
            }
            mBeside &= Math.hypot(event.getX(0) - mDownX, event.getY(0) - mDownY) <= mSlop;
            break;
        case MotionEvent.ACTION_POINTER_UP:
            // The finger that stays does not drag the part along from where the two were.
            mPinchFrom = 0f;
            mDragPointer = -1;
            break;
        case MotionEvent.ACTION_UP: {
            final int held = mPanelHeld;
            mPanelHeld = mDragPointer = -1;
            mPanelDragged = false;
            mPinchFrom = 0f;
            // A tap beside all of them lets go of the chosen one: the panel is for all then.
            if (mBeside)
                mSelected = null;
            mBeside = false;
            mDraft = places();
            // Not after its own buttons: it would jump away from under a finger that presses + again.
            if (held < 0)
                layoutPanel();
            if (held >= 0 && mPanelButtons[held].contains(x, y)) {
                performHapticFeedback(HapticFeedbackConstants.VIRTUAL_KEY);
                pressPanel(held);
            }
            break;
        }
        case MotionEvent.ACTION_CANCEL:
            mPanelHeld = mDragPointer = -1;
            mPinchFrom = 0f;
            mBeside = false;
            break;
        default:
            break;
        }
        invalidate();
        return true;
    }

    private void drawPanel(Canvas canvas) {
        final float u = mUnit;
        mFill.setShader(null);
        mFill.setColor(argb(0xE6, 0x0A1426));
        canvas.drawRoundRect(mPanel, 2f * u, 2f * u, mFill);
        mLine.setPathEffect(null);
        mLine.setColor(argb(0x90, CYAN));
        mLine.setStrokeWidth(0.24f * u);
        canvas.drawRoundRect(mPanel, 2f * u, 2f * u, mLine);
        // A grip: the panel can be moved.
        mFill.setColor(argb(0x70, CYAN));
        mRect.set(mPanel.centerX() - 4f * u, mPanel.top + 0.8f * u, mPanel.centerX() + 4f * u, mPanel.top + 1.3f * u);
        canvas.drawRoundRect(mRect, 0.25f * u, 0.25f * u, mFill);
        mText.setLetterSpacing(0f);
        mText.setColor(argb(0xF0, 0xE6F8FF));
        final float room = mPanel.width() - 4f * u;
        final int[] lines = {R.string.touch_help_move, mSelected != null ? R.string.touch_help_one : R.string.touch_help_all};
        for (int i = 0; i < lines.length; i++)
            fitText(canvas, getResources().getString(lines[i]), mPanel.centerX(), mPanel.top + (3.9f + 4f * i) * u, room, 3.1f * u);
        final String[] labels = {"\u2212", "+", "\u2212", "+",
                getResources().getString(mSelected != null && mSelected.hidden ? R.string.touch_show : R.string.touch_hide),
                getResources().getString(R.string.touch_reset), getResources().getString(R.string.touch_cancel),
                getResources().getString(R.string.touch_save)};
        for (int i = 0; i < mPanelButtons.length; i++) {
            final RectF b = mPanelButtons[i];
            final boolean usable = i != PANEL_HIDE || (mSelected != null && canHide(mSelected));
            mFill.setColor(argb(i == mPanelHeld ? 0xC0 : i == PANEL_SAVE ? 0x90 : 0x48, LIT));
            canvas.drawRoundRect(b, 1.2f * u, 1.2f * u, mFill);
            mLine.setColor(argb(usable ? 0xA0 : 0x30, CYAN));
            canvas.drawRoundRect(b, 1.2f * u, 1.2f * u, mLine);
            mText.setColor(argb(usable ? 0xFF : 0x50, 0xE6F8FF));
            fitText(canvas, labels[i], b.centerX(), b.centerY(), b.width() - 2f * u, i < PANEL_HIDE ? 6f * u : 3.6f * u);
        }
        final int[] names = {R.string.touch_size, R.string.touch_opacity};
        for (int i = 0; i < names.length; i++) {
            final RectF less = mPanelButtons[PANEL_SMALLER + 2 * i], more = mPanelButtons[PANEL_LARGER + 2 * i];
            final float cx = (less.right + more.left) / 2, width = more.left - less.right - u;
            mText.setColor(argb(0xB0, CYAN));
            fitText(canvas, getResources().getString(names[i]), cx, less.top + 1.9f * u, width, 2.9f * u);
            mText.setColor(argb(0xFF, 0xE6F8FF));
            fitText(canvas, shared(i == 1), cx, less.top + 5.9f * u, width, 4.2f * u);
        }
    }

    /** One line of text around a point, smaller where it would be wider than its room. */
    private void fitText(Canvas canvas, String text, float cx, float cy, float room, float size) {
        mText.setTextSize(size);
        final float width = mText.measureText(text);
        if (width > room)
            mText.setTextSize(size * room / width);
        canvas.drawText(text, cx, cy - (mText.ascent() + mText.descent()) / 2, mText);
    }

    private void drawEdit(Canvas canvas) {
        canvas.drawColor(argb(mPreview ? 0xF4 : 0xB4, 0x040A18));
        for (Part p : mParts) {
            if (p != mSelected)
                drawPart(canvas, p);
        }
        // It goes along with the button for the settings, and takes no touch that is meant for a control.
        if (mMonitor != null)
            drawMonitor(canvas, mMonitor);
        drawPanel(canvas);
        // Over the panel, so that it is seen while it is dragged across.
        if (mSelected != null)
            drawPart(canvas, mSelected);
    }

    private void drawPart(Canvas canvas, Part p) {
        // One that is not to be seen in the game is faint here, one that was taken away is crossed out.
        mOpacity = p.hidden ? 0.3f : Math.max(0.3f, p.opacity);
        for (Control c : p.controls)
            drawControl(canvas, c);
        mOpacity = 1f;
        final boolean chosen = p == mSelected;
        final float more = mUnit, rx = p.halfW * p.size + more, ry = p.halfH * p.size + more;
        mLine.setPathEffect(null);
        mLine.setColor(chosen ? argb(0xFF, 0xFFFFFF) : argb(0x38, CYAN));
        mLine.setStrokeWidth(mUnit * (chosen ? 0.4f : 0.2f));
        mRect.set(p.x - rx, p.y - ry, p.x + rx, p.y + ry);
        canvas.drawRoundRect(mRect, 1.5f * mUnit, 1.5f * mUnit, mLine);
        if (p.hidden) {
            mLine.setColor(argb(0xB0, 0xFF8FA3));
            mLine.setStrokeWidth(mUnit * 0.5f);
            canvas.drawLine(p.x - rx, p.y + ry, p.x + rx, p.y - ry, mLine);
        }
    }

    // ---- Touches on the gamepad ----

    private static boolean covers(Control c, float x, float y) {
        final float reach = c.kind == KIND_STICK ? c.r * 1.3f : c.r * 1.15f;
        return c.w > 0 ? Math.abs(x - c.cx) <= c.w * 0.56f && Math.abs(y - c.cy) <= c.h * 0.6f
                : Math.hypot(x - c.cx, y - c.cy) <= reach;
    }

    private Control at(float x, float y) {
        Control best = null;
        float bestDistance = Float.MAX_VALUE;
        for (Control c : mControls) {
            if (c.kind == KIND_MONITOR || c.part.hidden || c.pointer >= 0 || (mMenuOpen && c.kind != KIND_MENU)
                    || !covers(c, x, y))
                continue;
            final float d = (float) Math.hypot(x - c.cx, y - c.cy);
            if (d < bestDistance) {
                best = c;
                bestDistance = d;
            }
        }
        // The monitor only where no control is: it goes along with the button for the settings, over another perhaps.
        if (best == null && mMonitor != null && mMonitor.pointer < 0 && covers(mMonitor, x, y))
            best = mMonitor;
        return best;
    }

    /**
     * The stick for a finger that came down beside every control: the free one of that hand. Not at the top, where the
     * settings and the shoulders are, and not in the middle.
     */
    private Control floatingStick(float x, float y) {
        final float w = getWidth();
        if (!mFloating || mMenuOpen || mPanelsOpen || y < getHeight() * 0.25f || Math.abs(x - w / 2) < w * 0.05f)
            return null;
        Control best = null;
        for (Control c : mControls) {
            if (c.kind != KIND_STICK || c.part.hidden || c.pointer >= 0 || (c.part.x < w / 2) != (x < w / 2))
                continue;
            if (best == null || Math.hypot(x - c.cx, y - c.cy) < Math.hypot(x - best.cx, y - best.cy))
                best = c;
        }
        return best;
    }

    private Control held(int pointer) {
        for (Control c : mControls) {
            if (c.pointer == pointer)
                return c;
        }
        return null;
    }

    private void setDirections(Control c, int now) {
        final int[] keys = {KeyEvent.KEYCODE_DPAD_UP, KeyEvent.KEYCODE_DPAD_DOWN, KeyEvent.KEYCODE_DPAD_LEFT,
                KeyEvent.KEYCODE_DPAD_RIGHT};
        for (int i = 0; i < 4; i++) {
            final int bit = 1 << i;
            if ((now & bit) != (c.held & bit))
                ZoharPadBridge.button(keys[i], (now & bit) != 0);
        }
        c.held = now;
    }

    /**
     * How far a finger goes for a whole push toward (x, y). A stick that came to the finger can have less room than its
     * reach to the edge of the screen on that way.
     */
    private float travel(Control c, float x, float y) {
        final float far = (float) Math.hypot(x - c.cx, y - c.cy);
        if (!c.away || far <= 0f)
            return c.r;
        float room = Float.MAX_VALUE;
        if (x != c.cx)
            room = (x < c.cx ? c.cx : getWidth() - c.cx) * far / Math.abs(x - c.cx);
        if (y != c.cy)
            room = Math.min(room, (y < c.cy ? c.cy : getHeight() - c.cy) * far / Math.abs(y - c.cy));
        return Math.max(1.5f * mUnit, Math.min(c.r, room * 0.9f));
    }

    private void move(Control c, float x, float y) {
        final float reach = travel(c, x, y), dx = (x - c.cx) / reach, dy = (y - c.cy) / reach;
        if (c.kind == KIND_STICK) {
            final float length = (float) Math.hypot(dx, dy);
            final float scale = length > 1f ? 1f / length : 1f;
            c.dx = dx * scale;
            c.dy = dy * scale;
            ZoharPadBridge.axis(c.axis, c.dx);
            ZoharPadBridge.axis(c.axis + 1, c.dy);
        } else if (c.kind == KIND_DPAD) {
            int now = 0;
            if (Math.hypot(dx, dy) > 0.2) {
                // Eight ways: a direction holds within 67.5 degrees of its axis.
                final double angle = Math.atan2(dy, dx);
                final double limit = Math.cos(Math.toRadians(67.5));
                if (Math.sin(angle) < -limit) now |= 1;
                if (Math.sin(angle) > limit) now |= 2;
                if (Math.cos(angle) < -limit) now |= 4;
                if (Math.cos(angle) > limit) now |= 8;
            }
            setDirections(c, now);
        }
    }

    private void press(Control c, int pointer, float x, float y) {
        c.pointer = pointer;
        if (c.kind == KIND_STICK && mFloating) {
            c.away = true;
            c.cx = x;
            c.cy = y;
        }
        performHapticFeedback(HapticFeedbackConstants.VIRTUAL_KEY);
        if (c.kind == KIND_BUTTON)
            ZoharPadBridge.button(c.keycode, true);
        else if (c.kind == KIND_TRIGGER)
            ZoharPadBridge.axis(c.axis, 1f);
        else if (c.kind == KIND_MENU)
            ZoharPadBridge.escape();
        else if (c.kind == KIND_MONITOR) {
            mMonitorWide = !mMonitorWide;
            layoutMonitor();
        } else
            move(c, x, y);
    }

    private void release(Control c) {
        c.pointer = -1;
        if (c.kind == KIND_BUTTON)
            ZoharPadBridge.button(c.keycode, false);
        else if (c.kind == KIND_TRIGGER)
            ZoharPadBridge.axis(c.axis, -1f);
        else if (c.kind == KIND_STICK) {
            c.dx = c.dy = 0f;
            if (c.away) {
                c.away = false;
                place(c.part);
            }
            ZoharPadBridge.axis(c.axis, 0f);
            ZoharPadBridge.axis(c.axis + 1, 0f);
        } else if (c.kind == KIND_DPAD)
            setDirections(c, 0);
    }

    private void releaseAll() {
        for (Control c : mControls) {
            if (c.pointer >= 0)
                release(c);
        }
    }

    // ---- A finger on the settings ----

    private boolean settingsTouch(MotionEvent event) {
        int action = event.getActionMasked();
        if (action == MotionEvent.ACTION_DOWN)
            mFingerId = event.getPointerId(0);
        final int at = event.findPointerIndex(mFingerId);
        if (at < 0)
            return true;
        if (action == MotionEvent.ACTION_POINTER_UP && event.getActionIndex() == at)
            action = MotionEvent.ACTION_UP;
        final float x = event.getX(at), y = event.getY(at);
        switch (action) {
        case MotionEvent.ACTION_DOWN:
            mFinger = FINGER_DOWN;
            mDownX = mLastX = x;
            mDownY = mLastY = y;
            ZoharPadBridge.pointerMove(x, y);
            break;
        case MotionEvent.ACTION_MOVE:
            if (mFinger == FINGER_DOWN) {
                final float dx = Math.abs(x - mDownX), dy = Math.abs(y - mDownY);
                if (dy > mSlop && dy >= dx) {
                    mFinger = FINGER_SCROLL;
                    mLastY = y;
                } else if (dx > mSlop) {
                    mFinger = FINGER_DRAG;
                    ZoharPadBridge.pointerButton(true, mDownX, mDownY);
                }
            }
            if (mFinger == FINGER_SCROLL) {
                // The list follows the finger: a notch of the wheel for every few rows of pixels.
                ZoharPadBridge.wheel((y - mLastY) / (mUnit * 4.5f));
                mLastY = y;
            } else if (mFinger == FINGER_DRAG) {
                ZoharPadBridge.pointerMove(x, y);
                mLastY = y;
            }
            mLastX = x;
            break;
        case MotionEvent.ACTION_UP:
            if (mFinger == FINGER_DOWN) {
                ZoharPadBridge.pointerButton(true, mDownX, mDownY);
                ZoharPadBridge.pointerButton(false, mDownX, mDownY);
            } else if (mFinger == FINGER_DRAG) {
                ZoharPadBridge.pointerButton(false, x, y);
            }
            mFinger = FINGER_NONE;
            break;
        case MotionEvent.ACTION_CANCEL:
            if (mFinger == FINGER_DRAG)
                ZoharPadBridge.pointerButton(false, x, y);
            mFinger = FINGER_NONE;
            break;
        default:
            break;
        }
        return true;
    }

    @Override
    public boolean onTouchEvent(MotionEvent event) {
        if (mEditing)
            return editTouch(event);
        final boolean hidden = mShown <= 0f;
        wake();
        final int action = event.getActionMasked();
        final int index = event.getActionIndex();
        // With the settings open every finger works them, but one that comes down on the Zohar.
        if (mMenuOpen && (mFinger != FINGER_NONE || (action == MotionEvent.ACTION_DOWN && at(event.getX(), event.getY()) == null)))
            return settingsTouch(event);
        switch (action) {
        case MotionEvent.ACTION_DOWN:
        case MotionEvent.ACTION_POINTER_DOWN: {
            Control c = at(event.getX(index), event.getY(index));
            if (c == null)
                c = floatingStick(event.getX(index), event.getY(index));
            if (c == null) {
                // A first finger beside every control goes on to the program.
                if (action == MotionEvent.ACTION_DOWN)
                    return false;
                break;
            }
            // The touch that brings the controls back must not open the settings by chance.
            if (hidden && c.kind == KIND_MENU)
                break;
            press(c, event.getPointerId(index), event.getX(index), event.getY(index));
            break;
        }
        case MotionEvent.ACTION_MOVE:
            for (int i = 0; i < event.getPointerCount(); i++) {
                final Control c = held(event.getPointerId(i));
                if (c != null && (c.kind == KIND_STICK || c.kind == KIND_DPAD))
                    move(c, event.getX(i), event.getY(i));
            }
            break;
        case MotionEvent.ACTION_UP:
        case MotionEvent.ACTION_POINTER_UP: {
            final Control c = held(event.getPointerId(index));
            if (c != null)
                release(c);
            break;
        }
        case MotionEvent.ACTION_CANCEL:
            releaseAll();
            break;
        default:
            break;
        }
        invalidate();
        return true;
    }

    // ---- Drawing ----

    /** The alpha of the paint under a shader (shade): what it was from the control drawn before, when nothing set it. */
    private static final int SHADED = 0xB0;

    private int argb(int alpha, int rgb) {
        return (Math.round(alpha * mOpacity) << 24) | rgb;
    }

    /** Fills with a shader. The paint's own alpha counts too, and would else be the one of what was drawn before. */
    private void shade(Shader shader, int alpha) {
        mFill.setAlpha(alpha);
        mFill.setShader(shader);
    }

    /** A line drawn twice: wide and faint below, thin and bright above, as light that spreads. */
    private void glow(Canvas canvas, Path path, int rgb, int alpha, float width) {
        mLine.setPathEffect(null);
        mLine.setColor(argb(alpha / 5, rgb));
        mLine.setStrokeWidth(width * 3.6f);
        canvas.drawPath(path, mLine);
        mLine.setColor(argb(alpha, rgb));
        mLine.setStrokeWidth(width);
        canvas.drawPath(path, mLine);
    }

    private void glowCircle(Canvas canvas, float cx, float cy, float r, int rgb, int alpha, float width) {
        mPath.rewind();
        mPath.addCircle(cx, cy, r, Path.Direction.CW);
        glow(canvas, mPath, rgb, alpha, width);
    }

    /** A ring broken into arcs, turned by a start angle. */
    private void brokenRing(Canvas canvas, float cx, float cy, float r, int parts, float gapDegrees, float start,
            int rgb, int alpha, float width) {
        mRect.set(cx - r, cy - r, cx + r, cy + r);
        mLine.setPathEffect(null);
        mLine.setColor(argb(alpha, rgb));
        mLine.setStrokeWidth(width);
        final float sweep = 360f / parts - gapDegrees;
        for (int i = 0; i < parts; i++)
            canvas.drawArc(mRect, start + i * 360f / parts + gapDegrees / 2, sweep, false, mLine);
    }

    private void glass(Canvas canvas, float cx, float cy, float r, boolean pressed, int alpha) {
        shade(new RadialGradient(cx, cy - r * 0.35f, r * 1.25f,
                argb(pressed ? 0x9A : 0x52, pressed ? LIT : 0x12305E), argb(pressed ? 0x70 : 0x46, DEEP),
                Shader.TileMode.CLAMP), alpha);
        canvas.drawCircle(cx, cy, r, mFill);
        mFill.setShader(null);
    }

    private void drawFace(Canvas canvas, Control c) {
        final boolean pressed = c.pointer >= 0;
        final float u = mUnit;
        glass(canvas, c.cx, c.cy, c.r * 0.88f, pressed, SHADED);
        glowCircle(canvas, c.cx, c.cy, c.r * 0.88f, CYAN, pressed ? 0xF0 : 0x8C, u * 0.24f);
        // An outer ring in three arcs, and a short mark toward the middle of the four.
        brokenRing(canvas, c.cx, c.cy, c.r * 1.06f, 3, 34f, c.symbol * 90f - 150f, CYAN, pressed ? 0xE0 : 0x58, u * 0.3f);
        // The console's four signs, in its colours paled toward the interface's light.
        final int[] colours = {0, 0x7FF0CC, 0xFF8FA3, 0x8FBCFF, 0xEDA8F5};
        final int rgb = colours[c.symbol];
        final float s = c.r * 0.40f;
        mPath.rewind();
        switch (c.symbol) {
        case 1:
            mPath.moveTo(c.cx, c.cy - s * 1.1f);
            mPath.lineTo(c.cx + s * 1.1f, c.cy + s * 0.8f);
            mPath.lineTo(c.cx - s * 1.1f, c.cy + s * 0.8f);
            mPath.close();
            break;
        case 2:
            mPath.addCircle(c.cx, c.cy, s, Path.Direction.CW);
            break;
        case 3:
            mPath.moveTo(c.cx - s * 0.88f, c.cy - s * 0.88f);
            mPath.lineTo(c.cx + s * 0.88f, c.cy + s * 0.88f);
            mPath.moveTo(c.cx - s * 0.88f, c.cy + s * 0.88f);
            mPath.lineTo(c.cx + s * 0.88f, c.cy - s * 0.88f);
            break;
        default:
            mPath.addRect(c.cx - s * 0.86f, c.cy - s * 0.86f, c.cx + s * 0.86f, c.cy + s * 0.86f, Path.Direction.CW);
            break;
        }
        glow(canvas, mPath, rgb, pressed ? 0xFF : 0xC8, u * 0.5f);
    }

    /** A small round button with a text: the press of a stick. */
    private void drawRound(Canvas canvas, Control c) {
        final boolean pressed = c.pointer >= 0;
        final float u = mUnit;
        glass(canvas, c.cx, c.cy, c.r * 0.88f, pressed, SHADED);
        glowCircle(canvas, c.cx, c.cy, c.r * 0.88f, CYAN, pressed ? 0xF0 : 0x8C, u * 0.24f);
        mText.setColor(argb(pressed ? 0xFF : 0xC8, 0xD8F4FF));
        mText.setTextSize(c.r * 0.78f);
        mText.setLetterSpacing(0.06f);
        canvas.drawText(c.label, c.cx, c.cy - (mText.ascent() + mText.descent()) / 2, mText);
    }

    /** A slanted plate with a bright bar on its outer side and a corner bracket. */
    private void drawPlate(Canvas canvas, Control c) {
        final boolean pressed = c.pointer >= 0;
        final float u = mUnit, left = c.cx - c.w / 2, right = c.cx + c.w / 2, top = c.cy - c.h / 2,
                bottom = c.cy + c.h / 2, slant = c.h * 0.36f, m = c.right ? -1f : 1f;
        // The plate leans away from its edge of the screen.
        final float ax = c.right ? right : left, bx = c.right ? left : right;
        mPath.rewind();
        mPath.moveTo(ax, top);
        mPath.lineTo(bx - m * slant, top);
        mPath.lineTo(bx, top + slant);
        mPath.lineTo(bx, bottom);
        mPath.lineTo(ax + m * slant, bottom);
        mPath.lineTo(ax, bottom - slant);
        mPath.close();
        shade(new LinearGradient(0, top, 0, bottom, argb(pressed ? 0x9A : 0x58, pressed ? LIT : 0x12305E),
                argb(pressed ? 0x70 : 0x46, DEEP), Shader.TileMode.CLAMP), SHADED);
        canvas.drawPath(mPath, mFill);
        mFill.setShader(null);
        glow(canvas, mPath, CYAN, pressed ? 0xF0 : 0x80, u * 0.24f);
        // The bar of light on the outer side, and three short marks beside the text.
        mFill.setColor(argb(pressed ? 0xFF : 0xB0, CYAN));
        final float bar = c.h * 0.14f;
        canvas.drawRect(Math.min(ax, ax + m * bar), top + slant * 0.2f, Math.max(ax, ax + m * bar),
                bottom - slant * 1.2f, mFill);
        mLine.setColor(argb(pressed ? 0xD0 : 0x60, CYAN));
        mLine.setStrokeWidth(u * 0.2f);
        for (int i = 0; i < 3; i++) {
            final float x = bx - m * (slant * 0.5f + c.h * 0.16f * (i + 1));
            canvas.drawLine(x, bottom - c.h * 0.2f, x + m * c.h * 0.1f, bottom - c.h * 0.34f, mLine);
        }
        mText.setColor(argb(pressed ? 0xFF : 0xC0, 0xD8F4FF));
        mText.setTextSize(c.h * (c.label.length() > 2 ? 0.40f : 0.50f));
        mText.setLetterSpacing(0.16f);
        canvas.drawText(c.label, c.cx + m * c.h * 0.05f, c.cy - (mText.ascent() + mText.descent()) / 2, mText);
    }

    private void drawDpad(Canvas canvas, Control c) {
        final float u = mUnit, arm = c.r, half = c.r * 0.30f, inner = c.r * 0.30f;
        // A ring in four arcs behind the arms, as of a sight.
        brokenRing(canvas, c.cx, c.cy, c.r * 1.08f, 4, 46f, 45f, CYAN, 0x50, u * 0.26f);
        final float[][] ways = {{0, -1}, {0, 1}, {-1, 0}, {1, 0}};
        for (int i = 0; i < 4; i++) {
            final boolean on = (c.held & (1 << i)) != 0;
            final float wx = ways[i][0], wy = ways[i][1], px = -wy, py = wx; // along the arm, and across it
            // An arm: a plate from the core outward whose outer end comes to a blunt point.
            mPath.rewind();
            mPath.moveTo(c.cx + wx * inner + px * half, c.cy + wy * inner + py * half);
            mPath.lineTo(c.cx + wx * arm * 0.82f + px * half, c.cy + wy * arm * 0.82f + py * half);
            mPath.lineTo(c.cx + wx * arm + px * half * 0.45f, c.cy + wy * arm + py * half * 0.45f);
            mPath.lineTo(c.cx + wx * arm - px * half * 0.45f, c.cy + wy * arm - py * half * 0.45f);
            mPath.lineTo(c.cx + wx * arm * 0.82f - px * half, c.cy + wy * arm * 0.82f - py * half);
            mPath.lineTo(c.cx + wx * inner - px * half, c.cy + wy * inner - py * half);
            mPath.lineTo(c.cx + wx * inner * 0.55f, c.cy + wy * inner * 0.55f);
            mPath.close();
            mFill.setColor(argb(on ? 0x9A : 0x4C, on ? LIT : 0x0C2148));
            canvas.drawPath(mPath, mFill);
            glow(canvas, mPath, CYAN, on ? 0xF0 : 0x80, u * 0.24f);
            // Two chevrons that point outward.
            for (int k = 0; k < 2; k++) {
                final float at = arm * (0.52f + 0.17f * k), t = half * 0.5f;
                mPath.rewind();
                mPath.moveTo(c.cx + wx * (at - t * 0.7f) + px * t, c.cy + wy * (at - t * 0.7f) + py * t);
                mPath.lineTo(c.cx + wx * at, c.cy + wy * at);
                mPath.lineTo(c.cx + wx * (at - t * 0.7f) - px * t, c.cy + wy * (at - t * 0.7f) - py * t);
                glow(canvas, mPath, on ? 0xFFFFFF : CYAN, on ? 0xFF : (k == 0 ? 0x70 : 0xB0), u * 0.32f);
            }
        }
        // The core: a small diamond.
        mPath.rewind();
        mPath.moveTo(c.cx, c.cy - inner * 0.42f);
        mPath.lineTo(c.cx + inner * 0.42f, c.cy);
        mPath.lineTo(c.cx, c.cy + inner * 0.42f);
        mPath.lineTo(c.cx - inner * 0.42f, c.cy);
        mPath.close();
        mFill.setColor(argb(c.held != 0 ? 0xF0 : 0x90, CYAN));
        canvas.drawPath(mPath, mFill);
    }

    private void drawStick(Canvas canvas, Control c) {
        final boolean pressed = c.pointer >= 0;
        final float u = mUnit;
        mFill.setShader(null);
        mFill.setColor(argb(0x2C, DEEP));
        canvas.drawCircle(c.cx, c.cy, c.r, mFill);
        // The well: an outer ring in arcs, a dashed ring inside it, and marks at the four ways.
        brokenRing(canvas, c.cx, c.cy, c.r, 4, 18f, 45f, CYAN, pressed ? 0xC0 : 0x70, u * 0.3f);
        mLine.setPathEffect(new DashPathEffect(new float[] {u * 0.5f, u * 1.1f}, 0));
        mLine.setColor(argb(0x58, CYAN));
        mLine.setStrokeWidth(u * 0.22f);
        canvas.drawCircle(c.cx, c.cy, c.r * 0.78f, mLine);
        mLine.setPathEffect(null);
        for (int i = 0; i < 4; i++) {
            final double a = Math.PI / 2 * i;
            final float x = (float) Math.cos(a), y = (float) Math.sin(a);
            mLine.setColor(argb(0xA0, CYAN));
            mLine.setStrokeWidth(u * 0.3f);
            canvas.drawLine(c.cx + x * c.r * 0.90f, c.cy + y * c.r * 0.90f, c.cx + x * c.r * 1.08f, c.cy + y * c.r * 1.08f, mLine);
        }
        // Where the stick is pushed, the ring lights up over a quarter.
        if (pressed && Math.hypot(c.dx, c.dy) > 0.15) {
            final float angle = (float) Math.toDegrees(Math.atan2(c.dy, c.dx));
            mRect.set(c.cx - c.r, c.cy - c.r, c.cx + c.r, c.cy + c.r);
            mLine.setColor(argb(0x40, CYAN));
            mLine.setStrokeWidth(u * 1.4f);
            canvas.drawArc(mRect, angle - 40f, 80f, false, mLine);
            mLine.setColor(argb(0xFF, 0xFFFFFF));
            mLine.setStrokeWidth(u * 0.36f);
            canvas.drawArc(mRect, angle - 40f, 80f, false, mLine);
        }
        // The knob: glass, a ring, an inner ring in arcs that turns with the push, a point of light.
        final float kx = c.cx + c.dx * c.r * 0.58f, ky = c.cy + c.dy * c.r * 0.58f, kr = c.r * 0.47f;
        glass(canvas, kx, ky, kr, pressed, 0x2C);
        glowCircle(canvas, kx, ky, kr, CYAN, pressed ? 0xF0 : 0xA0, u * 0.28f);
        brokenRing(canvas, kx, ky, kr * 0.64f, 3, 40f, c.dx * 120f - 90f, CYAN, pressed ? 0xD0 : 0x70, u * 0.24f);
        mFill.setColor(argb(pressed ? 0xFF : 0xB0, 0xD8F4FF));
        canvas.drawCircle(kx, ky, kr * 0.13f, mFill);
    }

    /** The Zohar: an upright golden plate with rounded shoulders, a slit and a stone at its heart. */
    private void drawZohar(Canvas canvas, Control c) {
        final boolean lit = c.pointer >= 0 || mMenuOpen;
        final float h = c.r * 1.9f, w = h * 0.56f;
        final float left = c.cx - w / 2, top = c.cy - h / 2, right = c.cx + w / 2, bottom = c.cy + h / 2;
        mPath.rewind();
        mPath.moveTo(c.cx - w * 0.22f, top);
        mPath.lineTo(c.cx + w * 0.22f, top);
        mPath.lineTo(right, top + h * 0.20f);
        mPath.lineTo(right, top + h * 0.42f);
        mPath.lineTo(c.cx + w * 0.30f, top + h * 0.52f);
        mPath.lineTo(c.cx + w * 0.30f, bottom - h * 0.10f);
        mPath.lineTo(c.cx, bottom);
        mPath.lineTo(c.cx - w * 0.30f, bottom - h * 0.10f);
        mPath.lineTo(c.cx - w * 0.30f, top + h * 0.52f);
        mPath.lineTo(left, top + h * 0.42f);
        mPath.lineTo(left, top + h * 0.20f);
        mPath.close();
        shade(new LinearGradient(0, top, 0, bottom, argb(lit ? 0xD0 : 0x60, 0xFFE9A8),
                argb(lit ? 0xB0 : 0x48, 0xB8862B), Shader.TileMode.CLAMP), SHADED);
        canvas.drawPath(mPath, mFill);
        mFill.setShader(null);
        glow(canvas, mPath, GOLD, lit ? 0xFF : 0x90, mUnit * 0.24f);
        mLine.setColor(argb(lit ? 0xFF : 0x90, GOLD));
        mLine.setStrokeWidth(mUnit * 0.24f);
        canvas.drawLine(c.cx, top + h * 0.10f, c.cx, top + h * 0.24f, mLine);
        canvas.drawLine(c.cx, top + h * 0.44f, c.cx, bottom - h * 0.14f, mLine);
        mFill.setColor(argb(lit ? 0xFF : 0xA0, 0xBFF2FF));
        canvas.drawCircle(c.cx, top + h * 0.33f, w * 0.13f, mFill);
        mLine.setColor(argb(lit ? 0xE0 : 0x70, CYAN));
        canvas.drawCircle(c.cx, top + h * 0.33f, w * 0.21f, mLine);
    }

    /** The monitor: one line folded (pictures a second), four rows with bars opened out. */
    private void drawMonitor(Canvas canvas, Control c) {
        final float u = mUnit, left = c.cx - c.w / 2, top = c.cy - c.h / 2, right = c.cx + c.w / 2,
                bottom = c.cy + c.h / 2, cut = u * 1.6f;
        mPath.rewind();
        mPath.moveTo(left, top);
        mPath.lineTo(right - cut, top);
        mPath.lineTo(right, top + cut);
        mPath.lineTo(right, bottom);
        mPath.lineTo(left + cut, bottom);
        mPath.lineTo(left, bottom - cut);
        mPath.close();
        mFill.setShader(null);
        mFill.setColor(argb(0x86, DEEP));
        canvas.drawPath(mPath, mFill);
        glow(canvas, mPath, CYAN, 0x70, u * 0.2f);
        mText.setLetterSpacing(0.06f);
        mText.setTextAlign(Paint.Align.LEFT);
        final float figures = c.h - SLOWED_LINE * mSlowedBy.length * u; // the height of the part with the figures
        for (int i = 0; i < mSlowedBy.length; i++) {
            mText.setTextSize(u * 1.9f);
            final float wide = mText.measureText(mSlowedBy[i]), room = c.w - u * 2.8f;
            if (wide > room)
                mText.setTextSize(u * 1.9f * room / wide);
            mText.setColor(argb(0xF0, GOLD));
            canvas.drawText(mSlowedBy[i], left + u * 1.6f, top + figures + SLOWED_LINE * u * (i + 0.35f)
                    - (mText.ascent() + mText.descent()) / 2, mText);
        }
        if (!mMonitorWide) {
            mText.setTextSize(u * 3.0f);
            mText.setColor(argb(0xE6, 0xD8F4FF));
            canvas.drawText(String.format(java.util.Locale.US, "%.0f FPS", mFps), left + u * 1.6f,
                    top + figures / 2 - (mText.ascent() + mText.descent()) / 2, mText);
        } else {
            final String[] names = {"FPS", "CPU", "GPU", "RAM"};
            final String[] values = {String.format(java.util.Locale.US, "%.1f", mFps), mCpu + " %",
                    mGpuMs > 0 ? String.format(java.util.Locale.US, "%.1f ms", mGpuMs) : "-", mMemory + " MB"};
            // Each bar against a full scale: 60 pictures, the whole processor, the time that the pictures of this second
            // leave the graphics chip (full: it is what holds them up), 2 GB.
            final float[] parts = {mFps / 60f, mCpu / 100f, mGpuMs * mFps / 1000f, mMemory / 2048f};
            final float row = (figures - u * 2.2f) / 4f;
            for (int i = 0; i < 4; i++) {
                final float y = top + u * 1.1f + row * i + row / 2;
                mText.setTextSize(u * 2.5f);
                mText.setColor(argb(0xB0, CYAN));
                canvas.drawText(names[i], left + u * 1.6f, y - (mText.ascent() + mText.descent()) / 2, mText);
                mText.setColor(argb(0xF0, 0xE6F8FF));
                canvas.drawText(values[i], left + u * 8.4f, y - (mText.ascent() + mText.descent()) / 2, mText);
                final float bx = left + u * 18.2f, bw = right - u * 1.8f - bx, bh = u * 0.9f;
                mFill.setColor(argb(0x40, CYAN));
                canvas.drawRect(bx, y - bh / 2, bx + bw, y + bh / 2, mFill);
                mFill.setColor(argb(0xE0, i == 0 ? 0x7FF0CC : CYAN));
                canvas.drawRect(bx, y - bh / 2, bx + bw * Math.max(0f, Math.min(1f, parts[i])), y + bh / 2, mFill);
            }
        }
        mText.setTextAlign(Paint.Align.CENTER);
    }

    @Override
    protected void onDraw(Canvas canvas) {
        if (mEditing) {
            drawEdit(canvas);
            return;
        }
        // The figures stay: they are there to be read while nobody touches the screen.
        for (Control c : mControls)
            if (c.kind == KIND_MONITOR)
                drawControl(canvas, c);
        if (mShown <= 0f)
            return;
        final boolean fading = mShown < 1f;
        if (fading)
            canvas.saveLayerAlpha(0, 0, getWidth(), getHeight(), Math.round(255 * mShown));
        for (Control c : mControls) {
            if (c.kind != KIND_MENU && (mMenuOpen || c.kind == KIND_MONITOR || c.part.hidden || c.part.opacity <= 0f))
                continue;
            // Over the settings it is the way back to the game, and clear.
            mOpacity = mMenuOpen ? 1f : c.part.opacity;
            drawControl(canvas, c);
        }
        mOpacity = 1f;
        if (fading)
            canvas.restore();
    }

    private void drawControl(Canvas canvas, Control c) {
        if (c.kind == KIND_MENU)
            drawZohar(canvas, c);
        else if (c.kind == KIND_MONITOR)
            drawMonitor(canvas, c);
        else if (c.kind == KIND_DPAD)
            drawDpad(canvas, c);
        else if (c.kind == KIND_STICK)
            drawStick(canvas, c);
        else if (c.symbol != 0)
            drawFace(canvas, c);
        else if (c.w > 0)
            drawPlate(canvas, c);
        else
            drawRound(canvas, c);
    }
}
