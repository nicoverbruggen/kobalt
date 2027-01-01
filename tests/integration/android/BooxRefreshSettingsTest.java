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

    @Test public void defaultProfileNeedsAnOffer() throws Exception {
        assertTrue(BooxRefreshSettings.needsOffer(PKG, 3, theme(false), profile(false)));
    }

    @Test public void matchingThemeAndServiceSkipTheOffer() throws Exception {
        assertFalse(BooxRefreshSettings.needsOffer(PKG, 1, theme(true), profile(true)));
    }

    @Test public void aSavedThemeAloneIsNotEnough() throws Exception {
        assertTrue(BooxRefreshSettings.needsOffer(PKG, 3, theme(true), profile(true)));
        assertTrue(BooxRefreshSettings.needsOffer(PKG, 1, theme(true), profile(false)));
        assertTrue(BooxRefreshSettings.needsOffer(PKG, 1, theme(false), profile(true)));
    }

    @Test public void skipUnexpectedOrDisabledProfiles() throws Exception {
        assertFalse(BooxRefreshSettings.needsOffer(PKG, 3, theme(false).put("pkg", "other"), profile(false)));
        assertFalse(BooxRefreshSettings.needsOffer(PKG, 3, theme(false), profile(false).put("enable", false)));
        assertFalse(BooxRefreshSettings.needsOffer(PKG, 4, theme(false), profile(false)));
    }
}
