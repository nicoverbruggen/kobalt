package org.kobalt.android;

import android.content.Context;
import android.content.SharedPreferences;
import android.os.Bundle;
import android.util.Log;
import java.io.IOException;
import java.lang.reflect.Method;
import java.util.Collections;
import java.util.List;
import org.json.JSONException;
import org.json.JSONObject;

/** Apply the reader's own EinkWise profile after explicit confirmation. */
final class BooxRefreshSettings {
    private static final String TAG = "KobaltBOOX";
    private static final String ONYX = "android.onyx.optimization.";
    private static final int THEME = 1;

    private static final String PREFERENCES = "boox-refresh";
    private static final String SHOWN = "offer-shown";

    private static final String CHECKED_ACTIVITY = "activity-offer-shown";
    private static final String ACTIVITY = KobaltActivity.class.getName();

    static void offerShown(Context context) {
        context.getSharedPreferences(PREFERENCES, Context.MODE_PRIVATE).edit()
                .putBoolean(SHOWN, true).putBoolean(CHECKED_ACTIVITY, true).apply();
    }

    // BOOX looks up the component class before falling back to globalActivityConfig.
    // The class name is the same in Dev and production, unlike the package name.
    private static JSONObject override(JSONObject app) throws JSONException {
        if (app.isNull("activityConfigMap")) return null;
        JSONObject map = app.getJSONObject("activityConfigMap");
        return map.isNull(ACTIVITY) ? null : map.getJSONObject(ACTIVITY);
    }

    private static boolean preferredRefresh(JSONObject activity) throws JSONException {
        JSONObject refresh = activity.getJSONObject("refreshConfig");
        return !refresh.getBoolean("enable") && refresh.optInt("updateMode", -1) == 5
                && refresh.optInt("turbo", -1) == 0
                && "refresh_mode_1".equals(refresh.optString("refreshModeIndex"))
                && "regal_plus".equals(refresh.optString("refreshModeAlias"));
    }

    private static boolean preferredGlobal(JSONObject app) throws JSONException {
        JSONObject global = app.getJSONObject("globalActivityConfig");
        return !app.getBoolean("supportEAC") && !global.getBoolean("enable") && preferredRefresh(global);
    }

    static boolean needsOffer(String pkg, int active, JSONObject theme, JSONObject live,
                              boolean shown, boolean checkedActivity) throws JSONException {
        JSONObject app = theme.getJSONObject("appConfig");
        if (checkedActivity || !pkg.equals(theme.getString("pkg")) || !pkg.equals(app.getString("pkgName"))
                || !pkg.equals(live.getString("pkgName")) || !app.getBoolean("enable")
                || !live.getBoolean("enable") || theme.getInt("themeType") != THEME
                || active < 1 || active > 3)
            return false;
        // Respect a previous dismissal. Only revisit an otherwise correct installation
        // when an older build could have missed an activity-specific conflict.
        if (active != THEME || !preferredGlobal(app) || !preferredGlobal(live)) return !shown;
        JSONObject saved = override(app);
        JSONObject effective = override(live);
        return (saved != null && !preferredRefresh(saved)) || (effective != null && !preferredRefresh(effective));
    }

    private static JSONObject liveProfile(String pkg) throws ReflectiveOperationException, JSONException {
        List<?> profiles = (List<?>)Class.forName(ONYX + "EInkHelper")
                .getMethod("getAppConfigFromService", List.class).invoke(null, Collections.singletonList(pkg));
        if (profiles == null || profiles.size() != 1) throw new JSONException("Missing BOOX profile");
        JSONObject live = new JSONObject((String)profiles.get(0));
        if (!pkg.equals(live.getString("pkgName"))) throw new JSONException("Unexpected BOOX package");
        return live;
    }

    static boolean shouldOffer(Context context) {
        try {
            SharedPreferences prefs = context.getSharedPreferences(PREFERENCES, Context.MODE_PRIVATE);
            String pkg = context.getPackageName();
            Class<?> manager = Class.forName(ONYX + "EACAppThemeManager");
            Class<?> helper = Class.forName(ONYX + "EInkHelper");
            // Do not propose a change on firmware without the corresponding setters.
            Class.forName(ONYX + "BaseMMKV").getDeclaredMethod("saveValue", String.class, String.class);
            manager.getDeclaredMethod("setActiveThemeType", String.class, int.class);
            helper.getMethod("applyAppConfigToService", List.class, Bundle.class);
            int active = (Integer)manager.getMethod("getActiveThemeType", String.class).invoke(null, pkg);
            JSONObject theme = readerTheme(pkg);
            JSONObject live = liveProfile(pkg);
            boolean offer = needsOffer(pkg, active, theme, live, prefs.getBoolean(SHOWN, false),
                    prefs.getBoolean(CHECKED_ACTIVITY, false));
            Log.i(TAG, "Active BOOX theme " + active + ", saved activity=" + describeOverride(theme.getJSONObject("appConfig"))
                    + ", live activity=" + describeOverride(live) + ", offer refresh settings=" + offer);
            return offer;
        } catch (ReflectiveOperationException | JSONException | RuntimeException | LinkageError error) {
            Log.w(TAG, "BOOX refresh settings unavailable", error);
            return false;
        }
    }

