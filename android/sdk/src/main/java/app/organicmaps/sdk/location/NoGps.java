package app.organicmaps.sdk.location;

import android.content.Context;
import android.location.Location;
import android.location.LocationManager;
import android.os.Build;
import androidx.annotation.Keep;
import androidx.annotation.NonNull;
import androidx.annotation.Nullable;
import androidx.annotation.UiThread;
import androidx.core.location.LocationCompat;
import androidx.core.location.LocationManagerCompat;
import app.organicmaps.sdk.BuildConfig;
import app.organicmaps.sdk.util.Config;
import java.util.Locale;

/**
 * Navigation without GPS, done in the core (libs/map/nogps): it chooses the position to show from GPS, cell towers,
 * the marks of the user and the inertial navigation by the car speed and turns. The platform gives it the positions,
 * the sensors and the connections to the car. Everything is called on the UI thread.
 */
public final class NoGps
{
  // The orders of the enums are the same as in the core.

  public enum PositionSource
  {
    NONE,
    GPS,
    // Cell towers and Wi-Fi.
    NETWORK,
    MANUAL,
    // Car speed and turns.
    INERTIAL,
  }

  // What GPS is worth now, whether the car follows it or not.
  public enum GpsState
  {
    NONE,
    // Only Wi-Fi and cell towers, or not accurate positions.
    COARSE,
    SPOOFED,
    // Good positions not trusted yet after GPS was bad, or the satellites are searched after the start.
    CHECKING,
    GOOD,
  }

  public enum SourceState
  {
    DISCONNECTED,
    CONNECTING,
    // The ELM327 adapter doesn't answer: it is not plugged in, switched off or broken.
    NO_ADAPTER,
    // The sensor box is set up not to use ELM327.
    OBD_DISABLED,
    // The sensor box is connected, its ELM327 is being initialized or searches the protocol of the car.
    OBD_CONNECTING,
    // ELM327 of the sensor box has a bus error or has stopped answering.
    OBD_ERROR,
    // Connected, but the car doesn't tell its speed (ignition off, protocol search).
    NO_CAR_DATA,
    // The sensor box has gone after the engine was stopped: it switches its Wi-Fi off to save the car battery.
    BOX_SLEEPING,
    // The sensor box has switched itself off because the car battery was low: it comes back after it is unplugged.
    BOX_BATTERY_LOCK,
    // The sensor box is connected and doesn't talk to the car with the engine stopped.
    OBD_SLEEPING,
    CONNECTED,
    // The sensor box takes a new firmware: it sends no data until it restarts with it.
    UPDATING,
  }

  /**
   * The update of the firmware of the ESP32 sensor box.
   */
  public enum FirmwareUpdate
  {
    NONE,
    // The box is asked to take the firmware.
    STARTING,
    SENDING,
    // Everything is sent, the box checks it.
    VERIFYING,
    // The box restarts with the new firmware.
    RESTARTING,
    DONE,
    FAILED,
  }

  /**
   * What the phone does about the ESP32 sensor box over Bluetooth LE.
   */
  public enum BleState
  {
    // Bluetooth is not searched: it is not asked for, or the phone has no Bluetooth LE.
    OFF,
    NO_PERMISSION,
    // Bluetooth is switched off on the phone.
    DISABLED,
    SEARCHING,
    // A box is found, but it doesn't know the phone and doesn't accept a new one now.
    PAIRING_CLOSED,
    CONNECTING,
    // The phone asks the user for the code of the box.
    PAIRING,
    CONNECTED,
    // A cancelled or wrong code: not tried again until the user asks.
    PAIRING_FAILED,
    // A paired box sends nothing: it has forgotten the phone. Not tried again until the user asks.
    BOND_LOST,
    // A box is found that doesn't know the phone and has phones: a new one is added on one of them.
    PAIRING_BY_PHONE,
    // The same, and the box has no room: a phone is removed on one of them first.
    PAIRING_FULL,
    // A box of no car of the user is found, and the user has the most cars: a car is forgotten first.
    CAR_LIMIT,
  }

  /**
   * What the box does about a new phone, see nativeStartAddPhone().
   */
  public enum AddPhone
  {
    NONE,
    // The code is sent to the box.
    OPENING,
    // The box takes a new phone with the code for addPhoneSecondsLeft.
    OPEN,
    ADDED,
    // No phone has paired in time.
    EXPIRED,
    // The box has 4 phones.
    FULL,
    FAILED,
  }

