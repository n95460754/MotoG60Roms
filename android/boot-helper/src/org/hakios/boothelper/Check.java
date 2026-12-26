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

    final List<String> lines = new ArrayList<>();
    boolean ready = true;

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
            c.add(battery > BATTERY, level + (battery > BATTERY ? "" : ", трябва над " + BATTERY + "% или да се зарежда"));
        }
        return c;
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
