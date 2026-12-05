package org.hanoip.kaliboot;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.ActivityNotFoundException;
import android.content.Intent;
import android.net.Uri;
import android.graphics.Color;
import android.graphics.Typeface;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.view.Gravity;
import android.view.View;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.io.OutputStream;

/**
 * Kali Boot: reboot the Moto G60 (hanoip) into Kali Linux from the SD card.
 * All work is done by assets/kaliboot.sh as root (Magisk's su); this screen only starts it and shows its output.
 */
public class MainActivity extends Activity {
    private static final String[] PAYLOAD = {"kaliboot.sh", "switch-init", "kali-init", "kali-shell", "sd-usb", "kali-desktop", "keystate", "busybox"};
    private TextView log;
    private ScrollView scroll;
    private final Handler ui = new Handler(Looper.getMainLooper());
    private volatile boolean busy;

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setPadding(32, 48, 32, 32);
        root.setBackgroundColor(Color.rgb(16, 18, 24));

        TextView title = new TextView(this);
        title.setText("Kali Boot  —  Moto G60");
        title.setTextColor(Color.rgb(54, 125, 230));
        title.setTextSize(24);
        title.setTypeface(Typeface.DEFAULT_BOLD);
        root.addView(title);

        Button desktop = button("KALI DESKTOP ON THIS SCREEN", Color.rgb(30, 140, 90));
        desktop.setOnClickListener(v -> run("desktop-start", this::openViewer));
        root.addView(desktop);
        Button stop = button("Stop Kali desktop", Color.rgb(60, 64, 72));
        stop.setOnClickListener(v -> run("desktop-stop"));
        root.addView(stop);
        Button reboot = button("REBOOT TO KALI LINUX", Color.rgb(54, 125, 230));
        reboot.setOnClickListener(v -> confirm("Reboot into Kali Linux from the SD card?\n\n"
                + "Back to PixelOS: run reboot-android in Kali, or hold Power.\n\n"
                + "Without the app: hold Volume Up while the phone starts.", "reboot-kali"));
        root.addView(reboot);
        Button install = button("Install boot switch", Color.rgb(60, 64, 72));
        install.setOnClickListener(v -> confirm("Install the Kali boot switch?\n\nThe current boot image (with Magisk) "
                + "is backed up to /data/adb/kaliboot first, then patched with magiskboot and written back. "
                + "Remove the switch (Uninstall) before updating Magisk or PixelOS.", "install"));
        root.addView(install);
        Button status = button("Status", Color.rgb(60, 64, 72));
        status.setOnClickListener(v -> run("status"));
        root.addView(status);
        Button uninstall = button("Uninstall (restore backup)", Color.rgb(110, 40, 40));
        uninstall.setOnClickListener(v -> confirm("Write the saved boot image back?", "uninstall"));
        root.addView(uninstall);

        log = new TextView(this);
        log.setTextColor(Color.rgb(200, 210, 220));
        log.setTypeface(Typeface.MONOSPACE);
        log.setTextSize(12);
        scroll = new ScrollView(this);
        scroll.addView(log);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f);
        lp.topMargin = 24;
        root.addView(scroll, lp);
        setContentView(root);

        try {
            copyPayload();
            append("Ready. Root is requested from Magisk on the first action.\n");
            run("status");
        } catch (Exception e) {
            append("Could not unpack the app files: " + e + "\n");
        }
    }

    private Button button(String text, int color) {
        Button b = new Button(this);
        b.setText(text);
        b.setTextColor(Color.WHITE);
        b.setBackgroundColor(color);
        b.setGravity(Gravity.CENTER);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT);
        lp.topMargin = 20;
        b.setLayoutParams(lp);
        return b;
    }

    private void confirm(String message, String command) {
        new AlertDialog.Builder(this).setMessage(message)
                .setPositiveButton("OK", (d, w) -> run(command))
                .setNegativeButton("Cancel", null).show();
    }

    private void copyPayload() throws Exception {
        File dir = getFilesDir();
        for (String name : PAYLOAD) {
            File out = new File(dir, name);
            try (InputStream in = getAssets().open(name); OutputStream os = new FileOutputStream(out)) {
                byte[] buf = new byte[65536];
                int n;
                while ((n = in.read(buf)) > 0) {
                    os.write(buf, 0, n);
                }
            }
            out.setExecutable(true, false);
            out.setReadable(true, false);
        }
    }

    private void append(String text) {
        ui.post(() -> {
            log.append(text);
            scroll.post(() -> scroll.fullScroll(View.FOCUS_DOWN));
        });
    }

    /** Kali's desktop (VNC on 127.0.0.1:5901) in a VNC app, full screen with touch: AVNC (F-Droid) or any viewer. */
    private void openViewer() {
        ui.post(() -> {
            try {
                startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse("vnc://127.0.0.1:5901")));
            } catch (ActivityNotFoundException e) {
                append("No VNC viewer app installed. Install AVNC (F-Droid) or bVNC, then press the button again,\n"
                        + "or connect it by hand to 127.0.0.1 port 5901 (no password).\n");
            }
        });
    }

    private void run(String command) {
        run(command, null);
    }

    private void run(String command, Runnable onSuccess) {
        if (busy) {
            append("(busy, wait)\n");
            return;
        }
        busy = true;
        append("\n$ " + command + "\n");
        String files = getFilesDir().getAbsolutePath();
        new Thread(() -> {
            try {
                Process p = new ProcessBuilder("su", "-c", "sh " + files + "/kaliboot.sh " + command + " " + files)
                        .redirectErrorStream(true).start();
                try (BufferedReader r = new BufferedReader(new InputStreamReader(p.getInputStream()))) {
                    String line;
                    while ((line = r.readLine()) != null) {
                        append(line + "\n");
                    }
                }
                int code = p.waitFor();
                if (code != 0) {
                    append("(exit " + code + ")\n");
                } else if (onSuccess != null) {
                    onSuccess.run();
                }
            } catch (Exception e) {
                append("Root not available (is Magisk installed and access granted?): " + e + "\n");
            } finally {
                busy = false;
            }
        }).start();
    }
}
