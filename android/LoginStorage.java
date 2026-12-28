package org.qingyin.player;

import android.content.Context;
import android.security.keystore.KeyGenParameterSpec;
import android.security.keystore.KeyProperties;
import android.util.AtomicFile;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.security.GeneralSecurityException;
import java.security.KeyStore;
import java.util.Arrays;
import javax.crypto.Cipher;
import javax.crypto.KeyGenerator;
import javax.crypto.SecretKey;
import javax.crypto.spec.GCMParameterSpec;

// Private to this application. Only explicitly remembered, already verified
// logins reach store(). Never persist a password, an SMS code or browser data.
public final class LoginStorage {
    private static final int LIMIT = 128 * 1024;
    private static final String PROVIDER = "AndroidKeyStore";
    private static final int IV_SIZE = 12;
    private static final int TAG_BITS = 128;
    private static final byte FORMAT = 1;

    private LoginStorage() {}

    private static KeyStore keyStore() throws GeneralSecurityException, IOException {
        KeyStore keys = KeyStore.getInstance(PROVIDER);
        keys.load(null);
        return keys;
    }

    private static SecretKey newKey(String alias) throws GeneralSecurityException {
        KeyGenerator generator = KeyGenerator.getInstance(KeyProperties.KEY_ALGORITHM_AES, PROVIDER);
        generator.init(new KeyGenParameterSpec.Builder(alias,
                KeyProperties.PURPOSE_ENCRYPT | KeyProperties.PURPOSE_DECRYPT)
                .setBlockModes(KeyProperties.BLOCK_MODE_GCM)
                .setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE)
                .setKeySize(256)
                .build());
        return generator.generateKey();
    }

    // Serialize access including removal. A missing or invalid key is never
    // replaced on lookup. Null always means failure with no plaintext fallback.
    public static synchronized byte[] access(Context context, String action, String platform, byte[] input) {
        if (context == null || platform == null || !platform.matches("bd|bili|kg|kugou|mg|tx|wy")) return null;
        String alias = "org.qingyin.player.login.v1." + platform;
        try {
            File root = context.getNoBackupFilesDir();
            if (root == null) return null;
            AtomicFile file = new AtomicFile(new File(root, "login-v1-" + platform));
            if ("clear".equals(action)) {
                file.delete();
                KeyStore keys = keyStore();
                if (keys.containsAlias(alias)) keys.deleteEntry(alias);
                return !file.getBaseFile().exists() && !keys.containsAlias(alias) ? new byte[0] : null;
            }
            Cipher cipher = Cipher.getInstance("AES/GCM/NoPadding");
            byte[] scope = alias.getBytes(StandardCharsets.UTF_8);
            if ("store".equals(action)) {
                if (input == null || input.length == 0 || input.length > LIMIT) return null;
                // Rotate on each new opt-in. The provider supplies a fresh IV.
                cipher.init(Cipher.ENCRYPT_MODE, newKey(alias));
                byte[] iv = cipher.getIV();
                if (iv == null || iv.length != IV_SIZE) return null;
                cipher.updateAAD(scope);
                byte[] sealed = cipher.doFinal(input);
                FileOutputStream out = file.startWrite();
                try {
                    out.write(FORMAT);
                    out.write(iv);
                    out.write(sealed);
                    file.finishWrite(out);
                } catch (IOException | RuntimeException error) {
                    file.failWrite(out);
                    throw error;
                }
                // AtomicFile.finishWrite may report an I/O error only in the
                // system log. Check the committed bytes before claiming success.
                byte[] stored = file.readFully();
                if (stored.length != 1 + IV_SIZE + sealed.length || stored[0] != FORMAT ||
                    !Arrays.equals(iv, Arrays.copyOfRange(stored, 1, 1 + IV_SIZE)) ||
                    !Arrays.equals(sealed, Arrays.copyOfRange(stored, 1 + IV_SIZE, stored.length))) return null;
                return new byte[0];
            }
            if (!"lookup".equals(action) || file.getBaseFile().length() > LIMIT + 1 + IV_SIZE + TAG_BITS / 8)
                return null;
            SecretKey key = (SecretKey) keyStore().getKey(alias, null);
            if (key == null) return null;
            byte[] data = file.readFully();
            int header = 1 + IV_SIZE;
            if (data.length <= header + TAG_BITS / 8 || data.length > LIMIT + header + TAG_BITS / 8 ||
                data[0] != FORMAT) return null;
            cipher.init(Cipher.DECRYPT_MODE, key, new GCMParameterSpec(TAG_BITS, data, 1, IV_SIZE));
            cipher.updateAAD(scope);
            return cipher.doFinal(data, header, data.length - header);
        } catch (IOException | GeneralSecurityException | RuntimeException ignored) {
            return null;
        } finally {
            if (input != null) Arrays.fill(input, (byte) 0);
        }
    }
}