  /**
   * What the phone does about the place of the car when two phones are on one box: the one that changes the box
   * leads, the other one follows it.
   */
  public enum PeerRole
  {
    // The box can't pass the places on, or this phone is alone on it.
    NONE,
    LEADING,
    FOLLOWING,
  }

  public enum CalibrationState
  {
    NONE,
    CALIBRATING,
    DONE,
    // The phone or the car moved during the calibration.
    FAILED_MOVING,
    // The sensor box has been moved in the car since its calibration.
    MOUNT_MOVED,
    // The link to the sensor box was lost during the calibration, it is not connected again yet.
    LINK_LOST,
    // The sensor box couldn't measure or hasn't answered: the car may have stood still.
    FAILED,
  }

  /**
   * A value the sensor box sends in its status and info lines, esp32::BoxValue of the core: the Box values page shows
   * them in this order.
   */
  public enum BoxValue
  {
    // The car.
    ENGINE,
    RPM,
    // Volts.
    BOX_VOLTAGE,
    ELM_VOLTAGE,
    ECU_VOLTAGE,
    // "1" if the voltage of the box differs from the car, "0" if not.
    VOLTAGE_MISMATCH,
    // The gyroscope.
    IMU_NAME,
    IMU_STATE,
    IMU_CHIP_ID,
    // Hz.
    IMU_RATE,
    // °C.
    IMU_TEMPERATURE,
    IMU_ERRORS,
    // Seconds.
    BIAS_AGE,
    // °/s.
    BIAS,
    // OBD.
    OBD_STATE,
    OBD_PROTOCOL,
    OBD_ERROR,
    OBD_BAUD,
    // The box.
    FIRMWARE,
    BUILD_DATE,
    CHIP,
    BOARD,
    REVISION,
    ID,
    // KB.
    FLASH_SIZE,
    MAX_IMAGE_SIZE,
    SLOT,
    SLOT_STATE,
    ABILITIES,
    POWER_ONS,
    LAST_EVENT,
  }

  public enum Event
  {
    MANUAL_MODE_CHANGED,
    // The manual mode has been left by itself: GPS is trusted again.
    GPS_BACK,
    // The manual mode has been turned on by itself: GPS is lost or wrong while driving.
    GPS_LOST,
    GPS_SPOOFED,
    GPS_RESTORED,
    // The inertial navigation has left the roads: the car is stopped on the road, the user should mark it.
    ROAD_LOST,
    // The gyroscope turns the car the other way than GPS: the inertial navigation would turn it wrong.
    TURNS_REVERSED,
    // The car speed has stopped coming while the car is followed without GPS. Repeated while it lasts.
    MOTION_SOURCE_STOPPED,
    // The user has tapped the map in the manual mode where there is no road: the car is always on a road.
    MARK_NO_ROAD,
    // The car drives without GPS, but the gyroscope is not calibrated or the sensor box has been moved: the
    // position stands still. Repeated while it lasts.
    NOT_CALIBRATED,
    // The sensor box works with another firmware than the application comes with and can take it now.
    FIRMWARE_UPDATE_AVAILABLE,
    // The update of the firmware of the sensor box has ended.
    FIRMWARE_UPDATE_DONE,
    FIRMWARE_UPDATE_FAILED,
    // The sensor box has been powered on: it is new in the car, or it was taken out and may be put in another
    // way. The user should calibrate it on a level place.
    BOX_CALIBRATION_ADVISED,
    // The box has removed this phone on the request of the user: the car of the box is forgotten.
    THIS_PHONE_REMOVED,
    // GPS has measured a range of the speed table: Status.speedHintRange and getSpeedMilestone() tell which, and what
    // it has completed.
    SPEED_RANGE_CALIBRATED,
    // A run from a standing start is timed: Status.getSprintKind() and the sprint fields tell the result.
    SPRINT_MEASURED,
    // The box has connected after 5 minutes or more without it: a drive starts. LocationHelper starts a new file of
    // the trip log.
    TRIP_STARTED,
    // The sensor box has not proved itself and is not used until the link is made again: the user may have to forget
    // the car and pair the box again.
    BOX_REFUSED,
    // The box has erased everything on the request of the user and restarts as new: the car of the box is
    // forgotten and its system pairing removed.
    BOX_RESET,
    // The box has not reset itself: Status.boxResetError tells why.
    BOX_RESET_FAILED,
    // The tap on the road lost status waited for a GPS fix, which can't place the mark: the next tap on the map does.
    GPS_MARK_FAILED,
    // The tap on the road lost panel has placed the mark by a coarse GPS fix: the place is rough.
    MARK_BY_ROUGH_GPS,
    // The box saw the car drive without this phone: the restored place of the car is rough.
    RESTORE_CAR_ROUGH,
    // The box has taken the end of its assembly: it restarts as a new box, the next assembly box is looked for.
    ASSEMBLY_DONE,
    // The box has not finished its assembly: Status.assemblyError tells why.
    ASSEMBLY_DONE_FAILED,
  }

