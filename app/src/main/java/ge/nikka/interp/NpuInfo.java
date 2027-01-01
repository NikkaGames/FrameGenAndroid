package ge.nikka.interp;

import android.content.Context;
import android.os.Build;
import java.io.BufferedReader;
import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.io.OutputStream;
import java.util.concurrent.TimeUnit;

final class NpuInfo {
    static String detect(Context ctx) throws IOException, InterruptedException {
        String worker = new File(ctx.getApplicationInfo().nativeLibraryDir, "libmotion.so").getPath();
        String libs = "/system/lib64:/odm/lib64/aiframe:/odm/lib64:/vendor/lib64";
        ProcessBuilder cmd;
        if (Build.VERSION.SDK_INT >= 34) {
            // The renderer runs as root on these releases, so check the NPU from the same context.
            cmd = new ProcessBuilder("su", "-c", "export LD_LIBRARY_PATH=" + libs +
                    "; exec '" + worker.replace("'", "'\\''") + "' --probe");
        } else {
            cmd = new ProcessBuilder(worker, "--probe");
            cmd.environment().put("LD_LIBRARY_PATH", libs);
        }
        cmd.redirectError(new File("/dev/null"));
        Process proc = cmd.start();
        try {
            try (InputStream model = ctx.getAssets().open("motion.tflite");
                 OutputStream input = proc.getOutputStream()) {
                byte[] buf = new byte[4096];
                int n;
                while ((n = model.read(buf)) != -1) input.write(buf, 0, n);
            }
            if (!proc.waitFor(12, TimeUnit.SECONDS)) throw new IOException("NPU check timed out");
            try (BufferedReader lines = new BufferedReader(new InputStreamReader(proc.getInputStream(), "UTF-8"))) {
                String line;
                while ((line = lines.readLine()) != null) {
                    if (line.equals("FG_NPU_UNAVAILABLE")) return null;
                    if (line.startsWith("FG_NPU\t") && proc.exitValue() == 0) {
                        String[] parts = line.split("\t", -1);
                        if (parts.length == 3 && parts[1].length() != 0)
                            return parts[1] + " · " + (parts[2].length() == 0 ? "Version not reported" : parts[2]);
                    }
                }
            }
            throw new IOException("NPU check failed");
        } finally {
            proc.destroyForcibly();
        }
    }
}
