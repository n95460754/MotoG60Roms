package org.hakios.boothelper;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Intent;
import android.content.IntentFilter;
import android.os.BatteryManager;
import android.os.Bundle;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;

public final class MainActivity extends Activity {
    private TextView state;
    private Button check, start, reboot, report;

    @Override
    protected void onCreate(Bundle saved) {
        super.onCreate(saved);
        int pad = Math.round(20 * getResources().getDisplayMetrics().density);
        LinearLayout page = new LinearLayout(this);
        page.setOrientation(LinearLayout.VERTICAL);
        page.setPadding(pad, pad, pad, pad);
        text(page).setText(R.string.intro);
        check = button(page, R.string.check);
        state = text(page);
        state.setTextIsSelectable(true);
        start = button(page, R.string.start);
        start.setEnabled(false);
        reboot = button(page, R.string.reboot);
        reboot.setEnabled(false);
        report = button(page, R.string.report);
        TextView pc = text(page);
        pc.setText(R.string.pc);
        pc.setTextIsSelectable(true);
        check.setOnClickListener(v -> look(null));
        report.setOnClickListener(v -> tell());
        start.setOnClickListener(v -> new AlertDialog.Builder(this).setTitle(R.string.ask_start)
                .setMessage(R.string.conditions_start).setNegativeButton(R.string.no, null)
                .setPositiveButton(R.string.yes_start, (d, w) -> look(start)).show());
        reboot.setOnClickListener(v -> new AlertDialog.Builder(this).setTitle(R.string.ask).setMessage(R.string.conditions)
                .setNegativeButton(R.string.no, null).setPositiveButton(R.string.yes, (d, w) -> look(reboot)).show());
        ScrollView scroll = new ScrollView(this);
        scroll.addView(page);
        setContentView(scroll);
    }

    /** Checks; and only if all is still well, does what the button asked for (null: nothing). */
    private void look(Button go) {
        check.setEnabled(false);
        start.setEnabled(false);
        reboot.setEnabled(false);
        state.setText(R.string.checking);
        BatteryManager power = getSystemService(BatteryManager.class);
        int battery = power.getIntProperty(BatteryManager.BATTERY_PROPERTY_CAPACITY);
        // isCharging() says yes only after some minutes: this is the cable itself
        Intent now = registerReceiver(null, new IntentFilter(Intent.ACTION_BATTERY_CHANGED));
        boolean charging = now != null && now.getIntExtra(BatteryManager.EXTRA_PLUGGED, 0) != 0;
        new Thread(() -> {
            Check c = Check.of(Root.run(Check.SCRIPT), battery, charging);
            String dir = getFilesDir().getPath();
            if (c.ready) {
                try {
                    unpack("hakios-start");
                    for (String name : getAssets().list("")) {
                        if (name.startsWith("hakios_kexec-")) {
                            unpack(name);
                        }
                    }
                    unpack("stage2.img");
                    c.kexec(Root.run(Check.kexecCheck(dir)));
                } catch (IOException e) {
                    c.kexec(new Root.Result(-1, e.toString()));
                }
            }
            Root.Result r = go == reboot && c.ready ? Root.run(Check.REBOOT)
                    : go == start && c.start ? Root.run(Check.kexecGo(dir)) : null;
            runOnUiThread(() -> {
                String said = String.join("\n", c.lines) + "\n\n" + getString(c.ready ? R.string.ready : R.string.stop);
                if (r != null && r.code != 0) {
                    said += "\n\n" + getString(R.string.failed) + r.out.trim();
                }
                state.setText(said);
                check.setEnabled(true);
                reboot.setEnabled(c.ready);
                start.setEnabled(c.start);
            });
        }).start();
    }

    /** The last start's report: on the screen and in the clipboard. Nothing is sent anywhere. */
    private void tell() {
        report.setEnabled(false);
        state.setText(R.string.checking);
        new Thread(() -> {
            Root.Result r = Root.run(Check.report(getFilesDir().getPath()));
            runOnUiThread(() -> {
                getSystemService(ClipboardManager.class).setPrimaryClip(ClipData.newPlainText("HakiOS", r.out));
                state.setText(getString(R.string.copied) + "\n\n" + r.out.trim());
                report.setEnabled(true);
            });
        }).start();
    }

    private void unpack(String name) throws IOException {
        try (InputStream in = getAssets().open(name)) {
            Files.copy(in, new File(getFilesDir(), name).toPath(), StandardCopyOption.REPLACE_EXISTING);
        }
    }

    private TextView text(LinearLayout page) {
        TextView t = new TextView(this);
        t.setTextSize(16);
        int gap = Math.round(8 * getResources().getDisplayMetrics().density);
        t.setPadding(0, gap, 0, gap);
        page.addView(t);
        return t;
    }

    private Button button(LinearLayout page, int label) {
        Button b = new Button(this);
        b.setText(label);
        b.setAllCaps(false);
        page.addView(b);
        return b;
    }
}
