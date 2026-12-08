package app.organicmaps;

import static android.Manifest.permission.ACCESS_COARSE_LOCATION;
import static android.Manifest.permission.ACCESS_FINE_LOCATION;
import static android.Manifest.permission.BLUETOOTH_CONNECT;
import static android.Manifest.permission.BLUETOOTH_SCAN;
import static android.Manifest.permission.POST_NOTIFICATIONS;
import static android.content.pm.PackageManager.PERMISSION_GRANTED;
import static app.organicmaps.sdk.location.LocationState.FOLLOW;
import static app.organicmaps.sdk.location.LocationState.FOLLOW_AND_ROTATE;
import static app.organicmaps.sdk.location.LocationState.LOCATION_TAG;
import static app.organicmaps.sdk.util.PowerManagment.POWER_MANAGEMENT_TAG;
import static app.organicmaps.sdk.util.Utils.dimen;

import android.annotation.SuppressLint;
import android.app.Activity;
import android.app.Dialog;
import android.app.PendingIntent;
import android.content.Context;
import android.content.DialogInterface;
import android.content.Intent;
import android.content.res.Configuration;
import android.graphics.Color;
import android.location.Location;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.text.TextUtils;
import android.text.method.LinkMovementMethod;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.Window;
import android.widget.TextView;
import android.widget.Toast;
import androidx.activity.SystemBarStyle;
import androidx.activity.result.ActivityResult;
import androidx.activity.result.ActivityResultLauncher;
import androidx.activity.result.IntentSenderRequest;
import androidx.activity.result.contract.ActivityResultContracts;
import androidx.annotation.CallSuper;
import androidx.annotation.Keep;
import androidx.annotation.NonNull;
import androidx.annotation.Nullable;
import androidx.annotation.UiThread;
import androidx.annotation.VisibleForTesting;
import androidx.appcompat.widget.Toolbar;
import androidx.core.app.ActivityCompat;
import androidx.core.graphics.Insets;
import androidx.core.view.ViewCompat;
import androidx.core.view.WindowInsetsCompat;
import androidx.core.view.WindowInsetsControllerCompat;
import androidx.fragment.app.Fragment;
import androidx.fragment.app.FragmentManager;
import androidx.fragment.app.FragmentTransaction;
import androidx.lifecycle.ViewModelProvider;
import app.organicmaps.api.Const;
import app.organicmaps.base.BaseMwmFragmentActivity;
import app.organicmaps.bookmarks.BookmarkCategoriesActivity;
import app.organicmaps.downloader.DownloaderActivity;
import app.organicmaps.downloader.OnmapDownloader;
import app.organicmaps.editor.EditorActivity;
import app.organicmaps.editor.FeatureCategoryActivity;
import app.organicmaps.editor.OsmLoginActivity;
import app.organicmaps.help.HelpActivity;
import app.organicmaps.intent.Factory;
import app.organicmaps.intent.IntentProcessor;
import app.organicmaps.location.TrackRecordingService;
import app.organicmaps.maplayer.MapButtonsController;
import app.organicmaps.maplayer.MapButtonsViewModel;
import app.organicmaps.maplayer.ToggleMapLayerFragment;
import app.organicmaps.nogps.AboutNoGpsActivity;
import app.organicmaps.nogps.BoxBottomSheet;
import app.organicmaps.nogps.BoxTexts;
import app.organicmaps.nogps.FirmwareUpdateDialog;
import app.organicmaps.nogps.HowNoGpsActivity;
import app.organicmaps.nogps.MainMenuItems;
import app.organicmaps.nogps.NoGpsLinks;
import app.organicmaps.nogps.NoGpsMarkBand;
import app.organicmaps.nogps.ProfileActivity;
import app.organicmaps.nogps.intro.IntroModalFragment;
import app.organicmaps.nogps.intro.IntroOverlay;
import app.organicmaps.nogps.intro.IntroSequence;
import app.organicmaps.routing.NavigationController;
import app.organicmaps.routing.NavigationService;
import app.organicmaps.routing.RoutePointLabels;
import app.organicmaps.routing.RoutingErrorDialogFragment;
import app.organicmaps.routing.RoutingPlanController;
import app.organicmaps.routing.RoutingPlanFragment;
import app.organicmaps.routing.RoutingPlanViewModel;
import app.organicmaps.sdk.ChoosePositionMode;
import app.organicmaps.sdk.Framework;
import app.organicmaps.sdk.Map;
import app.organicmaps.sdk.MapController;
import app.organicmaps.sdk.MapRenderingListener;
import app.organicmaps.sdk.PlacePageActivationListener;
import app.organicmaps.sdk.Router;
import app.organicmaps.sdk.bookmarks.data.BookmarkManager;
import app.organicmaps.sdk.bookmarks.data.MapObject;
import app.organicmaps.sdk.bookmarks.data.TrackRecording;
import app.organicmaps.sdk.display.DisplayChangedListener;
import app.organicmaps.sdk.display.DisplayManager;
import app.organicmaps.sdk.display.DisplayType;
import app.organicmaps.sdk.downloader.MapManager;
import app.organicmaps.sdk.downloader.UpdateInfo;
import app.organicmaps.sdk.editor.Editor;
import app.organicmaps.sdk.editor.OsmOAuth;
import app.organicmaps.sdk.location.LocationHelper;
import app.organicmaps.sdk.location.LocationListener;
import app.organicmaps.sdk.location.LocationState;
import app.organicmaps.sdk.location.LocationUtils;
import app.organicmaps.sdk.location.NoGps;
import app.organicmaps.sdk.location.PeerRouteState;
import app.organicmaps.sdk.location.SensorListener;
import app.organicmaps.sdk.location.TrackRecorder;
import app.organicmaps.sdk.maplayer.isolines.IsolinesState;
import app.organicmaps.sdk.routing.RoutingController;
import app.organicmaps.sdk.routing.RoutingOptions;
import app.organicmaps.sdk.search.SearchEngine;
import app.organicmaps.sdk.settings.RoadType;
import app.organicmaps.sdk.settings.UnitLocale;
import app.organicmaps.sdk.util.Config;
import app.organicmaps.sdk.util.Language;
import app.organicmaps.sdk.util.PowerManagment;
import app.organicmaps.sdk.util.StringUtils;
import app.organicmaps.sdk.util.log.Logger;
import app.organicmaps.sdk.widget.placepage.PlacePageData;
import app.organicmaps.search.SearchFragmentController;
import app.organicmaps.search.SearchPageViewModel;
import app.organicmaps.search.SearchRequest;
import app.organicmaps.settings.SettingsActivity;
import app.organicmaps.util.SharingUtils;
import app.organicmaps.util.ThemeSwitcher;
import app.organicmaps.util.ThemeUtils;
import app.organicmaps.util.UiUtils;
import app.organicmaps.util.Utils;
import app.organicmaps.util.WindowInsetUtils.BaselinePaddingInsetsListener;
import app.organicmaps.util.bottomsheet.MenuBottomSheetFragment;
import app.organicmaps.util.bottomsheet.MenuBottomSheetItem;
import app.organicmaps.widget.placepage.PlacePageController;
import app.organicmaps.widget.placepage.PlacePageViewModel;
import com.google.android.material.bottomsheet.BottomSheetBehavior;
import com.google.android.material.dialog.MaterialAlertDialogBuilder;
import java.util.ArrayList;
import java.util.Objects;

