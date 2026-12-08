#pragma once

#include "map/nogps/box_car_values.hpp"
#include "map/nogps/delegate.hpp"
#include "map/nogps/esp32_source.hpp"
#include "map/nogps/esp32_update.hpp"
#include "map/nogps/gps_return_detector.hpp"
#include "map/nogps/gps_spoofing_detector.hpp"
#include "map/nogps/gyro_calibrator.hpp"
#include "map/nogps/inertial_navigator.hpp"
#include "map/nogps/motion_source.hpp"
#include "map/nogps/potholes.hpp"
#include "map/nogps/scheduler.hpp"
#include "map/nogps/speeding_meter.hpp"
#include "map/nogps/sprint_timer.hpp"
#include "map/nogps/storage.hpp"

#include "geometry/latlon.hpp"

#include "base/thread_checker.hpp"

#include <bitset>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace nogps
{
class Clock;
class MapApi;

enum class PositionSource
{
  None,
  Gps,
  // Cell towers and Wi-Fi.
  Network,
  Manual,
  // Car speed and turns.
  Inertial,
};

/// What GPS is worth now, whether the car follows it or not.
enum class GpsState
{
  // No position from the location services for Engine::kGpsLostMs.
  None,
  // Only Wi-Fi and cell towers, or positions less accurate than Engine::kGpsMaxAccuracyM.
  Coarse,
  // Told by the spoofing detector.
  Spoofed,
  // Good positions not trusted yet after GPS was bad, see GpsReturnDetector, or the satellites are searched after the
  // start.
  Checking,
  Good,
};

/// What the last speed range measured by GPS has completed, see Status::m_speedMilestone.
enum class SpeedMilestone
{
  // A range only.
  Range,
  // All the ranges of 5-60 km/h.
  City,
  // All of 5-100 km/h.
  OutOfTown,
  // All the ranges.
  Full,
};

std::string DebugPrint(PositionSource source);
std::string DebugPrint(GpsState state);
std::string DebugPrint(SpeedMilestone milestone);

/// Everything the UI shows about the navigation without GPS, taken at once.
struct Status
{
  // Where the shown position comes from and its accuracy.
  PositionSource m_source = PositionSource::None;
  double m_accuracyM = 0;
  bool m_manualMode = false;
  // The next tap on the map shows where the car is: the button for it is pressed.
  bool m_markByTap = false;
  // The user has tapped the road lost panel and the last GPS fix is old: the mark waits for the next one, see
  // Engine::PlaceMarkByGps().
  bool m_gpsMarkWaiting = false;
  bool m_gpsSpoofed = false;
  bool m_gpsDisabled = false;
  GpsState m_gpsState = GpsState::None;
  // The age of the last good GPS position, -1 if there is none.
  int64_t m_lastGoodGpsAgeMs = -1;
  // GPS works now, also in the manual mode where it is not used.
  std::optional<double> m_workingGpsAccuracyM;
  std::optional<double> m_workingNetworkAccuracyM;
  // The position is not from GPS: the user corrects it with the buttons.
  bool m_movedByHand = false;
  // The speed limit of the road the car is on, the way it goes, from OpenStreetMap: 0 for none, -1 if unknown.
  int m_speedLimitKmh = -1;

  bool m_inertialEnabled = false;
  bool m_esp32Source = false;
  // The box of the current car, see Engine::GetCars(): empty before a box is heard and with the ELM327 adapter.
  std::string m_carId;
  std::string m_elm327Address;
  // The rest is known while the inertial navigation works.
  bool m_inertialStarted = false;
  SourceState m_sourceState = SourceState::Disconnected;
  // What the platform does to reach the ESP32 sensor box over Bluetooth. BondLost also while it probes a lost pairing
  // with a connection that carries nothing, see Engine::OnEsp32BleState().
  BleState m_bleState = BleState::Off;
  std::string m_deviceName;
  // -1 if unknown.
  int m_speedKmh = -1;
  std::optional<CarInfo> m_carInfo;
  double m_speedScale = 1;
  int m_speedTableRanges = 0;
  // The rough table learned from the roads is used while GPS has measured no range.
  int m_roughSpeedTableRanges = 0;
  // The ranges of the table in use, the rough one while m_speedTableRanges is 0.
  SpeedTable::Ranges m_speedTable{};
  // The ranges GPS has measured, the rough table never: a range is measured when its m_scale is not 0.
  SpeedTable::Ranges m_gpsSpeedTable{};
  // The bar next to the speed tells that GPS has not measured the speed of the car, see Engine::UpdateSpeedHint().
  bool m_speedHintShown = false;
  // The range of the speed the bar tells about. At Event::SpeedRangeCalibrated, the range just measured.
  int m_speedHintRange = 0;
  // Accurate GPS measures the speed now.
  bool m_speedHintGps = false;
  // What the range of the last Event::SpeedRangeCalibrated has completed.
  SpeedMilestone m_speedMilestone = SpeedMilestone::Range;
  // The result of the last Event::SprintMeasured: the trap speed of the quarter mile, the best time of the car of that
  // kind before it, 0 for none, and whether it is faster than that.
  SprintKind m_sprintKind = SprintKind::To100;
  double m_sprintSec = 0;
  int m_sprintTrapKmh = 0;
  double m_sprintBestSec = 0;
  bool m_sprintRecord = false;
  double m_speedLagSec = 0;
  bool m_speedLagMeasured = false;
  CalibrationState m_calibration = CalibrationState::None;
  int m_calibrationProgress = 0;
  // The core waits for the car to stand still to calibrate the box, see Engine::CalibrateWhenStill(): it has not sent
  // the calibration yet or it runs.
  bool m_calibrationArmed = false;
  // The number of the try of the calibration while armed: 1 first, then one more after each time the car has moved,
  // up to Engine::kCalibrateWhenStillMaxFailures. 0 when not armed.
  int m_calibrationTries = 0;
  // The sensor box reports that it stands still.
  bool m_boxStill = false;
  // The box is connected to this phone and asks to be calibrated, see Engine::NeedsBoxCalibration(): the core
  // calibrates it by itself at a long stop.
  bool m_boxNeedsCalibration = false;
  bool m_hasInertialPosition = false;
  // The mark waits for the user to put it on a road: the road is lost. It is to be noticed at once.
  bool m_roadLost = false;
  // How many other roads the car may be on after a turn that fitted several, see InertialNavigator::kMaxMarks: the
  // user can switch the mark to them with SwitchMark().
  int m_otherMarks = 0;

  // The firmware of the ESP32 sensor box, empty until the box tells it.
  std::string m_boxFirmware;
  // All the box has told in this connection, for the page of its values.
  esp32::BoxValues m_boxValues;
  // The firmware for this box that comes with the application, if the box can take it now: it is connected
  // over Bluetooth. Empty otherwise.
  std::string m_bundledFirmware;
  Esp32Update::State m_firmwareUpdate = Esp32Update::State::None;
  int m_firmwareUpdateProgress = 0;
  // Why the update has failed, see Esp32Update::GetError().
  std::string m_firmwareUpdateError;
  // The user has not seen the offer of m_bundledFirmware yet: the event came when the application could not show it.
  // The application shows the offer and calls Engine::FirmwareOfferShown().
  bool m_firmwareOfferPending = false;
  // The sensor box has been powered on since the user calibrated it: it may stand in another way now.
  bool m_boxCalibrationAdvised = false;

  // The box is connected and knows its phones: they are listed, removed and added, see Engine::StartAddPhone().
  bool m_boxHasPhones = false;
  // The phones of the box, nothing until it lists them.
  std::optional<std::vector<esp32::Phone>> m_boxPhones;
  // Another phone has connected to the box first and changes it: the calibration, the firmware update and the phones
  // are for that phone, this one gets the data only.
  bool m_boxReadOnly = false;
  Esp32Source::AddPhone m_addPhone = Esp32Source::AddPhone::None;
  // The code to enter on the new phone while m_addPhone is Open, and how long the box takes it.
  std::string m_addPhoneCode;
  int m_addPhoneSecondsLeft = 0;
  // The firmware of the box is older than esp32::kMinFirmware: it is offered the update (m_bundledFirmware) and
  // nothing else; no data and no car values are taken from it.
  bool m_boxTooOld = false;
  // The box has failed to prove itself and is not used until the link is made again, see Event::BoxRefused.
  bool m_boxRefused = false;
  // The refusal is one that a new pairing mends: the box has no key of this phone, or it has another one. The user is
  // offered to forget the car and add it again.
  bool m_boxPairAgain = false;
  // The id of the refused box while m_boxPairAgain: the car to forget, which may be none of the cars of the phone.
  std::string m_boxPairAgainId;
  // Why the last Event::BoxResetFailed: the error of the box, "BUSY" while another phone changes it, "NOREPLY".
  std::string m_boxResetError;
  // The assembly mode is on, see Engine::SetAssemblyMode(). m_assemblyBoxId is the id of the box connected, empty
  // until it has told it.
  bool m_assemblyMode = false;
  std::string m_assemblyBoxId;
  // Why the last Event::AssemblyDoneFailed: the error of the box, "NOREPLY".
  std::string m_assemblyError;

  // The phone that changes the box leads the place, the other one follows it: it shows the place of the leader and
  // sends its corrections. None without the ability of the box or with one phone.
  PeerRole m_peerRole = PeerRole::None;
  // The name of the phone that leads while this one follows, empty if the box doesn't know it.
  std::string m_peerName;
};

/// Navigation without GPS: it chooses the position to show from GPS, cell towers, the marks of the user and the
/// inertial navigation. GPS jammed or spoofed is detected and the manual mode is turned on by itself, and left when
/// GPS is trusted again. Runs on the GUI thread.
class Engine : private InertialNavigator::Listener
{
public:
  // The manual position is re-sent to the core periodically, otherwise the location is treated as lost.
  static int64_t constexpr kManualRepeatIntervalMs = 5000;
  // Taps on the map are not precise, so the core matches a manual position to the route within this radius.
  static double constexpr kManualAccuracyM = 50;
  // The car stands on a road, not between houses, but a farther road is not the road the user means.
  static double constexpr kManualSnapRadiusM = 30;
  // A tap on the road lost panel places the mark by GPS: the mark snaps to a road within the fix accuracy clamped
  // to the manual snap radius and kGpsMarkMaxSnapM. A fix less accurate than kGpsMarkMaxAccuracyM is rough: it is
  // taken only when it is more accurate than the mark may be, and the user is told.
  static double constexpr kGpsMarkMaxAccuracyM = 300;
  static double constexpr kGpsMarkMaxSnapM = 100;
  // The place restored at the start is this rough when the box has seen the car drive without a phone: how far it
  // went is not known, the recorded starts were 0.6 to 9.7 km off. When the box tells the distance (DROVE), the place
  // is as rough as it was plus that distance.
  static double constexpr kDroveWithoutPhoneAccuracyM = 1000;
  // A road going another way is a crossing road: the car is on it, but it does not drive along it.
  static double constexpr kMaxRoadBearingDiffDeg = 45;
  // A point of the route closer than this to a road is on it, and goes along it within the angle.
  static double constexpr kRoadCheckRadiusM = 3;
  static double constexpr kMaxAlongRoadDiffDeg = 30;
  // Closer to the previous position, the side the car has turned to is not known.
  static double constexpr kMinTurnDistanceM = 5;
  // The position stopped at a turn is not moved further: the car can turn to another street there.
  // It is moved again after the car has really left the turn by this distance.
  static double constexpr kShiftBlockRadiusM = 10;
  static double constexpr kMinShiftM = 0.5;
  // A position without updates for longer than this is shown as lost.
  static int64_t constexpr kPositionStaleMs = 30'000;
  // The fused provider mixes GPS with cell towers and Wi-Fi: less accurate positions are from the network.
  static double constexpr kFusedSatelliteMaxAccuracyM = 30;
  // A position closer to the route than this is considered on the route even if it is very accurate.
  static double constexpr kMinOffRouteDistanceM = 50;
  // A position set by the user lies on the axis of the route if the car is on the route. The core keeps the
  // car on the route ahead of a farther one: it moves along the route forward only, and the car would be
  // shown ahead of the mark, e.g. after a mark behind the previous one. The route is rebuilt from it then.
  static double constexpr kManualOffRouteDistanceM = 10;
  // A car driving along a road farther than this from the route for this long has left the route, see
  // LeaveRouteIfBesideIt(). Two roads side by side are farther apart, a mark on the road of the route is
  // nearer: it is on the line of the route.
  static double constexpr kBesideRouteM = 15;
  static int64_t constexpr kBesideRouteMs = 2000;
  // A mark this near to the route is on its road.
  static double constexpr kOnRouteRoadM = 3;
  // The inertial mark is the search pivot only while it is more accurate than this, see IsPositionTrusted().
  static double constexpr kSearchPivotMaxAccuracyM = 500;
  // Trusted GPS positions are preferred over the inertial ones while they are this fresh. GPS gives a
  // position every second, so it is lost after a missed one.
  static int64_t constexpr kGpsFreshMs = 2000;
  // Without the inertial navigation a longer pause of GPS is waited for while navigating: the manual mode
  // needs a mark from the user.
  static int64_t constexpr kGpsLostMs = 5000;
  // The first GPS position after the start takes longer: the satellites are searched.
  static int64_t constexpr kGpsFirstFixMs = 15'000;
  // GPS farther than this from the inertial position following it is spoofed or broken: the inertial
  // position is calculated for a second only since the previous GPS position.
  static double constexpr kMaxGpsInertialDiffM = 30;
  // A less accurate GPS position is jammed, the inertial navigation is better.
  static double constexpr kGpsMaxAccuracyM = 30;
  // GPS farther from the roads than this plus its accuracy is led away by a spoofer, after several positions
  // in a row: a single one can be noise.
  static double constexpr kMaxGpsOffRoadM = 20;
  static int constexpr kOffRoadGpsCount = 3;
  // The car speed errors are a few percent, they are measured by accurate GPS only.
  static double constexpr kSpeedTableGpsMaxAccuracyM = 10;
  static double constexpr kOffRoadMinSpeedMps = 5;
  // The inertial navigation is considered active while its positions are used this recently.
  static int64_t constexpr kInertialActiveMs = 1000;
  // Old positions (e.g. the last known one after a provider restart) tell nothing about the car now.
  static int64_t constexpr kGpsMaxAgeMs = 5000;
  // A tap on the road lost panel with an old fix waits this long for a new one, e.g. while the app comes back from the
  // background and location restarts, and checks for it this often.
  static int64_t constexpr kGpsMarkWaitMs = 6000;
  static int64_t constexpr kGpsMarkPollMs = 200;
  // The state is written to the log every second while the car drives, so a drive can be analysed afterwards.
  static int64_t constexpr kTripLogIntervalMs = 1000;
  // After the user moves the mark by hand the position is not trusted for the rating this long: it may be anywhere.
  static int64_t constexpr kRatingAfterHandMoveMs = 10'000;
  // The trip that goes on is saved after every this many seconds of rated driving, besides each episode it ends.
  static double constexpr kSpeedingSaveEveryS = 60;
  // A standing car fills the log with the same lines: hours a day at home and at traffic lights. After a stop, and
  // after the position source or the box changes, the state is still written every second for this long: the car
  // reports its speed late, and the stop is seen.
  static int64_t constexpr kTripLogStandTailMs = 5000;
  // Then once in this time, to show that the application runs and what it has: nogps_replay.py tells by these lines
  // how long the car with the box connected has stood, and nogps_log.py splits the phone standing at a pause of
  // the TRIP lines of 60 s.
  static int64_t constexpr kTripLogStandIntervalMs = 30'000;
  // GPS of a standing car gives 0-1 km/h.
  static double constexpr kTripLogMovingGpsKmh = 3;
  // A walker or a cyclist is slower: the search puts the places ahead first only for a faster one.
  static double constexpr kSearchAheadMinKmh = 12;
  // A box that connects this long or more after the link to it has ended, or after the launch, starts a new file of
  // the trip log, see Event::TripStarted: the pause nogps_log.py ends a trip at. A Bluetooth dropout and a short stop
  // don't: the box sleeps a minute after the engine stops.
  static int64_t constexpr kTripFileLinkGapMs = 300'000;
  // GPS gives a position every second, a longer pause means it is lost.
  static int64_t constexpr kGpsStatusMaxAgeMs = 10'000;
  // GPS works when it gives a position every second, every 3 while the map does not follow it. The fused provider
  // of Android repeats the cell tower and Wi-Fi positions as accurate ones every 6: without GPS in the phone on
  // October 14 they were 3 m accurate, and the user was told that GPS was back.
  static int64_t constexpr kGpsStatusMaxGapMs = 4000;
  // Cell tower positions come once in several seconds.
  static int64_t constexpr kNetworkStatusMaxAgeMs = 60'000;
  // The road of the speed limit: the mark is on it, GPS within its accuracy, a road farther is another one.
  static double constexpr kSpeedLimitRoadM = 20;
  // The trusted position is saved not more often than this.
  static int64_t constexpr kSaveTrustedIntervalMs = 30'000;
  // The place of a driving car is saved not more often than this, of a standing one at once: the car is left where
  // it stands. A car that has moved less than this in a second stands.
  static int64_t constexpr kSaveCarIntervalMs = 10'000;
  static double constexpr kCarStandsM = 1;
  // The stopped car speed is told repeatedly: a message is easily missed while driving.
  static int64_t constexpr kMotionSourceWarningIntervalMs = 30'000;
  // The gyroscope not calibrated is told about when the car drives this fast for this long: the sensor box needs
  // a couple of seconds after it wakes up.
  static int constexpr kNotCalibratedSpeedKmh = 10;
  static int64_t constexpr kNotCalibratedDelayMs = 5000;
  // The car must stand still within this time after the user has asked to calibrate the box.
  static int64_t constexpr kCalibrateWhenStillTimeoutMs = 120'000;
  /// The box reports every failed calibration as the car moving: a still car that keeps failing is a bad mounting.
  static int constexpr kCalibrateWhenStillMaxFailures = 5;
  static int64_t constexpr kCalibrateWhenStillIntervalMs = 200;
  // An unknown speed (no OBD answer) this soon after a known one above 0 is a car that drives, not one that stands.
  static int64_t constexpr kAutoCalibrateDrivingHoldMs = 30'000;
  // The bar of the speed calibration slides out after this long at a speed GPS has not measured, and stays this long
  // after the speed leaves for a measured one or slows down below SpeedTable::kMinSpeedKmh: 49-51 km/h doesn't make
  // it flicker. GPS measures the speed now if it was good for that this recently.
  static int64_t constexpr kSpeedHintDelayMs = 1200;
  static int64_t constexpr kSpeedHintLingerMs = 5000;
  static int64_t constexpr kSpeedHintGpsMs = 3000;
  // The milestones of the speed table: the ranges of 5-60 and 5-100 km/h.
  static int constexpr kCitySpeedRanges = 6;
  static int constexpr kOutOfTownSpeedRanges = 10;
  // A new firmware is offered when the sensor box has been heard for this long: it tells the car speed by then.
  static int64_t constexpr kFirmwareOfferDelayMs = 5000;
  // Two power-ons of the sensor box are the same one if their times differ less than this and this part of the
  // time the box has worked since: it sleeps most of its time, and its clock is not exact then.
  static int64_t constexpr kSamePowerOnMs = 30'000;
  static double constexpr kBoxClockError = 0.1;
  // The follower takes a place of the leader in the manual mode if its own differs by more than this: the same box
  // gives both the same way, so the places differ only after a tap or a road the other phone has chosen.
  static double constexpr kPeerMinDiffM = 10;

  Engine(Delegate & delegate, MapApi & map, Storage & storage, Clock const & clock, Scheduler & scheduler);
  ~Engine() override;

  /// Starts and stops with the location updates of the platform.
  void Start();
  void Stop();
  bool IsActive() const { return m_active; }

  /// A position from the platform: GPS, cell towers or both mixed.
  void OnFix(Fix const & fix);
  /// The compass of the phone, degrees: it is only written to the log of a drive, to see if it can tell the way the
  /// car looks when GPS has not told it.
  void OnCompass(double headingDeg, double accuracyDeg);
  /// The last known network position at the start: GPS is verified against it before a fresh one comes.
  void OnLastKnownNetworkFix(Fix const & fix);

  // The sensors of the phone, Android axes and units: rad/s counter-clockwise, m/s² with the reaction to gravity.
  void OnGyro(int64_t timestampNs, double x, double y, double z);
  void OnAccel(int64_t timestampNs, double x, double y, double z);
  void OnElm327Connected();
  void OnElm327Bytes(std::string_view data);
  void OnElm327Closed(std::string const & reason);
  // The ESP32 sensor box over Bluetooth LE, see Delegate::Esp32BleOpen().
  void OnEsp32BleBytes(std::string_view bytes);
  /// `bondLost`: see Esp32Source::OnBleState().
  /// `boxId`: see Esp32Source::OnBleState().
  void OnEsp32BleState(BleState state, bool bondLost = false, std::string const & boxId = {});

  bool IsManualMode() const { return m_manualMode; }
  void SetManualMode(bool enabled);
  /// Puts the car on the road at the position, e.g. tapped on the map. Works only in the manual mode.
  /// \param by who puts the car there, for the by= of the log line, see PutMark().
  /// \returns false if there is no road at the position: the car is always on a road.
  bool SetManualLocation(ms::LatLon const & position, char const * by = "user");
  /// The next tap on the map shows where the car is, see PlaceMarkByTap(): the user has pressed the button for it.
  void SetMarkByTap(bool armed);
  bool IsMarkByTap() const { return m_markByTap; }
  /// The user has tapped the map to show where the car is. The car is followed from there without GPS, in the
  /// manual mode, which is left by itself when GPS is trusted again. Ends SetMarkByTap().
  /// \returns false if there is no road at the position.
  bool PlaceMarkByTap(ms::LatLon const & position);
  /// The user has tapped the road lost panel: the mark goes to the road nearest the last GPS fix along the car's
  /// heading, if the fix is fresh and trusted, however far from the mark. A coarse fix needs the mark to be less
  /// accurate than it, and Event::MarkByRoughGps tells the user; the tap on the map stays armed to correct it.
  /// The platform tells the user and arms SetMarkByTap() when it fails, the log tells which condition.
  /// When the fix is old or there is none, e.g. location has just restarted, it waits up to kGpsMarkWaitMs for a new
  /// one: Status::m_gpsMarkWaiting is on, and a refusal then arms SetMarkByTap() here and tells Event::GpsMarkFailed.
  /// \returns false if GPS can't place the mark, true if it did or waits for a fix.
  bool PlaceMarkByGps();
  /// Moves the position along the route, or along the road if there is no route, e.g. when the calculated
  /// position lags behind the car. The position never leaves the road and stops at the closest crossing.
  /// \param distanceM meters to move forward, negative to move back.
  /// \returns the distance the position was moved by, 0 if it can not be moved.
  double ShiftPosition(double distanceM);
  /// \returns true if the position has stopped at a turn and must not be moved that way until the car
  /// leaves the turn: the car can take another street there.
  /// \param forward true for the direction of the movement, false for the opposite one.
  bool IsShiftBlocked(bool forward);
  /// Turns the car around on its road: the car looks one of the two ways of the road, the user chooses the
  /// other one.
  void ReverseDirection();
  /// Shows the car on the next of the other roads it may be on, see Status::m_otherMarks, and rebuilds the route
  /// from there. The road it was shown on stays one of them.
  void SwitchMark();
  /// Ignores GPS as if it were jammed: the user drives by the sensor box where GPS works. It is kept after a
  /// restart, the map shows the choice.
  void SetGpsDisabled(bool disabled);

  /// The user has changed the route on this phone (set, edited, started or ended it): the other phone on the box gets
  /// the state, see PeerRoute. A route that the platform builds again, a stop that is passed, an arrival and a route
  /// restored at launch are not changes of the user. Nothing is sent without another phone on the box, with the switch
  /// off or while the platform takes a state of the other phone, see Delegate::OnPeerRoute().
  void ShareRoute(PeerRouteState const & state);
  /// The switch "Share the route", on by default. Off, this phone neither sends nor applies routes: the shared place
  /// is not affected.
  bool IsRouteShared() const;
  void SetRouteShared(bool shared);
  /// "ACTION |name| ms=<unix ms> |sentence|" in the trip log: what the routing of the user does, written with the
  /// clock of the engine as the routing library can't reach it. See RoutingManager::SetRouteLogListener().
  void LogRouteAction(std::string_view name, std::string const & sentence) const;

  /// A box not set up before is searched and saved once it is heard: the app closed in the search has no box.
  void SetInertialNavigationEnabled(bool enabled);
  bool IsInertialNavigationEnabled() const;
  void SetElm327Address(std::string const & address);
  /// Chooses where the car movement comes from: the ESP32 sensor box or the phone with an ELM327 adapter.
  void SetEsp32Source(bool esp32);
  void Calibrate();
  /// Calibrates the box as soon as it reports that the car stands still, see Status::m_calibrationArmed. If the car
  /// moves during the calibration, it starts again when the car is still. It stops when the box is not connected, is
  /// changed by another phone, or for kCalibrateWhenStillTimeoutMs without a still car. Nothing happens for a box
  /// that can't be calibrated now.
  void CalibrateWhenStill();
  void CancelCalibrateWhenStill();
  /// The user has cancelled the calibration the core started by itself: it doesn't start another until the box
  /// connects again.
  void DeclineAutoCalibration();
  /// The box is connected to this phone, this phone can change it, and it was never calibrated, or the calibration has
  /// failed, or the box was powered on since, see Event::BoxCalibrationAdvised.
  bool NeedsBoxCalibration();
  /// \returns the shake of the box in the last 3 s, the oldest first, in percent of the limit under which the box
  /// counts the car still. Empty without a box or with an old firmware. Cheap: the user interface polls it while it
  /// shows the shake.
  std::vector<int> GetBoxShake() const;
  /// Forgets the car speed errors, e.g. after new tyres.
  void ClearSpeedCalibration();

  /// The cars of the user, a car for each sensor box heard. What is learned about a car and where it was left is kept
  /// for each one. The box that connects tells the car: until it does, the car heard the last time is the current one.
  std::vector<Car> GetCars() const { return m_cars.GetCars(); }
  /// \returns the timed runs of the current car, newest first, see SprintTimer.
  std::vector<Sprint> GetSprints() const;
  /// \returns the timed runs kept for the car, newest first; empty for a car that is not there.
  std::vector<Sprint> GetSprints(std::string const & carId) const;
  /// \returns how the driver drives by the speeding over the newest trips, the trips of the phone newest first, see
  /// SpeedingMeter. The trip that goes on is among them.
  DrivingRating GetDrivingRating() const;
  /// The user drives the car, e.g. two boxes are near: the platform connects to its box if it is near too.
  void SelectCar(std::string const & id);
  /// An empty name gives the car its usual name back.
  void RenameCar(std::string const & id, std::string const & name);
  /// Forgets the car and what is learned about it. Without cars left the box is not looked for.
  void ForgetCar(std::string const & id);
  /// The cars left somewhere, other than the current one: its place is where the position is.
  std::vector<Car> GetParkedCars() const;
  /// Called when GetParkedCars() may have changed, e.g. to draw them on the map.
  void SetParkedCarsListener(std::function<void()> listener) { m_parkedCarsListener = std::move(listener); }

  /// Keeps the potholes in the file and loads them from it. Without a file they are kept while the engine lives.
  void SetPotholesFile(std::string const & path);
  /// The potholes the car has hit, see PotholeDetector.
  std::vector<Pothole> const & GetPotholes() const { return m_potholes.Get(); }
  /// Called when GetPotholes() has changed, e.g. to draw them on the map.
  void SetPotholesListener(std::function<void()> listener) { m_potholesListener = std::move(listener); }

  /// The firmwares of the ESP32 sensor box that come with the application: the box should work with the one
  /// for it, the application is tested with it.
  void SetFirmwares(std::vector<Firmware> firmwares);

  /// Asks the box of the car for its phones again, see Status::m_boxPhones.
  void ListBoxPhones();
  /// Removes the phone from the box. Removing this phone ends with Event::ThisPhoneRemoved.
  void ForgetBoxPhone(std::string const & address);
  /// Lets the box take a new phone with a new code for two minutes, see Status::m_addPhone.
  void StartAddPhone();
  /// The code is not shown any more. The box takes it until its time ends.
  void EndAddPhone();
  /// Erases all of the box, FACTORY_RESET: the phones, the keys, the calibration, the values of the car, the settings.
  /// The box answers and restarts as new: Event::BoxReset, or Event::BoxResetFailed. Only the phone that changes the
  /// box can do it.
  void FactoryResetBox();
  /// Turns the assembly mode on or off, `?nogps-assembly` in the search bar. In it the box that advertises the assembly
  /// flag is connected without a pairing or a proof, and nothing of it is kept: no car, no key, no values. Not saved:
  /// the application starts without it. The link to the box is made again by the rule of the mode.
  void SetAssemblyMode(bool on);
  bool IsAssemblyMode() const override { return m_assemblyMode; }
  /// Tells the box at the bench that its assembly is over, ASSEMBLY_DONE: Event::AssemblyDone, or
  /// Event::AssemblyDoneFailed. Only in the assembly mode.
  void FinishAssembly();
  /// Sends the firmware of Status::m_bundledFirmware to the box.
  void StartFirmwareUpdate();
  void CancelFirmwareUpdate();
  /// The user has been offered the firmware, see Status::m_firmwareOfferPending.
  void FirmwareOfferShown();

  /// \returns true if the position arrow must show the car direction instead of the compass.
  bool IsCarHeadingShown() const;

  Status GetStatus();
  /// The mark is a good place to sort the search results from: GPS is Good, or the inertial mark is on a road that is
  /// not lost and is more accurate than kSearchPivotMaxAccuracyM. Several possible marks don't matter: they lie within
  /// the accuracy.
  bool IsPositionTrusted() const;
  /// \returns the heading of the car in degrees clockwise from north while it drives and the heading is known: the
  /// search puts the places ahead before the ones behind.
  std::optional<double> GetMovingCarBearing() const;
  /// The whole state of the navigation in a line. It is written to the log every second, the same on every
  /// platform, so a drive can be analysed afterwards.
  std::string GetTripLine();

private:
  // InertialNavigator::Listener overrides:
  void OnInertialLocation(Fix const & fix) override;
  void OnRoadLost() override;
  void OnTurnsReversed() override;
  void OnMarkSwitched() override;
  void OnBoxHeard(std::string const & id, std::string const & firmware) override;
  std::string GetBoxAuthKey(std::string const & id, bool & confirmed) override;
  void OnBoxAuthKey(std::string const & id, std::string const & key, bool confirmed) override;
  void OnBoxCarValues(std::map<std::string, std::string> const & values) override;
  void OnBoxCarWritten(std::string const & key, std::string const & value, std::string const & error) override;
  void OnBoxFactoryReset(std::string const & error) override;
  void OnBoxAssemblyDone(std::string const & error) override;
  void OnThisPhoneRemoved() override;
  void OnBoxRefused() override;
  void OnBoxStopping() override;
  /// The link to the box is made or has ended: one made after kTripFileLinkGapMs without it starts a trip.
  void OnBoxLink(bool linked);
  void OnSprint(SprintTimer::Result const & result) override;
  void OnBoxDroveWithoutPhone(double distanceM) override;
  void OnPeerPlace(PeerPlace const & place) override;
  void OnPeerRoute(PeerRouteState const & state, std::string const & senderName) override;
  bool IsPeerRouteShared() const override { return IsRouteShared(); }
  void OnJolt(double joltMs2, int speedKmh) override;

  static PositionSource SourceOf(Fix const & fix);
  int64_t AgeMs(Fix const & fix) const;
  // Returns the time since the moment, the longest one if it hasn't happened.
  int64_t MsSince(std::optional<int64_t> timeMs) const;
  int64_t GetGpsSilenceMs() const;
  GpsState GetGpsState() const;
  bool IsGpsBack(Fix const & gps);
  bool IsSpeedTableGps(Fix const & gps);
  std::optional<double> GetCarSpeedMps() const;
  bool AgreesWithInertial(Fix const & gps) const;
  bool ContradictsInertial(Fix const & gps) const;
  bool IsOffRoadWhileDriving(Fix const & gps);
  bool IsNearRoad(Fix const & gps);
  bool IsAlongRoad(ms::LatLon const & position, double bearingDeg);
  std::optional<RoadPoint> SnapMarkToRoad(ms::LatLon const & position, std::optional<double> bearingDeg, double radiusM,
                                          std::optional<Fix> const & turnedFrom);
  /// The road the car is put on by a mark at the position, nothing if there is none.
  /// \param heading the way the car looks, nothing if it is not known.
  std::optional<RoadPoint> FindMarkRoad(ms::LatLon const & position, std::optional<double> heading,
                                        double radiusM = kManualSnapRadiusM);
  /// \param by who places the mark: "user" or "tap" for the user on the map, "gps_mark" for the GPS tap of the road
  /// lost panel, "peer" for the place of the other phone, "core" for a place the core guesses itself. The manual mode
  /// is already on when the panel or the peer places the mark, so SetManualMode() writes no line and the by= of this
  /// one is the only way the tools tell a tap of the user from the rest.
  /// \param told see InertialNavigator::SetMarkOnRoad().
  void PutMark(ms::LatLon const & position, RoadPoint const & road, char const * by,
               double accuracyM = kManualAccuracyM, bool told = true);
  void EnterManualModeByItself(std::string const & reason);
  void CheckGpsLost();
  void CheckMotionSourceStopped();
  void CheckNotCalibrated();
  /// Sends the calibration to the box when the car stands still, ends the wait. Called while the user waits.
  void CheckCalibrateWhenStill();
  /// Calibrates the box by itself as soon as it needs it and the car doesn't drive. Called every second.
  void CheckAutoCalibration();
  /// Shows the bar of the speed calibration while the car speed comes from the box at a speed GPS has not measured, and
  /// tells Event::SpeedRangeCalibrated when GPS has measured a range. Called every second.
  void UpdateSpeedHint();
  void CheckFirmwareUpdate();
  void DropFirmwareOffer();
  void CheckBoxCalibration();
  /// \returns the firmware for the connected sensor box, nullptr if there is none or the box can't take it now.
  Firmware const * FindBoxFirmware();
  void OnGpsSpoofingChanged(bool spoofed);
  // The same with what has switched it, for the trip log: "user" for the public ones.
  void SetManualMode(bool enabled, char const * by);
  void SetGpsDisabled(bool disabled, char const * by);
  /// "MAPS ms=<unix ms> version=260714" in the trip log: the maps the trip is driven on.
  void LogMapsVersion() const;
  void RebuildRouteIfOffRoute(Fix const & fix);
  void LeaveRouteIfBesideIt(Fix const & inertial);
  void SaveTrustedPosition();
  void RestoreTrustedPosition();
  /// \param now true to save a driving car too, e.g. when the location updates stop.
  void SaveCarPosition(bool now);
  /// Shows the car where it was left before the app was closed: it is not known otherwise until GPS or the user
  /// tells it.
  /// \param otherCar the car shown where it was left is not the car of the box, which was left elsewhere.
  void RestoreCarPosition(bool otherCar = false);
  /// The storage is of another car now: what is learned about the car and where it was left are of that car.
  void OnCarChanged();
  /// Shows the car where its storage tells it was left, if it stands where the start has put it or is not shown yet.
  /// \returns true if it is shown there.
  bool MoveParkedCar();
  void OnParkedCarsChanged();
  /// Where a pothole hit now is: the trusted GPS position or the mark on a road, nothing otherwise.
  std::optional<ms::LatLon> GetPotholePlace() const;
  /// Writes the values of the car the phone has changed to its box, see BoxCarValues.
  /// \param now at once, else not more often than BoxCarValues::kSaveIntervalMs.
  void SaveBoxCarValues(bool now);
  /// \param distanceSinceFixM, accuracyM see InertialNavigator::SetPosition().
  void StartInertialAtMark(double distanceSinceFixM = 0, double accuracyM = DeadReckoning::kBaseAccuracyM);
  void StartInertialNavigation();
  /// The box searched for has sent its data: it is set up.
  void SaveHeardBox();
  bool IsInertialActive() const;
  std::optional<double> GetCarBearing() const;
  int GetSpeedLimitKmh();
  void ShowCarHeading();
  bool IsCarFollowedApart() const;
  void NotifyLocationUpdated();
  enum class GpsMarkTry
  {
    Placed,
    // No fix or an old one: a new one may place it.
    Stale,
    Refused,
  };
  GpsMarkTry TryPlaceMarkByGps();
  void WaitForGpsMark();
  void StopWaitingForGpsMark();
  /// GPS gives a position every second, and the map moves the mark to a new one in 0.2 s: it would jump and stand.
  /// Between GPS positions the car is shown by the inertial navigation, which continues from every good GPS position.
  /// GPS stays the position of the engine.
  void ShowBetweenGpsPositions(Fix const & inertial);
  /// \returns the time of a position shown after the GPS one by the clock of GPS: the clock of the phone differs from
  /// it, and the core moves the mark by the times of the positions, see extrapolation::Extrapolator.
  int64_t UnixTimeAfterGps(int64_t timeMs) const;
  void ApplyManualLocation();
  void BlockShift(bool forward, ms::LatLon const & at);
  // Remembers the position as the last good one of GPS. Returns whether it is good.
  bool TrackWorkingGps(Fix const & location);
  std::optional<Fix> GetWorkingGps() const;
  std::optional<Fix> GetWorkingNetwork() const;
  PositionSource GetPositionSource() const;
  void LogTrip();
  // Rates the second of driving that LogTrip() writes.
  void RateSpeeding();
  bool IsMarkTrusted() const;
  /// \returns the trips of the phone, the oldest first, the one that goes on is the last.
  std::vector<SpeedingTrip> GetSpeedingTrips() const;
  void LogSpeeding(std::vector<SpeedingEpisode> const & episodes);
  void SaveSpeeding();
  void CloseSpeedingTrip();
  // The car drives by the box or by GPS.
  bool IsCarMoving() const;
  // Logs the change of the position source, of the GPS signal, of the box and of its Bluetooth link.
  /// \returns whether the position source or the box has changed.
  bool LogStateChanges();
  void Notify(Event event);
  /// \returns the box if the inertial navigation uses it.
  Esp32Source * GetBox();
  /// Tells the other phone on the box where the car is, if the role of this phone does, see PeerSync.
  /// \param source see esp32::Peer::m_source.
  void SharePlace(PeerTrigger trigger, char source, Fix const & place);
  void SharePlaceByTimer();
  /// Shows the place of the other phone as if the user had marked it.
  void ApplyPeerPlace(PeerPlace const & place);

  Delegate & m_delegate;
  MapApi & m_map;
  std::function<void()> m_parkedCarsListener;
  std::function<void()> m_potholesListener;
  PotholeDetector m_potholeDetector;
  PotholeStore m_potholes;
  std::string m_potholesFile;
  // The storage of the application with the values of the current car: m_storage.
  CarStorage m_cars;
  Storage & m_storage;
  Clock const & m_clock;
  Scheduler & m_scheduler;

  bool m_active = false;
  // The position passed to the platform the last time.
  std::optional<Fix> m_savedLocation;
  // The position shown the last time: m_savedLocation, or the car between GPS positions.
  std::optional<ms::LatLon> m_shownPosition;
  // The fix the engine was stopped with, e.g. in the background: the car may drive on without the phone. A mark is
  // this one while its place is the same and the user has not set a mark since: a fix of the same place is not new.
  std::optional<Fix> m_markAtStop;
  // In the manual mode GPS is ignored (it is jammed or spoofed) and the position is set by the user.
  bool m_manualMode = false;
  bool m_gpsDisabled = false;
  // A box is searched for and not saved until it is heard.
  bool m_boxSearched = false;
  // The box is connected over Bluetooth, and when it stopped to be: the creation of the engine before it ever was.
  bool m_boxLinked = false;
  int64_t m_boxLinkEndedMs;
  std::optional<Fix> m_manualLocation;
  // The next tap on the map shows where the car is.
  bool m_markByTap = false;
  // The last position set by the user.
  int64_t m_manualSetTimeMs = 0;
  // The last GPS position good enough to be used. It is kept in the manual mode too, where GPS is not used,
  // to tell the user that GPS works again.
  std::optional<Fix> m_lastGoodGps;
  // Since the good GPS position before it.
  int64_t m_lastGoodGpsGapMs = std::numeric_limits<int64_t>::max();
  // The last positions as the platform gave them, also not trusted or ignored: the log of a drive has them to
  // compare the shown position with. The satellites alone, and mixed with Wi-Fi and cell towers: iOS has only
  // the mix, Android may have both.
  std::optional<Fix> m_rawGps;
  std::optional<Fix> m_rawFused;
  struct Compass
  {
    double m_headingDeg = 0;
    double m_accuracyDeg = 0;
    int64_t m_timeMs = 0;
  };
  std::optional<Compass> m_compass;
  // After the manual mode the next real position must replace the manual one, even if it is less accurate.
  bool m_acceptNextLocation = false;
  // The source of the last position passed to the core, used to check the route when the source changes.
  PositionSource m_lastPositionSource = PositionSource::None;
  // The turns the position has stopped at, nothing if the position can be moved that way.
  std::optional<ms::LatLon> m_shiftStopForward;
  std::optional<ms::LatLon> m_shiftStopBack;

  // The values of the car on its box. The navigator writes them when it stops: it is destroyed before them.
  BoxCarValues m_boxCarValues{m_cars, m_clock};
  // The car of the box this link is to, empty when the box is over kMaxCars and is no car of ours.
  std::string m_boxHeardId;
  // The error of the last FACTORY_RESET that failed.
  std::string m_boxResetError;
  // The assembly mode is on, see SetAssemblyMode(). Not saved: the app starts without it.
  bool m_assemblyMode = false;
  // The error of the last ASSEMBLY_DONE that failed.
  std::string m_assemblyError;
  // The box has told that the engine of the car is stopped: it sleeps in a minute.
  bool m_boxEngineStopped = false;
  std::unique_ptr<InertialNavigator> m_inertial;
  std::optional<int64_t> m_lastTrustedGpsMs;
  // The last trusted GPS position by its own time, see Fix::m_timeMs: the inertial navigation continues from it.
  std::optional<int64_t> m_lastTrustedGpsTimeMs;
  int64_t m_savedTrustedTimeMs = 0;
  // The manual mode is on because there was no position at all, the user hasn't placed the car yet.
  bool m_manualForNoPosition = false;
  // The manual mode shows the car where it was left while GPS was trusted, until the first good GPS position.
  bool m_manualUntilGps = false;
  // The place of the car last saved, without the time, and when; where the car was a second ago.
  std::string m_savedCar;
  std::optional<int64_t> m_carSavedMs;
  // Where the car was shown at the start as it was left: another car connecting is shown where it was left instead.
  std::optional<ms::LatLon> m_parkedAt;
  std::optional<ms::LatLon> m_carSecondAgo;
  // When the manual mode was left: GPS was ignored in it, so it is waited for anew.
  std::optional<int64_t> m_manualLeftMs;
  // GPS positions off the roads in a row.
  int m_offRoadGpsCount = 0;
  // The start of the location updates.
  int64_t m_startTimeMs = 0;
  std::optional<int64_t> m_lastInertialUsedMs;
  // Since when the car has driven along a road beside the route.
  std::optional<int64_t> m_besideRouteSinceMs;
  // The mark has been on the road of the route since the route was left by a car beside it: a route that
  // does not start from the road of the car is not rebuilt again and again.
  bool m_wasOnRouteRoad = true;
  // When the last position of the platform was shown: the positions between GPS ones go on from it since then.
  int64_t m_fixShownMs = 0;
  // The speed limit at the shown position, it is looked up once per position.
  struct SpeedLimit
  {
    ms::LatLon m_position;
    std::optional<double> m_bearingDeg;
    int m_kmh = -1;
  };
  std::optional<SpeedLimit> m_speedLimit;
  // Positions shown between GPS positions in the last second, for the trip log.
  int m_positionsBetweenGps = 0;
  // When the last TRIP line was written, and when the car last drove or a state changed, see kTripLogStandTailMs.
  std::optional<int64_t> m_tripLoggedMs;
  std::optional<int64_t> m_tripEverySecondMs;
  // What the log says about the states now, to log their changes.
  struct LoggedState
  {
    std::string m_source;
    std::string m_gps;
    std::string m_box;
    std::string m_ble;
    std::string m_peer;
  };
  LoggedState m_loggedState;
  // The motion source of the inertial navigation gave the car speed, the user is told when it stops.
  bool m_motionSourceWorked = false;
  std::optional<int64_t> m_motionSourceWarnedMs;
  // Since when the car drives with the gyroscope not calibrated, and when the user was told about it.
  std::optional<int64_t> m_notCalibratedSinceMs;
  std::optional<int64_t> m_notCalibratedWarnedMs;
  // The bar of the speed calibration, see UpdateSpeedHint(): since when the car drives at a speed GPS has not measured,
  // and since when it doesn't while the bar is shown.
  bool m_speedHintShown = false;
  int m_speedHintRange = 0;
  std::optional<int64_t> m_speedHintSinceMs;
  std::optional<int64_t> m_speedHintLeftMs;
  SpeedMilestone m_speedMilestone = SpeedMilestone::Range;
  // The ranges GPS had measured at the last check, nothing after the start and when the table is taken from elsewhere:
  // a range the table had is not told as measured.
  std::optional<std::bitset<SpeedTable::kRanges>> m_measuredSpeedRanges;
  // When IsSpeedTableGps() was true the last time.
  std::optional<int64_t> m_speedTableGpsMs;
  // The trips closed before the one that goes on, the oldest first. Read from the storage at the first rated second.
  std::optional<std::vector<SpeedingTrip>> m_speedingTrips;
  SpeedingMeter m_speedingMeter;
  double m_speedingSavedRatedS = 0;
  // When the user moved the mark or shifted the position by hand the last time.
  std::optional<int64_t> m_userMovedMs;
  // The last timed run, see Status::m_sprintKind.
  Sprint m_lastSprint;
  double m_lastSprintBestSec = 0;
  bool m_lastSprintRecord = false;

  std::vector<Firmware> m_firmwares;
  Esp32Update::State m_firmwareUpdateState = Esp32Update::State::None;
  // The firmware of the box and of the application the user was asked about, not to ask again.
  std::string m_offeredFirmware;
  bool m_firmwareOfferPending = false;
  // Since when the box is known, and if the car has driven since: the update is offered before a trip, not at
  // a traffic light.
  std::optional<int64_t> m_boxKnownSinceMs;
  bool m_drivenWithBox = false;
  // The last calibration of the box by the user that is taken into account.
  std::optional<int64_t> m_boxCalibratedMs;
  // The box has been powered on, the user is to be told when the car stands.
  bool m_boxCalibrationAdvicePending = false;

  GpsSpoofingDetector m_spoofingDetector;
  GpsReturnDetector m_gpsReturnDetector;
  // Tells when GPS has worked long enough to measure the car speed errors by it.
  GpsReturnDetector m_speedTableGpsDetector;
  std::optional<Fix> m_networkLocation;

  Timer m_manualRepeatTimer;
  Timer m_gpsMarkWaitTimer;
  bool m_gpsMarkWaiting = false;
  int64_t m_gpsMarkWaitStartMs = 0;
  Timer m_peerTimer;
  // The place is set by the other phone: it is not told to it again.
  bool m_applyingPeer = false;
  Timer m_tripLogTimer;
  Timer m_calibrateTimer;
  // Since when the car is waited to stand still, and whether the box calibrates now.
  int64_t m_calibrateWaitMs = 0;
  bool m_calibrationSent = false;
  int m_calibrationFailures = 0;
  bool m_calibrationArmed = false;
  // The calibration was armed by CheckAutoCalibration(), not by the user: it ends when the car moves.
  bool m_calibrationAuto = false;
  // CheckAutoCalibration() has armed the calibration during the current stop: it doesn't arm again until the car moves.
  bool m_autoCalibrateTried = false;
  // When CheckAutoCalibration() last saw a speed above 0.
  int64_t m_lastDrivingMs = std::numeric_limits<int64_t>::min() / 2;
  // The user has cancelled the automatic calibration: it waits for the box to connect again.
  bool m_autoCalibrateCancelled = false;
  // The platform forgets the car on Event::ThisPhoneRemoved and Event::BoxReset: not while the box is being read.
  Timer m_phoneRemovedTimer;
  // Apart from the one above, so that one event does not replace the other.
  Timer m_boxResetTimer;
  Timer m_assemblyTimer;

  ThreadChecker m_threadChecker;
};
}  // namespace nogps
