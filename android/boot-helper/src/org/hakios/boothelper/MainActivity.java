package org.hakios.boothelper;

import android.app.Activity;
import android.app.AlertDialog;
import android.os.BatteryManager;
import android.os.Bundle;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

public final class MainActivity extends Activity {
    private TextView state;
    private Button check, reboot;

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
        reboot = button(page, R.string.reboot);
        reboot.setEnabled(false);
        TextView pc = text(page);
        pc.setText(R.string.pc);
        pc.setTextIsSelectable(true);
        check.setOnClickListener(v -> look(false));
        reboot.setOnClickListener(v -> new AlertDialog.Builder(this).setTitle(R.string.ask).setMessage(R.string.conditions)
                .setNegativeButton(R.string.no, null).setPositiveButton(R.string.yes, (d, w) -> look(true)).show());
        ScrollView scroll = new ScrollView(this);
        scroll.addView(page);
        setContentView(scroll);
    }

    /** Checks; with go, and only if all is still well, restarts. */
    private void look(boolean go) {
        check.setEnabled(false);
        reboot.setEnabled(false);
        state.setText(R.string.checking);
        BatteryManager power = getSystemService(BatteryManager.class);
        int battery = power.getIntProperty(BatteryManager.BATTERY_PROPERTY_CAPACITY);
        boolean charging = power.isCharging();
        new Thread(() -> {
            Check c = Check.of(Root.run(Check.SCRIPT), battery, charging);
            Root.Result r = go && c.ready ? Root.run(Check.REBOOT) : null;
            runOnUiThread(() -> {
                String said = String.join("\n", c.lines) + "\n\n" + getString(c.ready ? R.string.ready : R.string.stop);
                if (r != null && r.code != 0) {
                    said += "\n\n" + getString(R.string.failed) + r.out.trim();
                }
                state.setText(said);
                check.setEnabled(true);
                reboot.setEnabled(c.ready);
            });
        }).start();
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
