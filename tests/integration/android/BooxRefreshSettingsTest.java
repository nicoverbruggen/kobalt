package org.kobalt.android;

import org.json.JSONObject;
import org.junit.Test;
import static org.junit.Assert.*;

public class BooxRefreshSettingsTest {
    private static final String PKG = "org.kobalt.test";

    private JSONObject profile(boolean optimized) throws Exception {
        JSONObject refresh = new JSONObject().put("enable", !optimized).put("turbo", 0)
                .put("updateMode", optimized ? 5 : 0)
                .put("refreshModeIndex", optimized ? "refresh_mode_1" : "refresh_mode_3");
        if (optimized) refresh.put("refreshModeAlias", "regal_plus");
        JSONObject global = new JSONObject().put("enable", !optimized).put("refreshConfig", refresh);
        return new JSONObject().put("pkgName", PKG).put("enable", true)
                .put("supportEAC", !optimized).put("globalActivityConfig", global);
    }

    private JSONObject theme(boolean optimized) throws Exception {
        return new JSONObject().put("pkg", PKG).put("themeType", 1)
                .put("appConfig", profile(optimized));
    }

    private static final String ACTIVITY = "org.kobalt.android.KobaltActivity";

    private boolean firstOffer(String pkg, int active, JSONObject theme, JSONObject live) throws Exception {
        return BooxRefreshSettings.needsOffer(pkg, active, theme, live, false, false);
    }

    private JSONObject speedOverride(JSONObject app) throws Exception {
        JSONObject entry = new JSONObject(app.getJSONObject("globalActivityConfig").toString());
        entry.put("enable", true).put("clsName", ACTIVITY);
        entry.getJSONObject("refreshConfig").put("enable", true).put("refreshModeAlias", "new_speed")
                .put("refreshModeIndex", "refresh_mode_3").put("updateMode", 2).put("turbo", 5);
        entry.put("displayConfig", new JSONObject().put("contrast", 50));
        app.put("activityConfigMap", new JSONObject().put(ACTIVITY, entry));
        return entry;
    }

    @Test public void detectsAndRepairsSavedAndLiveSpeedDespiteDisabledEac() throws Exception {
        JSONObject theme = theme(true);
        JSONObject app = theme.getJSONObject("appConfig");
        JSONObject live = profile(true);
        JSONObject saved = speedOverride(app);
        assertTrue(firstOffer(PKG, 1, theme, live));
        speedOverride(live).getJSONObject("displayConfig").put("contrast", 75);
        assertTrue(BooxRefreshSettings.needsOffer(PKG, 1, theme, live, true, false));
        assertFalse(BooxRefreshSettings.needsOffer(PKG, 1, theme, live, true, true));
        JSONObject published = BooxRefreshSettings.configure(app, live, 1);
        JSONObject refresh = saved.getJSONObject("refreshConfig");
        assertFalse(refresh.getBoolean("enable"));
        assertEquals(5, refresh.getInt("updateMode"));
        assertEquals(0, refresh.getInt("turbo"));
        assertEquals("regal_plus", refresh.getString("refreshModeAlias"));
        assertTrue(saved.getBoolean("enable"));
        assertEquals(50, saved.getJSONObject("displayConfig").getInt("contrast"));
        assertTrue(firstOffer(PKG, 1, theme, live));
        JSONObject current = published.getJSONObject("activityConfigMap").getJSONObject(ACTIVITY);
        assertEquals(75, current.getJSONObject("displayConfig").getInt("contrast"));
        assertFalse(firstOffer(PKG, 1, theme, published));
        assertEquals(published.toString(), BooxRefreshSettings.configure(app, published, 1).toString());
    }

    @Test public void liveOnlyOverrideKeepsOtherFieldsAndDoesNotMutateSource() throws Exception {
        JSONObject theme = theme(true);
        JSONObject app = theme.getJSONObject("appConfig");
        JSONObject live = profile(true);
        JSONObject original = speedOverride(live);
        assertTrue(firstOffer(PKG, 1, theme, live));
        BooxRefreshSettings.configure(app, live, 1);
        JSONObject entry = app.getJSONObject("activityConfigMap").getJSONObject(ACTIVITY);
        assertEquals(50, entry.getJSONObject("displayConfig").getInt("contrast"));
        assertEquals(2, original.getJSONObject("refreshConfig").getInt("updateMode"));
        assertFalse(firstOffer(PKG, 1, theme, app));
    }

    @Test public void switchingThemesDoesNotImportThePreviousThemesActivity() throws Exception {
        JSONObject app = profile(false);
        JSONObject live = profile(false);
        speedOverride(live);
        JSONObject published = BooxRefreshSettings.configure(app, live, 3);
        assertFalse(app.has("activityConfigMap"));
        assertFalse(published.has("activityConfigMap"));
    }

    @Test public void unrelatedActivitiesDoNotTriggerAnOfferOrGetRewritten() throws Exception {
        JSONObject theme = theme(true);
        JSONObject app = theme.getJSONObject("appConfig");
        JSONObject other = speedOverride(profile(true));
        String before = other.toString();
        app.put("activityConfigMap", new JSONObject().put("other.Activity", other));
        assertFalse(firstOffer(PKG, 1, theme, profile(true)));
        BooxRefreshSettings.configure(app, profile(true), 1);
        assertEquals(before, other.toString());
        assertFalse(app.getJSONObject("activityConfigMap").has(ACTIVITY));
    }

    @Test public void olderDismissalStillSuppressesAnOrdinaryProfileOffer() throws Exception {
        assertFalse(BooxRefreshSettings.needsOffer(PKG, 3, theme(false), profile(false), true, false));
        assertFalse(BooxRefreshSettings.needsOffer(PKG, 1, theme(true), profile(true), true, false));
    }

    @Test public void defaultProfileNeedsAnOffer() throws Exception {
        assertTrue(firstOffer(PKG, 3, theme(false), profile(false)));
    }

    @Test public void matchingThemeAndServiceSkipTheOffer() throws Exception {
        assertFalse(firstOffer(PKG, 1, theme(true), profile(true)));
    }

    @Test public void aSavedThemeAloneIsNotEnough() throws Exception {
        assertTrue(firstOffer(PKG, 3, theme(true), profile(true)));
        assertTrue(firstOffer(PKG, 1, theme(true), profile(false)));
        assertTrue(firstOffer(PKG, 1, theme(false), profile(true)));
    }

    @Test public void skipUnexpectedOrDisabledProfiles() throws Exception {
        assertFalse(firstOffer(PKG, 3, theme(false).put("pkg", "other"), profile(false)));
        assertFalse(firstOffer(PKG, 3, theme(false), profile(false).put("enable", false)));
        assertFalse(firstOffer(PKG, 4, theme(false), profile(false)));
    }
}
