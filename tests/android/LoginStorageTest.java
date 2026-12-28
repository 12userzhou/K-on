package org.qingyin.checks;

import android.app.Activity;
import android.app.Instrumentation;
import android.content.Context;
import android.os.Bundle;
import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.Arrays;
import org.qingyin.player.LoginStorage;

// Runs in a temporary test application, with no network permission and no
// access to K-on's data. Only synthetic markers are stored.
public final class LoginStorageTest extends Instrumentation {
    private String phase;

    @Override public void onCreate(Bundle args) {
        phase = args.getString("phase");
        start();
    }

    private static byte[] marker(String value) {
        return ("K-on storage fixture · 测试 " + value).getBytes(StandardCharsets.UTF_8);
    }

    private static void check(boolean ok) {
        if (!ok) throw new AssertionError();
    }

    @Override public void onStart() {
        Bundle result = new Bundle();
        try {
            Context context = getTargetContext();
            check(context.getPackageName().startsWith("org.qingyin.checks.case"));
            File root = context.getNoBackupFilesDir();
            File one = new File(root, "login-v1-bd");
            File two = new File(root, "login-v1-wy");
            if ("write".equals(phase)) {
                check(LoginStorage.access(context, "lookup", "bd", null) == null);
                check(LoginStorage.access(context, "store", "lx", marker("test")) == null);
                check(LoginStorage.access(context, "store", "wy", new byte[0]) == null);
                check(LoginStorage.access(context, "store", "wy", new byte[128 * 1024 + 1]) == null);
                check(!one.exists() && !two.exists());
                byte[] input = marker("first");
                check(LoginStorage.access(context, "store", "bd", input) != null);
                check(Arrays.equals(input, new byte[input.length]));
                check(LoginStorage.access(context, "store", "wy", marker("second")) != null);
                for (File f : new File[]{one, two}) {
                    String bytes = new String(Files.readAllBytes(f.toPath()), StandardCharsets.ISO_8859_1);
                    check(!bytes.contains("K-on storage fixture"));
                }
            } else if ("restore".equals(phase)) {
                check(Arrays.equals(LoginStorage.access(context, "lookup", "bd", null), marker("first")));
                check(Arrays.equals(LoginStorage.access(context, "lookup", "wy", null), marker("second")));
                check(LoginStorage.access(context, "store", "bd", marker("new")) != null);
                check(Arrays.equals(LoginStorage.access(context, "lookup", "bd", null), marker("new")));
                // A different provider's record and a truncated record must both fail closed.
                Files.write(one.toPath(), Files.readAllBytes(two.toPath()));
                check(LoginStorage.access(context, "lookup", "bd", null) == null);
                Files.write(one.toPath(), new byte[]{1});
                check(LoginStorage.access(context, "lookup", "bd", null) == null);
                check(LoginStorage.access(context, "clear", "bd", null) != null);
                check(LoginStorage.access(context, "clear", "bd", null) != null);
                check(!one.exists());
                check(Arrays.equals(LoginStorage.access(context, "lookup", "wy", null), marker("second")));
                check(LoginStorage.access(context, "clear", "wy", null) != null);
            } else {
                check("cleared".equals(phase));
                check(!one.exists() && !two.exists());
                check(LoginStorage.access(context, "lookup", "bd", null) == null);
                check(LoginStorage.access(context, "lookup", "wy", null) == null);
            }
            result.putString("check", "passed-" + phase);
            finish(Activity.RESULT_OK, result);
        } catch (Exception | AssertionError failure) {
            result.putString("check", "failed-" + phase + "-" + failure.getClass().getSimpleName() +
                    "-" + failure.getStackTrace()[0].getLineNumber());
            finish(Activity.RESULT_CANCELED, result);
        }
    }
}
