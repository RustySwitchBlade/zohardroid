package io.github.projectzohar.android;

import android.app.ActivityManager;
import android.content.Context;
import android.content.Intent;
import android.database.Cursor;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.os.Looper;
import android.os.ParcelFileDescriptor;
import android.os.SystemClock;
import android.os.storage.StorageManager;
import android.os.storage.StorageVolume;
import android.provider.DocumentsContract;
import android.provider.OpenableColumns;
import android.util.Log;
import android.view.InputDevice;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.view.WindowManager;

import org.libsdl.app.SDLActivity;
import org.libsdl.app.SDLSurface;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.List;

/**
 * The program on Android: the launcher, or one game session when the activity was started with
 * arguments. The native code is the library libmain.so, whose main the platform library's
 * activity calls on a thread of its own.
 *
 * On the other systems the launcher starts the program again as a second process for every game
 * session. Android has no program file to start: the session is the activity ZoharGameActivity,
 * which the manifest puts in a process of its own, and the native code asks this class to start
 * it (base/infra/platform/zp.cpp: zp_spawn_self_start and the functions after it). The methods
 * it calls take one int and return one, and are called on the native code's thread.
 */
public class ZoharActivity extends SDLActivity {
    private static final String TAG = "zohar";
    /** The program's arguments, as an array of strings. */
    static final String EXTRA_ARGS = "args";
    /** The program's arguments in one string, separated by spaces: for a start from adb. */
    static final String EXTRA_LINE = "argline";
    /** The number of the start, which the one that started this activity waits under. */
    static final String EXTRA_TOKEN = "token";
    /** What programStatus answers while the other activity runs (zp.cpp: kAndroidRunning). */
    static final int RUNNING = -1000;
    /** The time an activity may take to come up in its process before its absence counts. */
    private static final long START_MS = 10000;

    private static final int[] CONTROLLER_AXES = {MotionEvent.AXIS_X, MotionEvent.AXIS_Y, MotionEvent.AXIS_Z,
            MotionEvent.AXIS_RZ, MotionEvent.AXIS_HAT_X, MotionEvent.AXIS_HAT_Y, MotionEvent.AXIS_LTRIGGER,
            MotionEvent.AXIS_RTRIGGER, MotionEvent.AXIS_GAS, MotionEvent.AXIS_BRAKE};
    /** How far of its way an axis is moved by a player: a worn stick moves a little by itself. */
    private static final float CONTROLLER_USED = 0.3f;

    private long mStartedAt;
    /** The gamepad on the screen, in a game session. Null in the launcher, whose screens are touched directly. */
    private TouchControls mTouchControls;
    /** The game's process was seen since the last start: once it is gone, the game has ended. */
    private boolean mSeenGame;
    /** This is a game session, not the launcher. */
    private boolean mGame;
    /** How the game session before this one ended (CrashWatch.lastGameEnd). */
    private String mLastEnd = "";

    @Override
    protected String[] getLibraries() {
        return new String[] {"SDL3", "main"};
    }

    @Override
    protected SDLSurface createSDLSurface(Context context) {
        return new ZoharSurface(context);
    }

    /** What this activity was started with, and in a game session how the last one ended (ztrial.h). */
    @Override
    protected String[] getArguments() {
        final String[] args = startArguments();
        if (mLastEnd.isEmpty())
            return args;
        final String[] all = java.util.Arrays.copyOf(args, args.length + 2);
        // Before the others: one that a test gives by hand goes over it.
        System.arraycopy(args, 0, all, 2, args.length);
        all[0] = "--env";
        all[1] = "ZOHAR_LAST_END=" + mLastEnd;
        return all;
    }

