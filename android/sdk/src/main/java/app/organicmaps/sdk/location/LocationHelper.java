package app.organicmaps.sdk.location;

import static android.Manifest.permission.ACCESS_COARSE_LOCATION;
import static android.Manifest.permission.ACCESS_FINE_LOCATION;

import android.annotation.SuppressLint;
import android.app.PendingIntent;
import android.content.Context;
import android.location.Location;
import android.location.LocationManager;
import android.os.Build;
import android.os.Handler;
import android.os.Looper;
import androidx.annotation.NonNull;
import androidx.annotation.Nullable;
import androidx.annotation.RequiresPermission;
import androidx.annotation.UiThread;
import androidx.core.content.ContextCompat;
import androidx.core.location.GnssStatusCompat;
import androidx.core.location.LocationListenerCompat;
import androidx.core.location.LocationManagerCompat;
import androidx.core.location.LocationRequestCompat;
import app.organicmaps.sdk.Framework;
import app.organicmaps.sdk.Map;
import app.organicmaps.sdk.bookmarks.data.MapObject;
import app.organicmaps.sdk.routing.JunctionInfo;
import app.organicmaps.sdk.routing.RoutingController;
import app.organicmaps.sdk.util.Config;
import app.organicmaps.sdk.util.NetworkPolicy;
import app.organicmaps.sdk.util.log.Logger;
import app.organicmaps.sdk.util.log.LogsManager;
import java.util.Collections;
import java.util.TreeMap;
import org.chromium.base.ObserverList;

public class LocationHelper implements BaseLocationProvider.Listener
{
  // Replaced 0 with 100ms. Seems like it is not working on Lineage, EOS, MicroG, ...
  // https://github.com/organicmaps/organicmaps/issues/11076
  // Probably https://github.com/organicmaps/organicmaps/issues/10133
  // Probably https://github.com/organicmaps/organicmaps/issues/9018
  private static final long INTERVAL_FOLLOW_MS = 100;
  private static final long INTERVAL_NOT_FOLLOW_MS = 3000;
  private static final long INTERVAL_NAVIGATION_MS = 100;
  private static final long INTERVAL_TRACK_RECORDING = 100;

  private static final long AGPS_EXPIRATION_TIME_MS = 16 * 60 * 60 * 1000; // 16 hours
  private static final long LOCATION_UPDATE_TIMEOUT_MS = 30 * 1000; // 30 seconds

  // Network (cell towers and Wi-Fi) positions are used to detect spoofed GPS.
  private static final long INTERVAL_NETWORK_MS = 5000;

  /**
   * The events of the navigation without GPS, on the UI thread.
   */
  public interface NoGpsListener
  {
    void onNoGpsEvent(@NonNull NoGps.Event event);
  }

  /**
   * The route the other phone on the box has changed, on the UI thread. Not called while the switch "Share the route"
   * is off.
   */
  public interface PeerRouteListener
  {
    void onPeerRoute(@NonNull PeerRouteState state, @NonNull String senderName);
  }

  @NonNull
  private final Context mContext;
  @NonNull
  private final SensorHelper mSensorHelper;

  private static final String TAG = LocationState.LOCATION_TAG;

  private final ObserverList<LocationListener> mListeners = new ObserverList<>();
  private final ObserverList.RewindableIterator<LocationListener> mListenersIterator = mListeners.rewindableIterator();

  @Nullable
  private Location mSavedLocation;
  // The last positions from the platform as they came, also not used, and the satellites: the GPS sheet tells them.
  @Nullable
  private Location mLastPlatformLocation;
  @Nullable
  private Satellites mSatellites;
  private MapObject mMyPosition;
  @NonNull
  private final LocationProviderFactory mLocationProviderFactory = new LocationProviderFactory();
  @NonNull
  private BaseLocationProvider mLocationProvider;
  @Nullable
  private BaseLocationProvider mOldLocationProvider;
  private long mInterval;
  private boolean mInFirstRun;
  private boolean mActive;
  // The system location is stopped while the car is followed by the box in the background.
  private boolean mSystemLocationPaused;
  private final LocationOffWait mLocationOffWait = new LocationOffWait();

  /**
   * The user was asked to turn the location services on. The location is not started again by itself while they are
   * off: the saved car position puts the map into the follow mode, the location error moves it to the pending mode,
   * which starts the location again, and the system asks again, endlessly.
   */
  static class LocationOffWait
  {
    private boolean mWaits;

