package app.organicmaps.sdk.util;

import android.content.Context;
import android.content.SharedPreferences;
import android.os.Build;
import androidx.annotation.NonNull;
import androidx.annotation.Nullable;

public final class Config
{
  @SuppressWarnings("NotNullFieldNotInitialized")
  @NonNull
  private static SharedPreferences mPrefs;

  @SuppressWarnings("NotNullFieldNotInitialized")
  @NonNull
  private static String mFlavor;

  @SuppressWarnings("NotNullFieldNotInitialized")
  @NonNull
  private static String mApplicationId;

  private static int mVersionCode;

  @SuppressWarnings("NotNullFieldNotInitialized")
  @NonNull
  private static String mVersionName;

  private static final String KEY_APP_STORAGE = "StoragePath";

  private static final String KEY_DOWNLOADER_AUTO = "AutoDownloadEnabled";
  static final String KEY_PREF_STATISTICS = "StatisticsEnabled";
  private static final String KEY_PREF_USE_GS = "UseGoogleServices";

  private static final String KEY_MISC_DISCLAIMER_ACCEPTED = "IsDisclaimerApproved";

  private static final String KEY_MISC_LOCATION_REQUESTED = "LocationRequested";
  private static final String KEY_MISC_USE_MOBILE_DATA = "UseMobileData";
  private static final String KEY_MISC_USE_MOBILE_DATA_TIMESTAMP = "UseMobileDataTimestamp";
  private static final String KEY_MISC_USE_MOBILE_DATA_ROAMING = "UseMobileDataRoaming";
  private static final String KEY_MISC_KEEP_SCREEN_ON = "KeepScreenOn";
  private static final String KEY_MISC_SCREEN_ROTATION = "ScreenRotation";

  private static final String KEY_MISC_SHOW_ON_LOCK_SCREEN = "ShowOnLockScreen";
  private static final String KEY_MISC_AGPS_TIMESTAMP = "AGPSTimestamp";
  private static final String KEY_DONATE_URL = "DonateUrl";
  private static final String KEY_PREF_SEARCH_HISTORY = "SearchHistoryEnabled";
  private static final String KEY_PREF_NOGPS_SHARE_POSITION = "NoGpsSharePosition";

  public static final String KEY_PREF_LAST_SEARCHED_TAB = "LastSearchTab";

  /**
   * The total number of app launches.
   */
  private static final String KEY_APP_LAUNCH_NUMBER = "LaunchNumber";
  /**
   * The timestamp for the most recent app launch.
   */
  private static final String KEY_APP_LAST_SESSION_TIMESTAMP = "LastSessionTimestamp";
  /**
   * The version code of the first installed version of the app.
   */
  private static final String KEY_APP_FIRST_INSTALL_VERSION_CODE = "FirstInstallVersion";
  /**
   * The version code of the last launched version of the app.
   */
  private static final String KEY_APP_LAST_INSTALL_VERSION_CODE = "LastInstallVersion";
  /**
   * True if the first start animation has been seen.
   */
  private static final String KEY_MISC_FIRST_START_DIALOG_SEEN = "FirstStartDialogSeen";
  /**
   * True once the intro of the first start has been shown, see nogps.intro.IntroSequence.
   */
  private static final String KEY_MISC_NOGPS_INTRO_SHOWN = "NoGpsIntroShown";

  private Config() {}

  private static boolean isFdroid()
  {
    return mFlavor.equals("fdroid");
  }

  private static int getInt(String key, int def)
  {
    return nativeGetInt(key, def);
  }

  private static long getLong(String key, long def)
  {
    return nativeGetLong(key, def);
  }

  private static float getFloat(@NonNull final String key, final float def)
  {
    return (float) nativeGetDouble(key, def);
  }

  @NonNull
  private static String getString(String key)
  {
    return getString(key, "");
  }

  @NonNull
  private static String getString(String key, String def)
  {
    return nativeGetString(key, def);
  }

  private static boolean getBool(String key)
  {
    return getBool(key, false);
  }