public class MwmActivity extends BaseMwmFragmentActivity
    implements PlacePageActivationListener, MapRenderingListener, RoutingController.Container, LocationListener,
               SensorListener, LocationState.ModeChangeListener, BookmarkManager.BookmarksLoadingListener,
               MenuBottomSheetFragment.MenuBottomSheetInterfaceWithHeader, PlacePageController.PlacePageListener,
               MapButtonsController.MapButtonClickListener, DisplayChangedListener, RoutingPlanController
{
  private static final String TAG = MwmActivity.class.getSimpleName();
  // Before the intro of the first start opens: the map and its panels are drawn under it.
  private static final long INTRO_DELAY_MS = 700;

  public static final String EXTRA_COUNTRY_ID = "country_id";
  public static final String EXTRA_CATEGORY_ID = "category_id";
  public static final String EXTRA_BOOKMARK_ID = "bookmark_id";
  public static final String EXTRA_TRACK_ID = "track_id";
  public static final String EXTRA_UPDATE_THEME = "update_theme";
  public static final String EXTRA_START_TRACK_RECORDING = "start_track_recording";
  public static final String EXTRA_FINISH_TRACK_RECORDING = "finish_track_recording";
  // Stored both in the saved instance state and, when the core restarts, in the intent itself.
  static final String EXTRA_CONSUMED = "mwm.extra.intent.processed";
  private boolean mIntentConsumed = false;
  private boolean mPreciseLocationDialogShown = false;

  private static final String MAIN_MENU_ID = "MAIN_MENU_BOTTOM_SHEET";
  private static final String MAP_TOOLS_MENU_ID = "MAP_TOOLS_MENU_BOTTOM_SHEET";
  private static final String LAYERS_MENU_ID = "LAYERS_MENU_BOTTOM_SHEET";

  private static final String POWER_SAVE_DISCLAIMER_SHOWN = "POWER_SAVE_DISCLAIMER_SHOWN";

  @SuppressWarnings("NotNullFieldNotInitialized")
  @NonNull
  private MapController mMapController;

  private View mPointChooser;
  private Toolbar mPointChooserToolbar;
  private TextView mPointChooserTitle;
  private TextView mPointChooserHint;

  private NavigationController mNavigationController;
  @Nullable
  private OnmapDownloader mOnmapDownloader;

  private String mDonatesUrl;

  private final MainMenuItems.Handlers mMainMenuHandlers = new MainMenuItems.Handlers() {
    @Override
    public void openProfile()
    {
      MwmActivity.this.openProfile();
    }

    @Override
    public void openSettings()
    {
      onSettingsOptionSelected();
    }

    @Override
    public void openMapTools()
    {
      closeBottomSheet(MAIN_MENU_ID);
      MenuBottomSheetFragment.newInstance(MAP_TOOLS_MENU_ID, getString(R.string.nogps_menu_map_tools))
          .show(getSupportFragmentManager(), MAP_TOOLS_MENU_ID);
    }

    @Override
    public void shareLocation()
    {
      onShareLocationOptionSelected();
    }

    @Override
    public void openBookmarks()
    {
      showBookmarks();
    }

    @Override
    public void downloadMaps()
    {
      onDownloadMapsOptionSelected();
    }

    @Override
    public void toggleTrackRecording()
    {
      onTrackRecordingOptionSelected();
    }

    @Override
    public void addPlace()
    {
      onAddPlaceOptionSelected();
    }

    @Override
    public void openHowItWorks()
    {
      showHowNoGps();
    }

    @Override
    public void openAboutNoGps()
    {
      showAboutNoGps();
    }

    @Override
    public void openAboutOrganicMaps()
    {
      showHelp();
    }

    @Override
    public void buyBox()
    {
      MwmActivity.this.buyBox();
    }

    @Override
    public void donate()
    {
      onDonateOptionSelected();
    }
  };

  private int mNavBarHeight;

  private RoutingPlanViewModel mRoutingPlanViewModel;
  private PlacePageViewModel mPlacePageViewModel;
  private SearchPageViewModel mSearchPageViewModel;
  private MapButtonsViewModel mMapButtonsViewModel;
  private MapButtonsController.LayoutMode mPreviousMapLayoutMode;

  @Nullable
  private WindowInsetsCompat mCurrentWindowInsets;

  @Nullable
  private Dialog mLocationErrorDialog;

  @Nullable
  private Dialog mAlertDialog;

  @SuppressWarnings("NotNullFieldNotInitialized")
  private ActivityResultLauncher<String[]> mLocationPermissionRequest;
  private boolean mLocationPermissionRequestedForRecording = false;

  @SuppressWarnings("NotNullFieldNotInitialized")
  private ActivityResultLauncher<String> mPostNotificationPermissionRequest;
  private ActivityResultLauncher<String[]> mBoxBluetoothPermissionRequest;
  // Once for a start of the app: after two refusals the system doesn't ask any more by itself.
  private static boolean sBoxBluetoothPermissionAsked;

  @SuppressWarnings("NotNullFieldNotInitialized")
  private ActivityResultLauncher<IntentSenderRequest> mLocationResolutionRequest;
  @SuppressWarnings("NotNullFieldNotInitialized")
  @NonNull
  private ActivityResultLauncher<SharingUtils.SharingIntent> mShareLauncher;
  @SuppressWarnings("NotNullFieldNotInitialized")
  private ActivityResultLauncher<Intent> mPowerSaveSettings;
  @SuppressWarnings("NotNullFieldNotInitialized")
  private ActivityResultLauncher<Intent> mHowNoGpsRequest;
  private boolean mPowerSaveDisclaimerShown = false;

  @SuppressWarnings("NotNullFieldNotInitialized")
  @NonNull
  private DisplayManager mDisplayManager;
  private final LocationHelper.NoGpsListener mNoGpsListener = this::onNoGpsEvent;
  // The other phone on the box has set a route: its name is shown, the route itself is taken by RoutingController.
  private final LocationHelper.PeerRouteListener mPeerRouteListener = (state, senderName) ->
  {
    if (state.mMode != PeerRouteState.Mode.ENDED)
      Toast.makeText(this, getString(R.string.nogps_route_from, senderName), Toast.LENGTH_LONG).show();
  };

  private boolean mRemoveDisplayListener = true;
  private static int mLastUiMode = Configuration.UI_MODE_TYPE_UNDEFINED;

  public static Intent createShowMapIntent(@NonNull Context context, @Nullable String countryId)
  {
    return new Intent(context, DownloadResourcesLegacyActivity.class).putExtra(EXTRA_COUNTRY_ID, countryId);
  }

  @Override
  public void onRenderingCreated()
  {
    checkMeasurementSystem();
  }

  // A debug build drives a recorded trip again when its file is put to the folder of the application, e.g. with
  // adb, and writes the trip log of that drive next to it. See NoGpsReplay.cpp.
  private void replayTripIfAsked()
  {
    final java.io.File dir = getExternalFilesDir(null);
    if (dir == null)
      return;
    final java.io.File input = new java.io.File(dir, "nogps-replay-in.txt");
    final java.io.File taken = new java.io.File(dir, "nogps-replay-running.txt");
    if (!input.exists())
      return;
    taken.delete();
    if (input.renameTo(taken))
      NoGps.nativeReplay(taken.getAbsolutePath(), new java.io.File(dir, "nogps-replay-out.txt").getAbsolutePath());
  }

  @Override
  @Keep
  public void onRenderingInitializationFinished()
  {
    if (BuildConfig.DEBUG)
      replayTripIfAsked();
    ThemeSwitcher.INSTANCE.synchronizeMapStyle(this, mMapController.isRenderingActive());

    Framework.nativeRestoreDownloadQueue();

    if (RoutingController.get().isPlanning())
      restoreRoutingUI(MapButtonsController.LayoutMode.planning);
    else if (RoutingController.get().isNavigating())
      restoreRoutingUI(MapButtonsController.LayoutMode.navigation);
    else if (RoutingController.get().hasSavedRoute())
      RoutingController.get().restoreRoute();
    if (mSearchPageViewModel.getSearchEnabled().getValue() == null && mSearchPageViewModel.isSearchPersistedActive())
    {
      mSearchPageViewModel.setSearchPageLastState(mSearchPageViewModel.getPersistedSheetState());
      final SearchRequest restored = new SearchRequest(mSearchPageViewModel.getPersistedQuery(), null,
                                                       mSearchPageViewModel.getPersistedIsCategory());
      mSearchPageViewModel.setSearchEnabled(true, restored);
    }

    if (TrackRecorder.nativeIsTrackRecordingEnabled() && !startTrackRecording())
    {
      // The user has revoked location permissions in the system settings, causing the app to
      // restart while recording was active. Save the recorded data and stop the recording.
      saveAndStopTrackRecording();
    }

    processIntent();
    migrateOAuthCredentials();
    // The panels of the map are laid out by then and the balloons of the intro find them.
    getWindow().getDecorView().postDelayed(this::startNoGpsIntro, INTRO_DELAY_MS);
  }

  /**
   * Tells what the app is and what its panels do, once on the first start on the map, see nogps.intro.IntroOverlay.
   */
  private void startNoGpsIntro()
  {
    final RoutingController routing = RoutingController.get();
    if (!IntroSequence.isNeeded(Config.isNoGpsIntroShown(), routing.isPlanning() || routing.isNavigating()))
      return;
    playNoGpsIntro();
  }

  /**
   * Plays the intro whatever the flag says: the first start and the How NonGPS works page both end here. The map may
   * be gone, stopped or busy with the navigation by the end of the delay, and then nothing is played.
   */
  private void playNoGpsIntro()
  {
    final IntroOverlay overlay = findViewById(R.id.nogps_intro);
    if (overlay == null || overlay.isRunning() || isFinishing())
      return;
    // The first step is a dialog fragment, and committing it past onSaveInstanceState throws: the screen went off or
    // another activity came up within the delay. The intro waits for the next start, or the next tap of the page.
    if (getSupportFragmentManager().isStateSaved())
      return;
    final RoutingController routing = RoutingController.get();
    if (routing.isPlanning() || routing.isNavigating())
      return;
    if (!(getSupportFragmentManager().findFragmentById(R.id.map_buttons) instanceof MapButtonsController buttons)
        || buttons.getView() == null)
      return;
    buttons.setIntroMode(true);
    // As soon as the intro is shown, and only then, whoever asked for it: an app killed halfway through it does not
    // show it again, while an activity that went away before the modal appeared still shows it on the next start.
    Config.setNoGpsIntroShown();
    overlay.start(buttons::getIntroAnchor,
                  () -> IntroModalFragment.show(getSupportFragmentManager()), () -> buttons.setIntroMode(false));
  }

  private void finishNoGpsIntro()
  {
    final IntroOverlay overlay = findViewById(R.id.nogps_intro);
    if (overlay != null)
      overlay.finish();
  }

  /**
   * Process intents AFTER rendering is initialized.
   */
  private void processIntent()
  {
    if (!Map.isEngineCreated())
      throw new AssertionError("Must be called with initialized Drape");

    final Intent intent = getIntent();
    if (intent == null || mIntentConsumed)
      return;
    mIntentConsumed = true;

    if (intent.getBooleanExtra(EXTRA_START_TRACK_RECORDING, false))
    {
      if (!TrackRecorder.nativeIsTrackRecordingEnabled())
        startTrackRecording();
      return;
    }
    if (intent.getBooleanExtra(EXTRA_FINISH_TRACK_RECORDING, false))
    {
      if (TrackRecorder.nativeIsTrackRecordingEnabled() && !isTrackRecordingPPOpened())
        showTrackRecordingPP();
      return;
    }

    final long categoryId = intent.getLongExtra(EXTRA_CATEGORY_ID, -1);
    final long bookmarkId = intent.getLongExtra(EXTRA_BOOKMARK_ID, -1);
    final long trackId = intent.getLongExtra(EXTRA_TRACK_ID, -1);
    if (bookmarkId != -1)
    {
      Objects.requireNonNull(BookmarkManager.INSTANCE.getBookmarkInfo(bookmarkId));
      BookmarkManager.INSTANCE.showBookmarkOnMap(bookmarkId);
      return;
    }
    else if (trackId != -1)
    {
      Objects.requireNonNull(BookmarkManager.INSTANCE.getTrack(trackId));
      Framework.nativeShowTrackRect(trackId);
      return;
    }
    else if (categoryId != -1)
    {
      BookmarkManager.INSTANCE.showBookmarkCategoryOnMap(categoryId);
      return;
    }

    final String countryId = intent.getStringExtra(EXTRA_COUNTRY_ID);
    if (countryId != null)
    {
      Framework.nativeShowCountry(countryId, false);
      return;
    }

    final IntentProcessor[] mIntentProcessors = {
        new Factory.GoggleAssistanceIntentProcessor(),
        new Factory.UrlProcessor(),
        new Factory.KmzKmlProcessor(),
        new Factory.SharedTextProcessor(),
    };
    for (IntentProcessor ip : mIntentProcessors)
    {
      if (ip.process(intent, this))
        break;
    }
  }

  private void migrateOAuthCredentials()
  {
    if (OsmOAuth.containsOAuth1Credentials())
    {
      // Remove old OAuth v1 secrets
      OsmOAuth.clearOAuth1Credentials();
      if (!BuildConfig.MAP_EDITING)
        return;

      // Notify user to re-login
      dismissAlertDialog();
      final DialogInterface.OnClickListener navigateToLoginHandler =
          (dialog, which) -> startActivity(new Intent(MwmActivity.this, OsmLoginActivity.class));

      final int marginBase = getResources().getDimensionPixelSize(R.dimen.margin_base);
      final float textSize = getResources().getDimension(R.dimen.line_spacing_extra_1);
      final TextView text = new TextView(this);
      text.setText(getText(R.string.alert_reauth_message));
      text.setPadding(marginBase, marginBase, marginBase, marginBase);
      text.setTextSize(textSize);
      text.setMovementMethod(LinkMovementMethod.getInstance());

      mAlertDialog = new MaterialAlertDialogBuilder(this, R.style.MwmTheme_AlertDialog)
                         .setTitle(R.string.login_osm)
                         .setView(text)
                         .setPositiveButton(R.string.login, navigateToLoginHandler)
                         .setNegativeButton(R.string.cancel, null)
                         .setOnDismissListener(dialog -> mAlertDialog = null)
                         .show();
    }
  }

  private static void checkMeasurementSystem()
  {
    UnitLocale.initializeCurrentUnits();
  }

  public boolean closeSearchFragment()
  {
    Fragment f = getSupportFragmentManager().findFragmentById(R.id.search_container_fragment);
    if (f instanceof SearchFragmentController controller)
      return controller.onBackPressed();
    return false;
  }

  public void forceCloseSearchFragment()
  {
    if (mSearchPageViewModel == null)
      return;
    mSearchPageViewModel.setSearchEnabled(false, null);
  }

  private void showBookmarks()
  {
    BookmarkCategoriesActivity.start(this);
  }

  private void showHelp()
  {
    Intent intent = new Intent(this, HelpActivity.class);
    startActivity(intent);
  }

  private void showAboutNoGps()
  {
    startActivity(new Intent(this, AboutNoGpsActivity.class));
  }

  /// Closes with RESULT_OK when its button asks for the intro, see nogps.HowNoGpsFragment.
  private void showHowNoGps()
  {
    mHowNoGpsRequest.launch(new Intent(this, HowNoGpsActivity.class));
  }

  private void openProfile()
  {
    startActivity(new Intent(this, ProfileActivity.class));
  }

  private void buyBox()
  {
    Utils.openUrl(this, NoGpsLinks.SHOP_URL);
  }

  public void showSearch(String query)
  {
    showSearch(query, null, false);
  }

  // Entry point for deep links (om://search, geo://, Google Assistant). isSearchOnMap=true runs a
  // viewport-only search that drops result pins on the map without opening the sheet; otherwise the
  // sheet is opened via the ViewModel.
  public void showSearch(String query, @Nullable String locale, boolean isSearchOnMap)
  {
    if (isSearchOnMap)
    {
      runViewportOnlySearch(query, locale);
      return;
    }
    mSearchPageViewModel.setSearchEnabled(true, new SearchRequest(query, locale));
  }

  private void runViewportOnlySearch(@NonNull String query, @Nullable String locale)
  {
    // Clear prior search results and API points so only the new query owns the map markers.
    SearchEngine.INSTANCE.cancel();

    final String lang = locale != null ? locale : Language.getKeyboardLocale(this);
    final Location loc = MwmApplication.from(this).getLocationHelper().getSavedLocation();
    final boolean hasLocation = loc != null;
    final double lat = hasLocation ? loc.getLatitude() : 0;
    final double lon = hasLocation ? loc.getLongitude() : 0;

    SearchEngine.INSTANCE.setQuery(query);
    SearchEngine.INSTANCE.searchInteractive(query, false /* isCategory */, lang, System.nanoTime(),
                                            false /* isMapAndTable */, hasLocation, lat, lon);
  }

  public void showEditor()
  {
    // TODO(yunikkk) think about refactoring. It probably should be called in editor.
    Editor.nativeStartEdit();
    EditorActivity.start(this);
  }

  private void shareMyLocation()
  {
    final Location loc = MwmApplication.from(this).getLocationHelper().getSavedLocation();
    if (loc != null)
    {
      SharingUtils.shareLocation(this, loc);
      return;
    }

    dismissLocationErrorDialog();
    mLocationErrorDialog = new MaterialAlertDialogBuilder(MwmActivity.this, R.style.MwmTheme_AlertDialog)
                               .setMessage(R.string.unknown_current_position)
                               .setCancelable(true)
                               .setPositiveButton(R.string.ok, null)
                               .setOnDismissListener(dialog -> mLocationErrorDialog = null)
                               .show();
  }

  private void showDownloader(boolean openDownloaded)
  {
    final Bundle args = new Bundle();
    args.putBoolean(DownloaderActivity.EXTRA_OPEN_DOWNLOADED, openDownloaded);
    startActivity(new Intent(this, DownloaderActivity.class).putExtras(args));
  }

  @Override
  public void onDisplayChangedToCar(@NonNull Runnable onTaskFinishedCallback)
  {
    mRemoveDisplayListener = false;
    startActivity(new Intent(this, MapPlaceholderActivity.class));
    mMapController.setOnDestroyListener(onTaskFinishedCallback);
    finish();
  }

  @Override
  public void onConfigurationChanged(@NonNull Configuration newConfig)
  {
    super.onConfigurationChanged(newConfig);

    final int newType = newConfig.uiMode & Configuration.UI_MODE_TYPE_MASK;
    final int oldType = mLastUiMode & Configuration.UI_MODE_TYPE_MASK;

    mLastUiMode = newConfig.uiMode;

    final boolean carModeChanged =
        newType != oldType && (newType == Configuration.UI_MODE_TYPE_CAR || oldType == Configuration.UI_MODE_TYPE_CAR);

    if (carModeChanged)
      return;

    recreate();
  }

  /**
   * The activity created once the core is up does not inherit this instance's saved state, so the
   * mark has to travel in the intent, which outlives the flag reset in {@link SplashActivity}.
   * <p>
   * The mark is written even when it is {@code false}. Its mere presence tells the splash that the
   * state of this intent is known, so a file that has not been imported yet is not written off as
   * handled by {@link SplashActivity#markIntentConsumedIfRelaunchedFromHistory}.
   */
  @Override
  protected void prepareIntentForCoreRestart(@NonNull Intent intent, @Nullable Bundle savedInstanceState)
  {
    if (savedInstanceState != null)
      intent.putExtra(EXTRA_CONSUMED, savedInstanceState.getBoolean(EXTRA_CONSUMED, false));
  }

  /**
   * Tells whether the intent this activity starts with has already been processed. A configuration
   * change restores the mark from the instance's own state, while a core restart through
   * {@link SplashActivity} re-creates the activity from scratch and only the intent survives.
   * A relaunch from Recents re-delivers the original intent, so it counts as consumed.
   */
  @VisibleForTesting
  static boolean isIntentConsumed(@Nullable Bundle savedInstanceState, @Nullable Intent intent)
  {
    if (savedInstanceState != null)
      return savedInstanceState.getBoolean(EXTRA_CONSUMED, false);
    if (intent == null)
      return false;
    if (intent.hasExtra(EXTRA_CONSUMED))
      return intent.getBooleanExtra(EXTRA_CONSUMED, false);
    return (intent.getFlags() & Intent.FLAG_ACTIVITY_LAUNCHED_FROM_HISTORY) != 0;
  }

  @SuppressLint("InlinedApi")
  @CallSuper
  @Override
  protected void onSafeCreate(@Nullable Bundle savedInstanceState)
  {
    super.onSafeCreate(savedInstanceState);

    mIntentConsumed = isIntentConsumed(savedInstanceState, getIntent());

    setContentView(R.layout.activity_map);
    makeNavigationBarTransparentInLightMode();

    mRoutingPlanViewModel = new ViewModelProvider(this).get(RoutingPlanViewModel.class);
    mPlacePageViewModel = new ViewModelProvider(this).get(PlacePageViewModel.class);
    mSearchPageViewModel = new ViewModelProvider(this).get(SearchPageViewModel.class);
    mMapButtonsViewModel = new ViewModelProvider(this).get(MapButtonsViewModel.class);
    TrackRecordingService.isRecording().observe(this, recording -> {
      // Recording can also be started from the widget or stopped from the notification.
      final boolean uiShown = Boolean.TRUE.equals(mMapButtonsViewModel.getTrackRecorderState().getValue());
      if (Boolean.TRUE.equals(recording) && !uiShown)
        showTrackRecordingUi();
      else if (Boolean.FALSE.equals(recording) && uiShown)
        stopTrackRecording();
    });
    // We don't need to manually handle removing the observers it follows the activity lifecycle
    mMapButtonsViewModel.getBottomButtonsHeight().observe(this, this::onMapBottomButtonsHeightChange);
    mMapButtonsViewModel.getLayoutMode().observe(this, this::initNavigationButtons);
    // Bridge search-active state into RoutingPlanViewModel so the routing sheet hides under the search
    // bottom sheet. RoutingPlanFragment stays decoupled from SearchPageViewModel; the activity is the
    // single place that knows about both subsystems.
    mSearchPageViewModel.getSearchEnabled().observe(this, enabled -> {
      mRoutingPlanViewModel.setIsSearchActive(Boolean.TRUE.equals(enabled));
      // A disabled search page cannot own a pending pick. The map chooser takes ownership before closing
      // search and cancels the pick when it closes; this also handles search dismissal and activity recreation.
      if (!Boolean.TRUE.equals(enabled)
          && !Boolean.TRUE.equals(mRoutingPlanViewModel.getIsPointChooserActive().getValue()))
        RoutingController.get().cancelPoiPick();
    });

    // Note: You must call registerForActivityResult() before the fragment or activity is created.
    mLocationPermissionRequest = registerForActivityResult(new ActivityResultContracts.RequestMultiplePermissions(),
                                                           this::onLocationPermissionsResult);
    mLocationResolutionRequest = registerForActivityResult(new ActivityResultContracts.StartIntentSenderForResult(),
                                                           this::onLocationResolutionResult);
    mPostNotificationPermissionRequest = registerForActivityResult(new ActivityResultContracts.RequestPermission(),
                                                                   this::onPostNotificationPermissionResult);
    // The state of the box tells whether it is given.
    mBoxBluetoothPermissionRequest =
        registerForActivityResult(new ActivityResultContracts.RequestMultiplePermissions(), result -> {});
    mPowerSaveSettings =
        registerForActivityResult(new ActivityResultContracts.StartActivityForResult(), this::onPowerSaveResult);

    mShareLauncher = SharingUtils.RegisterLauncher(this);

    // The How NonGPS works page asks for the intro: the map is back by then and its panels are laid out.
    mHowNoGpsRequest = registerForActivityResult(new ActivityResultContracts.StartActivityForResult(), result -> {
      if (result.getResultCode() == RESULT_OK)
        getWindow().getDecorView().postDelayed(this::playNoGpsIntro, INTRO_DELAY_MS);
    });

    // The modal of the intro was closed: its balloons follow, see nogps.intro.IntroOverlay.
    getSupportFragmentManager().setFragmentResultListener(IntroModalFragment.RESULT_CLOSED, this, (key, result) -> {
      final IntroOverlay overlay = findViewById(R.id.nogps_intro);
      if (overlay != null)
        overlay.onModalClosed();
    });

    mDisplayManager = MwmApplication.from(this).getDisplayManager();
    if (mDisplayManager.isCarDisplayUsed())
    {
      mRemoveDisplayListener = false;
      startActivity(new Intent(this, MapPlaceholderActivity.class));
      finish();
      return;
    }
    mDisplayManager.addListener(DisplayType.Device, this);

    final Intent intent = getIntent();
    final boolean isLaunchByDeepLink = intent != null && !intent.hasCategory(Intent.CATEGORY_LAUNCHER);
    initViews(isLaunchByDeepLink);
    updateViewsInsets();

    if (getIntent().getBooleanExtra(EXTRA_UPDATE_THEME, false))
      ThemeSwitcher.INSTANCE.synchronizeApplicationTheme();

    ThemeSwitcher.INSTANCE.synchronizeMapStyle(this, mMapController.isRenderingActive());

    /*
     * onRenderingInitializationFinished() hook is not called when MwmActivity is recreated with the already
     * initialized Drape engine. This can happen when the activity is swiped away from the most recent app lists
     * during navigation and then restarted from the launcher. Call this hook explicitly here to run operations
     * that require initialized Drape, such as restoring navigation and processing incoming intents.
     * https://github.com/organicmaps/organicmaps/issues/6712
     */
    if (Map.isEngineCreated())
      onRenderingInitializationFinished();
    updateDrivingOptionCount();
  }

  @NonNull
  @Override
  protected SystemBarStyle getStatusBarStyle()
  {
    return SystemBarStyle.auto(Color.TRANSPARENT, Color.TRANSPARENT);
  }

  private void refreshLightStatusBar()
  {
    UiUtils.setLightStatusBar(this, !(ThemeUtils.isDarkTheme(this) || RoutingController.get().isPlanning()
                                      || ChoosePositionMode.get() != ChoosePositionMode.None));
  }

  private void updateViewsInsets()
  {
    // Global listener on the activity's semantic root, so insets are captured regardless
    // of which overlay views happen to be present at dispatch time.
    ViewCompat.setOnApplyWindowInsetsListener(findViewById(R.id.coordinator), (view, windowInsets) -> {
      final int trackRecorderOffset =
          TrackRecorder.nativeIsTrackRecordingEnabled() ? dimen(this, R.dimen.map_button_size) : 0;
      final Insets systemBars = windowInsets.getInsets(WindowInsetsCompat.Type.systemBars());
      // Drive nav-bar height from the AndroidX visibility signal — pre-R FLAG_FULLSCREEN
      // hides only the status bar, so inferring from app state misreports the nav bar.
      mNavBarHeight = windowInsets.isVisible(WindowInsetsCompat.Type.navigationBars()) ? systemBars.bottom : 0;
      // For the first loading, set compass top margin to status bar size
      // The top inset will be then be updated by the routing controller
      if (mCurrentWindowInsets == null)
        updateCompassOffset(trackRecorderOffset + systemBars.top, systemBars.right);
      refreshLightStatusBar();
      // The ruler is at the end edge.
      final boolean rtl = view.getLayoutDirection() == View.LAYOUT_DIRECTION_RTL;
      updateBottomWidgetsOffset(rtl ? systemBars.left : systemBars.right);
      mCurrentWindowInsets = windowInsets;
      return windowInsets;
    });

    // Position-chooser overlay paddings: the root takes the bottom inset, the toolbar takes
    // the side + top insets so it clears status bar and side cutouts.
    ViewCompat.setOnApplyWindowInsetsListener(mPointChooser, BaselinePaddingInsetsListener.onlyBottom());
    ViewCompat.setOnApplyWindowInsetsListener(mPointChooserToolbar, BaselinePaddingInsetsListener.excludeBottom());
  }

  private int getDownloadMapsCounter()
  {
    UpdateInfo info = MapManager.nativeGetUpdateInfo(null);
    return info == null ? 0 : info.filesCount;
  }

  private void initViews(boolean isLaunchByDeeplink)
  {
    mMapController = new MapController(findViewById(R.id.map), MwmApplication.from(this).getLocationHelper(), this,
                                       this::reportUnsupported, isLaunchByDeeplink);
    getLifecycle().addObserver(mMapController);

    initNavigationButtons();

    mNavigationController = new NavigationController(
        this, v -> onSettingsOptionSelected(), v -> openVoiceInstructionsSettings(), this::updateBottomWidgetsOffset);
    // TrafficManager.INSTANCE.attach(mNavigationController);
    initOnmapDownloader();
    initPositionChooser();
  }

  private void updateDrivingOptionCount()
  {
    mRoutingPlanViewModel.setDrivingOptionsCount(
        RoutingOptions.getActiveRoadTypes(RoutingController.get().getLastRouterType()).size());
  }

  private void initPositionChooser()
  {
    mPointChooser = findViewById(R.id.position_chooser);
    if (mPointChooser == null)
      return;

    mPointChooserToolbar = mPointChooser.findViewById(R.id.toolbar_point_chooser);
    mPointChooserTitle = mPointChooser.findViewById(R.id.title);
    mPointChooserHint = mPointChooser.findViewById(R.id.hint);
    UiUtils.showHomeUpButton(mPointChooserToolbar);
    mPointChooserToolbar.setNavigationOnClickListener(v -> closePositionChooser());
    mPointChooser.findViewById(R.id.done).setOnClickListener(v -> {
      switch (ChoosePositionMode.get())
      {
      case Api:
        final Intent apiResult = new Intent();
        final double[] center = Framework.nativeGetScreenRectCenter();
        apiResult.putExtra(Const.EXTRA_POINT_LAT, center[0]);
        apiResult.putExtra(Const.EXTRA_POINT_LON, center[1]);
        apiResult.putExtra(Const.EXTRA_ZOOM_LEVEL, Framework.nativeGetDrawScale());
        setResult(Activity.RESULT_OK, apiResult);
        finish();
        break;
      case Editor:
        if (Framework.nativeIsDownloadedMapAtScreenCenter())
        {
          // Snapshot the position now: by the time the user picks a category the viewport may
          // have drifted (location follow, layout changes) and the recheck inside the JNI
          // create call would land on a different — possibly unloaded — MWM.
          final double[] editorCenter = Framework.nativeGetScreenRectCenter();
          FeatureCategoryActivity.start(MwmActivity.this, editorCenter[0], editorCenter[1]);
        }
        else
        {
          dismissAlertDialog();
          mAlertDialog = new MaterialAlertDialogBuilder(this, R.style.MwmTheme_AlertDialog)
                             .setTitle(R.string.message_invalid_feature_position)
                             .setPositiveButton(R.string.ok, null)
                             .setOnDismissListener(dialog -> mAlertDialog = null)
                             .show();
        }
        break;
      case Routing:
        final double[] routePoint = Framework.nativeGetScreenRectCenter();
        // An empty address is fine: the route point then falls back to formatted coordinates.
        RoutingController.get().onPoiSelected(MapObject.createMapObject(
            MapObject.POI, Framework.nativeGetAddress(routePoint[0], routePoint[1]), "", routePoint[0], routePoint[1]));
        break;
      case None: throw new IllegalStateException("Unexpected position chooser mode");
      }
      closePositionChooser();
    });
    UiUtils.hide(mPointChooser);
  }

  /**
   *Hides/shows UI while keeping state
   * @param isUiHidden True to hide the UI
   **/
  public void hideOrShowUIWithoutClosingPlacePage(boolean isUiHidden)
  {
    // Used instead of closeBottomSheet to preserve state and hide instantly
    UiUtils.showIf(!isUiHidden, findViewById(R.id.place_page_container_fragment));
    mMapButtonsViewModel.setButtonsHidden(isUiHidden);
  }

  public void showPositionChooserForAPI(@Nullable String appName)
  {
    showPositionChooser(ChoosePositionMode.Api, false, false);
    if (!TextUtils.isEmpty(appName))
    {
      setTitle(appName);
      mPointChooserTitle.setText(appName);
    }
  }

  public void showPositionChooserForEditor(boolean isBusiness, boolean applyPosition)
  {
    showPositionChooser(ChoosePositionMode.Editor, isBusiness, applyPosition);
  }

  public void showPositionChooserForRoutePoint()
  {
    // The shortcut row stays clickable while the search sheet animates away, by which time the other row or
    // a result may already have consumed the pick, leaving nothing for the crosshair to commit into.
    if (!RoutingController.get().isWaitingPoiPick())
      return;

    showPositionChooser(ChoosePositionMode.Routing, false, false);
  }

  private void showPositionChooser(ChoosePositionMode mode, boolean isBusiness, boolean applyPosition)
  {
    if (isFullscreen())
      exitFullscreen();
    // Re-entering the same mode must keep the chooser open: closing Routing would cancel the pending pick.
    // Mark the chooser active before closing panels so the routing sheet stays hidden as search closes.
    if (ChoosePositionMode.get() != mode)
      closePositionChooser();
    mRoutingPlanViewModel.setIsPointChooserActive(true);
    closeFloatingPanels();
    updatePositionChooserText(mode);
    UiUtils.show(mPointChooser);
    mMapButtonsViewModel.setButtonsHidden(true);
    ChoosePositionMode.set(mode, isBusiness, applyPosition);
    refreshLightStatusBar();
  }

  private void updatePositionChooserText(ChoosePositionMode mode)
  {
    if (mode != ChoosePositionMode.Routing)
    {
      mPointChooserTitle.setText(R.string.editor_add_select_location);
      mPointChooserHint.setText(R.string.editor_focus_map_on_location);
      return;
    }

    final RoutingController controller = RoutingController.get();
    mPointChooserTitle.setText(
        RoutePointLabels.pickTitle(controller.getWaitingPoiPickType(), controller.isPoiPickReplaceStop()));
    mPointChooserHint.setText(R.string.choose_point_on_map_hint);
  }

  private void hidePositionChooser()
  {
    UiUtils.hide(mPointChooser);
    ChoosePositionMode mode = ChoosePositionMode.get();
    ChoosePositionMode.set(ChoosePositionMode.None, false, false);
    mMapButtonsViewModel.setButtonsHidden(false);
    mRoutingPlanViewModel.setIsPointChooserActive(false);
    Framework.nativeDeactivatePopup();
    refreshLightStatusBar();
    if (mode == ChoosePositionMode.Api)
      finish();
    // No-op once Done committed the point; cancels the pick on every other way out.
    else if (mode == ChoosePositionMode.Routing)
      RoutingController.get().cancelPoiPick();
  }

  private void initNavigationButtons()
  {
    initNavigationButtons(mMapButtonsViewModel.getLayoutMode().getValue());
  }

  private void initNavigationButtons(MapButtonsController.LayoutMode layoutMode)
  {
    // The panels of the balloons are replaced by those of the navigation: the intro is over.
    if (layoutMode != MapButtonsController.LayoutMode.regular)
      finishNoGpsIntro();
    // Recreate the navigation buttons with the correct layout when it changes
    if (mPreviousMapLayoutMode != layoutMode)
    {
      FragmentTransaction transaction =
          getSupportFragmentManager().beginTransaction().replace(R.id.map_buttons, new MapButtonsController());
      transaction.commit();
      mPreviousMapLayoutMode = layoutMode;
    }
  }

  @Override
  public void onSearchCanceled()
  {
    cancelNavigationSearch();
    forceCloseSearchFragment();
  }

  private void cancelNavigationSearch()
  {
    mMapButtonsViewModel.setSearchOption(null);
    // The navigation search wheel runs a viewport search without the sheet, so closing the sheet doesn't cancel it.
    SearchEngine.INSTANCE.cancelInteractiveSearch();
  }

  @Override
  public void onMapButtonClick(MapButtonsController.MapButtons button)
  {
    switch (button)
    {
    case zoomIn -> Map.zoomIn();
    case zoomOut -> Map.zoomOut();
    case myPosition ->
    {
      Logger.i(LOCATION_TAG, "The location button pressed");
      MwmApplication.from(this).getLocationHelper().onUserAsksForLocation();
      // Calls onMyPositionModeChanged(mode + 1).
      LocationState.nativeSwitchToNextMode();
    }
    case toggleMapLayer -> toggleMapLayerBottomSheet();
    case bookmarks -> showBookmarks();
    case search -> showSearch("");
    case menu ->
    {
      closeFloatingPanels();
      showBottomSheet(MAIN_MENU_ID);
    }
    case help -> showHelp();
    case trackRecordingStatus -> toggleTrackRecordingPP();
    case manualPosition -> toggleMarkByTap();
    case positionStatus -> placeMarkByGps();
    case reverseDirection -> NoGps.nativeReverseDirection();
    case switchMark -> NoGps.nativeSwitchMark();
    }
  }

  /**
   * The next tap on the map shows where the car is; the button pressed again takes it back. The car is followed
   * without GPS from the mark, GPS is taken again by itself when it is trusted.
   */
  private void toggleMarkByTap()
  {
    final boolean armed = !NoGps.getStatus().markByTap;
    NoGps.nativeSetMarkByTap(armed);
    if (armed)
      Toast.makeText(this, R.string.nogps_mark_by_tap, Toast.LENGTH_SHORT).show();
  }

  /** The status "Road lost" is tapped: GPS places the mark, or the next tap on the map does. */
  private void placeMarkByGps()
  {
    if (NoGps.nativePlaceMarkByGps())
      return;
    NoGps.nativeSetMarkByTap(true);
    Toast.makeText(this, R.string.nogps_gps_mark_failed, Toast.LENGTH_LONG).show();
  }

  private void onNoGpsEvent(@NonNull NoGps.Event event)
  {
    final int message = switch (event)
    {
      case FIRMWARE_UPDATE_AVAILABLE, FIRMWARE_UPDATE_DONE, FIRMWARE_UPDATE_FAILED -> onFirmwareEvent(event);
      // The bar on the map asks to calibrate the box until it is.
      case BOX_CALIBRATION_ADVISED -> 0;
      case THIS_PHONE_REMOVED -> onThisPhoneRemoved();
      // The bar next to the speed celebrates it.
      case SPEED_RANGE_CALIBRATED -> 0;
      // The card over the map tells the time of a run.
      case SPRINT_MEASURED -> 0;
      // LocationHelper has started a new file of the trip log.
      case TRIP_STARTED -> 0;
      case BOX_REFUSED -> onBoxRefused();
      case BOX_RESET -> onBoxReset();
      case BOX_RESET_FAILED -> R.string.nogps_box_reset_failed;
      case GPS_MARK_FAILED -> R.string.nogps_gps_mark_failed;
      case MARK_BY_ROUGH_GPS -> R.string.nogps_mark_by_rough_gps;
      case RESTORE_CAR_ROUGH -> R.string.nogps_restore_car_rough;
      case ASSEMBLY_DONE -> R.string.nogps_assembly_done;
      case ASSEMBLY_DONE_FAILED -> R.string.nogps_assembly_failed;
      // The buttons show the mode, they are updated every second.
      case MANUAL_MODE_CHANGED -> 0;
      case GPS_BACK -> R.string.nogps_gps_back_auto;
      case GPS_LOST -> R.string.nogps_gps_lost_auto;
      case GPS_SPOOFED -> R.string.nogps_gps_spoofed;
      case GPS_RESTORED -> R.string.nogps_gps_restored;
      case ROAD_LOST -> R.string.nogps_road_lost;
      case TURNS_REVERSED -> R.string.nogps_turns_reversed;
      // The part to look at: the box itself or the adapter in the car.
      case MOTION_SOURCE_STOPPED ->
        NoGps.getStatus().esp32Source ? R.string.nogps_box_stopped : R.string.nogps_obd_stopped;
      // The car is always on a road.
      case MARK_NO_ROAD -> R.string.nogps_mark_no_road;
      case NOT_CALIBRATED -> notCalibratedMessage(NoGps.getStatus());
    };
    if (message != 0)
      Toast.makeText(this, message, event == NoGps.Event.MARK_NO_ROAD ? Toast.LENGTH_SHORT : Toast.LENGTH_LONG).show();
  }

  /**
   * The firmware of the sensor box: asks the user to install the one of the application and tells how it ended.
   * @return 0, there is no message of a fixed text.
   */
  private int onFirmwareEvent(@NonNull NoGps.Event event)
  {
    final NoGps.Status status = NoGps.getStatus();
    // The dialog tells how it ended.
    final boolean inDialog = FirmwareUpdateDialog.isShown(getSupportFragmentManager());
    if (event == NoGps.Event.FIRMWARE_UPDATE_DONE && !inDialog)
    {
      Toast.makeText(this, getString(R.string.nogps_firmware_done, status.boxFirmware), Toast.LENGTH_LONG).show();
    }
    else if (event == NoGps.Event.FIRMWARE_UPDATE_FAILED && !inDialog)
    {
      final String reason = BoxTexts.firmwareError(this, status.firmwareUpdateError);
      Toast.makeText(this, getString(R.string.nogps_firmware_failed, reason), Toast.LENGTH_LONG).show();
    }
    else if (event == NoGps.Event.FIRMWARE_UPDATE_AVAILABLE)
    {
      offerFirmwareUpdate();
    }
    return 0;
  }

  /**
   * The box works with another firmware than the application is tested with. When the activity can't show the offer,
   * the core keeps it pending and onResumeFragments() asks again.
   */
  private void offerFirmwareUpdate()
  {
    final NoGps.Status status = NoGps.getStatus();
    if (!status.bundledFirmware.isEmpty() && !isFinishing() && !getSupportFragmentManager().isStateSaved())
    {
      NoGps.nativeFirmwareOfferShown();
      new MaterialAlertDialogBuilder(this, R.style.MwmTheme_AlertDialog)
          .setTitle(R.string.nogps_firmware_title)
          .setMessage(getString(R.string.nogps_firmware_offer, status.boxFirmware, status.bundledFirmware))
          .setPositiveButton(getString(R.string.nogps_firmware_install, status.bundledFirmware),
                             (dialog, which) -> {
                               NoGps.nativeStartFirmwareUpdate();
                               FirmwareUpdateDialog.show(getSupportFragmentManager());
                             })
          .setNegativeButton(R.string.later, null)
          .show();
    }
  }

  /**
   * The box doesn't take this phone any more: its car is forgotten as by the user.
   */
  private int onThisPhoneRemoved()
  {
    final String carId = NoGps.getStatus().carId;
    if (carId.isEmpty())
      return R.string.nogps_phone_removed;
    final LocationHelper helper = MwmApplication.from(this).getLocationHelper();
    helper.forgetCar(carId);
    // The box has erased its keys: the old system pairing would only block the next connection.
    if (helper.unpairBox(carId))
      return R.string.nogps_phone_removed;
    Toast.makeText(this, getString(R.string.nogps_phone_removed_unpair, carId), Toast.LENGTH_LONG).show();
    return 0;
  }

  /**
   * The box has erased everything on the request of the user and restarts as new: its car is forgotten and its old
   * system pairing removed, as when it removes this phone.
   */
  private int onBoxReset()
  {
    final String carId = NoGps.getStatus().carId;
    if (carId.isEmpty())
      return R.string.nogps_box_reset_done;
    final LocationHelper helper = MwmApplication.from(this).getLocationHelper();
    helper.forgetCar(carId);
    if (helper.unpairBox(carId))
      return R.string.nogps_box_reset_done;
    Toast.makeText(this, getString(R.string.nogps_box_reset_unpair, carId), Toast.LENGTH_LONG).show();
    return 0;
  }

  /**
   * The box has not proved that it is the box of the car. When it has lost the key of this phone or keeps another,
   * one tap forgets the car and adds it again; nothing changes without it, as a fake box could answer the same.
   */
  private int onBoxRefused()
  {
    final NoGps.Status status = NoGps.getStatus();
    if (!status.boxPairAgain || status.boxPairAgainId.isEmpty())
      return R.string.nogps_box_refused;
    if (!isFinishing() && !getSupportFragmentManager().isStateSaved())
    {
      final String carId = status.boxPairAgainId;
      new MaterialAlertDialogBuilder(this, R.style.MwmTheme_AlertDialog)
          .setTitle(R.string.nogps_box_pair_again_title)
          .setMessage(R.string.nogps_box_pair_again_text)
          .setPositiveButton(
              R.string.nogps_box_pair_again,
              (dialog, which) -> {
                final LocationHelper helper = MwmApplication.from(this).getLocationHelper();
                helper.forgetCar(carId);
                // The old system pairing would only block the new one.
                if (!helper.unpairBox(carId))
                  Toast.makeText(this, getString(R.string.nogps_box_pair_again_unpair, carId), Toast.LENGTH_LONG)
                      .show();
                showBoxSheet(BoxBottomSheet.Page.ADD_CAR);
              })
          .setNegativeButton(R.string.later, null)
          .show();
    }
    return 0;
  }

  private void showBoxSheet(@NonNull BoxBottomSheet.Page page)
  {
    BoxBottomSheet.show(getSupportFragmentManager(), page);
  }

  /**
   * The car is not followed while it drives: what is to be calibrated.
   */
  private static int notCalibratedMessage(@NonNull NoGps.Status status)
  {
    if (!status.esp32Source)
      return R.string.nogps_gyro_stopped;
    return status.getCalibration() == NoGps.CalibrationState.MOUNT_MOVED ? R.string.nogps_box_moved_stopped
                                                                         : R.string.nogps_box_uncalibrated_stopped;
  }

  private boolean closeBottomSheet(String id)
  {
    MenuBottomSheetFragment bottomSheet = (MenuBottomSheetFragment) getSupportFragmentManager().findFragmentByTag(id);
    if (bottomSheet == null || !bottomSheet.isAdded())
      return false;
    bottomSheet.dismiss();
    return true;
  }

  private void showBottomSheet(String id)
  {
    MenuBottomSheetFragment.newInstance(id).show(getSupportFragmentManager(), id);
  }

  private void toggleMapLayerBottomSheet()
  {
    if (!closeBottomSheet(LAYERS_MENU_ID))
      showBottomSheet(LAYERS_MENU_ID);
  }

  /**
   * @return False if the place page was already closed, true otherwise
   */
  public boolean closePlacePage()
  {
    if (mPlacePageViewModel.getMapObject().getValue() == null)
      return false;

    mPlacePageViewModel.setMapObject(null);
    return true;
  }

  /**
   * @return False if the navigation menu was already collapsed or hidden, true otherwise
   */
  public boolean collapseNavMenu()
  {
    if (mNavigationController.isNavMenuCollapsed() || mNavigationController.isNavMenuHidden())
      return false;
    mNavigationController.collapseNavMenu();
    return true;
  }

  /**
   * @return False if the position chooser was already closed, true otherwise
   */
  private boolean closePositionChooser()
  {
    if (UiUtils.isVisible(mPointChooser))
    {
      hidePositionChooser();
      return true;
    }
    return false;
  }

  private void closeFloatingToolbarsAndPanels()
  {
    closePositionChooser();
    closeFloatingPanels();
  }

  public void closeFloatingPanels()
  {
    closeBottomSheet(LAYERS_MENU_ID);
    closeBottomSheet(MAIN_MENU_ID);
    closeBottomSheet(MAP_TOOLS_MENU_ID);
    forceCloseSearchFragment();
    closePlacePage();
  }

  public void startLocationToPoint(final @Nullable MapObject endPoint)
  {
    // Without GPS and without a mark of the user there is nowhere to build the route from: the plan of the route
    // would open and wait, as if the application hung.
    final NoGps.Status noGps = NoGps.getStatus();
    if (noGps.manualMode && noGps.getSource() == NoGps.PositionSource.NONE)
    {
      Toast.makeText(this, R.string.nogps_no_position_for_route, Toast.LENGTH_LONG).show();
      return;
    }

    closeFloatingPanels();
    if (isFullscreen())
      exitFullscreen();

    if (LocationState.getMode() == LocationState.NOT_FOLLOW_NO_POSITION)
    {
      MwmApplication.from(this).getLocationHelper().onUserAsksForLocation();
      // Calls onMyPositionModeChanged(PENDING_POSITION).
      LocationState.nativeSwitchToNextMode();
    }

    MapObject startPoint = MwmApplication.from(this).getLocationHelper().getMyPosition();
    RoutingController.get().prepare(startPoint, endPoint);
  }

  private void initOnmapDownloader()
  {
    mOnmapDownloader = new OnmapDownloader(this, this.findViewById(R.id.onmap_downloader));
  }

  @Override
  protected void onSaveInstanceState(@NonNull Bundle outState)
  {
    RoutingController.get().onSaveState();

    Integer sheetState = mSearchPageViewModel.getSearchPageLastState().getValue();
    boolean isSearchActive = Boolean.TRUE.equals(mSearchPageViewModel.getSearchEnabled().getValue())
                          && sheetState != null && sheetState != BottomSheetBehavior.STATE_HIDDEN;
    final String query = isSearchActive ? SearchEngine.INSTANCE.getCachedSearchBarQuery() : null;
    final boolean isCategory = isSearchActive && mSearchPageViewModel.isCurrentToolbarCategorical();
    mSearchPageViewModel.persistSearchState(isSearchActive, query != null ? query : "",
                                            isSearchActive ? sheetState : BottomSheetBehavior.STATE_HIDDEN, isCategory);

    if (!isChangingConfigurations())
      RoutingController.get().saveRoute();
    else
      // We no longer need in a saved route if it's a configuration changing: theme switching,
      // orientation changing, etc. Otherwise, the saved route might be restored at undesirable moment.
      RoutingController.get().deleteSavedRoute();

    outState.putBoolean(POWER_SAVE_DISCLAIMER_SHOWN, mPowerSaveDisclaimerShown);
    outState.putBoolean(EXTRA_CONSUMED, mIntentConsumed);
    super.onSaveInstanceState(outState);
  }

  @Override
  protected void onRestoreInstanceState(@NonNull Bundle savedInstanceState)
  {
    super.onRestoreInstanceState(savedInstanceState);
    // The routing plan fragment is restored by the FragmentManager and re-applies its own saved sheet state,
    // so there is nothing routing-related to restore here.
    mPowerSaveDisclaimerShown = savedInstanceState.getBoolean(POWER_SAVE_DISCLAIMER_SHOWN, false);
  }

  private void rebuildLastRoute()
  {
    RoutingController.get().attach(this);
    RoutingController.get().rebuildLastRoute();
  }

  private void onIsolinesStateChanged(@NonNull IsolinesState type)
  {
    if (type == IsolinesState.NODATA)
    {
      Toast.makeText(this, R.string.isolines_location_error_dialog, Toast.LENGTH_SHORT).show();
    }

    if (type == IsolinesState.EXPIREDDATA)
    {
      mAlertDialog = new MaterialAlertDialogBuilder(this, R.style.MwmTheme_AlertDialog)
                         .setTitle(R.string.downloader_update_maps)
                         .setMessage(R.string.isolines_activation_error_dialog)
                         .setPositiveButton(
                             R.string.ok, (dialog, which) -> startActivity(new Intent(this, DownloaderActivity.class)))
                         .setNegativeButton(R.string.cancel, null)
                         .setOnDismissListener(dialog -> mAlertDialog = null)
                         .show();
    }
  }

  @Override
  protected void onNewIntent(Intent intent)
  {
    setIntent(intent);
    mIntentConsumed = false;
    super.onNewIntent(intent);
    if (mMapController.isRenderingActive())
      processIntent();
  }

  @CallSuper
  @Override
  protected void onResume()
  {
    super.onResume();
    ThemeSwitcher.INSTANCE.synchronizeApplicationTheme();
    ThemeSwitcher.INSTANCE.synchronizeMapStyle(this, mMapController.isRenderingActive());
    makeNavigationBarTransparentInLightMode();
    // The pick lives in RoutingController, which clears it without touching the chooser, and can do so while
    // this Activity is stopped and detached from it. Only the mode survives, so re-check it on the way in.
    ChoosePositionMode mode = ChoosePositionMode.get();
    if (mode == ChoosePositionMode.Routing && !RoutingController.get().isWaitingPoiPick())
    {
      hidePositionChooser();
      mode = ChoosePositionMode.None;
    }

    if (mode != ChoosePositionMode.None)
    {
      // Only the routing title is derived from state that outlives the view; Editor and Api use the layout default.
      if (mode == ChoosePositionMode.Routing)
        updatePositionChooserText(ChoosePositionMode.Routing);
      UiUtils.show(mPointChooser);
      mMapButtonsViewModel.setButtonsHidden(true);
      mRoutingPlanViewModel.setIsPointChooserActive(true);
    }
    else if (isFullscreen())
      setFullscreen(true);
    else
      exitFullscreen();
    if (mOnmapDownloader != null)
      mOnmapDownloader.onResume();

    mNavigationController.refresh();
    refreshLightStatusBar();

    MwmApplication.from(this).getSensorHelper().addListener(this);
  }

  @Override
  protected void onResumeFragments()
  {
    super.onResumeFragments();
    RoutingController.get().restore();
    if (NoGps.getStatus().firmwareOfferPending)
      offerFirmwareUpdate();
    // An update goes on while the app was away.
    FirmwareUpdateDialog.show(getSupportFragmentManager());
  }

  @Override
  protected void onPause()
  {
    if (mOnmapDownloader != null)
      mOnmapDownloader.onPause();
    MwmApplication.from(this).getSensorHelper().removeListener(this);
    dismissLocationErrorDialog();
    dismissAlertDialog();
    super.onPause();
  }

  @Override
  protected void onStart()
  {
    RoutingController.get().attach(this);
    super.onStart();

    Framework.nativePlacePageActivationListener(this);
    BookmarkManager.INSTANCE.addLoadingListener(this);
    MwmApplication.from(getApplicationContext()).getIsolinesManager().attach(this::onIsolinesStateChanged);
    updateDrivingOptionCount();
    RoutingController.get().applyPendingRoutingOptions();
    LocationState.nativeSetListener(this);
    MwmApplication.from(this).getLocationHelper().addListener(this);
    MwmApplication.from(this).getLocationHelper().addNoGpsListener(mNoGpsListener);
    MwmApplication.from(this).getLocationHelper().addPeerRouteListener(mPeerRouteListener);
    Utils.keepScreenOn(Config.isKeepScreenOnEnabled() || RoutingController.get().isNavigating(), getWindow());
  }

  @Override
  protected void onStop()
  {
    super.onStop();

    Framework.nativeRemovePlacePageActivationListener(this);
    BookmarkManager.INSTANCE.removeLoadingListener(this);
    MwmApplication.from(this).getLocationHelper().removeListener(this);
    MwmApplication.from(this).getLocationHelper().removeNoGpsListener(mNoGpsListener);
    MwmApplication.from(this).getLocationHelper().removePeerRouteListener(mPeerRouteListener);
    if (mDisplayManager.isDeviceDisplayUsed() && !RoutingController.get().isNavigating())
      LocationState.nativeRemoveListener();
    // Attached unconditionally in onStart()
    RoutingController.get().detach();
    MwmApplication.from(getApplicationContext()).getIsolinesManager().detach();
    Utils.keepScreenOn(false, getWindow());

    final String backUrl = Framework.nativeGetParsedBackUrl();
    if (!TextUtils.isEmpty(backUrl))
      Utils.openUri(this, Uri.parse(backUrl), null);
  }

  @CallSuper
  @Override
  protected void onSafeDestroy()
  {
    super.onSafeDestroy();
    mLocationPermissionRequest.unregister();
    mLocationPermissionRequest = null;
    mLocationResolutionRequest.unregister();
    mLocationResolutionRequest = null;
    mPostNotificationPermissionRequest.unregister();
    mPostNotificationPermissionRequest = null;
    mPowerSaveSettings.unregister();
    mPowerSaveSettings = null;
    if (mRemoveDisplayListener && !isChangingConfigurations())
      mDisplayManager.removeListener(DisplayType.Device);
  }

  @Override
  public void onBackPressed()
  {
    if (!handleBackPress())
    {
      try
      {
        super.onBackPressed();
      }
      catch (IllegalStateException e)
      {
        // Sometimes this can be called after onSaveState() for unknown reason.
      }
    }
  }

  /** @return true if the back press was consumed by closing an open panel, menu, or route. */
  @Override
  public boolean handleBackPress()
  {
    final RoutingController routingController = RoutingController.get();
    return (closeBottomSheet(MAIN_MENU_ID) || closeBottomSheet(MAP_TOOLS_MENU_ID) || closeBottomSheet(LAYERS_MENU_ID)
            || collapseNavMenu() || closePlacePage() || closePositionChooser() || closeSearchFragment()
            || routingController.resetToPlanningStateIfNavigating() || routingController.cancel());
  }

  @Override
  public void onPlacePageActivated(@NonNull PlacePageData data)
  {
    // This will open the place page
    mPlacePageViewModel.setMapObject((MapObject) data);
  }

  @Override
  public void onPlacePageDeactivated()
  {
    if (mPlacePageViewModel.getMapObject().getValue() == null
        || mPlacePageViewModel.getMapObject().getValue().isTrackRecording())
      return;
    closePlacePage();
  }

  @Override
  public void onSwitchFullScreenMode()
  {
    if (mSearchPageViewModel.getSearchEnabled().getValue() == Boolean.TRUE)
      return;

    if (isFullscreen())
      exitFullscreen();
    else
      setFullscreen(true);

    if (isFullscreen())
    {
      closePlacePage();
      // Show the toast every time so that users don't forget and don't get trapped in the FS mode.
      // TODO(pastk): there are better solutions, see https://github.com/organicmaps/organicmaps/issues/9344
      Toast.makeText(this, R.string.long_tap_toast, Toast.LENGTH_LONG).show();
    }
  }

  public void setFullscreen(boolean isFullscreen)
  {
    final RoutingController rc = RoutingController.get();
    if (rc.isNavigating() || rc.isBuilding() || rc.isPlanning())
      return;

    mMapButtonsViewModel.setFullscreen(isFullscreen);
    mMapButtonsViewModel.setButtonsHidden(isFullscreen);
    UiUtils.setFullscreen(this, isFullscreen);
  }

  private void exitFullscreen()
  {
    mMapButtonsViewModel.setFullscreen(false);
    mMapButtonsViewModel.setButtonsHidden(false);
    UiUtils.setFullscreen(this, false);
  }

  private boolean isFullscreen()
  {
    return Boolean.TRUE.equals(mMapButtonsViewModel.getFullscreen().getValue());
  }

  // Light navigation-bar icons can only be requested from API 26 (O). Below that, a transparent bar
  // would leave the default light icons invisible over a light map, so keep the system default there
  // (EdgeToEdge's scrim). From API 26 the bar is transparent and its icons follow the theme.
  private void makeNavigationBarTransparentInLightMode()
  {
    if (Build.VERSION.SDK_INT < Build.VERSION_CODES.O)
      return;
    final boolean isLightMode = !app.organicmaps.sdk.util.Utils.isDarkMode(this);
    final Window window = getWindow();
    // Android 15 draws the app edge to edge with a transparent bar and ignores the color.
    if (Build.VERSION.SDK_INT < Build.VERSION_CODES.VANILLA_ICE_CREAM)
      window.setNavigationBarColor(Color.TRANSPARENT);
    new WindowInsetsControllerCompat(window, window.getDecorView()).setAppearanceLightNavigationBars(isLightMode);
    if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q)
      window.setNavigationBarContrastEnforced(false);
  }

  @Override
  public boolean dispatchGenericMotionEvent(MotionEvent event)
  {
    if (event.getActionMasked() == MotionEvent.ACTION_SCROLL)
    {
      int exponent = event.getAxisValue(MotionEvent.AXIS_VSCROLL) < 0 ? -1 : 1;
      Map.onScale(Math.pow(1.7f, exponent), event.getX(), event.getY(), true);
      return true;
    }
    return super.onGenericMotionEvent(event);
  }

  public void customOnNavigateUp()
  {
    // The map screen has no docked side panel to pop, so up-navigation is a no-op here.
  }

  void updateCompassOffset(int offsetY)
  {
    updateCompassOffset(offsetY, -1);
  }

  void updateCompassOffset(int offsetY, int offsetX)
  {
    mMapController.updateCompassOffset(offsetX, offsetY);

    final double north = MwmApplication.from(this).getSensorHelper().getSavedNorth();
    if (!Double.isNaN(north))
      Map.onCompassUpdated(north, true);
  }

  public void onMapBottomButtonsHeightChange(float height)
  {
    updateBottomWidgetsOffset();
  }

  public void updateBottomWidgetsOffset()
  {
    updateBottomWidgetsOffset(-1);
  }

  public void updateBottomWidgetsOffset(int offsetX)
  {
    int offsetY = mNavBarHeight;
    final Float bottomButtonHeight = mMapButtonsViewModel.getBottomButtonsHeight().getValue();
    if (bottomButtonHeight != null)
      offsetY = Math.max(offsetY, bottomButtonHeight.intValue() + mNavBarHeight);
    final View navBottomSheetLineFrame = findViewById(R.id.line_frame);
    final View navBottomSheetNavBar = findViewById(R.id.nav_bottom_sheet_nav_bar);
    if (navBottomSheetLineFrame != null)
      offsetY = Math.max(offsetY, navBottomSheetLineFrame.getHeight() + navBottomSheetNavBar.getHeight());
    if (mDisplayManager.isDeviceDisplayUsed())
    {
      mMapController.updateBottomWidgetsOffset(offsetX, offsetY);
      mMapController.updateMyPositionRoutingOffset(
          NoGpsMarkBand.routingOffsetPx(offsetY, getResources().getDimensionPixelSize(R.dimen.nogps_mark_clearance)));
    }
  }

  @Override
  public void updateMenu()
  {
    final RoutingController controller = RoutingController.get();

    if (controller.isNavigating())
    {
      mNavigationController.show(true);
      mMapButtonsViewModel.setBottomButtonsHidden(true);
      return;
    }

    if (controller.isPlanning())
    {
      mMapButtonsViewModel.setBottomButtonsHidden(true);
      if (getSupportFragmentManager().findFragmentByTag(RoutingPlanFragment.TAG) == null)
      {
        setRoutingBottomSheetActive(true);
        return;
      }
      mRoutingPlanViewModel.triggerMenuUpdate();
    }
    else
    {
      mMapButtonsViewModel.setBottomButtonsHidden(false);
    }
  }

  public void setRoutingBottomSheetActive(boolean active)
  {
    final FragmentManager fm = getSupportFragmentManager();
    if (active)
    {
      if (fm.findFragmentByTag(RoutingPlanFragment.TAG) == null)
      {
        fm.beginTransaction()
            .replace(R.id.routing_container, new RoutingPlanFragment(), RoutingPlanFragment.TAG)
            .commitNowAllowingStateLoss();
        updateMenu();
      }
    }
    else
    {
      Fragment fragment = fm.findFragmentByTag(RoutingPlanFragment.TAG);
      if (fragment != null)
      {
        fm.beginTransaction().remove(fragment).commitNowAllowingStateLoss();
      }
    }
  }

  @Override
  public void showRoutePlan(boolean show, @Nullable Runnable completionListener)
  {
    if (show)
    {
      setRoutingBottomSheetActive(true);
      if (completionListener != null)
        completionListener.run();
    }
    else
    {
      setRoutingBottomSheetActive(false);
      mRoutingPlanViewModel.setShowRoutingBottomSheet(false);
      if (completionListener != null)
        completionListener.run();
    }
  }

  @Override
  public void showNavigation(boolean show)
  {
    // TODO:
    // mPlacePage.refreshViews();
    mNavigationController.show(show);
    if (mOnmapDownloader != null)
      mOnmapDownloader.updateState(false);
  }

  @Override
  public void updateBuildProgress(int progress, Router router)
  {
    mRoutingPlanViewModel.setBuildProgress(progress, router.ordinal());
  }

  @Override
  public void onStartRouteBuilding()
  {
    Fragment fragment = getSupportFragmentManager().findFragmentByTag(RoutingPlanFragment.TAG);
    if (fragment instanceof RoutingPlanFragment plan)
      plan.onBuildStarted();
  }

  @Override
  public void onNavigationCancelled()
  {
    closeFloatingToolbarsAndPanels();
    ThemeSwitcher.INSTANCE.synchronizeApplicationTheme();
    ThemeSwitcher.INSTANCE.synchronizeMapStyle(this, mMapController.isRenderingActive());
    NavigationService.stopService(this);
    cancelNavigationSearch();
    mMapButtonsViewModel.setLayoutMode(MapButtonsController.LayoutMode.regular);
    refreshLightStatusBar();
    Utils.keepScreenOn(Config.isKeepScreenOnEnabled(), getWindow());
  }

  private void restoreRoutingUI(@NonNull MapButtonsController.LayoutMode layoutMode)
  {
    if (layoutMode == MapButtonsController.LayoutMode.navigation)
    {
      ThemeSwitcher.INSTANCE.synchronizeApplicationTheme();
      ThemeSwitcher.INSTANCE.synchronizeMapStyle(this, mMapController.isRenderingActive());
      Utils.keepScreenOn(true, getWindow());
    }
    mMapButtonsViewModel.setLayoutMode(layoutMode);
    refreshLightStatusBar();
  }

  @Override
  public void onNavigationStarted()
  {
    closeFloatingToolbarsAndPanels();
    ThemeSwitcher.INSTANCE.synchronizeApplicationTheme();
    ThemeSwitcher.INSTANCE.synchronizeMapStyle(this, mMapController.isRenderingActive());
    mMapButtonsViewModel.setLayoutMode(MapButtonsController.LayoutMode.navigation);
    refreshLightStatusBar();

    // Don't start the background navigation service without fine location.
    if (!LocationUtils.checkFineLocationPermission(this))
    {
      Logger.w(LOCATION_TAG, "Permission ACCESS_FINE_LOCATION is not granted, skipping NavigationService");
      return;
    }

    requestPostNotificationsPermission();
    NavigationService.startForegroundService(this);
    Utils.keepScreenOn(true, getWindow());
  }

  @Override
  public void onPlanningCancelled()
  {
    closeFloatingToolbarsAndPanels();
    mMapButtonsViewModel.setLayoutMode(MapButtonsController.LayoutMode.regular);
    refreshLightStatusBar();
  }

  @Override
  public void onPlanningStarted()
  {
    closeFloatingToolbarsAndPanels();
    mMapButtonsViewModel.setLayoutMode(MapButtonsController.LayoutMode.planning);
    refreshLightStatusBar();
  }

  @Override
  public void onResetToPlanningState()
  {
    closeFloatingToolbarsAndPanels();
    ThemeSwitcher.INSTANCE.synchronizeApplicationTheme();
    ThemeSwitcher.INSTANCE.synchronizeMapStyle(this, mMapController.isRenderingActive());
    NavigationService.stopService(this);
    // Route edits while planning land here too. The routing state is already PREPARE, hence the layout check.
    if (mMapButtonsViewModel.getLayoutMode().getValue() == MapButtonsController.LayoutMode.navigation)
      cancelNavigationSearch();
    else
      mMapButtonsViewModel.setSearchOption(null);
    mMapButtonsViewModel.setLayoutMode(MapButtonsController.LayoutMode.planning);
    refreshLightStatusBar();
  }

  @Override
  public void onAddedStop()
  {
    forceCloseSearchFragment();
    closePlacePage();
  }

  @Override
  public void onRemovedStop()
  {
    forceCloseSearchFragment();
    closePlacePage();
  }

  @Override
  public void onStopPointLimitReached()
  {
    Toast.makeText(this, R.string.routing_max_stops_reached, Toast.LENGTH_LONG).show();
  }

  @Override
  public void onPoiPickCompleted()
  {
    forceCloseSearchFragment();
    closePlacePage();
  }

  @Override
  public void onBuiltRoute()
  {}

  @Override
  public void onCommonBuildError(int lastResultCode, @NonNull String[] lastMissingMaps)
  {
    RoutingErrorDialogFragment fragment = RoutingErrorDialogFragment.create(
        getSupportFragmentManager().getFragmentFactory(), getApplicationContext(), lastResultCode, lastMissingMaps);
    fragment.show(getSupportFragmentManager(), RoutingErrorDialogFragment.class.getSimpleName());
  }

  @Override
  public void onDrivingOptionsBuildError()
  {
    mRoutingPlanViewModel.triggerDrivingOptionsError();
  }
  @Override
  public void onDrivingOptionsWarning()
  {
    // The route built, but the engine flagged roads the user may want to avoid (tolls, ferries, etc.).
    Logger.i(TAG, "Driving options warning: the built route uses roads that could be avoided");
  }

  public boolean showRoutingDisclaimer()
  {
    if (Config.isRoutingDisclaimerAccepted())
      return true;

    final StringBuilder builder = new StringBuilder();
    for (int resId :
         new int[] {R.string.dialog_routing_disclaimer_priority, R.string.dialog_routing_disclaimer_precision,
                    R.string.dialog_routing_disclaimer_recommendations, R.string.dialog_routing_disclaimer_borders,
                    R.string.dialog_routing_disclaimer_beware})
      builder.append(getString(resId)).append("\n\n");

    dismissAlertDialog();
    mAlertDialog = new MaterialAlertDialogBuilder(this, R.style.MwmTheme_AlertDialog)
                       .setTitle(R.string.dialog_routing_disclaimer_title)
                       .setMessage(builder.toString())
                       .setCancelable(false)
                       .setNegativeButton(R.string.decline, null)
                       .setPositiveButton(R.string.accept,
                                          (dlg, which) -> {
                                            Config.acceptRoutingDisclaimer();
                                            closeFloatingPanels();
                                            setFullscreen(false);
                                            RoutingController.get().start();
                                          })
                       .setOnDismissListener(dialog -> mAlertDialog = null)
                       .show();

    return false;
  }

  @Override
  public boolean showStartPointNotice()
  {
    final RoutingController controller = RoutingController.get();

    // S - start, F - finish, L - my position
    // -S-F-L -> Start
    // -S-F+L -> Finish
    // -S+F-L -> Start
    // -S+F+L -> Start + Use
    // +S-F-L -> Finish
    // +S-F+L -> Finish
    // +S+F-L -> Hide
    // +S+F+L -> Hide
    final MapObject myPosition = MwmApplication.from(this).getLocationHelper().getMyPosition();
    if (myPosition != null && controller.getEndPoint() == null)
      return false;
    if (controller.getStartPoint() == null)
      return false;
    if (controller.getEndPoint() == null)
      return false;

    final MapObject startPoint = Objects.requireNonNull(controller.getStartPoint());
    if (startPoint.isMyPosition())
      return true;

    final MapObject endPoint = Objects.requireNonNull(controller.getEndPoint());
    final MaterialAlertDialogBuilder builder = new MaterialAlertDialogBuilder(this, R.style.MwmTheme_AlertDialog)
        .setTitle(R.string.p2p_only_from_current)
        .setMessage(R.string.p2p_reroute_from_current)
        .setCancelable(false)
        .setNegativeButton(R.string.cancel, null)
        .setPositiveButton(R.string.ok, endPoint.isMyPosition() ?
            (dialog, which) -> controller.swapPoints() :
            (dialog, which) -> {
              // The current location may change while this dialog is still shown on the screen.
              controller.setStartPoint(myPosition);
            }
        )
        .setOnDismissListener(dialog -> mAlertDialog = null);
    dismissAlertDialog();
    mAlertDialog = builder.show();
    return false;
  }

  @Override
  public void onMyPositionModeChanged(int newMode)
  {
    Logger.d(LOCATION_TAG, "newMode = " + LocationState.nameOf(newMode));
    mMapButtonsViewModel.setMyPositionMode(newMode);
    RoutingController controller = RoutingController.get();
    if (controller.isPlanning() || controller.isBuilding() || controller.isErrorEncountered())
      mRoutingPlanViewModel.triggerMenuUpdate();

    final LocationHelper locationHelper = MwmApplication.from(this).getLocationHelper();

    // Check if location was disabled by the user.
    if (LocationState.getMode() == LocationState.NOT_FOLLOW_NO_POSITION)
    {
      Logger.i(LOCATION_TAG, "Location updates are stopped by the user manually.");
      if (locationHelper.isActive())
        locationHelper.stop();
      return;
    }

    // Check for any location permissions.
    if (!LocationUtils.checkLocationPermission(this))
    {
      Logger.w(LOCATION_TAG, "Permissions ACCESS_COARSE_LOCATION and ACCESS_FINE_LOCATION are not granted");
      // Calls onMyPositionModeChanged(NOT_FOLLOW_NO_POSITION).
      LocationState.nativeOnLocationError(LocationState.ERROR_DENIED);

      Logger.i(LOCATION_TAG, "Requesting ACCESS_FINE_LOCATION + ACCESS_FINE_LOCATION permissions");
      dismissLocationErrorDialog();
      mLocationPermissionRequest.launch(new String[] {ACCESS_COARSE_LOCATION, ACCESS_FINE_LOCATION});
      return;
    }

    locationHelper.restartWithNewMode();

    if ((newMode == FOLLOW || newMode == FOLLOW_AND_ROTATE) && !LocationUtils.checkFineLocationPermission(this))
    {
      // Try to optimistically request FINE permission for FOLLOW and FOLLOW_AND_ROTATE modes.
      Logger.i(LOCATION_TAG, "Requesting ACCESS_FINE_LOCATION permission for " + LocationState.nameOf(newMode));
      dismissLocationErrorDialog();
      mLocationPermissionRequest.launch(new String[] {ACCESS_COARSE_LOCATION, ACCESS_FINE_LOCATION});
      return;
    }
    requestBoxBluetoothPermission();
  }

  /**
   * The navigation without GPS looks for the sensor box over Bluetooth LE out of the box, without the sensors
   * screen opened. Asked after the location is settled: only one request is shown at a time, and its dialogs
   * are dismissed when another one comes.
   */
  private void requestBoxBluetoothPermission()
  {
    if (Build.VERSION.SDK_INT < Build.VERSION_CODES.S || sBoxBluetoothPermissionAsked
        || !LocationUtils.checkFineLocationPermission(this))
      return;
    final NoGps.Status status = NoGps.getStatus();
    if (!status.inertialEnabled || !status.esp32Source)
      return;
    sBoxBluetoothPermissionAsked = true;
    if (ActivityCompat.checkSelfPermission(this, BLUETOOTH_SCAN) == PERMISSION_GRANTED
        && ActivityCompat.checkSelfPermission(this, BLUETOOTH_CONNECT) == PERMISSION_GRANTED)
      return;
    Logger.i(TAG, "Requesting BLUETOOTH_SCAN + BLUETOOTH_CONNECT permissions for the sensor box");
    mBoxBluetoothPermissionRequest.launch(new String[] {BLUETOOTH_SCAN, BLUETOOTH_CONNECT});
  }

  /**
   * Dismiss the active modal dialog from the screen, if any.
   */
  private void dismissAlertDialog()
  {
    if (mAlertDialog != null && mAlertDialog.isShowing())
      mAlertDialog.dismiss();
    mAlertDialog = null;
  }

  /**
   * Dismiss location error dialog from the screen, if any.
   */
  private void dismissLocationErrorDialog()
  {
    if (mLocationErrorDialog != null && mLocationErrorDialog.isShowing())
      mLocationErrorDialog.dismiss();
    mLocationErrorDialog = null;
  }

  /**
   * Called when location is updated.
   * @param location new location
   */
  @Override
  @UiThread
  public void onLocationUpdated(@NonNull Location location)
  {
    dismissLocationErrorDialog();

    final RoutingController routing = RoutingController.get();
    if (!routing.isNavigating())
      return;

    mNavigationController.update(Framework.nativeGetRouteFollowingInfo());
  }

  @Override
  @UiThread
  public void onLocationUpdateTimeout()
  {
    requestBatterySaverPermission();
  }

  /**
   * Called when compass data is updated.
   * @param north offset from the north
   */
  @Override
  @UiThread
  public void onCompassUpdated(double north)
  {
    Map.onCompassUpdated(north, false);
  }

  @Override
  @UiThread
  public void onCompassCalibrationRecommended()
  {
    Toast.makeText(this, getString(R.string.compass_calibration_recommended), Toast.LENGTH_LONG).show();
  }

  @Override
  @UiThread
  public void onCompassCalibrationRequired()
  {
    Toast.makeText(this, getString(R.string.compass_calibration_required), Toast.LENGTH_LONG).show();
  }

  /**
   * Request POST_NOTIFICATIONS permission.
   */
  public void requestPostNotificationsPermission()
  {
    if (Build.VERSION.SDK_INT < Build.VERSION_CODES.TIRAMISU
        || ActivityCompat.checkSelfPermission(this, POST_NOTIFICATIONS) == PERMISSION_GRANTED)
    {
      Logger.i(TAG, "Permissions POST_NOTIFICATIONS is granted");
      return;
    }

    Logger.i(TAG, "Requesting POST_NOTIFICATIONS permission");
    mPostNotificationPermissionRequest.launch(POST_NOTIFICATIONS);
  }

  /**
   * Called on the result of the system location dialog.
   * @param permissions permissions granted or refused.
   */
  @UiThread
  private void onLocationPermissionsResult(java.util.Map<String, Boolean> permissions)
  {
    // Print permissions that have been granted or refused.
    for (java.util.Map.Entry<String, Boolean> entry : permissions.entrySet())
    {
      final String permission = entry.getKey().substring(entry.getKey().lastIndexOf('.') + 1);
      if (entry.getValue())
        Logger.i(LOCATION_TAG, "Permission " + permission + " has been granted");
      else
        Logger.w(LOCATION_TAG, "Permission " + permission + " has been refused");
    }

    boolean requestedForRecording = mLocationPermissionRequestedForRecording;
    mLocationPermissionRequestedForRecording = false;
    if (LocationUtils.checkLocationPermission(this))
    {
      final boolean hasFineLocationPermission = LocationUtils.checkFineLocationPermission(this);

      if (LocationState.getMode() == LocationState.NOT_FOLLOW_NO_POSITION)
        LocationState.nativeSwitchToNextMode();

      if (requestedForRecording && hasFineLocationPermission)
        startTrackRecording();

      if (hasFineLocationPermission)
      {
        Logger.i(LOCATION_TAG, "ACCESS_FINE_LOCATION permission granted");
      }
      else
      {
        Logger.w(LOCATION_TAG, "Only ACCESS_COARSE_LOCATION permission granted");
        if (mLocationErrorDialog != null && mLocationErrorDialog.isShowing())
        {
          Logger.w(LOCATION_TAG, "Don't show 'Precise Location denied' dialog because another dialog is in progress");
          return;
        }
        if (!mPreciseLocationDialogShown)
        {
          mPreciseLocationDialogShown = true;
          final MaterialAlertDialogBuilder builder =
              new MaterialAlertDialogBuilder(this, R.style.MwmTheme_AlertDialog)
                  .setTitle("⚠ " + getString(R.string.limited_accuracy))
                  .setMessage(R.string.precise_location_is_disabled_long_text)
                  .setNegativeButton(R.string.close, (dialog, which) -> dialog.dismiss())
                  .setCancelable(true)
                  .setOnDismissListener(dialog -> mLocationErrorDialog = null);
          final Intent intent = Utils.makeSystemLocationSettingIntent(this);
          if (intent != null)
          {
            intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
            intent.addFlags(Intent.FLAG_ACTIVITY_NO_HISTORY);
            intent.addFlags(Intent.FLAG_ACTIVITY_EXCLUDE_FROM_RECENTS);
            builder.setPositiveButton(R.string.location_settings, (dialog, which) -> startActivity(intent));
          }
          mLocationErrorDialog = builder.show();
        }
        else
        {
          Toast.makeText(this, R.string.precise_location_is_disabled_long_text, Toast.LENGTH_LONG).show();
        }
      }
      return;
    }

    Logger.w(LOCATION_TAG, "Permissions ACCESS_COARSE_LOCATION and ACCESS_FINE_LOCATION have been refused");
    // Calls onMyPositionModeChanged(NOT_FOLLOW_NO_POSITION).
    LocationState.nativeOnLocationError(LocationState.ERROR_DENIED);

    if (mLocationErrorDialog != null && mLocationErrorDialog.isShowing())
    {
      Logger.w(LOCATION_TAG, "Don't show 'location denied' error dialog because another dialog is in progress");
      return;
    }

    mLocationErrorDialog = new MaterialAlertDialogBuilder(this, R.style.MwmTheme_AlertDialog)
                               .setTitle(R.string.enable_location_services)
                               .setMessage(R.string.location_is_disabled_long_text)
                               .setOnDismissListener(dialog -> mLocationErrorDialog = null)
                               .setNegativeButton(R.string.close, null)
                               .show();
  }

  /**
   * Called on the result of the POST_NOTIFICATIONS request.
   * @param granted true if permission has been granted.
   */
  @UiThread
  private void onPostNotificationPermissionResult(boolean granted)
  {
    if (granted)
      Logger.i(TAG, "Permission POST_NOTIFICATIONS has been granted");
    else
      Logger.w(TAG, "Permission POST_NOTIFICATIONS has been refused");
  }

  @UiThread
  private void onPowerSaveResult(@NonNull ActivityResult result)
  {
    if (!PowerManagment.isSystemPowerSaveMode(this))
      Logger.i(POWER_MANAGEMENT_TAG, "Power Save mode has been disabled on the device");
    else
      Logger.w(POWER_MANAGEMENT_TAG, "Power Save mode wasn't disabled on the device");
  }

  /**
   * Called by GoogleFusedLocationProvider to request to GPS and/or Wi-Fi.
   * @param pendingIntent an intent to launch.
   */
  @Override
  @UiThread
  public void onLocationResolutionRequired(@NonNull PendingIntent pendingIntent)
  {
    Logger.d(LOCATION_TAG);

    // Cancel our dialog in favor of system dialog.
    dismissLocationErrorDialog();

    // Launch system permission resolution dialog.
    Logger.i(LOCATION_TAG, "Starting location resolution dialog");
    IntentSenderRequest intentSenderRequest = new IntentSenderRequest.Builder(pendingIntent.getIntentSender()).build();
    mLocationResolutionRequest.launch(intentSenderRequest);
  }

  /**
   * Triggered by onLocationResolutionRequired().
   * @param result invocation result.
   */
  @UiThread
  private void onLocationResolutionResult(@NonNull ActivityResult result)
  {
    final int resultCode = result.getResultCode();
    Logger.d(LOCATION_TAG, "resultCode = " + resultCode);

    if (resultCode != Activity.RESULT_OK)
    {
      Logger.w(LOCATION_TAG, "Location resolution has been refused");
      // Calls onMyPositionModeChanged(NOT_FOLLOW_NO_POSITION).
      LocationState.nativeOnLocationError(LocationState.ERROR_GPS_OFF);
      return;
    }

    Logger.i(LOCATION_TAG, "Location resolution has been granted, restarting location");
    final LocationHelper helper = MwmApplication.from(this).getLocationHelper();
    helper.onUserAsksForLocation();
    if (LocationState.getMode() == LocationState.NOT_FOLLOW_NO_POSITION)
    {
      // Calls onMyPositionModeChanged(PENDING_POSITION).
      LocationState.nativeSwitchToNextMode();
    }
    else if (LocationUtils.checkLocationPermission(this))
    {
      // The mode is already pending or following: nothing calls onMyPositionModeChanged, start the location here.
      helper.restartWithNewMode();
    }
  }

  /**
   * Called by AndroidNativeLocationProvider when no suitable location methods are available.
   */
  @Override
  @UiThread
  public void onLocationDisabled()
  {
    Logger.d(LOCATION_TAG, "settings = " + LocationUtils.areLocationServicesTurnedOn(this));

    // Calls onMyPositionModeChanged(NOT_FOLLOW_NO_POSITION).
    LocationState.nativeOnLocationError(LocationState.ERROR_GPS_OFF);

    if (mLocationErrorDialog != null && mLocationErrorDialog.isShowing())
    {
      Logger.d(LOCATION_TAG, "Don't show 'location disabled' error dialog because another dialog is in progress");
      return;
    }

    final MaterialAlertDialogBuilder builder = new MaterialAlertDialogBuilder(this, R.style.MwmTheme_AlertDialog)
                                                   .setTitle(R.string.enable_location_services)
                                                   .setMessage(R.string.location_is_disabled_long_text)
                                                   .setOnDismissListener(dialog -> mLocationErrorDialog = null)
                                                   .setNegativeButton(R.string.close, null);
    final Intent intent = Utils.makeSystemLocationSettingIntent(this);
    if (intent != null)
    {
      intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
      intent.addFlags(Intent.FLAG_ACTIVITY_NO_HISTORY);
      intent.addFlags(Intent.FLAG_ACTIVITY_EXCLUDE_FROM_RECENTS);
      builder.setPositiveButton(R.string.location_settings, (dialog, which) -> startActivity(intent));
    }
    mLocationErrorDialog = builder.show();
  }

  private boolean requestBatterySaverPermission()
  {
    if (!PowerManagment.isSystemPowerSaveMode(this))
    {
      Logger.i(POWER_MANAGEMENT_TAG, "Power Save mode is disabled on the device");
      return true;
    }
    Logger.w(POWER_MANAGEMENT_TAG, "Power Save mode is enabled on the device");

    if (mPowerSaveDisclaimerShown)
    {
      Logger.i(POWER_MANAGEMENT_TAG, "The Power Save disclaimer has been already shown in this session");
      return true;
    }

    // TODO (rtsisyk): re-enable this new dialog for all cases after testing on the track recorder.
    if (!TrackRecorder.nativeIsTrackRecordingEnabled())
      return true;

    final Intent intent = PowerManagment.makeSystemPowerSaveSettingIntent(this);
    if (intent == null)
    {
      Logger.w(POWER_MANAGEMENT_TAG, "No known way to launch the system Power Save settings");
      return true;
    }

    dismissAlertDialog();
    final MaterialAlertDialogBuilder builder =
        new MaterialAlertDialogBuilder(this, R.style.MwmTheme_AlertDialog)
            .setTitle(R.string.current_location_unknown_error_title)
            .setCancelable(true)
            .setMessage(R.string.power_save_dialog_summary)
            .setNegativeButton(R.string.not_now,
                               (dialog, which) -> {
                                 Logger.d(POWER_MANAGEMENT_TAG, "The Power Save disclaimer was ignored");
                                 mPowerSaveDisclaimerShown = true;
                               })
            .setOnDismissListener(dialog -> mAlertDialog = null)
            .setPositiveButton(R.string.settings, (dlg, which) -> {
              Logger.d(POWER_MANAGEMENT_TAG, "Launching the system Power Save settings");
              mPowerSaveDisclaimerShown = true;
              mPowerSaveSettings.launch(intent);
            });
    Logger.d(POWER_MANAGEMENT_TAG, "Displaying the Power Save disclaimer");
    mAlertDialog = builder.show();
    return false;
  }

  @Override
  public void onBookmarksFileUnsupported(@NonNull Uri uri)
  {
    dismissAlertDialog();
    mAlertDialog =
        new MaterialAlertDialogBuilder(this, R.style.MwmTheme_AlertDialog)
            .setTitle(R.string.load_kmz_title)
            .setMessage(getString(R.string.unknown_file_type, uri))
            .setPositiveButton(R.string.ok, null)
            .setNegativeButton(R.string.report_a_bug,
                               (dialog, which)
                                   -> Utils.sendBugReport(mShareLauncher, this, getString(R.string.load_kmz_title),
                                                          getString(R.string.unknown_file_type, uri)))
            .setOnDismissListener(dialog -> mAlertDialog = null)
            .show();
  }

  @Override
  public void onBookmarksFileDownloadFailed(@NonNull Uri uri, @NonNull String error)
  {
    dismissAlertDialog();
    mAlertDialog =
        new MaterialAlertDialogBuilder(this, R.style.MwmTheme_AlertDialog)
            .setTitle(R.string.load_kmz_title)
            .setMessage(getString(R.string.failed_to_open_file, uri, error))
            .setPositiveButton(R.string.ok, null)
            .setNegativeButton(R.string.report_a_bug,
                               (dialog, which)
                                   -> Utils.sendBugReport(mShareLauncher, this, getString(R.string.load_kmz_title),
                                                          getString(R.string.failed_to_open_file, uri, error)))
            .setOnDismissListener(dialog -> mAlertDialog = null)
            .show();
  }

  @Override
  public void onBookmarksFileImportSuccessful()
  {
    Utils.showSnackbar(this, findViewById(R.id.coordinator), R.string.load_kmz_successful);
  }

  @Override
  public void onBookmarksFileImportFailed()
  {
    dismissAlertDialog();
    mAlertDialog = new MaterialAlertDialogBuilder(this, R.style.MwmTheme_AlertDialog)
                       .setTitle(R.string.load_kmz_title)
                       .setMessage(R.string.load_kmz_failed)
                       .setPositiveButton(R.string.ok, null)
                       .setOnDismissListener(dialog -> mAlertDialog = null)
                       .show();
  }

  @Override
  public boolean onKeyUp(int keyCode, KeyEvent event)
  {
    switch (keyCode)
    {
    case KeyEvent.KEYCODE_DPAD_DOWN: Map.zoomOut(); return true;
    case KeyEvent.KEYCODE_DPAD_UP: Map.zoomIn(); return true;
    case KeyEvent.KEYCODE_ESCAPE:
      final Intent currIntent = getIntent();
      final String backUrl = Framework.nativeGetParsedBackUrl();
      if (TextUtils.isEmpty(backUrl) || (currIntent != null && Factory.isStartedForApiResult(currIntent)))
      {
        finish();
        return true;
      }
      return super.onKeyUp(keyCode, event);
    default: return super.onKeyUp(keyCode, event);
    }
  }

  public void onAddPlaceOptionSelected()
  {
    closeFloatingPanels();
    showPositionChooserForEditor(false, false);
  }

  public void onDownloadMapsOptionSelected()
  {
    RoutingController.get().cancel();
    closeFloatingPanels();
    showDownloader(false);
  }

  public void onDonateOptionSelected()
  {
    Utils.openUrl(this, mDonatesUrl);
    Framework.nativeDidShowDonationPage();
  }

  public void onSettingsOptionSelected()
  {
    Intent intent = new Intent(this, SettingsActivity.class);
    closeFloatingPanels();
    startActivity(intent);
  }

  private void openVoiceInstructionsSettings()
  {
    SettingsActivity.startForVoiceInstructions(this);
  }

  private boolean startTrackRecording()
  {
    if (!LocationUtils.checkFineLocationPermission(this))
    {
      Logger.i(TAG, "Location permission not granted");
      // This variable is a simple hack to re initiate the flow
      // according to action of user. Calling it hack because we are avoiding
      // creation of new methods by using this variable.
      mLocationPermissionRequestedForRecording = true;
      mLocationPermissionRequest.launch(new String[] {ACCESS_COARSE_LOCATION, ACCESS_FINE_LOCATION});
      return false;
    }

    requestPostNotificationsPermission();

    showTrackRecordingUi();
    Toast.makeText(this, R.string.track_recording, Toast.LENGTH_SHORT).show();
    TrackRecordingService.startForegroundService(getApplicationContext());
    return true;
  }

  private void showTrackRecordingUi()
  {
    if (mCurrentWindowInsets != null)
    {
      final int offset = mCurrentWindowInsets.getInsets(WindowInsetsCompat.Type.systemBars()).top;
      updateCompassOffset(offset + dimen(this, R.dimen.map_button_size));
    }
    mMapButtonsViewModel.setTrackRecorderState(true);
  }

  private void stopTrackRecording()
  {
    if (mCurrentWindowInsets != null)
    {
      final int offsetY = mCurrentWindowInsets.getInsets(WindowInsetsCompat.Type.systemBars()).top;
      final int offsetX = mCurrentWindowInsets.getInsets(WindowInsetsCompat.Type.systemBars()).right;
      updateCompassOffset(offsetY, offsetX);
    }
    // Reset the state before stopping the service: its observer re-enters this method while the state is on.
    mMapButtonsViewModel.setTrackRecorderState(false);
    TrackRecordingService.stopService(getApplicationContext());
    closeBottomSheet(MAIN_MENU_ID);
    closeBottomSheet(MAP_TOOLS_MENU_ID);
    if (isTrackRecordingPPOpened())
      closePlacePage();
  }

  private void saveAndStopTrackRecording()
  {
    TrackRecorder.saveAndStop();
    stopTrackRecording();
  }

  private void onTrackRecordingOptionSelected()
  {
    if (TrackRecorder.nativeIsTrackRecordingEnabled())
      toggleTrackRecordingPP();
    else
      startTrackRecording();
  }

  private void toggleTrackRecordingPP()
  {
    if (isTrackRecordingPPOpened())
      mPlacePageViewModel.setMapObject(null);
    else
      showTrackRecordingPP();
  }

  private boolean isTrackRecordingPPOpened()
  {
    final MapObject mapObject = mPlacePageViewModel.getMapObject().getValue();
    return mapObject != null && mapObject.isTrackRecording();
  }

  private void showTrackRecordingPP()
  {
    String title = StringUtils.nativeFormatDistance(0).toString(this) + " • "
                 + Utils.formatDuration(this, 0, R.dimen.text_size_body_3);
    mPlacePageViewModel.setMapObject(new TrackRecording(title, getString(R.string.track_recording_title)));
  }

  public void onShareLocationOptionSelected()
  {
    closeFloatingPanels();
    shareMyLocation();
  }

  @Override
  @Nullable
  public ArrayList<MenuBottomSheetItem> getMenuBottomSheetItems(String id)
  {
    if (id.equals(MAP_TOOLS_MENU_ID))
      return MainMenuItems.createMapTools(BuildConfig.MAP_EDITING, getDownloadMapsCounter(), mMainMenuHandlers);
    if (!id.equals(MAIN_MENU_ID))
      return null;
    mDonatesUrl = Utils.getDonateUrl(getApplicationContext());
    return MainMenuItems.create(!TextUtils.isEmpty(mDonatesUrl), getDownloadMapsCounter(), mMainMenuHandlers);
  }

  @Override
  @Nullable
  public Fragment getMenuBottomSheetFragment(String id)
  {
    // The map has no layers button, the layers are on top of the menu.
    if (id.equals(LAYERS_MENU_ID) || id.equals(MAIN_MENU_ID))
      return new ToggleMapLayerFragment();
    return null;
  }

  @Override
  public void onPlacePageRequestToggleRouteSettings(@NonNull RoadType roadType)
  {
    forceCloseSearchFragment();
    closePlacePage();
    RoutingOptions.addOption(RoutingController.get().getLastRouterType(), roadType);
    rebuildLastRoute();
    updateDrivingOptionCount();
  }

  @Override
  public void onTrackRecordingSaved()
  {
    saveAndStopTrackRecording();
  }

  public void onTrackRecordingCancelled()
  {
    TrackRecorder.nativeDiscardTrackRecording();
    stopTrackRecording();
  }

  @Override
  public void onPlacePageActiveChanged(boolean active)
  {
    mRoutingPlanViewModel.setIsPlacePageActive(active);
  }

  @Override
  public void onTrimMemory(int level)
  {
    super.onTrimMemory(level);

    Logger.d(TAG, "Trim memory, level = " + level);
    if (level >= TRIM_MEMORY_RUNNING_LOW && level != TRIM_MEMORY_UI_HIDDEN)
      Framework.nativeMemoryWarning();
  }

  private void reportUnsupported()
  {
    new MaterialAlertDialogBuilder(this, R.style.MwmTheme_AlertDialog)
        .setMessage(R.string.unsupported_phone)
        .setCancelable(false)
        .setPositiveButton(R.string.close, (dlg, which) -> this.moveTaskToBack(true))
        .show();
  }
}