    void onAskedToTurnOn()
    {
      mWaits = true;
    }

    // Started, or the user asks for the location: it may be asked to turn on again.
    void onStartAllowed()
    {
      mWaits = false;
    }

    boolean blocksStart(boolean servicesOn)
    {
      return mWaits && !servicesOn;
    }
  }

  private final Handler mHandler;
  private final Runnable mLocationTimeoutRunnable = this::notifyLocationUpdateTimeout;

  private final ObserverList<NoGpsListener> mNoGpsListeners = new ObserverList<>();
  private final ObserverList<PeerRouteListener> mPeerRouteListeners = new ObserverList<>();
  @NonNull
  private final MotionSensors mMotionSensors;
  @NonNull
  private final Elm327Transport mElm327 = new Elm327Transport();
  @NonNull
  private final Esp32BleTransport mEsp32Ble;
  @NonNull
  private final MockLocationShare mMockShare;
  // Some providers (e.g. Google fused) don't report network positions separately, so request them explicitly.
  private final LocationListenerCompat mNetworkListener = this::onLocationChanged;

  /**
   * The platform part of the navigation without GPS.
   */
  private final NoGps.Delegate mNoGpsDelegate = new NoGps.Delegate() {
    @Override
    public void startMotionSensors(boolean gyroscope)
    {
      mMotionSensors.start(gyroscope);
    }

    @Override
    public void stopMotionSensors()
    {
      mMotionSensors.stop();
    }

    @Override
    public void elm327Connect(@NonNull String address)
    {
      mElm327.connect(address);
    }

    @Override
    public void elm327Write(@NonNull byte[] data)
    {
      mElm327.write(data);
    }

    @Override
    public void elm327Close()
    {
      mElm327.close();
    }

    @Override
    public void esp32BleOpen()
    {
      mEsp32Ble.open();
    }

    @Override
    public void esp32BleSend(@NonNull byte[] line)
    {
      mEsp32Ble.send(line);
    }

    @Override
    public void esp32BleSendFirmware(@NonNull byte[] piece)
    {
      mEsp32Ble.sendFirmware(piece);
    }

    @Override
    public void esp32BleClose()
    {
      mEsp32Ble.close();
    }

    @NonNull
    @Override
    public String getPhoneName()
    {
      return Build.MODEL;
    }

    @Override
    public void onPeerRoute(int mode, int router, boolean startPoint, @NonNull double[] lats, @NonNull double[] lons,
                            @NonNull String[] names, @NonNull String senderName)
    {
      final PeerRouteState state = PeerRouteState.fromNative(mode, router, startPoint, lats, lons, names);
      for (PeerRouteListener listener : mPeerRouteListeners)
        listener.onPeerRoute(state, senderName);
    }

    @Override
    public void onPosition(@NonNull Location location)
    {
      mSavedLocation = location;
      mMyPosition = null;
      mMockShare.onPosition(location);
      notifyLocationUpdated();
    }

    @Override
    public void onEvent(int event)
    {
      final NoGps.Event noGpsEvent = NoGps.toEvent(event);
      if (noGpsEvent == null)
        return;
      // Here and not in a listener: a drive starts in the background too, and the core logs the calibration of the car
      // right after the event.
      if (noGpsEvent == NoGps.Event.TRIP_STARTED)
        LogsManager.INSTANCE.startTrip();
      for (NoGpsListener listener : mNoGpsListeners)
        listener.onNoGpsEvent(noGpsEvent);
    }
  };

  @NonNull
  private final GnssStatusCompat.Callback mGnssStatusCallback = new GnssStatusCompat.Callback() {
    @Override
    public void onStarted()
    {
      Logger.d(TAG);
    }

    @Override
    public void onStopped()
    {
      Logger.d(TAG);
      mSatellites = null;
    }

    @Override
    public void onFirstFix(int ttffMillis)
    {
      Logger.d(TAG, "ttffMillis = " + ttffMillis);
    }

    @Override
    public void onSatelliteStatusChanged(@NonNull GnssStatusCompat status)
    {
      int used = 0;
      float cn0 = 0;
      final java.util.Map<Integer, Integer> usedBySystem = new TreeMap<>();
      for (int i = 0; i < status.getSatelliteCount(); i++)
      {
        if (!status.usedInFix(i))
          continue;
        used++;
        cn0 += status.getCn0DbHz(i);
        usedBySystem.merge(status.getConstellationType(i), 1, Integer::sum);
      }
      mSatellites = new Satellites(used, status.getSatelliteCount(), Collections.unmodifiableMap(usedBySystem),
                                   used > 0 ? cn0 / used : 0);
    }
  };