  // The kinds of the runs from a standing start.
  public enum SprintKind
  {
    TO_100,
    QUARTER_MILE,
  }

  // What the last speed range measured by GPS has completed.
  public enum SpeedMilestone
  {
    RANGE,
    // All of 5-60 km/h.
    CITY,
    // All of 5-100 km/h.
    OUT_OF_TOWN,
    FULL,
  }

  // nogps::Provider.
  static final int PROVIDER_GPS = 0;
  static final int PROVIDER_NETWORK = 1;
  static final int PROVIDER_FUSED = 2;
  static final int PROVIDER_MANUAL = 3;
  static final int PROVIDER_INERTIAL = 4;

  public static final String MANUAL_PROVIDER = "manual";
  public static final String INERTIAL_PROVIDER = "inertial";
  // The speed table ranges, as in SpeedTable of the core.
  public static final int SPEED_TABLE_RANGE_KMH = 10;
  public static final int SPEED_TABLE_MIN_KMH = 5;
  // A range is measured after this distance.
  public static final int SPEED_TABLE_MIN_DISTANCE_M = 300;

  public static int speedTableFromKmh(int range)
  {
    return Math.max(SPEED_TABLE_MIN_KMH, range * SPEED_TABLE_RANGE_KMH);
  }

  public static int speedTableToKmh(int range)
  {
    return (range + 1) * SPEED_TABLE_RANGE_KMH;
  }

  /**
   * Everything the UI shows, taken at once. Filled by the core.
   */
  @Keep
  public static final class Status
  {
    @Keep
    int source;
    // Of the shown position.
    @Keep
    public float accuracyM;
    @Keep
    public boolean manualMode;
    // The next tap on the map shows where the car is.
    @Keep
    public boolean markByTap;
    // The road lost status is tapped and the mark waits for a new GPS fix.
    @Keep
    public boolean gpsMarkWaiting;
    @Keep
    public boolean gpsSpoofed;
    @Keep
    public boolean gpsDisabled;
    @Keep
    int gpsState;
    // The age of the last good GPS position, -1 if there is none.
    @Keep
    public long lastGoodGpsAgeMs;
    // GPS works now, also in the manual mode where it is not used. The accuracy is negative if it doesn't.
    @Keep
    public float workingGpsAccuracyM;
    @Keep
    public float workingNetworkAccuracyM;
    // The position is not from GPS: the user corrects it with the buttons.
    @Keep
    public boolean movedByHand;