  private static boolean getBool(String key, boolean def)
  {
    return nativeGetBoolean(key, def);
  }

  private static void setInt(String key, int value)
  {
    nativeSetInt(key, value);
  }

  private static void setLong(String key, long value)
  {
    nativeSetLong(key, value);
  }

  private static void setFloat(@NonNull final String key, final float value)
  {
    nativeSetDouble(key, value);
  }

  private static void setString(String key, String value)
  {
    nativeSetString(key, value);
  }

  private static void setBool(String key)
  {
    setBool(key, true);
  }

  private static void setBool(String key, boolean value)
  {
    nativeSetBoolean(key, value);
  }

  @NonNull
  public static String getApplicationId()
  {
    return mApplicationId;
  }

  public static int getVersionCode()
  {
    return mVersionCode;
  }

  @NonNull
  public static String getVersionName()
  {
    return mVersionName;
  }

  public static String getStoragePath()
  {
    return getString(KEY_APP_STORAGE);
  }

  public static void setStoragePath(String path)
  {
    setString(KEY_APP_STORAGE, path);
  }

  public static boolean isAutodownloadEnabled()
  {
    return getBool(KEY_DOWNLOADER_AUTO, true);
  }

  public static void setAutodownloadEnabled(boolean enabled)
  {
    setBool(KEY_DOWNLOADER_AUTO, enabled);
  }

  public static void setStatisticsEnabled(boolean enabled)
  {
    setBool(KEY_PREF_STATISTICS, enabled);
  }

  public static boolean isKeepScreenOnEnabled()
  {
    // A driver must see the map and the position status all the time.
    return getBool(KEY_MISC_KEEP_SCREEN_ON, true);
  }

  public static void setKeepScreenOnEnabled(boolean enabled)
  {
    setBool(KEY_MISC_KEEP_SCREEN_ON, enabled);
  }

  public static boolean isScreenRotationEnabled()
  {
    // A phone in a car holder turned the map over with the auto-rotation: the screens are upright unless asked.
    return getBool(KEY_MISC_SCREEN_ROTATION, false);
  }

  public static void setScreenRotationEnabled(boolean enabled)
  {
    setBool(KEY_MISC_SCREEN_ROTATION, enabled);
  }

  public static boolean isShowOnLockScreenEnabled()
  {
    // Disabled by default on Android 7.1 and earlier devices.
    // See links below for details:
    // https://github.com/organicmaps/organicmaps/issues/2857
    // https://github.com/organicmaps/organicmaps/issues/3967
    final boolean defaultValue = Build.VERSION.SDK_INT >= Build.VERSION_CODES.O;
    return getBool(KEY_MISC_SHOW_ON_LOCK_SCREEN, defaultValue);
  }

  public static void setShowOnLockScreenEnabled(boolean enabled)
  {
    setBool(KEY_MISC_SHOW_ON_LOCK_SCREEN, enabled);
  }

  public static boolean useGoogleServices()
  {
    // F-droid users expect non-free networks to be disabled by default
    // https://t.me/organicmaps/47334
    // Additionally, in the µG play-services-location library which is used for
    // F-droid builds, GMS api availability is stubbed and always returns true.
    // https://github.com/microg/GmsCore/issues/2309
    // For more details, see the discussion in
    // https://github.com/organicmaps/organicmaps/pull/9575
    return getBool(KEY_PREF_USE_GS, !isFdroid());
  }

  public static void setUseGoogleService(boolean use)
  {
    setBool(KEY_PREF_USE_GS, use);
  }

  public static boolean isRoutingDisclaimerAccepted()
  {
    return getBool(KEY_MISC_DISCLAIMER_ACCEPTED);
  }

  public static void acceptRoutingDisclaimer()
  {
    setBool(KEY_MISC_DISCLAIMER_ACCEPTED);
  }

  public static boolean isLocationRequested()
  {
    return getBool(KEY_MISC_LOCATION_REQUESTED);
  }

