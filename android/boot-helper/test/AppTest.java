package org.hakios.boothelper;

import static org.junit.Assert.*;

import android.app.AlertDialog;
import android.content.DialogInterface;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.content.Intent;
import android.os.BatteryManager;
import android.os.Looper;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.TextView;
import java.io.FileOutputStream;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.Paths;
import java.util.ArrayList;
import java.util.List;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.Shadows;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.GraphicsMode;
import org.robolectric.shadows.ShadowAlertDialog;

/** The whole app in Robolectric, with a stand-in for su that writes down what it was asked and restarts nothing. */
@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34, qualifiers = "w411dp-h936dp-xhdpi")
@GraphicsMode(GraphicsMode.Mode.NATIVE)
public class AppTest {
    static final Path FAKE = Paths.get(System.getenv("FAKE"));
    static final int START = 1, REBOOT = 2;
    MainActivity app;

    @Before
    public void fresh() throws Exception {
        Files.deleteIfExists(FAKE.resolve("log"));
        phone("hanoip", "unlocked", "0");
        kernel("U-Boot 0x80080000, device tree\nOK: ready");
        battery(80);
        charging(false);
        app = Robolectric.setupActivity(MainActivity.class);
    }

    static void phone(String device, String state, String uid) throws Exception {
        Files.writeString(FAKE.resolve("device"), device);
        Files.writeString(FAKE.resolve("uid"), uid);
        Files.writeString(FAKE.resolve("cmdline"), "a=1 androidboot.serialno=SECRET"
                + (state == null ? "" : " androidboot.vbmeta.device_state=" + state) + " b=2\n");
    }

    static void kernel(String says) throws Exception {
        Files.writeString(FAKE.resolve("kernel"), says + "\n");
    }

    static void battery(int percent) {
        Shadows.shadowOf(RuntimeEnvironment.getApplication().getSystemService(BatteryManager.class))
                .setIntProperty(BatteryManager.BATTERY_PROPERTY_CAPACITY, percent);
    }

    static void charging(boolean yes) {
        // the cable is in, and isCharging() does not say so yet
        Shadows.shadowOf(RuntimeEnvironment.getApplication().getSystemService(BatteryManager.class)).setIsCharging(false);
        RuntimeEnvironment.getApplication().sendStickyBroadcast(new Intent(Intent.ACTION_BATTERY_CHANGED)
                .putExtra(BatteryManager.EXTRA_PLUGGED, yes ? BatteryManager.BATTERY_PLUGGED_USB : 0));
    }

    static <T extends View> void all(View v, Class<T> kind, List<T> into) {
        if (v.getClass() == kind) {
            into.add(kind.cast(v));
        }
        if (v instanceof ViewGroup) {
            for (int i = 0; i < ((ViewGroup) v).getChildCount(); i++) {
                all(((ViewGroup) v).getChildAt(i), kind, into);
            }
        }
    }

    <T extends View> T nth(Class<T> kind, int n) {
        List<T> found = new ArrayList<>();
        all(app.findViewById(android.R.id.content), kind, found);
        return found.get(n);
    }

    Button button(int n) {
        return nth(Button.class, n);
    }

    String said() {
        return nth(TextView.class, 1).getText().toString();
    }

    static void idle() {
        Shadows.shadowOf(Looper.getMainLooper()).idle();
    }

    void settle() throws Exception {
        for (int i = 0; i < 200 && !button(0).isEnabled(); i++) {
            Thread.sleep(25);
            idle();
        }
        assertTrue("it came back", button(0).isEnabled());
    }

    void check() throws Exception {
        button(0).performClick();
        settle();
    }

    void answer(int which) throws Exception {
        ShadowAlertDialog.getLatestAlertDialog().getButton(which).performClick();
        idle();
        settle();
    }

    /** What su was asked, without the looking. */
    static List<String> done() throws Exception {
        List<String> log = Files.exists(FAKE.resolve("log")) ? Files.readAllLines(FAKE.resolve("log")) : new ArrayList<>();
        log.removeIf(l -> l.equals("LOOK"));
        return log;
    }

