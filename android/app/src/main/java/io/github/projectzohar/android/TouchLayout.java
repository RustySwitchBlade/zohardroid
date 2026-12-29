package io.github.projectzohar.android;

import android.content.Context;
import android.util.Log;

import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;
import java.util.HashMap;
import java.util.Locale;
import java.util.Map;

/**
 * Where the player put the parts of the gamepad on the screen, how large and how clear: the file touch-controls.txt in
 * the program's folder config/. A file and not the system's preferences, because the launcher and a game
 * session are two processes and both change it. A line for each part that is not where it is by default:
 *
 *     NAME=SIDE X Y SIZE [OPACITY [hidden]]
 *
 * SIDE is L, C or R: X counts from the left edge, the middle or the right edge of the screen, so that a
 * layout fits a screen of another shape too. X and Y are in hundredths of the screen's height, SIZE is 1 for
 * the size by default. OPACITY is 0 (not to be seen, but there) to 1, which it is when it is left out. "hidden" takes
 * the part away: it is neither drawn nor does it take a touch.
 */
final class TouchLayout {
    static final float SMALLEST = 0.3f, LARGEST = 1.8f;

    static final class Place {
        char side;
        float x, y, size, opacity = 1f;
        boolean hidden;
    }

    private TouchLayout() {
    }

    private static File file(Context context) {
        final File shared = context.getExternalFilesDir(null);
        return new File(new File(shared != null ? shared : context.getFilesDir(), "config"), "touch-controls.txt");
    }

    /** The places read from a text. A line that is damaged is left out: that part stays where it is by default. */
    static Map<String, Place> parse(String text) {
        final Map<String, Place> places = new HashMap<>();
        for (String line : text.split("\\r?\\n")) {
            final int equals = line.indexOf('=');
            final String[] words = line.substring(equals + 1).trim().split("\\s+");
            if (equals <= 0 || words.length < 4 || words.length > 6 || words[0].length() != 1 || "LCR".indexOf(words[0].charAt(0)) < 0)
                continue;
            try {
                final Place p = new Place();
                p.side = words[0].charAt(0);
                p.x = Float.parseFloat(words[1]);
                p.y = Float.parseFloat(words[2]);
                p.size = Float.parseFloat(words[3]);
                if (words.length > 4)
                    p.opacity = Float.parseFloat(words[4]);
                p.hidden = words.length > 5 && words[5].equals("hidden");
                if (Float.isFinite(p.x) && Float.isFinite(p.y) && p.opacity >= 0f && p.opacity <= 1f && p.size >= SMALLEST - 0.01f && p.size <= LARGEST + 0.01f)
                    places.put(line.substring(0, equals).trim(), p);
            } catch (NumberFormatException e) {
                Log.w("zohar", "touch-controls.txt: not a place: " + line);
            }
        }
        return places;
    }

    static String write(Map<String, Place> places) {
        final StringBuilder text = new StringBuilder();
        for (Map.Entry<String, Place> e : new java.util.TreeMap<>(places).entrySet()) {
            final Place p = e.getValue();
            text.append(String.format(Locale.US, "%s=%c %.2f %.2f %.3f", e.getKey(), p.side, p.x, p.y, p.size));
            // Left out where it says nothing: versions before 0.4.3-android16 take no line that has more.
            if (p.opacity < 1f || p.hidden)
                text.append(String.format(Locale.US, " %.2f%s", p.opacity, p.hidden ? " hidden" : ""));
            text.append('\n');
        }
        return text.toString();
    }

    static Map<String, Place> load(Context context) {
        final File file = file(context);
        try {
            if (file.isFile() && file.length() < 65536)
                return parse(new String(Files.readAllBytes(file.toPath()), StandardCharsets.UTF_8));
        } catch (IOException e) {
            Log.w("zohar", "the layout of the touch controls cannot be read: " + e);
        }
        return new HashMap<>();
    }

    /** Writes the file beside its place first, so that a full disk leaves the old one. */
    static boolean save(Context context, Map<String, Place> places) {
        final File file = file(context), part = new File(file.getPath() + ".part");
        try {
            Files.createDirectories(file.getParentFile().toPath());
            Files.write(part.toPath(), write(places).getBytes(StandardCharsets.UTF_8));
            Files.move(part.toPath(), file.toPath(), StandardCopyOption.REPLACE_EXISTING);
            return true;
        } catch (IOException e) {
            Log.w("zohar", "the layout of the touch controls cannot be written: " + e);
            return false;
        }
    }
}