  public static void setLocationRequested()
  {
    setBool(KEY_MISC_LOCATION_REQUESTED);
  }

  public enum UiTheme
  {
    /**
     * Follows the device's system-wide light/dark setting.
     */
    SYSTEM("auto"),
    /**
     * Always uses the light theme regardless of time or device settings.
     */
    LIGHT("default"),
    /**
     * Always uses the dark theme regardless of time or device settings.
     */
    DARK("night"),
    /**
     * Automatically switches between dark and light based on sunrise/sunset at the current location.
     */
    SCHEDULED("scheduled"),
    /**
     * Switches between dark and light by the ambient light sensor of the phone.
     */
    LIGHT_SENSOR("light_sensor");

    UiTheme(@NonNull String value)
    {
      this.value = value;
    }

    @NonNull
    public final String value;

    private static final String KEY_UI_THEME_PREFERENCE = "UiThemeSettings";
    private static final String KEY_AUTO_DARK_NAVIGATION_PREFERENCE = "AutoDarkNavigation";

    private static final String LEGACY_NAV_AUTO_THEME = "nav_auto";

    @NonNull
    public String getValue()
    {
      return value;
    }

    public static UiTheme ofValue(@Nullable String value)
    {
      for (UiTheme uiTheme : UiTheme.values())
      {
        if (uiTheme.value.equalsIgnoreCase(value))
          return uiTheme;
      }
      return UiTheme.SYSTEM;
    }

    @NonNull
    public static UiTheme getUiThemePreference(boolean isLightSensorAvailable)
    {
      final String value = getString(KEY_UI_THEME_PREFERENCE);
      final boolean isLegacyNavAuto = LEGACY_NAV_AUTO_THEME.equalsIgnoreCase(value);
      if (isLegacyNavAuto && !nativeHasConfigValue(KEY_AUTO_DARK_NAVIGATION_PREFERENCE))
      {
        setAutoDarkNavigationEnabled(true);
      }

      return resolveSavedTheme(value, Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q, isLightSensorAvailable);
    }

    @NonNull
    static UiTheme resolveSavedTheme(@NonNull String value, boolean isSystemThemeAvailable,
                                     boolean isLightSensorAvailable)
    {
      final var fallbackTheme = isSystemThemeAvailable ? UiTheme.SYSTEM : UiTheme.SCHEDULED;
      if (value.isEmpty())
        return fallbackTheme;

      final var savedTheme = UiTheme.ofValue(value);
      final var isUnavailable = (savedTheme == UiTheme.SYSTEM && !isSystemThemeAvailable)
                             || (savedTheme == UiTheme.LIGHT_SENSOR && !isLightSensorAvailable);
      return isUnavailable ? fallbackTheme : savedTheme;
    }

    public static boolean setUiThemePreference(@NonNull UiTheme theme, boolean isLightSensorAvailable)
    {
      if (getUiThemePreference(isLightSensorAvailable).equals(theme))
        return false;

      setString(KEY_UI_THEME_PREFERENCE, theme.value);
      return true;
    }

    public static boolean isAutoDarkNavigationEnabled()
    {
      return getBool(KEY_AUTO_DARK_NAVIGATION_PREFERENCE);
    }

    public static boolean setAutoDarkNavigationEnabled(boolean enabled)
    {
      final var prev = isAutoDarkNavigationEnabled();
      if (prev == enabled)
        return false;

      setBool(KEY_AUTO_DARK_NAVIGATION_PREFERENCE, enabled);
      return true;
    }
  }

  public static boolean isLargeFontsSize()
  {
    return nativeGetLargeFontsSize();
  }

  public static void setLargeFontsSize(boolean value)
  {
    nativeSetLargeFontsSize(value);
  }

  @NonNull
  public static NetworkPolicy.Type getUseMobileDataSettings()
  {
    int value = getInt(KEY_MISC_USE_MOBILE_DATA, NetworkPolicy.NONE);

    if (value < 0 || value >= NetworkPolicy.Type.values().length)
      return NetworkPolicy.Type.ASK;

    return NetworkPolicy.Type.values()[value];
  }