    void picture(String name) throws Exception {
        View v = app.getWindow().getDecorView();
        Bitmap b = Bitmap.createBitmap(v.getWidth(), v.getHeight(), Bitmap.Config.ARGB_8888);
        v.draw(new Canvas(b));
        try (FileOutputStream o = new FileOutputStream(FAKE.resolve(name).toFile())) {
            b.compress(Bitmap.CompressFormat.PNG, 100, o);
        }
    }

    @Test
    public void nothingHappensByItself() {
        assertFalse(button(START).isEnabled() || button(REBOOT).isEnabled());
        assertFalse("su is not asked at the start", Files.exists(FAKE.resolve("log")));
    }

    @Test
    public void goodPhoneRestartsOnlyAfterYes() throws Exception {
        check();
        picture("good.png");
        assertTrue(said(), button(REBOOT).isEnabled() && said().contains("отключен") && !said().contains("SECRET"));
        button(REBOOT).performClick();
        assertEquals("not before yes", List.of(), done());
        answer(DialogInterface.BUTTON_NEGATIVE);
        assertEquals("no means no", List.of(), done());
        button(REBOOT).performClick();
        answer(DialogInterface.BUTTON_POSITIVE);
        assertEquals(List.of("REBOOT"), done());
    }

    void refused(String why) throws Exception {
        check();
        assertFalse(said(), button(REBOOT).isEnabled() || button(START).isEnabled());
        assertTrue(said(), said().contains(why));
        assertEquals(List.of(), done());
    }

    @Test
    public void startsOnlyAfterYes() throws Exception {
        check();
        assertTrue(said(), button(START).isEnabled() && said().contains("може сам"));
        button(START).performClick();
        assertEquals("not before yes", List.of(), done());
        answer(DialogInterface.BUTTON_NEGATIVE);
        assertEquals("no means no", List.of(), done());
        button(START).performClick();
        answer(DialogInterface.BUTTON_POSITIVE);
        assertEquals(List.of("START"), done());
    }

    @Test
    public void noKexecLocksOnlyStart() throws Exception {
        kernel("NO: this kernel has no kexec");
        check();
        picture("nokexec.png");
        assertTrue(said(), said().contains("заключен. Това ядро няма kexec"));
        kernel("NO: this kernel has no kexec, and the module is for another one: 4.14.1-x #1 SMP");
        check();
        assertTrue(said(), !button(START).isEnabled() && said().contains("тук ядрото е друго: 4.14.1-x #1 SMP"));
        assertFalse(button(START).isEnabled());
        assertTrue(button(REBOOT).isEnabled());
    }

    @Test
    public void kexecGoneBeforeYes() throws Exception {
        check();
        button(START).performClick();
        kernel("NO: does not fit");
        answer(DialogInterface.BUTTON_POSITIVE);
        assertEquals("checked again before the start", List.of(), done());
        assertTrue(said(), said().contains("does not fit"));
    }

    @Test
    public void earlierStartIsTold() throws Exception {
        Files.writeString(app.getFilesDir().toPath().resolve("start.log"), "OK: loaded\nNO: no /dev/dri/card0; Android goes on\n");
        check();
        assertTrue(said(), said().contains("Предишният опит каза: OK: loaded\nNO: no /dev/dri/card0"));
        assertTrue("an OK of the log is not the answer", button(START).isEnabled());
        kernel("NO: this kernel has no kexec");
        check();
        assertFalse(button(START).isEnabled());
    }

    @Test
    public void startNeedsTheBatteryToo() throws Exception {
        battery(30);
        refused("трябва над 50%");
    }

    @Test
    public void otherPhone() throws Exception {
        phone("sunfish", "unlocked", "0");
        refused("трябва hanoip");
    }

    @Test
    public void locked() throws Exception {
        phone("hanoip", "locked", "0");
        refused("заключен");
    }