    @Keep
    public boolean inertialEnabled;
    @Keep
    public boolean esp32Source;
    // The box of the current car, see getCars(): empty before a box is heard.
    @Keep
    @NonNull
    public String carId = "";
    // Empty if no adapter is chosen.
    @Keep
    public String elm327Address = "";
    // The rest is known while the inertial navigation works.
    @Keep
    public boolean inertialStarted;
    @Keep
    int sourceState;
    @Keep
    int bleState;
    @Keep
    public String deviceName = "";
    // -1 if unknown.
    @Keep
    public int speedKmh = -1;
    @Keep
    public boolean hasCarInfo;
    // The limit of the road the mark is on, the way it goes, in km/h: 0 if there is none, -1 if unknown.
    @Keep
    public int speedLimitKmh = -1;
    // -1 if unknown, 0 if stopped, 1 if running.
    @Keep
    public int engineRunning = -1;
    // The car data: -1 if unknown.
    @Keep
    public int rpm = -1;
    @Keep
    public int boxMillivolts = -1;
    @Keep
    public int elmMillivolts = -1;
    @Keep
    public int ecuMillivolts = -1;
    @Keep
    public boolean voltageMismatch;
    @Keep
    public double speedScale = 1;
    @Keep
    public int speedTableRanges;
    // The ranges of the rough table learned from the roads, it is used while GPS has measured none.
    @Keep
    public int roughSpeedTableRanges;
    // The ranges of the table in use, the rough one while speedTableRanges is 0: the distance driven by the car
    // speed and the ratio, 0 until the range is measured.
    @Keep
    public float[] speedTableCarM = new float[0];
    @Keep
    public float[] speedTableScale = new float[0];
    // The table GPS has measured, without the rough one.
    @Keep
    public float[] gpsSpeedTableCarM = new float[0];
    @Keep
    public float[] gpsSpeedTableScale = new float[0];
    // The bar next to the speed: GPS has not measured the speed of the car. The range it tells about, at
    // Event.SPEED_RANGE_CALIBRATED the one just measured.
    @Keep
    public boolean speedHintShown;
    @Keep
    public int speedHintRange;
    // Accurate GPS measures the speed now.
    @Keep
    public boolean speedHintGps;
    @Keep
    int speedMilestone;
    // The result of the last Event.SPRINT_MEASURED: the trap speed of the quarter mile, the best time of the car of
    // that kind before it, 0 for none, and whether it is faster than that.
    @Keep
    int sprintKind;
    @Keep
    public double sprintSec;
    @Keep
    public int sprintTrapKmh;
    @Keep
    public double sprintBestSec;
    @Keep
    public boolean sprintRecord;
    @Keep
    public double speedLagSec;
    @Keep
    public boolean speedLagMeasured;
    @Keep
    int calibration;
    @Keep
    public int calibrationProgress;
    // The core waits for the car to stand still to calibrate the box, or calibrates it, see nativeCalibrateWhenStill().
    @Keep
    public boolean calibrationArmed;
    // The number of the try of the calibration while armed, 1 first; 0 when not armed.
    @Keep
    public int calibrationTries;
    // The sensor box reports that it stands still.
    @Keep
    public boolean boxStill;
    @Keep
    public boolean hasInertialPosition;
    // The mark waits for the user to put it on a road: the road is lost.
    @Keep
    public boolean roadLost;
    // How many other roads the car may be on after a turn that fitted several: the mark can be switched to them.
    @Keep
    public int otherMarks;
    // The firmware of the ESP32 sensor box, empty until the box tells it.
    @Keep
    @NonNull
    public String boxFirmware = "";
    // The firmware for this box that comes with the application, if the box can take it now; empty otherwise.
    @Keep
    @NonNull
    public String bundledFirmware = "";
    @Keep
    int firmwareUpdate;
    @Keep
    public int firmwareUpdateProgress;
    // Why the update has failed: a code of the box (MOVING, LOW_VOLTAGE etc.) or of the application.
    @Keep
    @NonNull
    public String firmwareUpdateError = "";
    // The user has not seen the offer of bundledFirmware: show it and call nativeFirmwareOfferShown().
    @Keep
    public boolean firmwareOfferPending;
    // The sensor box has been powered on since the user calibrated it.
    @Keep
    public boolean boxCalibrationAdvised;
    // The box is connected and knows its phones: they are listed, removed and added.
    @Keep
    public boolean boxHasPhones;
    // The box has listed its phones in boxPhones.
    @Keep
    public boolean boxPhonesListed;
    @Keep
    @NonNull
    public Phone[] boxPhones = new Phone[0];
    // Another phone has connected to the box first and changes it: this one gets the data only.
    @Keep
    public boolean boxReadOnly;
    // The box is connected and asks to be calibrated: the core does it at a long stop of the car.
    @Keep
    public boolean boxNeedsCalibration;
    @Keep
    int addPhone;
    @Keep
    int peerRole;
    // The name of the phone this one follows, empty if the box doesn't know it.
    @Keep
    @NonNull
    public String peerName = "";
    // The code to enter on the new phone while addPhone is OPEN.
    @Keep
    @NonNull
    public String addPhoneCode = "";
    // The firmware of the box is older than the application drives: only the update is offered for it.
    @Keep
    public boolean boxTooOld;
    // The box has not proved itself and is not used until the link is made again.
    @Keep
    public boolean boxRefused;
    // The refusal is one a new pairing mends: the box has no key of this phone or has another one. The user is
    // offered to forget the car and add it again.
    @Keep
    public boolean boxPairAgain;
    @Keep
    public String boxPairAgainId = "";
    // The error of the box to the last full reset that failed: "BUSY" while another phone changes it.
    @Keep
    @NonNull
    public String boxResetError = "";
    // The assembly mode is on (`?nogps-assembly`): the box is connected without a pairing and nothing of it is kept.
    @Keep
    public boolean assemblyMode;
    // The box connected in the assembly mode, empty until it has told its id.
    @Keep
    @NonNull
    public String assemblyBoxId = "";
    // The error of the box to the last end of the assembly that failed.
    @Keep
    @NonNull
    public String assemblyError = "";
    @Keep
    public int addPhoneSecondsLeft;
    // All the sensor box has told in this connection, in the order of BoxValue: the values with their units, empty if
    // the box sends the field empty. See getBoxValueId().
    @Keep
    int[] boxValueIds = new int[0];
    @Keep
    @NonNull
    public String[] boxValues = new String[0];