    private static JSONObject readerTheme(String pkg) throws ReflectiveOperationException, JSONException {
        Class<?> manager = Class.forName(ONYX + "EACAppThemeManager");
        List<?> themes = (List<?>)manager.getMethod("loadThemes", String.class).invoke(null, pkg);
        for (Object entry : themes) {
            JSONObject theme = new JSONObject((String)entry);
            if (theme.getInt("themeType") != THEME) continue;
            JSONObject app = theme.getJSONObject("appConfig");
            if (!pkg.equals(theme.getString("pkg")) || !pkg.equals(app.getString("pkgName"))
                    || !app.getBoolean("enable"))
                throw new JSONException("Unexpected BOOX theme");

            return theme;
        }
        throw new JSONException("Missing BOOX reader theme");
    }

    private static String describeOverride(JSONObject app) throws JSONException {
        JSONObject activity = override(app);
        if (activity == null) return "none";
        JSONObject refresh = activity.getJSONObject("refreshConfig");
        return "enabled=" + refresh.optBoolean("enable") + " mode=" + refresh.optInt("updateMode", -1)
                + " turbo=" + refresh.optInt("turbo", -1);
    }

    static void logFastMode() {
        try {
            Class<?> helper = Class.forName("android.onyx.ViewUpdateHelper");
            Log.i(TAG, "BOOX fast=" + helper.getMethod("isInFastMode").invoke(null)
                    + ", system fast=" + helper.getMethod("isInSystemFastMode").invoke(null));
        } catch (ReflectiveOperationException | RuntimeException | LinkageError error) {
            Log.i(TAG, "BOOX fast mode unavailable");
        }
    }

    private static void setRefresh(JSONObject activity) throws JSONException {
        activity.getJSONObject("refreshConfig").put("enable", false).put("refreshModeAlias", "regal_plus")
                .put("refreshModeIndex", "refresh_mode_1").put("updateMode", 5)
                .put("turbo", 0).put("animationDuration", 20).put("antiFlicker", 10)
                .put("gcInterval", 20).put("supportRegal", false).put("useGCForNewSurface", false);
    }

    static JSONObject configure(JSONObject app, JSONObject live, int active) throws JSONException {
        JSONObject global = app.getJSONObject("globalActivityConfig");
        setRefresh(global);
        global.put("enable", false);
        app.put("supportEAC", false);
        JSONObject activity = override(app);
        if (activity != null) setRefresh(activity);
        if (active != THEME) return app;
        JSONObject effective = override(live);
        if (effective == null) return app;

        // Keep a live-only entry in the theme too. If both exist, preserve their
        // separate display and input settings when publishing the active reader.
        JSONObject profile = activity == null ? app : new JSONObject(app.toString());
        JSONObject current = new JSONObject(effective.toString());
        setRefresh(current);
        if (profile.isNull("activityConfigMap")) profile.put("activityConfigMap", new JSONObject());
        profile.getJSONObject("activityConfigMap").put(ACTIVITY, current);
        return profile;
    }

    static boolean apply(Context context) {
        try {
            String pkg = context.getPackageName();
            JSONObject theme = readerTheme(pkg);
            JSONObject app = theme.getJSONObject("appConfig");
            Class<?> manager = Class.forName(ONYX + "EACAppThemeManager");
            Method active = manager.getMethod("getActiveThemeType", String.class);
            String profile = configure(app, liveProfile(pkg), (Integer)active.invoke(null, pkg)).toString();
            theme.put("changed", true);
            // Use BOOX's own store selection. Direct MMKV calls are blocked in the app.
            Method write = Class.forName(ONYX + "BaseMMKV")
                    .getDeclaredMethod("saveValue", String.class, String.class);
            write.setAccessible(true);
            Method select = manager.getDeclaredMethod("setActiveThemeType", String.class, int.class);
            select.setAccessible(true);
            Method publish = Class.forName(ONYX + "EInkHelper")
                    .getMethod("applyAppConfigToService", List.class, Bundle.class);

            write.invoke(null, "eac_theme_" + pkg + "@theme_type_" + THEME, theme.toString());
            write.invoke(null, "eac_app_" + pkg, profile);
            select.invoke(null, pkg, THEME);
            if (!Integer.valueOf(THEME).equals(active.invoke(null, pkg)))
                throw new IOException("BOOX theme selection did not persist");
            Bundle options = new Bundle();
            options.putInt("args_operation_flag", 0);
            Log.i(TAG, "Selected BOOX reader theme for " + pkg + ", applying to service");
            publish.invoke(null, Collections.singletonList(profile), options);
            return true;
        } catch (ReflectiveOperationException | JSONException | IOException | RuntimeException | LinkageError error) {
            Log.w(TAG, "BOOX reader theme change failed", error);
            return false;
        }
    }
}