    private String[] startArguments() {
        final Intent intent = getIntent();
        String[] args = intent.getStringArrayExtra(EXTRA_ARGS);
        if (args == null) {
            final String line = intent.getStringExtra(EXTRA_LINE);
            if (line != null && !line.trim().isEmpty())
                args = line.trim().split("\\s+");
        }
        return args != null ? args : new String[0];
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        // Before the native libraries load, which is a place to crash of its own.
        CrashWatch.keepJavaCrashes(this);
        for (String arg : startArguments()) {
            if ("--game".equals(arg))
                mGame = true;
        }
        // Before this session is one itself.
        if (mGame)
            mLastEnd = CrashWatch.lastGameEnd(this);
        super.onCreate(savedInstanceState);
        if (mGame && mLayout != null) {
            mTouchControls = new TouchControls(this, false);
            mLayout.addView(mTouchControls, new ViewGroup.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                    ViewGroup.LayoutParams.MATCH_PARENT));
        }
    }

    /**
     * The program covers the whole screen from its first moment to its last. The platform library's activity starts
     * with the system's bars and takes them away when the program makes its window. The gamepad on the screen lies
     * over the picture, and on some devices what is drawn there kept the size from the middle of that change: the
     * strip of the navigation bar stayed black.
     */
    @Override
    protected boolean sendCommand(int command, Object data) {
        if (command != COMMAND_CHANGE_WINDOW_STYLE)
            return super.sendCommand(command, data);
        // From onCreate, before the window has a size. Going through the library's own way would wait for one here,
        // on the thread that gives it.
        if (Looper.getMainLooper().isCurrentThread()) {
            coverScreen();
            return true;
        }
        return super.sendCommand(command, 1);
    }

    /** The flags the platform library's activity sets for a full screen, set at once. */
    @SuppressWarnings("deprecation")
    private void coverScreen() {
        final Window window = getWindow();
        // Also beside a camera on a long edge, which the theme's shortEdges leaves out. Before the window is shown,
        // so that it has its size from the first layout on.
        if (Build.VERSION.SDK_INT >= 30)
            window.getAttributes().layoutInDisplayCutoutMode =
                    WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_ALWAYS;
        window.addFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN);
        window.clearFlags(WindowManager.LayoutParams.FLAG_FORCE_NOT_FULLSCREEN);
        window.getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_FULLSCREEN
                | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
                | View.SYSTEM_UI_FLAG_LAYOUT_STABLE);
        mFullscreenModeActive = true;
    }

    /** Called by the native code: the program's settings over the game are open (1) or closed (0). */
    public int menuState(final int open) {
        runOnUiThread(() -> {
            if (mTouchControls != null)
                mTouchControls.setMenuOpen(open != 0);
        });
        return 0;
    }

    /** Called by the native code: the seconds without a touch after which the gamepad on the screen fades out, 0: never. */
    public int touchControlsFade(final int seconds) {
        runOnUiThread(() -> {
            if (mTouchControls != null)
                mTouchControls.setFadeAfter(seconds);
        });
        return 0;
    }

    /** Called by the native code: the program's own panels over the game are shown (1) or not (0). */
    public int panelsState(final int open) {
        runOnUiThread(() -> {
            if (mTouchControls != null)
                mTouchControls.setPanelsOpen(open != 0);
        });
        return 0;
    }

    /** Called by the native code: whether the sticks on the screen come to the finger (1) or stay where they are (0). */
    public int touchControlsFloating(final int on) {
        runOnUiThread(() -> {
            if (mTouchControls != null)
                mTouchControls.setFloatingSticks(on != 0);
        });
        return 0;
    }

    /**
     * Called by the native code: the screen on which the player moves and resizes the gamepad on the screen. It
     * lies over the settings that opened it. The launcher has no gamepad of its own and shows one for this only.
     */
    public int editTouchControls(int unused) {
        runOnUiThread(() -> {
            if (mLayout == null || isFinishing())
                return;
            if (mTouchControls != null) {
                mTouchControls.startEdit(null);
                return;
            }
            final TouchControls preview = new TouchControls(this, true);
            mTouchControls = preview;
            mLayout.addView(preview, new ViewGroup.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                    ViewGroup.LayoutParams.MATCH_PARENT));
            // Not at once: the touch that ended it is still being delivered to the view.
            preview.startEdit(() -> preview.post(() -> {
                mLayout.removeView(preview);
                if (mTouchControls == preview)
                    mTouchControls = null;
            }));
        });
        return 1;
    }

    /** Called by the native code (app/android_http.h), on a thread that may wait. All texts are UTF-8. */
    public byte[] httpSend(byte[] address, byte[] post, byte[] type, byte[] agent, int most) {
        try {
            return Http.send(new String(address, StandardCharsets.UTF_8), post, new String(type, StandardCharsets.UTF_8),
                    new String(agent, StandardCharsets.UTF_8), most);
        } finally {
            // It can hold a password.
            java.util.Arrays.fill(post, (byte) 0);
        }
    }

    public void httpCancel(byte[] agent) {
        Http.cancel(new String(agent, StandardCharsets.UTF_8));
    }

    /**
     * This application's own folder on each memory card in the phone, for converted game data (data_folder_cards in
     * app/settings/data_folder.cpp): a line each, the folder, a tab and the card's name. Such a folder needs no permission.
     */
    public String storageCards() {
        final StringBuilder lines = new StringBuilder();
        final StorageManager storage = getSystemService(StorageManager.class);
        for (final File folder : getExternalFilesDirs(null)) {
            try {
                // null for a card that is there and cannot be used now.
                if (folder == null || !Environment.isExternalStorageRemovable(folder)
                        || !Environment.MEDIA_MOUNTED.equals(Environment.getExternalStorageState(folder)))
                    continue;
                final StorageVolume volume = storage != null ? storage.getStorageVolume(folder) : null;
                final String name = volume != null ? volume.getDescription(this) : null;
                lines.append(folder.getAbsolutePath()).append('\t')
                        .append(name != null ? name.replaceAll("[\\t\\n]", " ") : "").append('\n');
            } catch (final IllegalArgumentException gone) {
                Log.w("zohar", "a memory card went while it was looked at: " + gone);
            }
        }
        return lines.toString();
    }

    /** Called by the native code: this version, as its release is called ("0.4.2-android7"). */
    public String appVersion() {
        try {
            return getPackageManager().getPackageInfo(getPackageName(), 0).versionName;
        } catch (android.content.pm.PackageManager.NameNotFoundException e) {
            return "";
        }
    }

    /** The number the file chooser for a disc answers under. The platform library counts its own from 0. */
    private static final int REQUEST_DISC = 0x5A44;

    /** Tells the program which document was chosen: its address, "#" and its name, or an empty text for none. */
    private static native void nativeDiscChosen(String address);

    /** Called by the native code: the system's file chooser, for a disc image. */
    public int chooseDisc(int unused) {
        runOnUiThread(() -> {
            // All files: Android knows no type for most disc images, and greys out what it does not know.
            final Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*");
            // In the folder Download at first: the page of recent files, where it opens otherwise, does not list a disc
            // image that was copied over USB.
            intent.putExtra(DocumentsContract.EXTRA_INITIAL_URI,
                    DocumentsContract.buildDocumentUri("com.android.externalstorage.documents", "primary:Download"));
            // Not the apps of cloud services: a disc has gigabytes, and most of them give it as a stream.
            intent.putExtra(Intent.EXTRA_LOCAL_ONLY, true);
            try {
                startActivityForResult(intent, REQUEST_DISC);
            } catch (RuntimeException e) {
                Log.e(TAG, "the file chooser could not be opened: " + e);
                nativeDiscChosen("");
            }
        });
        return 1;
    }

    /** The numbers the choosers for a save to read and for a file to write answer under. */
    private static final int REQUEST_FILE = 0x5A46, REQUEST_NEW_FILE = 0x5A4E;

    /** Tells the program which file was chosen, as nativeDiscChosen does. False when it no longer waits for one. */
    private static native boolean nativeFileChosen(String address);

    private void askForFile(Intent intent, int request) {
        runOnUiThread(() -> {
            try {
                startActivityForResult(intent.addCategory(Intent.CATEGORY_OPENABLE), request);
            } catch (RuntimeException e) {
                Log.e(TAG, "the file chooser could not be opened: " + e);
                nativeFileChosen("");
            }
        });
    }

    /** Called by the native code: the system's file chooser, for a file of any kind. */
    public int chooseFile(String unused) {
        askForFile(new Intent(Intent.ACTION_OPEN_DOCUMENT).setType("*/*"), REQUEST_FILE);
        return 1;
    }

    /** Called by the native code: the system's chooser for the place and the name of a new file. */
    public int createFile(String name) {
        // The type of a .zip is known. Any other name keeps its ending only when the type says nothing about it.
        askForFile(new Intent(Intent.ACTION_CREATE_DOCUMENT)
                .setType(name.endsWith(".zip") ? "application/zip" : "application/octet-stream")
                .putExtra(Intent.EXTRA_TITLE, name), REQUEST_NEW_FILE);
        return 1;
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        final Uri uri = resultCode == RESULT_OK && data != null ? data.getData() : null;
        if (requestCode == REQUEST_FILE || requestCode == REQUEST_NEW_FILE) {
            final boolean waited = nativeFileChosen(uri != null ? documentAddress(uri) : "");
            // The system ended the program behind the chooser, which has made the file all the same. An empty file must
            // not stay there: it would pass for a backup.
            if (!waited && uri != null && requestCode == REQUEST_NEW_FILE && documentSize(uri.toString()) == 0) {
                removeDocument(uri.toString());
                android.widget.Toast.makeText(this, R.string.file_lost, android.widget.Toast.LENGTH_LONG).show();
            }
            return;
        }
        if (requestCode != REQUEST_DISC) {
            super.onActivityResult(requestCode, resultCode, data);
            return;
        }
        if (uri == null) {
            nativeDiscChosen("");
            return;
        }
        try {
            // So that the disc can still be read after the program was closed.
            getContentResolver().takePersistableUriPermission(uri, Intent.FLAG_GRANT_READ_URI_PERMISSION);
        } catch (RuntimeException e) {
            Log.w(TAG, "the disc can be read until the program is closed only: " + e);
        }
        nativeDiscChosen(documentAddress(uri));
    }

    /** The address of a document, "#" and its name. */
    private String documentAddress(Uri uri) {
        String name = null;
        try (Cursor cursor = getContentResolver().query(uri, new String[] {OpenableColumns.DISPLAY_NAME}, null, null, null)) {
            if (cursor != null && cursor.moveToFirst())
                name = cursor.getString(0);
        } catch (RuntimeException e) {
            Log.w(TAG, "the name of the document is not known: " + e);
        }
        if (name == null || name.isEmpty())
            name = uri.getLastPathSegment();
        return uri + "#" + (name != null ? name.replaceAll("[\\r\\n/]", " ") : "");
    }

    /** Called by the native code, on any thread: the number of an open file of a chosen document, or -1. */
    public int openDocument(String address) {
        try (ParcelFileDescriptor file = getContentResolver().openFileDescriptor(Uri.parse(address), "r")) {
            return file != null ? file.detachFd() : -1;
        } catch (IOException | RuntimeException e) {
            Log.w(TAG, "the document cannot be opened: " + e);
            return -1;
        }
    }

    /** More than the largest file that the program takes in. */
    private static final long LARGEST_COPY = 256L << 20;

    /**
     * Called by the native code: copies a chosen document into a file of the program. 1 when all of it is there, 0 when
     * the document cannot be read, -1 when the file cannot be written. The copies go through the system's own streams
     * and not through the number of an open file, because only those tell when the other end, a cloud service for
     * one, has failed.
     */
    public int copyFromDocument(String address, String path) {
        final byte[] part = new byte[1 << 18];
        try (ParcelFileDescriptor file = getContentResolver().openFileDescriptor(Uri.parse(address), "r")) {
            if (file == null)
                return 0;
            final java.io.InputStream in = new ParcelFileDescriptor.AutoCloseInputStream(file);
            try (java.io.OutputStream out = new java.io.FileOutputStream(path)) {
                long all = 0;
                for (int got; ; ) {
                    try {
                        got = in.read(part);
                    } catch (IOException e) {
                        Log.w(TAG, "the document cannot be read: " + e);
                        return 0;
                    }
                    if (got < 0)
                        return 1;
                    all += got;
                    if (all > LARGEST_COPY)
                        return 0;
                    out.write(part, 0, got);
                }
            } catch (IOException e) {
                Log.w(TAG, "the copy of the document cannot be written: " + e);
                return -1;
            }
        } catch (IOException | RuntimeException e) {
            Log.w(TAG, "the document cannot be opened: " + e);
            return 0;
        }
    }

    /**
     * Called by the native code: writes a file of the program into a document, whose old content goes. 1 when the
     * system has taken all of it.
     */
    public int copyToDocument(String path, String address) {
        ParcelFileDescriptor file = null;
        try (java.io.InputStream in = new java.io.FileInputStream(path)) {
            file = getContentResolver().openFileDescriptor(Uri.parse(address), "wt");
            if (file == null)
                return 0;
            final java.io.OutputStream out = new java.io.FileOutputStream(file.getFileDescriptor());
            final byte[] part = new byte[1 << 18];
            for (int got; (got = in.read(part)) >= 0; )
                out.write(part, 0, got);
            out.flush();
            try {
                file.getFileDescriptor().sync();
            } catch (java.io.SyncFailedException e) {
                // A pipe to another program has nothing to bring to the storage.
            }
            if (file.canDetectErrors())
                file.checkError();
            file.close();
            return 1;
        } catch (IOException | RuntimeException e) {
            Log.w(TAG, "the document cannot be written: " + e);
            if (file != null) {
                try {
                    file.closeWithError("the program could not write all of it");
                } catch (IOException | RuntimeException again) {
                    Log.w(TAG, "nor closed: " + again);
                }
            }
            return 0;
        }
    }

    /** Called by the native code: the size of a document as its owner gives it, or -1 when it does not. */
    public int documentSize(String address) {
        try (Cursor cursor = getContentResolver().query(Uri.parse(address), new String[] {OpenableColumns.SIZE}, null, null, null)) {
            if (cursor != null && cursor.moveToFirst() && !cursor.isNull(0))
                return (int) Math.min(cursor.getLong(0), Integer.MAX_VALUE);
        } catch (RuntimeException e) {
            Log.w(TAG, "the size of the document is not known: " + e);
        }
        return -1;
    }

    /** Called by the native code: deletes a document that the chooser made and that could not be filled. */
    public int removeDocument(String address) {
        try {
            return DocumentsContract.deleteDocument(getContentResolver(), Uri.parse(address)) ? 1 : 0;
        } catch (IOException | RuntimeException e) {
            Log.w(TAG, "the empty document stays: " + e);
            return 0;
        }
    }

    /** Back leaves the screen on which the controls are moved. The program does not see it. */
    @Override
    public boolean dispatchKeyEvent(android.view.KeyEvent event) {
        if (mTouchControls != null && mTouchControls.editing() && event.getKeyCode() == android.view.KeyEvent.KEYCODE_BACK) {
            if (event.getAction() == android.view.KeyEvent.ACTION_UP)
                mTouchControls.backFromEdit();
            return true;
        }
        if (mTouchControls != null && (event.isFromSource(InputDevice.SOURCE_GAMEPAD)
                || event.isFromSource(InputDevice.SOURCE_JOYSTICK)))
            mTouchControls.controllerUsed();
        return super.dispatchKeyEvent(event);
    }

    /** The sticks, triggers and the cross of a controller. The gamepad on the screen sends no events of this kind. */
    @Override
    public boolean dispatchGenericMotionEvent(MotionEvent event) {
        if (mTouchControls != null && event.isFromSource(InputDevice.SOURCE_JOYSTICK))
            for (int axis : CONTROLLER_AXES)
                if (Math.abs(event.getAxisValue(axis)) >= CONTROLLER_USED) {
                    mTouchControls.controllerUsed();
                    break;
                }
        return super.dispatchGenericMotionEvent(event);
    }

    /** Called by the native code while it loads and was left: 1 once it is in front again with a surface. */
    public int inFront(int ignored) {
        return mCurrentNativeState == NativeState.RESUMED ? 1 : 0;
    }

    /** Called by the native code once a second with the figures of the monitor on the screen. */
    public void perfStats(final int fpsTenths, final int cpuPercent, final int gpuHundredthsMs, final int memoryMib) {
        runOnUiThread(() -> {
            if (mTouchControls != null)
                mTouchControls.setFigures(fpsTenths / 10f, cpuPercent, gpuHundredthsMs / 100f, memoryMib,
                        DeviceInfo.slowedBy(this));
        });
    }

    @Override
    protected void onStart() {
        super.onStart();
        if (mGame)
            CrashWatch.gameRuns(this, true);
    }

    @Override
    protected void onStop() {
        // In the background the system may end the game to make room, which is no crash.
        if (mGame)
            CrashWatch.gameRuns(this, false);
        super.onStop();
    }

    @Override
    protected void onResume() {
        super.onResume();
        // After a game that crashed the launcher comes to the front, before the system has written down why it ended.
        if (!mGame)
            getWindow().getDecorView().postDelayed(this::askAboutCrash, 1500);
    }

    /** Asks once about each end of the program that nobody asked for. */
    private void askAboutCrash() {
        if (isFinishing() || isDestroyed() || !CrashWatch.look(this, !gameProcessRuns()))
            return;
        new android.app.AlertDialog.Builder(this, android.R.style.Theme_DeviceDefault_Dialog_Alert).setTitle(R.string.crash_title).setMessage(R.string.crash_text)
                .setPositiveButton(R.string.crash_report, (dialog, which) -> openReport(true))
                .setNegativeButton(R.string.crash_not_now, null).show();
    }

    private void openReport(boolean crash) {
        startActivity(new Intent(this, ReportActivity.class).putExtra(ReportActivity.EXTRA_CRASH, crash));
    }

    /** Called by the native code: the screen that reports a problem, over the program. */
    public int reportProblem(int unused) {
        runOnUiThread(() -> openReport(false));
        return 1;
    }

    /** Called by the native code, for the play log: the heat and the battery in a few words. */
    public String deviceState() {
        return DeviceInfo.state(this);
    }

    @Override
    protected void onDestroy() {
        super.onDestroy();
        // The native code ran to its end and keeps what it set up: the next start gets a new process.
        if (isFinishing())
            System.exit(0);
    }

    private File statusFile(int token) {
        return new File(getCacheDir(), "program-" + token + ".status");
    }

    private boolean gameProcessRuns() {
        final ActivityManager manager = (ActivityManager) getSystemService(ACTIVITY_SERVICE);
        final List<ActivityManager.RunningAppProcessInfo> list = manager.getRunningAppProcesses();
        if (list == null)
            return false;
        final String name = getPackageName() + ":game";
        for (ActivityManager.RunningAppProcessInfo info : list) {
            if (name.equals(info.processName))
                return true;
        }
        return false;
    }

    /**
     * Starts the program again with these arguments: a game session (--game) as ZoharGameActivity,
     * anything else as the launcher. Returns the number of the start, or 0 when it failed.
     */
    public int startProgram(String[] args) {
        boolean game = false;
        for (String arg : args) {
            if ("--game".equals(arg))
                game = true;
        }
        final int token = (int) (SystemClock.elapsedRealtime() & 0x3fffffff) | 1;
        final Intent intent = new Intent(this, game ? ZoharGameActivity.class : ZoharActivity.class);
        intent.putExtra(EXTRA_ARGS, args);
        intent.putExtra(EXTRA_TOKEN, token);
        statusFile(token).delete();
        try {
            startActivity(intent);
        } catch (RuntimeException e) {
            Log.e(TAG, "the activity could not be started: " + e);
            return 0;
        }
        mStartedAt = SystemClock.elapsedRealtime();
        mSeenGame = false;
        return token;
    }

    /**
     * The status the activity of that start ended with, -1 when it ended without telling one (its
     * process is gone), or RUNNING.
     */
    public int programStatus(int token) {
        final File file = statusFile(token);
        if (file.exists()) {
            int status = -1;
            try {
                status = Integer.parseInt(new String(Files.readAllBytes(file.toPath()), StandardCharsets.UTF_8).trim());
            } catch (Exception e) {
                Log.w(TAG, "the status of the program could not be read: " + e);
            }
            file.delete();
            return status;
        }
        if (gameProcessRuns()) {
            mSeenGame = true;
            return RUNNING;
        }
        // Not there: it has not come up yet, or it ended without leaving a status.
        if (!mSeenGame && SystemClock.elapsedRealtime() - mStartedAt < START_MS)
            return RUNNING;
        return -1;
    }

    /** Leaves the status this activity's program ends with for the one that started it. */
    public int reportExitStatus(int status) {
        final int token = getIntent().getIntExtra(EXTRA_TOKEN, 0);
        if (token <= 0)
            return 0;
        final File file = statusFile(token);
        final File part = new File(file.getPath() + ".part");
        try (FileOutputStream out = new FileOutputStream(part)) {
            out.write(Integer.toString(status).getBytes(StandardCharsets.UTF_8));
        } catch (Exception e) {
            Log.w(TAG, "the status of the program could not be written: " + e);
            return 0;
        }
        return part.renameTo(file) ? 1 : 0;
    }

    /** 1 when the program itself started this activity (the launcher a session), 0 otherwise. */
    public int startedByProgram(int unused) {
        return getIntent().getIntExtra(EXTRA_TOKEN, 0) > 0 ? 1 : 0;
    }

    /** Ending the other activity from here: not done on Android. */
    public int endProgram(int token) {
        return 0;
    }
}