    /**
     * The box or the adapter tells the speed of the car: the car is followed by it. Without the car data, e.g. on a
     * parking with the engine stopped, the car stands where it is.
     */
    public boolean hasCarData()
    {
      return inertialStarted && speedKmh >= 0;
    }

    @NonNull
    public PositionSource getSource()
    {
      return PositionSource.values()[source];
    }

    @NonNull
    public GpsState getGpsState()
    {
      return GpsState.values()[gpsState];
    }

    @NonNull
    public SourceState getSourceState()
    {
      return SourceState.values()[sourceState];
    }

    @NonNull
    public BleState getBleState()
    {
      return BleState.values()[bleState];
    }

    @NonNull
    public CalibrationState getCalibration()
    {
      return CalibrationState.values()[calibration];
    }

    @NonNull
    public SpeedMilestone getSpeedMilestone()
    {
      return SpeedMilestone.values()[speedMilestone];
    }

    @NonNull
    public SprintKind getSprintKind()
    {
      return SprintKind.values()[sprintKind];
    }

    @NonNull
    public FirmwareUpdate getFirmwareUpdate()
    {
      return FirmwareUpdate.values()[firmwareUpdate];
    }

    @NonNull
    public BoxValue getBoxValueId(int i)
    {
      return BoxValue.values()[boxValueIds[i]];
    }

    @NonNull
    public AddPhone getAddPhone()
    {
      return AddPhone.values()[addPhone];
    }

    @NonNull
    public PeerRole getPeerRole()
    {
      return PeerRole.values()[peerRole];
    }
  }

  /**
   * A phone paired with the sensor box.
   */
  @Keep
  public static final class Phone
  {
    // The Bluetooth address the box knows the phone by: nativeForgetBoxPhone() takes it.
    @NonNull
    public final String address;
    // The model the phone has told the box, empty if none.
    @NonNull
    public final String name;
    // When it connected the last time, 0 if unknown.
    public final long seenUnixS;
    public final boolean thisPhone;
    // The box takes the commands that change it from this phone, false if not known.
    public final boolean changesBox;

    @Keep
    Phone(@NonNull String address, @NonNull String name, long seenUnixS, boolean thisPhone, boolean changesBox)
    {
      this.address = address;
      this.name = name;
      this.seenUnixS = seenUnixS;
      this.thisPhone = thisPhone;
      this.changesBox = changesBox;
    }
  }

  /**
   * A car is known by the sensor box in it: what the navigation learns about a car is kept for each one.
   */
  @Keep
  public static final class Car
  {
    // The four characters of the name of the box, NoGPS-XXXX.
    @NonNull
    public final String id;
    // Empty until the user names the car.
    @NonNull
    public final String name;
    @NonNull
    public final String firmware;
    // When the box told about itself the last time.
    public final long lastSeenUnixMs;

    @Keep
    Car(@NonNull String id, @NonNull String name, @NonNull String firmware, long lastSeenUnixMs)
    {
      this.id = id;
      this.name = name;
      this.firmware = firmware;
      this.lastSeenUnixMs = lastSeenUnixMs;
    }
  }

  /**
   * A timed run from a standing start, kept for the car.
   */
  @Keep
  public static final class Sprint
  {
    @NonNull
    public final SprintKind kind;
    public final long unixTimeMs;
    public final double sec;
    // The speed at the end of the quarter mile, 0 for 0-100 km/h.
    public final int trapKmh;

    @Keep
    Sprint(int kind, long unixTimeMs, double sec, int trapKmh)
    {
      this.kind = SprintKind.values()[kind];
      this.unixTimeMs = unixTimeMs;
      this.sec = sec;
      this.trapKmh = trapKmh;
    }
  }

  /**
   * A trip rated by the speeding of the driver, see SpeedingMeter in the core.
   */
  @Keep
  public static final class SpeedingTrip
  {
    public final long unixTimeMs;
    public final double ratedKm;
    public final double ratedMin;
    public final int score;
    // The episodes of the bands +20...40, +40...60 and over +60.
    @NonNull
    public final int[] bandCounts;

    @Keep
    SpeedingTrip(long unixTimeMs, double ratedKm, double ratedMin, int score, @NonNull int[] bandCounts)
    {
      this.unixTimeMs = unixTimeMs;
      this.ratedKm = ratedKm;
      this.ratedMin = ratedMin;
      this.score = score;
      this.bandCounts = bandCounts;
    }
  }