  public LocationHelper(@NonNull Context context, @NonNull SensorHelper sensorHelper)
  {
    mContext = context;
    mSensorHelper = sensorHelper;
    mLocationProvider = mLocationProviderFactory.getProvider(mContext, this);
    mHandler = new Handler(Looper.getMainLooper());
    mMotionSensors = new MotionSensors(context);
    mEsp32Ble = new Esp32BleTransport(context);
    mMockShare = new MockLocationShare(context);
  }

  /**
   * Tells that the paired box connected while the location was stopped in the background, e.g. the car is started
   * after a parking.
   */
  @UiThread
  public void setBoxWakeListener(@Nullable Runnable listener)
  {
    mEsp32Ble.setWakeListener(listener);
  }

  /**
   * Creates the navigation without GPS in the core, when the core is initialized.
   */
  @UiThread
  public void initNoGps()
  {
    NoGps.create(mNoGpsDelegate);
  }

  /**
   * Looks for the sensor box again after a failed pairing or a lost bond: see NoGps.BleState.
   */
  @UiThread
  public void retryBox()
  {
    mEsp32Ble.retry();
  }

  /**
   * The user adds a car: only a box that is not of a known car is connected, until it is heard or this is called
   * with false.
   */
  @UiThread
  public void searchNewBox(boolean newOnly)
  {
    mEsp32Ble.searchNewBox(newOnly);
  }

  /**
   * @return true if the box of the car, other than the connected one, was seen in the last minute: the car may be
   * switched to.
   */
  @UiThread
  public boolean isBoxNearby(@NonNull String id)
  {
    return mEsp32Ble.isBoxNearby(id);
  }

  /**
   * Forgets the car with what is learned about it. Its box, still paired, is not connected until the car is added
   * again. Without cars left the box is not looked for.
   */
  @UiThread
  public void forgetCar(@NonNull String id)
  {
    mEsp32Ble.forgetBox(id);
    NoGps.nativeForgetCar(id);
  }

  /**
   * Removes the system pairing of the box of the car after the box has erased this phone.
   * @return false if the user has to remove it in the Bluetooth settings.
   */
  @UiThread
  public boolean unpairBox(@NonNull String carId)
  {
    return mEsp32Ble.unpairBox(carId);
  }

  /**
   * @return MapObject.MY_POSITION, null if location is not yet determined or "My position" button is switched off.
   */
  @Nullable
  public MapObject getMyPosition()
  {
    if (!isActive())
    {
      mMyPosition = null;
      return null;
    }

    if (mSavedLocation == null)
      return null;

    if (mMyPosition == null)
      mMyPosition = MapObject.createMapObject(MapObject.MY_POSITION, "", "", mSavedLocation.getLatitude(),
                                              mSavedLocation.getLongitude());

    return mMyPosition;
  }

  /**
   * Obtains last known location.
   * @return {@code null} if no location is saved.
   */
  @Nullable
  public Location getSavedLocation()
  {
    return mSavedLocation;
  }

  /**
   * The last position from GPS or the fused provider, also not used by the navigation without GPS.
   */
  @Nullable
  public Location getLastPlatformLocation()
  {
    return mLastPlatformLocation;
  }

  /**
   * The satellites the last time GPS told them, null if it is stopped.
   */
  @Nullable
  public Satellites getSatellites()
  {
    return mSatellites;
  }

  /**
   * Indicates about whether a location provider is polling location updates right now or not.
   */
  public boolean isActive()
  {
    return mActive;
  }