  public static void setUseMobileDataSettings(@NonNull NetworkPolicy.Type value)
  {
    setInt(KEY_MISC_USE_MOBILE_DATA, value.ordinal());
    setBool(KEY_MISC_USE_MOBILE_DATA_ROAMING, ConnectionState.INSTANCE.isInRoaming());
  }

  public static void setMobileDataTimeStamp(long timestamp)
  {
    setLong(KEY_MISC_USE_MOBILE_DATA_TIMESTAMP, timestamp);
  }

  static long getMobileDataTimeStamp()
  {
    return getLong(KEY_MISC_USE_MOBILE_DATA_TIMESTAMP, 0L);
  }

  static boolean getMobileDataRoaming()
  {
    return getBool(KEY_MISC_USE_MOBILE_DATA_ROAMING, false);
  }

  public static void setAgpsTimestamp(long timestamp)
  {
    setLong(KEY_MISC_AGPS_TIMESTAMP, timestamp);
  }

  public static long getAgpsTimestamp()
  {
    return getLong(KEY_MISC_AGPS_TIMESTAMP, 0L);
  }

  public static boolean isTransliteration()
  {
    return nativeGetTransliteration();
  }

  public static void setTransliteration(boolean value)
  {
    nativeSetTransliteration(value);
  }

  public static boolean isNY()
  {
    return getBool("NY");
  }

  @NonNull
  public static String getDonateUrl()
  {
    return getString(KEY_DONATE_URL);
  }

  public static void init(@NonNull SharedPreferences prefs, @NonNull String flavor, @NonNull String applicationId,
                          int versionCode, @NonNull String versionName)
  {
    mPrefs = prefs;
    mFlavor = flavor;
    mApplicationId = applicationId;
    mVersionCode = versionCode;
    mVersionName = versionName;
    final SharedPreferences.Editor editor = mPrefs.edit();

    // Update counters.
    final int launchNumber = mPrefs.getInt(KEY_APP_LAUNCH_NUMBER, 0);
    editor.putInt(KEY_APP_LAUNCH_NUMBER, launchNumber + 1);
    editor.putLong(KEY_APP_LAST_SESSION_TIMESTAMP, System.currentTimeMillis());
    editor.putInt(KEY_APP_LAST_INSTALL_VERSION_CODE, mVersionCode);
    if (launchNumber == 0 || mPrefs.getInt(KEY_APP_FIRST_INSTALL_VERSION_CODE, 0) == 0)
      editor.putInt(KEY_APP_FIRST_INSTALL_VERSION_CODE, mVersionCode);

    // Clean up legacy counters.
    editor.remove("FirstInstallFlavor");
    editor.remove("SessionNumber");
    editor.remove("WhatsNewShownVersion");
    editor.remove("LastRatedSession");
    editor.remove("RatedDialog");

    // Migrate ENABLE_SCREEN_SLEEP to KEEP_SCREEN_ON.
    final String KEY_MISC_ENABLE_SCREEN_SLEEP = "EnableScreenSleep";
    if (nativeHasConfigValue(KEY_MISC_ENABLE_SCREEN_SLEEP))
    {
      nativeSetBoolean(KEY_MISC_KEEP_SCREEN_ON, !getBool(KEY_MISC_ENABLE_SCREEN_SLEEP, false));
      nativeDeleteConfigValue(KEY_MISC_ENABLE_SCREEN_SLEEP);
    }

    editor.apply();
  }

  public static boolean isFirstLaunch(@NonNull Context context)
  {
    return !mPrefs.getBoolean(KEY_MISC_FIRST_START_DIALOG_SEEN, false);
  }

  public static void setFirstStartDialogSeen(@NonNull Context context)
  {
    mPrefs.edit().putBoolean(KEY_MISC_FIRST_START_DIALOG_SEEN, true).apply();
  }