  /**
   * How the driver drives: the score over the newest trips, and the trips newest first.
   */
  @Keep
  public static final class DrivingRating
  {
    // False until there is enough rated driving to show the score.
    public final boolean enough;
    public final int score;
    // The rated driving the score is taken over.
    public final double ratedKm;
    @NonNull
    public final int[] bandCounts;
    @NonNull
    public final SpeedingTrip[] trips;

    @Keep
    DrivingRating(boolean enough, int score, double ratedKm, @NonNull int[] bandCounts, @NonNull SpeedingTrip[] trips)
    {
      this.enough = enough;
      this.score = score;
      this.ratedKm = ratedKm;
      this.bandCounts = bandCounts;
      this.trips = trips;
    }
  }

  /**
   * What the platform does for the core.
   */
  @Keep
  interface Delegate {
    /**
     * The accelerometer, and the gyroscope if asked, to {@link #onAccel} and {@link #onGyro}.
     */
    @Keep
    void startMotionSensors(boolean gyroscope);

    @Keep
    void stopMotionSensors();

    /**
     * The ELM327 adapter over Bluetooth SPP: {@link #onElm327Connected} or {@link #onElm327Closed} follows.
     */
    @Keep
    void elm327Connect(@NonNull String address);

    @Keep
    void elm327Write(@NonNull byte[] data);

    @Keep
    void elm327Close();

    /**
     * The ESP32 sensor box over Bluetooth LE: the bytes go to {@link #nativeOnEsp32BleBytes}, the state to
     * {@link #nativeOnEsp32BleState}.
     */
    @Keep
    void esp32BleOpen();

    @Keep
    void esp32BleSend(@NonNull byte[] line);

    /**
     * A piece of a new firmware for the box, written to its characteristic for them.
     */
    @Keep
    void esp32BleSendFirmware(@NonNull byte[] piece);

    @Keep
    void esp32BleClose();

    /**
     * The model of the phone: the sensor box shows it in the list of its phones.
     */
    @Keep
    @NonNull
    String getPhoneName();

    /**
     * The other phone on the box has changed the route, see {@link PeerRouteState#fromNative}. Not called while
     * {@link #nativeIsRouteShared} is off.
     */
    @Keep
    void onPeerRoute(int mode, int router, boolean startPoint, @NonNull double[] lats, @NonNull double[] lons,
                     @NonNull String[] names, @NonNull String senderName);

    /**
     * The position to show and to navigate by.
     */
    @Keep
    void onPosition(@NonNull Location location);

    @Keep
    void onEvent(int event);
  }

  private NoGps() {}

  @UiThread
  static void create(@NonNull Delegate delegate)
  {
    nativeCreate(delegate);
  }

  @UiThread
  static void onLocation(@NonNull Location location, boolean lastKnownNetwork)
  {
    final int provider;
    if (LocationManager.GPS_PROVIDER.equals(location.getProvider()))
      provider = PROVIDER_GPS;
    else if (LocationManager.NETWORK_PROVIDER.equals(location.getProvider()))
      provider = PROVIDER_NETWORK;
    else
      provider = PROVIDER_FUSED;
    final LocationCompatExtractor.Altitude altitude = LocationCompatExtractor.getAltitude(location);
    nativeOnFix(provider, location.getLatitude(), location.getLongitude(), location.getAccuracy(),
                location.hasBearing(), location.getBearing(), LocationCompat.hasBearingAccuracy(location),
                LocationCompat.hasBearingAccuracy(location) ? LocationCompat.getBearingAccuracyDegrees(location) : 0,
                location.hasSpeed(), location.getSpeed(), altitude != null, altitude != null ? altitude.altitude() : 0,
                altitude != null ? altitude.accuracy() : -1, location.getElapsedRealtimeNanos() / 1_000_000,
                location.getTime(), lastKnownNetwork);
  }

  /**
   * @return the location the core has sent to the platform.
   */
  @NonNull
  @Keep
  @SuppressWarnings("unused") // Called from JNI.
  static Location createLocation(int provider, double lat, double lon, float accuracy, boolean hasBearing,
                                 float bearing, boolean hasSpeed, float speed, boolean hasAltitude, double altitude,
                                 float altitudeAccuracy, long elapsedMs, long unixMs)
  {
    final String name = switch (provider)
    {
      case PROVIDER_GPS -> LocationManager.GPS_PROVIDER;
      case PROVIDER_NETWORK -> LocationManager.NETWORK_PROVIDER;
      case PROVIDER_MANUAL -> MANUAL_PROVIDER;
      case PROVIDER_INERTIAL -> INERTIAL_PROVIDER;
      default -> LocationUtils.FUSED_PROVIDER;
    };
    final Location location = new Location(name);
    location.setLatitude(lat);
    location.setLongitude(lon);
    location.setAccuracy(accuracy);
    if (hasBearing)
      location.setBearing(bearing);
    if (hasSpeed)
      location.setSpeed(speed);
    if (hasAltitude)
      location.setAltitude(altitude);
    if (altitudeAccuracy >= 0)
      LocationCompat.setVerticalAccuracyMeters(location, altitudeAccuracy);
    location.setTime(unixMs);
    location.setElapsedRealtimeNanos(elapsedMs * 1_000_000);
    return location;
  }

