package org.kobalt.android;

import android.app.Activity;
import android.app.AlertDialog;
import android.app.ProgressDialog;
import android.content.Intent;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.net.Uri;
import android.provider.Settings;
import androidx.core.content.FileProvider;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.net.URL;
import java.security.MessageDigest;
import javax.net.ssl.HttpsURLConnection;

final class ApkUpdate {
    static final int ALLOW_INSTALL = 81;
    private final Activity activity;
    private File pending;
    private volatile boolean closed;
    private boolean busy;
    private ProgressDialog progress;

    ApkUpdate(Activity activity) { this.activity = activity; }

    void download(String address, String digest, long size, int version) {
        if (busy || closed) return;
        busy = true;
        progress = new ProgressDialog(activity);
        progress.setProgressStyle(ProgressDialog.STYLE_HORIZONTAL);
        progress.setMessage("Downloading Kobalt update…");
        progress.setCancelable(false);
        progress.show();
        new Thread(() -> {
            File file = null;
            try {
                File directory = new File(activity.getFilesDir(), "updates");
                if (!directory.isDirectory() && !directory.mkdirs()) throw new IOException();
                file = new File(directory, "kobalt-" + version + ".apk");
                // Delete APKs left by earlier updates. The installer may still need the
                // current file after this activity yields to Android.
                File[] previous = directory.listFiles();
                if (previous != null) for (File old : previous) if (!old.equals(file)) old.delete();
                HttpsURLConnection connection = (HttpsURLConnection) new URL(address).openConnection();
                try {
                    connection.setInstanceFollowRedirects(false);
                    connection.setConnectTimeout(15000);
                    connection.setReadTimeout(30000);
                    if (connection.getResponseCode() != 200) throw new IOException();
                    try (InputStream in = connection.getInputStream(); FileOutputStream out = new FileOutputStream(file)) {
                        verifiedCopy(in, out, size, digest, percent -> {
                            if (closed) throw new IOException();
                            activity.runOnUiThread(() -> { if (progress != null) progress.setProgress(percent); });
                        });
                    }
                } finally {
                    connection.disconnect();
                }
                PackageManager pm = activity.getPackageManager();
                PackageInfo apk = pm.getPackageArchiveInfo(file.getPath(), PackageManager.GET_SIGNING_CERTIFICATES);
                PackageInfo installed = pm.getPackageInfo(activity.getPackageName(), PackageManager.GET_SIGNING_CERTIFICATES);
                if (apk == null || !installed.packageName.equals(apk.packageName)
                        || apk.getLongVersionCode() != version || version <= installed.getLongVersionCode()
                        || apk.signingInfo == null || installed.signingInfo == null
                        || !java.util.Arrays.equals(apk.signingInfo.getApkContentsSigners(), installed.signingInfo.getApkContentsSigners()))
                    throw new IOException();
                final File verified = file;
                activity.runOnUiThread(() -> {
                    if (closed) return;
                    finishProgress();
                    pending = verified;
                    install(true);
                });
            } catch (Exception error) {
                if (file != null) file.delete();
                activity.runOnUiThread(() -> { if (!closed) { finishProgress(); failed(); } });
            }
        }, "kobalt-apk-download").start();
    }

    interface Progress { void update(int percent) throws IOException; }

    static void verifiedCopy(InputStream in, java.io.OutputStream out, long size, String digest, Progress progress) throws Exception {
        if (size <= 0 || size > 512L * 1024 * 1024) throw new IOException();
        MessageDigest sha = MessageDigest.getInstance("SHA-256");
        byte[] buffer = new byte[65536];
        long total = 0;
        int last = -1;
        for (int count; (count = in.read(buffer)) != -1;) {
            total += count;
            if (total > size) throw new IOException();
            out.write(buffer, 0, count);
            sha.update(buffer, 0, count);
            int percent = (int)(total * 100 / size);
            if (percent != last) { progress.update(percent); last = percent; }
        }
        StringBuilder hex = new StringBuilder();
        for (byte value : sha.digest()) hex.append(String.format(java.util.Locale.ROOT, "%02x", value));
        if (total != size || !digest.contentEquals(hex)) throw new IOException();
    }

    void install(boolean askPermission) {
        if (pending == null || closed) return;
        try {
            if (!activity.getPackageManager().canRequestPackageInstalls()) {
                if (askPermission) {
                    activity.startActivityForResult(new Intent(Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES,
                            Uri.parse("package:" + activity.getPackageName())), ALLOW_INSTALL);
                    return;
                }
                throw new IOException();
            }
            Uri uri = FileProvider.getUriForFile(activity, activity.getPackageName() + ".qtprovider", pending);
            activity.startActivity(new Intent(Intent.ACTION_VIEW).setDataAndType(uri, "application/vnd.android.package-archive")
                    .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION));
            busy = false;
            pending = null;
        } catch (Exception error) { failed(); }
    }

    private void finishProgress() {
        if (progress != null) progress.dismiss();
        progress = null;
    }

    private void failed() {
        busy = false;
        pending = null;
        new AlertDialog.Builder(activity).setMessage("Kobalt could not verify or install the update. Check your connection and installation permission, then try again.")
                .setPositiveButton(android.R.string.ok, null).show();
    }

    void close() { closed = true; finishProgress(); }
}
