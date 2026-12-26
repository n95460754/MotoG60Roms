package org.hakios.boothelper;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.util.concurrent.TimeUnit;

/** One command through su. */
final class Root {
    static final class Result {
        final int code;
        final String out;

        Result(int code, String out) {
            this.code = code;
            this.out = out;
        }
    }

    /** Waits up to a minute: the owner is asked first. */
    static Result run(String command) {
        Process p;
        try {
            p = new ProcessBuilder("su", "-c", command).redirectErrorStream(true).start();
        } catch (IOException e) {
            return new Result(-1, "няма su");
        }
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        Thread reader = new Thread(() -> {
            byte[] b = new byte[4096];
            try (InputStream in = p.getInputStream()) {
                for (int n; (n = in.read(b)) > 0; ) {
                    synchronized (out) {
                        out.write(b, 0, n);
                    }
                }
            } catch (IOException ignored) {
                // the process is gone: what it said so far stands
            }
        });
        reader.start();
        int code = -1;
        try {
            p.getOutputStream().close();
            if (p.waitFor(60, TimeUnit.SECONDS)) {
                code = p.exitValue();
            } else {
                p.destroyForcibly();
            }
            reader.join(2000);
        } catch (IOException | InterruptedException e) {
            p.destroyForcibly();
        }
        synchronized (out) {
            return new Result(code, new String(out.toByteArray(), StandardCharsets.UTF_8));
        }
    }

    private Root() {}
}