  @NonNull
  public static Status getStatus()
  {
    final Status status = new Status();
    nativeGetStatus(status);
    return status;
  }

  /// The Organic Maps version the build is based on, "2026.10.27-10", see tools/unix/nogps_version.sh.
  @NonNull
  public static String getUpstreamVersion()
  {
    return BuildConfig.UPSTREAM_VERSION;
  }

  /// "2026.11.08-7-Google (26110807, abcdef12)", with the commit of the build: tells which build it is.
  @NonNull
  public static String getVersion()
  {
    return String.format(Locale.ROOT, "%s (%d, %s)", Config.getVersionName(), Config.getVersionCode(),
                         BuildConfig.GIT_HASH);
  }

  /// "2026.11.08-7-Google (26110807, abcdef12), Organic Maps 2026.10.27-10", in About and the trip log.
  @NonNull
  public static String getFullVersion()
  {
    return getVersion() + ", Organic Maps " + BuildConfig.UPSTREAM_VERSION;
  }

  /// Before Android 12 the box is not found while the location of the phone is switched off: a Bluetooth scan finds
  /// nothing then. The box state is BleState.DISABLED, as with Bluetooth off.
  public static boolean isLocationOffForBox(@NonNull Context context, @NonNull Status status)
  {
    return status.getBleState() == BleState.DISABLED && isLocationOffForBox(context);
  }