  private void notifyLocationUpdated()
  {
    if (mSavedLocation == null)
      throw new IllegalStateException("No saved location");

    mHandler.removeCallbacks(mLocationTimeoutRunnable);
    mHandler.postDelayed(mLocationTimeoutRunnable, LOCATION_UPDATE_TIMEOUT_MS); // Reset the timeout.

    mListenersIterator.rewind();
    while (mListenersIterator.hasNext())
      mListenersIterator.next().onLocationUpdated(mSavedLocation);

    // If we are still in the first run mode, i.e. user is staying on the first run screens,
    // not on the map, we mustn't post location update to the core. Only this preserving allows us
    // to play nice zoom animation once a user will leave first screens and will see a map.
    if (mInFirstRun)
    {
      Logger.d(TAG, "Location update is obtained and must be ignored, because the app is in a first run mode");
      return;
    }

    final LocationCompatExtractor.Altitude altitude = LocationCompatExtractor.getAltitude(mSavedLocation);
    LocationState.nativeLocationUpdated(
        mSavedLocation.getTime(), mSavedLocation.getLatitude(), mSavedLocation.getLongitude(),
        mSavedLocation.getAccuracy(), altitude != null ? altitude.altitude() : 0,
        altitude != null ? altitude.accuracy() : -1, mSavedLocation.hasSpeed() ? mSavedLocation.getSpeed() : -1,
        mSavedLocation.hasBearing() ? mSavedLocation.getBearing() : -1);
  }

  private void notifyLocationUpdateTimeout()
  {
    mHandler.removeCallbacks(mLocationTimeoutRunnable);
    if (!isActive())
    {
      Logger.w(TAG, "Provider is not active");
      return;
    }

    Logger.d(TAG);
    mListenersIterator.rewind();
    while (mListenersIterator.hasNext())
      mListenersIterator.next().onLocationUpdateTimeout();
  }

  /**
   * GPS, cell towers or both mixed: the navigation without GPS in the core chooses the position to show from them,
   * the marks of the user and the inertial navigation, and passes it back to {@link NoGps.Delegate#onPosition}.
   */
  @Override
  public void onLocationChanged(@NonNull Location location)
  {
    // Not logged: every second, the trip log of the core has the positions while the car moves.
    if (!isActive())
    {
      Logger.w(TAG, "Provider is not active");
      return;
    }
    // Our own position, shared with other apps.
    if (mMockShare.dropsFix(location))
      return;

    if (!LocationManager.NETWORK_PROVIDER.equals(location.getProvider()))
      mLastPlatformLocation = location;
    NoGps.onLocation(location, false /* lastKnownNetwork */);
  }

  // Used by GoogleFusedLocationProvider.
  @SuppressWarnings("unused")
  @Override
  @UiThread
  public void onLocationResolutionRequired(@NonNull PendingIntent pendingIntent)
  {
    Logger.d(TAG);

    if (!isActive())
    {
      Logger.w(TAG, "Provider is not active");
      return;
    }

    // Stop provider until location resolution is granted.
    mLocationOffWait.onAskedToTurnOn();
    stop();
    LocationState.nativeOnLocationError(LocationState.ERROR_GPS_OFF);

    mListenersIterator.rewind();
    while (mListenersIterator.hasNext())
      mListenersIterator.next().onLocationResolutionRequired(pendingIntent);
  }

  // Used by GoogleFusedLocationProvider.
  @SuppressWarnings("unused")
  @RequiresPermission(anyOf = {ACCESS_COARSE_LOCATION, ACCESS_FINE_LOCATION})
  @Override
  @UiThread
  public void onFusedLocationUnsupported()
  {
    // Try to downgrade to the native provider first and restart the service before notifying the user.
    Logger.d(TAG, "provider = " + mLocationProvider.getClass().getSimpleName() + " is not supported,"
                      + " downgrading to use native provider");
    mLocationProvider.stop();
    mLocationProvider = new AndroidNativeProvider(mContext, this);
    mActive = true;
    mLocationProvider.start(mInterval);
  }

  @UiThread
  public void addPeerRouteListener(@NonNull PeerRouteListener listener)
  {
    mPeerRouteListeners.addObserver(listener);
  }

  @UiThread
  public void removePeerRouteListener(@NonNull PeerRouteListener listener)
  {
    mPeerRouteListeners.removeObserver(listener);
  }

  @UiThread
  public void addNoGpsListener(@NonNull NoGpsListener listener)
  {
    mNoGpsListeners.addObserver(listener);
  }

  @UiThread
  public void removeNoGpsListener(@NonNull NoGpsListener listener)
  {
    mNoGpsListeners.removeObserver(listener);
  }