  /**
   * Config.isFirstLaunch() is consumed in SplashActivity, so the intro of the map has its own key. It is set as soon
   * as the intro is shown, so an app killed halfway through it does not show it again.
   */
  public static boolean isNoGpsIntroShown()
  {
    return getBool(KEY_MISC_NOGPS_INTRO_SHOWN);
  }

  public static void setNoGpsIntroShown()
  {
    setBool(KEY_MISC_NOGPS_INTRO_SHOWN);
  }

  public static boolean isSearchHistoryEnabled()
  {
    return getBool(KEY_PREF_SEARCH_HISTORY, true);
  }

  public static void setSearchHistoryEnabled(boolean enabled)
  {
    setBool(KEY_PREF_SEARCH_HISTORY, enabled);
  }

  // The map of the link in a shared place that the user asked to remember; null asks every time.
  @Nullable
  public static ShareLinkProvider getShareLinkProvider()
  {
    return ShareLinkProvider.fromInt(nativeGetShareLinkProvider());
  }

  public static void setShareLinkProvider(@Nullable ShareLinkProvider provider)
  {
    nativeSetShareLinkProvider(ShareLinkProvider.toInt(provider));
  }

  public static boolean isNoGpsSharePositionEnabled()
  {
    return getBool(KEY_PREF_NOGPS_SHARE_POSITION, false);
  }

  public static void setNoGpsSharePositionEnabled(boolean enabled)
  {
    setBool(KEY_PREF_NOGPS_SHARE_POSITION, enabled);
  }

  public static class TTS
  {
    interface Keys
    {
      String ENABLED = "TtsEnabled";
      String LANGUAGE = "TtsLanguage";
      String VOLUME = "TtsVolume";
      String STREETS = "TtsStreetNames";
    }

    public interface Defaults
    {
      boolean ENABLED = true;

      float VOLUME_MIN = 0.0f;
      float VOLUME_MAX = 1.0f;
      float VOLUME = VOLUME_MAX;

      boolean STREETS = false; // TTS may mangle some languages, do not announce streets by default
    }

    public static boolean isEnabled()
    {
      return getBool(Keys.ENABLED, Defaults.ENABLED);
    }

    public static void setEnabled(final boolean enabled)
    {
      setBool(Keys.ENABLED, enabled);
    }

    @NonNull
    public static String getLanguage()
    {
      return getString(Keys.LANGUAGE);
    }

    public static void setLanguage(@NonNull final String language)
    {
      setString(Keys.LANGUAGE, language);
    }

    public static float getVolume()
    {
      return getFloat(Keys.VOLUME, Defaults.VOLUME);
    }

    public static void setVolume(final float volume)
    {
      setFloat(Keys.VOLUME, volume);
    }

    public static boolean getAnnounceStreets()
    {
      return getBool(Keys.STREETS, Defaults.STREETS);
    }

    public static void setAnnounceStreets(boolean enabled)
    {
      setBool(Keys.STREETS, enabled);
    }
  }

  private static native boolean nativeHasConfigValue(String name);
  private static native boolean nativeDeleteConfigValue(String name);
  private static native boolean nativeGetBoolean(String name, boolean defaultValue);
  private static native void nativeSetBoolean(String name, boolean value);
  private static native int nativeGetInt(String name, int defaultValue);
  private static native void nativeSetInt(String name, int value);
  private static native long nativeGetLong(String name, long defaultValue);
  private static native void nativeSetLong(String name, long value);
  private static native double nativeGetDouble(String name, double defaultValue);
  private static native void nativeSetDouble(String name, double value);
  private static native String nativeGetString(String name, String defaultValue);
  private static native void nativeSetString(String name, String value);
  private static native int nativeGetShareLinkProvider();
  private static native void nativeSetShareLinkProvider(int provider);
  private static native boolean nativeGetLargeFontsSize();
  private static native void nativeSetLargeFontsSize(boolean value);
  private static native boolean nativeGetTransliteration();
  private static native void nativeSetTransliteration(boolean value);
}