    @Test
    public void noRoot() throws Exception {
        phone("hanoip", "unlocked", "2000");
        refused("Root: няма");
    }

    @Test
    public void lowBattery() throws Exception {
        battery(50);
        refused("трябва над 50%");
    }

    @Test
    public void cableIsSeenWithAFullBatteryToo() throws Exception {
        check();
        assertFalse(said(), said().contains("зарежда се"));
        charging(true);
        check();
        assertTrue(said(), said().contains("✓ Батерия: 80%, зарежда се"));
    }

    @Test
    public void lowBatteryButCharging() throws Exception {
        battery(20);
        charging(true);
        check();
        picture("charging.png");
        assertTrue(said(), button(REBOOT).isEnabled() && said().contains("20%, зарежда се"));
        button(REBOOT).performClick();
        answer(DialogInterface.BUTTON_POSITIVE);
        assertEquals(List.of("REBOOT"), done());
    }

    @Test
    public void chargerPulledBeforeYes() throws Exception {
        battery(20);
        charging(true);
        check();
        button(REBOOT).performClick();
        charging(false);
        answer(DialogInterface.BUTTON_POSITIVE);
        assertEquals(List.of(), done());
    }

    @Test
    public void chargingDoesNotExcuseTheRest() throws Exception {
        charging(true);
        phone("sunfish", "unlocked", "0");
        refused("трябва hanoip");
    }

    @Test
    public void stateNotSeen() throws Exception {
        phone("hanoip", null, "0");
        check();
        assertTrue(said(), said().contains("? Bootloader") && button(REBOOT).isEnabled());
    }

    @Test
    public void batteryFellBeforeYes() throws Exception {
        check();
        button(REBOOT).performClick();
        battery(20);
        answer(DialogInterface.BUTTON_POSITIVE);
        assertEquals("checked again before the restart", List.of(), done());
    }

    @Test
    public void reportIsShownAndCopied() throws Exception {
        Files.writeString(app.getFilesDir().toPath().resolve("start.log"), "OK: loaded\n");
        button(3).performClick();
        for (int i = 0; i < 200 && !button(3).isEnabled(); i++) {
            Thread.sleep(25);
            idle();
        }
        assertTrue(said(), said().contains("== start.log\nOK: loaded") && said().contains("== pstore"));
        String copy = app.getSystemService(android.content.ClipboardManager.class).getPrimaryClip().getItemAt(0).getText().toString();
        assertTrue(copy, copy.contains("OK: loaded"));
        assertEquals("it only reads", List.of(), done());
        picture("report.png");
    }

    @Test
    public void reportLeavesPrivateLinesOut() throws Exception {
        Path d = Files.createDirectories(FAKE.resolve("pstore"));
        Files.writeString(d.resolve("console-ramoops-0"), "[1.0] hakios: 1 screens, 5 planes, context bank 3: 0\n"
                + "cmdline androidboot.x=SECRET\nwlan SSID SECRET\nmac aa:bb:cc:dd:ee:ff SECRET\nip 192.168.0.9 SECRET\nIMEI SECRET\n"
                + "usb SerialNumber SECRET\n[2.0] hakios: jumping\nhakios: over: MMU off\n> dm_init\n"
                + "\033[1;33;40m|  HakiOS\r\n[oosexgang] hakios: loader\nidentity: serial number SECRET\n");
        String cmd = Check.report("/nowhere").replace("/sys/fs/pstore", d.toString());
        Process p = new ProcessBuilder("sh", "-c", cmd).redirectErrorStream(true).start();
        String out = new String(p.getInputStream().readAllBytes(), java.nio.charset.StandardCharsets.UTF_8);
        assertTrue(out, out.contains("context bank 3") && out.contains("hakios: jumping"));
        assertTrue(out, out.contains("== after the jump\nhakios: over: MMU off\n> dm_init\n|  HakiOS\n[oosexgang] hakios: loader\n== pstore"));
        assertFalse(out, out.contains("SECRET"));
    }
}
