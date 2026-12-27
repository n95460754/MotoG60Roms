package org.hakios.boothelper;

import java.util.ArrayList;
import java.util.List;

/** What the phone says about itself, and whether it may go to the bootloader. Knows nothing of Android: tested on a computer. */
final class Check {
    /** Only reads. The command line also holds the serial number, so only the one word needed is taken out of it. */
    static final String SCRIPT = "echo uid=$(id -u); echo device=$(getprop ro.product.device); "
            + "echo state=$(cat /proc/cmdline 2>/dev/null | tr ' ' '\\n' | "
            + "sed -n 's/^androidboot.vbmeta.device_state=//p' | head -n 1)";
    static final String REBOOT = "/system/bin/reboot bootloader";
    static final int BATTERY = 50;

    /** ../kexec/hakios-start.c. The files are the app's own, in dir; the log of an earlier start is shown again. */
    static String kexecCheck(String dir) {
        return "cd '" + dir + "' && chmod 700 hakios-start && { [ ! -s start.log ] || { echo LOG; tail -n 5 start.log; echo END; }; "
                + "./hakios-start check stage2.img; }";
    }

    static String kexecGo(String dir) {
        return "cd '" + dir + "' && ./hakios-start go stage2.img > start.log 2>&1 < /dev/null";
    }

    /**
     * What is left of the last start: the tool's own words, why the phone says it restarted, the end of the old kernel's log
     * and what came after it, as the memory kept them (pstore). Only reads. Lines that may name the phone or its networks are left out.
     */
    static String report(String dir) {
        return "echo '== start.log'; tail -n 20 '" + dir + "/start.log' 2>&1; "
                + "echo '== restart'; for p in ro.boot.bootreason sys.boot.reason sys.boot.reason.last; do echo $p=$(getprop $p); done; "
                + "echo \"up $(cut -d. -f1 /proc/uptime) s\"; uname -rv; "
                // what jump.S, U-Boot and the loader wrote behind the old kernel's log; without the colours of the screen
                + "echo '== after the jump'; for f in /sys/fs/pstore/console-ramoops-0 /sys/fs/pstore/console-ramoops; do "
                + "[ -s $f ] || continue; tr -d '\\033\\r' < $f | sed 's/\\[[?]*[0-9][0-9;]*[A-Za-z]//g' | sed -n '/hakios: over: /,$p' | tail -n 70; done 2>&1 "
                + "| grep -avE '" + PRIVATE + "' | cut -c1-200; "
                + "echo '== pstore'; ls /sys/fs/pstore 2>&1; "
                + "for f in /sys/fs/pstore/dmesg-ramoops-0 /sys/fs/pstore/console-ramoops-0 /sys/fs/pstore/console-ramoops; do "
                + "[ -s $f ] || continue; echo \"== $f\"; grep -aE 'hakios: |Unable to handle|Internal error|Kernel panic|Comm: |Error taking|BUG|[ ]pc : |[ ]lr : ' $f | head -n 40; echo ...; tail -n 12 $f; done 2>&1 "
                + "| grep -avE '" + PRIVATE + "' | cut -c1-200";
    }

    static final String PRIVATE = "[Ss]erial|androidboot|[Ii][Mm][Ee][Ii]|[Ss][Ss][Ii][Dd]|([0-9A-Fa-f]{2}:){3}|([0-9]{1,3}[.]){3}[0-9]";

    final List<String> lines = new ArrayList<>();
    boolean ready = true;
    /** This phone can start HakiOS by itself. */
    boolean start;

    static Check of(Root.Result root, int battery, boolean charging) {
        Check c = new Check();
        String device = value(root.out, "device"), state = value(root.out, "state");
        boolean uid0 = root.code == 0 && value(root.out, "uid").equals("0");
        c.add(uid0, "Root: " + (uid0 ? "има" : "няма или е отказан"));
        if (uid0) {
            c.add(device.equals("hanoip"), "Модел: " + (device.isEmpty() ? "неизвестен" : device)
                    + (device.equals("hanoip") ? " (Moto G60)" : ", а трябва hanoip"));
            // the property ro.boot.vbmeta.device_state is not asked: ROMs change it to please apps
            if (state.equals("unlocked")) {
                c.add(true, "Bootloader: отключен");
            } else if (state.equals("locked")) {
                c.add(false, "Bootloader: заключен. Не го отключвай без собственика: изтрива всичко");
            } else {
                c.lines.add("? Bootloader: не се вижда. Провери с fastboot getvar unlocked");
            }
        }
        String level = "Батерия: " + (battery < 0 ? "неизвестна" : battery + "%");
        if (battery <= BATTERY && charging) {
            // nothing of HakiOS charges the phone: said, not refused
            c.lines.add("! " + level + ", зарежда се. След рестарта може да спре да се зарежда: дръж теста кратък");
        } else {
            c.add(battery > BATTERY, level + (battery > BATTERY ? charging ? ", зарежда се" : "" : ", трябва над " + BATTERY + "% или да се зарежда"));
        }
        return c;
    }

    /** The answer of kexecCheck. No is not an error: the way over the bootloader is still there. */
    void kexec(Root.Result r) {
        String said = r.out, before = "";
        int log = said.indexOf("LOG\n"), end = said.indexOf("\nEND\n");
        if (log == 0 && end > 0) {
            before = said.substring(4, end).trim();
            said = said.substring(end + 5);
        }
        start = ready && r.code == 0 && said.contains("OK: ready");
        if (start) {
            lines.add("✓ Този телефон може сам, без компютър");
        } else if (said.contains("module is for another one")) {
            lines.add("– Рестарт в HakiOS: заключен. Приложението е за PixelOS 17.0-20261125 и 17.0-20261209, а тук ядрото е друго:"
                    + said.substring(said.lastIndexOf("one") + 4).trim().replaceAll("^:? *", " "));
        } else if (said.contains("this kernel has no kexec")) {
            lines.add("– Рестарт в HakiOS: заключен. Това ядро няма kexec");
        } else {
            lines.add("– Рестарт в HakiOS: заключен. " + said.trim());
        }
        if (!before.isEmpty()) {
            lines.add("Предишният опит каза: " + before);
        }
    }

    private void add(boolean ok, String line) {
        lines.add((ok ? "✓ " : "✗ ") + line);
        ready &= ok;
    }

    private static String value(String out, String name) {
        for (String line : out.split("\n")) {
            if (line.startsWith(name + "=")) {
                return line.substring(name.length() + 1).trim();
            }
        }
        return "";
    }
}