  @SuppressLint("MissingPermission")
  private void startNetworkUpdates()
  {
    final LocationManager locationManager = (LocationManager) mContext.getSystemService(Context.LOCATION_SERVICE);
    if (!locationManager.isProviderEnabled(LocationManager.NETWORK_PROVIDER))
    {
      Logger.w(TAG, "Network provider is disabled, GPS spoofing detection is limited");
      return;
    }
    // Verify the very first GPS positions too, the fresh network position may arrive only several seconds later.
    final Location lastNetworkLocation = locationManager.getLastKnownLocation(LocationManager.NETWORK_PROVIDER);
    if (lastNetworkLocation != null && !mMockShare.dropsFix(lastNetworkLocation))
      NoGps.onLocation(lastNetworkLocation, true /* lastKnownNetwork */);
    final LocationRequestCompat request = new LocationRequestCompat.Builder(INTERVAL_NETWORK_MS).build();
    LocationManagerCompat.requestLocationUpdates(locationManager, LocationManager.NETWORK_PROVIDER, request,
                                                 mNetworkListener, Looper.getMainLooper());
  }

  // Removing the updates requires no permission.
  @SuppressLint("MissingPermission")
  private void stopNetworkUpdates()
  {
    final LocationManager locationManager = (LocationManager) mContext.getSystemService(Context.LOCATION_SERVICE);
    LocationManagerCompat.removeUpdates(locationManager, mNetworkListener);
  }

  // RouteSimulationProvider doesn't really require location permissions.
  @SuppressLint("MissingPermission")
  public void startNavigationSimulation(JunctionInfo[] points)
  {
    Logger.i(TAG);
    mOldLocationProvider = mLocationProvider;
    mLocationProvider.stop();
    mLocationProvider = new RouteSimulationProvider(mContext, this, points);
    mActive = true;
    mLocationProvider.start(mInterval);
  }

  @SuppressLint("MissingPermission")
  public void stopNavigationSimulation()
  {
    Logger.i(TAG);
    mLocationProvider.stop();
    if (mOldLocationProvider == null)
      throw new IllegalStateException("Should be called only after startNavigationSimulation()");
    mLocationProvider = mOldLocationProvider;
    mActive = true;
    mLocationProvider.start(mInterval);
  }

  @Override
  @UiThread
  public void onLocationDisabled()
  {
    Logger.d(TAG, "provider = " + mLocationProvider.getClass().getSimpleName()
                      + " settings = " + LocationUtils.areLocationServicesTurnedOn(mContext));

    mLocationOffWait.onAskedToTurnOn();
    stop();
    LocationState.nativeOnLocationError(LocationState.ERROR_GPS_OFF);

    mListenersIterator.rewind();
    while (mListenersIterator.hasNext())
      mListenersIterator.next().onLocationDisabled();
  }

  /**
   * Registers listener to obtain location updates.
   *
   * @param listener    listener to be registered.
   */
  @UiThread
  public void addListener(@NonNull LocationListener listener)
  {
    Logger.d(TAG, "listener: " + listener + " count was: " + mListeners.size());

    mListeners.addObserver(listener);
    if (mSavedLocation != null)
      listener.onLocationUpdated(mSavedLocation);
  }

  /**
   * Removes given location listener.
   * @param listener listener to unregister.
   */
  @UiThread
  public void removeListener(@NonNull LocationListener listener)
  {
    Logger.d(TAG, "listener: " + listener + " count was: " + mListeners.size());
    mListeners.removeObserver(listener);
  }

  private long calcLocationUpdatesInterval()
  {
    if (RoutingController.get().isNavigating())
      return INTERVAL_NAVIGATION_MS;

    if (TrackRecorder.nativeIsTrackRecordingEnabled())
      return INTERVAL_TRACK_RECORDING;

    final int mode = Map.isEngineCreated() ? LocationState.getMode() : LocationState.NOT_FOLLOW_NO_POSITION;
    return switch (mode)
    {
      case LocationState.PENDING_POSITION, LocationState.FOLLOW, LocationState.FOLLOW_AND_ROTATE -> INTERVAL_FOLLOW_MS;
      case LocationState.NOT_FOLLOW, LocationState.NOT_FOLLOW_NO_POSITION -> INTERVAL_NOT_FOLLOW_MS;
      default -> throw new IllegalArgumentException("Unsupported location mode: " + mode);
    };
  }