  static boolean isLocationOffForBox(@NonNull Context context)
  {
    if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S)
      return false;
    final LocationManager manager = (LocationManager) context.getSystemService(Context.LOCATION_SERVICE);
    return manager != null && !LocationManagerCompat.isLocationEnabled(manager);
  }

  @Nullable
  static Event toEvent(int event)
  {
    final Event[] events = Event.values();
    return event >= 0 && event < events.length ? events[event] : null;
  }

  private static native void nativeCreate(@NonNull Delegate delegate);

  static native void nativeStart();

  static native void nativeStop();

  private static native void nativeOnFix(int provider, double lat, double lon, float accuracy, boolean hasBearing,
                                         float bearing, boolean hasBearingAccuracy, float bearingAccuracy,
                                         boolean hasSpeed, float speed, boolean hasAltitude, double altitude,
                                         float altitudeAccuracy, long elapsedMs, long unixMs, boolean lastKnownNetwork);

  static native void nativeOnGyro(long timestampNs, float x, float y, float z);

  static native void nativeOnAccel(long timestampNs, float x, float y, float z);

  static native void nativeOnElm327Connected();

  static native void nativeOnElm327Bytes(@NonNull byte[] data);

  static native void nativeOnElm327Closed(@NonNull String reason);

  static native void nativeOnEsp32BleBytes(@NonNull byte[] data);

  /**
   * @param state one of the states of {@link Esp32BleTransport}.
   * @param bondLost the pairing is thought lost: STATE_CONNECTED then is a probe that carries nothing until the box is
   *                 heard.
   * @param boxId    the four characters of the name of the box the link is to, null if the box tells none: another id
   *                 in the box's own info refuses it.
   */
  static native void nativeOnEsp32BleState(int state, boolean bondLost, @Nullable String boxId);

  /// The next tap on the map shows where the car is, it ends this: the user has pressed the button for it.
  public static native void nativeSetMarkByTap(boolean armed);

  /// The car is at the point: the mark goes to the nearest road, the map follows the car.
  /// @return false if there is no road near, the core sends MARK_NO_ROAD then.
  public static native boolean nativePlaceMark(double lat, double lon);

  /// The mark goes by the last GPS fix near the car, see nogps::Engine::PlaceMarkByGps().
  /// @return false if GPS can't place it: the caller tells the user and arms the tap with nativeSetMarkByTap().
  public static native boolean nativePlaceMarkByGps();

  public static native void nativeReverseDirection();

  /// Shows the car on the next of the other roads it may be on, see Status.otherMarks.
  public static native void nativeSwitchMark();

  /// Drives a recorded trip again through a navigation of its own and writes its trip log to the file, for
  /// debug builds. The input is made from a trip log by a script, see NoGpsReplay.cpp. Called on the UI thread.
  public static native void nativeReplay(@NonNull String inputPath, @NonNull String outputPath);

  public static native void nativeSetGpsDisabled(boolean disabled);

  public static native void nativeSetInertialNavigationEnabled(boolean enabled);

  public static native void nativeSetElm327Address(@NonNull String address);

  public static native void nativeSetEsp32Source(boolean esp32);

  /**
   * The user has changed the route on this phone: the other phone on the box gets it, see PeerRouteState.
   */
  static native void nativeShareRoute(int mode, int router, boolean startPoint, @NonNull double[] lats,
                                      @NonNull double[] lons, @NonNull String[] names);

  /**
   * The switch "Share the route", on by default. Off, this phone neither sends nor takes routes.
   */
  public static native boolean nativeIsRouteShared();

  public static native void nativeSetRouteShared(boolean shared);

  public static native void nativeCalibrate();

  /**
   * Calibrates the box as soon as the car stands still, see {@link Status#calibrationArmed}. The core disarms itself
   * after the calibration, with a lost link or 2 min without a still car.
   */
  public static native void nativeCalibrateWhenStill();

  /**
   * The user has cancelled the calibration the core started at a long stop: it starts none until the box connects
   * again.
   */
  public static native void nativeDeclineAutoCalibration();

  /**
   * @return the shake of the box in the last 3 s, the oldest first, in percent of the limit under which the box counts
   *         the car still. Empty without a box or with an old firmware.
   */
  @NonNull
  public static native int[] nativeGetBoxShake();

  /**
   * Sends the firmware that comes with the application to the sensor box, see {@link Status#bundledFirmware}.
   */
  public static native void nativeStartFirmwareUpdate();

  public static native void nativeCancelFirmwareUpdate();

  /**
   * The user has been offered the firmware, see {@link Status#firmwareOfferPending}.
   */
  public static native void nativeFirmwareOfferShown();

  public static native void nativeClearSpeedCalibration();

  /**
   * The cars of the user in the order they were added, a car for each box heard.
   */
  @NonNull
  public static native Car[] nativeGetCars();

  /**
   * How the driver drives by the speeding, see DrivingRating.
   */
  @NonNull
  public static native DrivingRating nativeGetDrivingRating();

  /**
   * The timed runs of the current car, newest first.
   */
  @NonNull
  public static native Sprint[] nativeGetSprints();

  /**
   * The timed runs kept for the car, newest first; none for a car that is not there.
   */
  @NonNull
  public static native Sprint[] nativeGetSprints(@NonNull String carId);

  /**
   * No car is added over this many: the user can't add one.
   */
  public static native int nativeGetMaxCars();

  /**
   * The user drives the car: its values are used, the box of the car is looked for.
   */
  public static native void nativeSelectCar(@NonNull String id);

  /**
   * An empty name gives the car its usual name back.
   */
  public static native void nativeRenameCar(@NonNull String id, @NonNull String name);

  /**
   * See LocationHelper.forgetCar(): the box is not connected again either.
   */
  static native void nativeForgetCar(@NonNull String id);

  /**
   * Asks the box of the car for its phones again, see Status.boxPhones.
   */
  public static native void nativeListBoxPhones();

  /**
   * Removes the phone from the box. Removing this phone ends with Event.THIS_PHONE_REMOVED.
   */
  public static native void nativeForgetBoxPhone(@NonNull String address);

  /**
   * Erases all of the box: the phones, the keys, the calibration, the values of the car, the settings. Ends with
   * Event.BOX_RESET, or Event.BOX_RESET_FAILED.
   */
  public static native void nativeFactoryResetBox();

  /**
   * Whether the assembly mode is on, see Status.assemblyMode. The transport asks it when it opens the link.
   */
  public static native boolean nativeIsAssemblyMode();

  /**
   * Tells the box at the bench that its assembly is over: it erases everything and restarts as a new box. Ends with
   * Event.ASSEMBLY_DONE, or Event.ASSEMBLY_DONE_FAILED.
   */
  public static native void nativeFinishAssembly();

  /**
   * Lets the box take a new phone with a new code for two minutes, see Status.addPhone.
   */
  public static native void nativeStartAddPhone();

  /**
   * The code is not shown any more.
   */
  public static native void nativeEndAddPhone();

  private static native void nativeGetStatus(@NonNull Status status);
}