  /**
   * Restart the location with a new refresh interval if changed.
   */
  @RequiresPermission(anyOf = {ACCESS_COARSE_LOCATION, ACCESS_FINE_LOCATION})
  public void restartWithNewMode()
  {
    if (!isActive())
    {
      if (!waitsForLocationOn())
        start();
      return;
    }

    final long newInterval = calcLocationUpdatesInterval();
    if (newInterval == mInterval)
      return;

    Logger.i(TAG, "update refresh interval: old = " + mInterval + " new = " + newInterval);
    mInterval = newInterval;
    // It starts with the new interval when it resumes.
    if (mSystemLocationPaused)
      return;
    mLocationProvider.stop();
    mLocationProvider.start(newInterval);
  }

  /**
   * Starts polling location updates.
   */
  @RequiresPermission(anyOf = {ACCESS_COARSE_LOCATION, ACCESS_FINE_LOCATION})
  public void start()
  {
    if (isActive())
    {
      Logger.d(TAG, "Already started");
      return;
    }

    Logger.i(TAG);
    mLocationOffWait.onStartAllowed();
    checkForAgpsUpdates();

    if (LocationUtils.checkFineLocationPermission(mContext))
      mSensorHelper.start();

    final long oldInterval = mInterval;
    mInterval = calcLocationUpdatesInterval();
    Logger.i(TAG, "provider = " + mLocationProvider.getClass().getSimpleName() + " mInFirstRun = " + mInFirstRun
                      + " oldInterval = " + oldInterval + " interval = " + mInterval);
    mActive = true;
    // A log file of the day goes on over runs, maybe of another build: each run tells its version.
    Logger.i(TAG, "NonGPS Maps " + NoGps.getFullVersion());
    NoGps.nativeStart();
    mMockShare.start();
    mLocationProvider.start(mInterval);
    mHandler.postDelayed(mLocationTimeoutRunnable, LOCATION_UPDATE_TIMEOUT_MS);
    subscribeToGnssStatusUpdates();
    startNetworkUpdates();
  }

  /**
   * Stops the polling location updates.
   */
  public void stop()
  {
    if (!isActive())
    {
      Logger.d(TAG, "Already stopped");
      return;
    }

    Logger.i(TAG);
    if (!mSystemLocationPaused)
    {
      mLocationProvider.stop();
      unsubscribeFromGnssStatusUpdates();
      stopNetworkUpdates();
    }
    mSystemLocationPaused = false;
    mMockShare.setGpsHeard(true);
    mMockShare.stop();
    NoGps.nativeStop();
    mSensorHelper.stop();
    mHandler.removeCallbacks(mLocationTimeoutRunnable);
    mActive = false;
  }

  /**
   * Stops the system location in the background while the navigation without GPS follows the car by the box: it
   * doesn't need GPS, and the system gives no location in the background without its permission.
   */
  public void pauseSystemLocation()
  {
    if (!isActive() || mSystemLocationPaused)
      return;
    Logger.i(TAG);
    mLocationProvider.stop();
    unsubscribeFromGnssStatusUpdates();
    stopNetworkUpdates();
    mHandler.removeCallbacks(mLocationTimeoutRunnable);
    mSystemLocationPaused = true;
    mMockShare.setGpsHeard(false);
  }

  @RequiresPermission(anyOf = {ACCESS_COARSE_LOCATION, ACCESS_FINE_LOCATION})
  public void resumeSystemLocation()
  {
    if (!mSystemLocationPaused)
      return;
    Logger.i(TAG);
    mSystemLocationPaused = false;
    mMockShare.setGpsHeard(true);
    mLocationProvider.start(mInterval);
    mHandler.postDelayed(mLocationTimeoutRunnable, LOCATION_UPDATE_TIMEOUT_MS);
    subscribeToGnssStatusUpdates();
    startNetworkUpdates();
  }

  /**
   * Resume location services when entering the foreground.
   */
  public void resumeLocationInForeground()
  {
    if (isActive() && !mSystemLocationPaused)
      return;
    else if (!Map.isEngineCreated())
    {
      // LocationState.nativeGetMode() is initialized only after drape creation.
      // https://github.com/organicmaps/organicmaps/issues/1128#issuecomment-1784435190
      Logger.d(TAG, "Engine is not created yet.");
      return;
    }
    else if (LocationState.getMode() == LocationState.NOT_FOLLOW_NO_POSITION)
    {
      Logger.i(TAG, "Location updates are stopped by the user manually.");
      return;
    }
    else if (!LocationUtils.checkLocationPermission(mContext))
    {
      Logger.i(TAG, "Permissions ACCESS_FINE_LOCATION and ACCESS_COARSE_LOCATION are not granted");
      return;
    }

    if (isActive())
      resumeSystemLocation();
    else if (!waitsForLocationOn())
      start();
  }

  /**
   * The user asks for the location, e.g. by the location button: it is started even if the location services are
   * off, so the user is asked to turn them on again.
   */
  @UiThread
  public void onUserAsksForLocation()
  {
    mLocationOffWait.onStartAllowed();
  }

  private boolean waitsForLocationOn()
  {
    if (!mLocationOffWait.blocksStart(LocationUtils.areLocationServicesTurnedOn(mContext)))
      return false;
    Logger.d(TAG, "Location services are off, waiting for the user to ask for the location");
    return true;
  }

  private void checkForAgpsUpdates()
  {
    if (!NetworkPolicy.getCurrentNetworkUsageStatus())
      return;

    long previousTimestamp = Config.getAgpsTimestamp();
    long currentTimestamp = System.currentTimeMillis();
    if (previousTimestamp + AGPS_EXPIRATION_TIME_MS > currentTimestamp)
    {
      Logger.d(TAG, "A-GPS should be up to date");
      return;
    }

    Logger.d(TAG, "Requesting new A-GPS data");
    Config.setAgpsTimestamp(currentTimestamp);
    final LocationManager manager = (LocationManager) mContext.getSystemService(Context.LOCATION_SERVICE);
    manager.sendExtraCommand(LocationManager.GPS_PROVIDER, "force_xtra_injection", null);
    manager.sendExtraCommand(LocationManager.GPS_PROVIDER, "force_time_injection", null);
  }

  private void subscribeToGnssStatusUpdates()
  {
    // Subscribe to the low-level GNSS status to keep the green dot location indicator always firing.
    // https://github.com/organicmaps/organicmaps/issues/5999#issuecomment-1793713369
    if (!LocationUtils.checkFineLocationPermission(mContext))
      return;
    final LocationManager locationManager = (LocationManager) mContext.getSystemService(Context.LOCATION_SERVICE);
    LocationManagerCompat.registerGnssStatusCallback(locationManager, ContextCompat.getMainExecutor(mContext),
                                                     mGnssStatusCallback);
  }

  private void unsubscribeFromGnssStatusUpdates()
  {
    final LocationManager locationManager = (LocationManager) mContext.getSystemService(Context.LOCATION_SERVICE);
    LocationManagerCompat.unregisterGnssStatusCallback(locationManager, mGnssStatusCallback);
  }

  @UiThread
  public boolean isInFirstRun()
  {
    return mInFirstRun;
  }

  @UiThread
  public void onEnteredIntoFirstRun()
  {
    Logger.i(TAG);
    mInFirstRun = true;
  }

  @UiThread
  public void onExitFromFirstRun()
  {
    Logger.i(TAG);
    if (!mInFirstRun)
      throw new AssertionError("Must be called only after 'onEnteredIntoFirstRun' method!");

    mInFirstRun = false;

    // If there is a location we need just to pass it to the listeners, so that
    // my position state machine will be switched to the FOLLOW state.
    if (mSavedLocation != null)
    {
      notifyLocationUpdated();
      Logger.d(TAG, "Current location is available, so play the nice zoom animation");
      Framework.nativeRunFirstLaunchAnimation();
    }
  }

  public boolean isGmsLocationProviderAvailable()
  {
    return mLocationProviderFactory.isGmsLocationProviderAvailable(mContext);
  }

  /**
   * The satellites of the last fix, see GnssStatusCompat.
   */
  public static final class Satellites
  {
    public final int used;
    public final int inView;
    // Of the satellites used, by GnssStatusCompat.CONSTELLATION_*.
    @NonNull
    public final java.util.Map<Integer, Integer> usedBySystem;
    // The mean signal of the satellites used, dB-Hz.
    public final float meanCn0DbHz;

    Satellites(int used, int inView, @NonNull java.util.Map<Integer, Integer> usedBySystem, float meanCn0DbHz)
    {
      this.used = used;
      this.inView = inView;
      this.usedBySystem = usedBySystem;
      this.meanCn0DbHz = meanCn0DbHz;
    }
  }
}
