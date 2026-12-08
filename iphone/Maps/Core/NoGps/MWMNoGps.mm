#import "MWMNoGps.h"
#import "MWMLocationManager.h"
#import "MWMRoutePoint.h"
#import "MWMRouter.h"
#import "SwiftBridge.h"

#import <CoreApi/AppInfo.h>
#include <CoreApi/Framework.h>
#import <CoreApi/Logger.h>

#include "map/nogps/clock.hpp"
#include "map/nogps/delegate.hpp"
#include "map/nogps/engine.hpp"

#include "geometry/mercator.hpp"

#include "base/logging.hpp"

#include <memory>

NSNotificationName const MWMNoGpsEventNotification = @"MWMNoGpsEventNotification";
NSString * const MWMNoGpsEventKey = @"event";

namespace
{
NSData * ToData(std::string const & bytes)
{
  return [NSData dataWithBytes:bytes.data() length:bytes.size()];
}

/// The iOS part of the navigation without GPS: the car movement comes from the ESP32 sensor box only, over Bluetooth
/// LE. The phone with an ELM327 adapter is not offered: iOS has no Bluetooth SPP for the adapters.
class NoGpsDelegate : public nogps::Delegate
{
public:
  void StartMotionSensors(bool) override {}
  void StopMotionSensors() override {}

  void Elm327Connect(std::string const &) override {}
  void Elm327Write(std::string const &) override {}
  void Elm327Close() override {}

  void Esp32BleOpen() override { [m_esp32 open]; }
  void Esp32BleSend(std::string const & line) override { [m_esp32 send:ToData(line)]; }
  void Esp32BleSendFirmware(std::string const & piece) override { [m_esp32 sendFirmware:ToData(piece)]; }
  void Esp32BleClose() override { [m_esp32 close]; }
  std::string GetPhoneName() override { return AppInfo.sharedInfo.deviceModel.UTF8String; }

  void OnPeerRoute(nogps::PeerRouteState const & state, std::string const & senderName) override
  {
    NSMutableArray<MWMRoutePoint *> * points = [NSMutableArray arrayWithCapacity:state.m_points.size()];
    for (auto const & point : state.m_points)
    {
      m2::PointD const mercatorPoint = mercator::FromLatLon(point.m_position);
      [points addObject:[[MWMRoutePoint alloc] initWithCGPoint:CGPointMake(mercatorPoint.x, mercatorPoint.y)
                                                         title:@(point.m_name.c_str())
                                                      subtitle:@""
                                                          type:MWMRoutePointTypeIntermediate
                                             intermediateIndex:0]];
    }
    [MWMRouter applyPeerRouteWithMode:static_cast<MWMNoGpsRouteMode>(state.m_mode)
                               router:state.m_router
                           startPoint:state.m_startPoint
                               points:points
                           senderName:@(senderName.c_str())];
  }

  bool IsBoxPairing() const { return m_esp32.isPairing; }
  void ForgetBoxes() { [m_esp32 forgetKnownBoxes]; }
  void ForgetBox(NSString * carId) { [m_esp32 forgetBox:carId]; }
  bool IsBoxNearby(NSString * carId) const { return [m_esp32 isBoxNearby:carId]; }
  void SearchNewBox(bool newOnly) { [m_esp32 searchNewBox:newOnly]; }
  void RetryBox() { [m_esp32 retry]; }

  void OnPosition(nogps::Fix const & fix) override
  {
    CLLocationCoordinate2D const coordinate = CLLocationCoordinate2DMake(fix.m_position.m_lat, fix.m_position.m_lon);
    CLLocation * location =
        [[CLLocation alloc] initWithCoordinate:coordinate
                                      altitude:fix.m_altitudeM.value_or(0)
                            horizontalAccuracy:fix.m_accuracyM
                              verticalAccuracy:fix.m_altitudeM ? fix.m_altitudeAccuracyM.value_or(0) : -1
                                        course:fix.m_bearingDeg.value_or(-1)
                                         speed:fix.m_speedMps.value_or(-1)
                                     timestamp:[NSDate dateWithTimeIntervalSince1970:fix.m_unixTimeMs / 1000.0]];
    bool const fromGps = fix.m_provider == nogps::Provider::Gps || fix.m_provider == nogps::Provider::Fused;
    [MWMLocationManager onNoGpsPosition:location fromGps:fromGps];
  }

  void OnEvent(nogps::Event event) override
  {
    // Here and not in an observer: the core logs the calibration of the car right after the event.
    if (event == nogps::Event::TripStarted)
      [Logger startTrip];
    [NSNotificationCenter.defaultCenter postNotificationName:MWMNoGpsEventNotification
                                                      object:nil
                                                    userInfo:@{
                                                      MWMNoGpsEventKey: @(static_cast<NSInteger>(event))
                                                    }];
  }

private:
  Esp32BleTransport * m_esp32 = [[Esp32BleTransport alloc] init];
};

NoGpsDelegate & Delegate()
{
  static NoGpsDelegate delegate;
  return delegate;
}

nogps::Engine & Engine()
{
  static nogps::Engine * engine = nullptr;
  if (!engine)
  {
    engine = &GetFramework().CreateNoGps(Delegate());
    // The box is the only source of the car movement on iOS.
    if (!engine->GetStatus().m_esp32Source)
      engine->SetEsp32Source(true);
  }
  return *engine;
}

std::optional<double> NonNegative(double value)
{
  if (value < 0)
    return {};
  return value;
}
}  // namespace

@interface MWMNoGpsBoxValueItem ()

- (instancetype)initWithKind:(MWMNoGpsBoxValue)kind value:(NSString *)value;

@end

@implementation MWMNoGpsBoxValueItem

- (instancetype)initWithKind:(MWMNoGpsBoxValue)kind value:(NSString *)value
{
  self = [super init];
  if (self)
  {
    _kind = kind;
    _value = value;
  }
  return self;
}

@end

@interface MWMNoGpsSprint ()

- (instancetype)initWithSprint:(nogps::Sprint const &)sprint;

@end

@implementation MWMNoGpsSprint

- (instancetype)initWithSprint:(nogps::Sprint const &)sprint
{
  self = [super init];
  if (self)
  {
    _kind = static_cast<MWMNoGpsSprintKind>(sprint.m_kind);
    _date = [NSDate dateWithTimeIntervalSince1970:sprint.m_unixTimeMs / 1000.0];
    _sec = sprint.m_sec;
    _trapKmh = sprint.m_trapKmh;
  }
  return self;
}

@end

namespace
{
NSArray<NSNumber *> * BandCountsToObjC(std::array<int, 3> const & counts)
{
  return @[@(counts[0]), @(counts[1]), @(counts[2])];
}
}  // namespace

@interface MWMNoGpsSpeedingTrip ()

- (instancetype)initWithTrip:(nogps::SpeedingTrip const &)trip;

@end

@implementation MWMNoGpsSpeedingTrip

- (instancetype)initWithTrip:(nogps::SpeedingTrip const &)trip
{
  self = [super init];
  if (self)
  {
    _date = [NSDate dateWithTimeIntervalSince1970:trip.m_unixTimeMs / 1000.0];
    _ratedKm = trip.m_ratedM / 1000;
    _ratedMinutes = trip.m_ratedS / 60;
    _score = trip.GetScore();
    _bandCounts = BandCountsToObjC(trip.GetBandCounts());
  }
  return self;
}

@end

@interface MWMNoGpsDrivingRating ()

- (instancetype)initWithRating:(nogps::DrivingRating const &)rating;

@end

@implementation MWMNoGpsDrivingRating

- (instancetype)initWithRating:(nogps::DrivingRating const &)rating
{
  self = [super init];
  if (self)
  {
    _enough = rating.m_enough;
    _score = rating.m_score;
    _ratedKm = rating.m_ratedKm;
    _bandCounts = BandCountsToObjC(rating.m_bandCounts);
    NSMutableArray<MWMNoGpsSpeedingTrip *> * trips = [NSMutableArray array];
    for (auto const & trip : rating.m_trips)
      [trips addObject:[[MWMNoGpsSpeedingTrip alloc] initWithTrip:trip]];
    _trips = trips;
  }
  return self;
}

@end

@interface MWMNoGpsCar ()

- (instancetype)initWithCar:(nogps::Car const &)car;

@end

@implementation MWMNoGpsCar

- (instancetype)initWithCar:(nogps::Car const &)car
{
  self = [super init];
  if (self)
  {
    _carId = @(car.m_id.c_str());
    _name = @(car.m_name.c_str());
    _firmware = @(car.m_firmware.c_str());
    if (car.m_lastSeenUnixMs > 0)
      _lastSeen = [NSDate dateWithTimeIntervalSince1970:car.m_lastSeenUnixMs / 1000.0];
  }
  return self;
}

@end

@interface MWMNoGpsPhone ()

- (instancetype)initWithPhone:(nogps::esp32::Phone const &)phone;

@end

@implementation MWMNoGpsPhone

- (instancetype)initWithPhone:(nogps::esp32::Phone const &)phone
{
  self = [super init];
  if (self)
  {
    _address = @(phone.m_address.c_str());
    _name = @(phone.m_name.c_str());
    if (phone.m_seenUnixS > 0)
      _lastSeen = [NSDate dateWithTimeIntervalSince1970:phone.m_seenUnixS];
    _thisPhone = phone.m_thisPhone;
    _changesBox = phone.m_changesBox;
  }
  return self;
}

@end

@interface MWMNoGpsStatus ()

- (instancetype)initWithStatus:(nogps::Status const &)status;

@end

@implementation MWMNoGpsStatus

- (instancetype)initWithStatus:(nogps::Status const &)status
{
  self = [super init];
  if (self)
  {
    _source = static_cast<MWMNoGpsPositionSource>(status.m_source);
    _accuracyM = status.m_accuracyM;
    _manualMode = status.m_manualMode;
    _markByTap = status.m_markByTap;
    _gpsMarkWaiting = status.m_gpsMarkWaiting;
    _gpsSpoofed = status.m_gpsSpoofed;
    _gpsDisabled = status.m_gpsDisabled;
    _gpsState = static_cast<MWMNoGpsGpsState>(status.m_gpsState);
    _lastGoodGpsAge = status.m_lastGoodGpsAgeMs < 0 ? -1 : status.m_lastGoodGpsAgeMs / 1000.0;
    _workingGpsAccuracyM = status.m_workingGpsAccuracyM.value_or(-1);
    _workingNetworkAccuracyM = status.m_workingNetworkAccuracyM.value_or(-1);
    _movedByHand = status.m_movedByHand;
    _speedLimitKmh = status.m_speedLimitKmh;
    _inertialEnabled = status.m_inertialEnabled;
    _carId = @(status.m_carId.c_str());
    _inertialStarted = status.m_inertialStarted;
    _sourceState = static_cast<MWMNoGpsSourceState>(status.m_sourceState);
    _bleState = static_cast<MWMNoGpsBleState>(status.m_bleState);
    _deviceName = @(status.m_deviceName.c_str());
    _speedKmh = status.m_speedKmh;
    _hasCarInfo = status.m_carInfo.has_value();
    auto const car = status.m_carInfo.value_or(nogps::CarInfo());
    _engineRunning = car.m_engineRunning ? static_cast<NSInteger>(*car.m_engineRunning) : -1;
    _rpm = car.m_rpm;
    _boxMillivolts = car.m_boxMillivolts;
    _elmMillivolts = car.m_elmMillivolts;
    _ecuMillivolts = car.m_ecuMillivolts;
    _voltageMismatch = car.m_voltageMismatch;
    _speedScale = status.m_speedScale;
    _speedTableRanges = status.m_speedTableRanges;
    _roughSpeedTableRanges = status.m_roughSpeedTableRanges;
    NSMutableArray<NSNumber *> * carM = [NSMutableArray arrayWithCapacity:status.m_speedTable.size()];
    NSMutableArray<NSNumber *> * scale = [NSMutableArray arrayWithCapacity:status.m_speedTable.size()];
    for (auto const & range : status.m_speedTable)
    {
      [carM addObject:@(range.m_carM)];
      [scale addObject:@(range.m_scale)];
    }
    _speedTableCarM = carM;
    _speedTableScale = scale;
    NSMutableArray<NSNumber *> * gpsCarM = [NSMutableArray arrayWithCapacity:status.m_gpsSpeedTable.size()];
    NSMutableArray<NSNumber *> * gpsScale = [NSMutableArray arrayWithCapacity:status.m_gpsSpeedTable.size()];
    for (auto const & range : status.m_gpsSpeedTable)
    {
      [gpsCarM addObject:@(range.m_carM)];
      [gpsScale addObject:@(range.m_scale)];
    }
    _gpsSpeedTableCarM = gpsCarM;
    _gpsSpeedTableScale = gpsScale;
    _speedHintShown = status.m_speedHintShown;
    _speedHintRange = status.m_speedHintRange;
    _speedHintGps = status.m_speedHintGps;
    _speedMilestone = static_cast<MWMNoGpsSpeedMilestone>(status.m_speedMilestone);
    _sprintKind = static_cast<MWMNoGpsSprintKind>(status.m_sprintKind);
    _sprintSec = status.m_sprintSec;
    _sprintTrapKmh = status.m_sprintTrapKmh;
    _sprintBestSec = status.m_sprintBestSec;
    _sprintRecord = status.m_sprintRecord;
    _speedLagSec = status.m_speedLagSec;
    _speedLagMeasured = status.m_speedLagMeasured;
    _calibration = static_cast<MWMNoGpsCalibrationState>(status.m_calibration);
    _calibrationProgress = status.m_calibrationProgress;
    _calibrationArmed = status.m_calibrationArmed;
    _calibrationTries = status.m_calibrationTries;
    _boxStill = status.m_boxStill;
    _firmwareOfferPending = status.m_firmwareOfferPending;
    _boxCalibrationAdvised = status.m_boxCalibrationAdvised;
    _hasInertialPosition = status.m_hasInertialPosition;
    _roadLost = status.m_roadLost;
    _otherMarks = status.m_otherMarks;
    _boxFirmware = @(status.m_boxFirmware.c_str());
    _bundledFirmware = @(status.m_bundledFirmware.c_str());
    _firmwareUpdate = static_cast<MWMNoGpsFirmwareUpdate>(status.m_firmwareUpdate);
    _firmwareUpdateProgress = status.m_firmwareUpdateProgress;
    _firmwareUpdateError = @(status.m_firmwareUpdateError.c_str());
    NSMutableArray<MWMNoGpsBoxValueItem *> * boxValues = [NSMutableArray arrayWithCapacity:status.m_boxValues.size()];
    for (auto const & [kind, value] : status.m_boxValues)
      [boxValues addObject:[[MWMNoGpsBoxValueItem alloc] initWithKind:static_cast<MWMNoGpsBoxValue>(kind)
                                                                value:@(value.c_str())]];
    _boxValues = boxValues;
    _boxHasPhones = status.m_boxHasPhones;
    if (status.m_boxPhones)
    {
      NSMutableArray<MWMNoGpsPhone *> * phones = [NSMutableArray arrayWithCapacity:status.m_boxPhones->size()];
      for (auto const & phone : *status.m_boxPhones)
        [phones addObject:[[MWMNoGpsPhone alloc] initWithPhone:phone]];
      _boxPhones = phones;
    }
    _boxReadOnly = status.m_boxReadOnly;
    _boxNeedsCalibration = status.m_boxNeedsCalibration;
    _peerRole = static_cast<MWMNoGpsPeerRole>(status.m_peerRole);
    _peerName = @(status.m_peerName.c_str());
    _addPhone = static_cast<MWMNoGpsAddPhone>(status.m_addPhone);
    _addPhoneCode = @(status.m_addPhoneCode.c_str());
    _addPhoneSecondsLeft = status.m_addPhoneSecondsLeft;
    _boxTooOld = status.m_boxTooOld;
    _boxRefused = status.m_boxRefused;
    _boxPairAgain = status.m_boxPairAgain;
    _boxPairAgainId = @(status.m_boxPairAgainId.c_str());
    _boxResetError = @(status.m_boxResetError.c_str());
    _assemblyMode = status.m_assemblyMode;
    _assemblyBoxId = @(status.m_assemblyBoxId.c_str());
    _assemblyError = @(status.m_assemblyError.c_str());
  }
  return self;
}

@end

@implementation MWMNoGps

static CLLocation * lastPlatformLocation;

+ (void)onLocation:(CLLocation *)location
{
  static nogps::SystemClock const clock;
  lastPlatformLocation = location;
  NSTimeInterval const age = -location.timestamp.timeIntervalSinceNow;
  nogps::Fix fix;
  // CoreLocation mixes GPS with Wi-Fi and cell towers, the core tells them apart by the accuracy.
  fix.m_provider = nogps::Provider::Fused;
  fix.m_position = {location.coordinate.latitude, location.coordinate.longitude};
  fix.m_accuracyM = location.horizontalAccuracy;
  fix.m_bearingDeg = NonNegative(location.course);
  fix.m_bearingAccuracyDeg = NonNegative(location.courseAccuracy);
  fix.m_speedMps = NonNegative(location.speed);
  if (location.verticalAccuracy >= 0)
  {
    fix.m_altitudeM = location.altitude;
    fix.m_altitudeAccuracyM = location.verticalAccuracy;
  }
  fix.m_timeMs = clock.NowMs() - static_cast<int64_t>(age * 1000);
  fix.m_unixTimeMs = static_cast<int64_t>(location.timestamp.timeIntervalSince1970 * 1000);
  Engine().OnFix(fix);
}

+ (CLLocation *)lastPlatformLocation
{
  return lastPlatformLocation;
}

+ (void)onHeading:(CLHeading *)heading
{
  Engine().OnCompass(heading.trueHeading >= 0 ? heading.trueHeading : heading.magneticHeading, heading.headingAccuracy);
}

+ (void)start
{
  // A log file of the day goes on over runs, maybe of another build: each run tells its version.
  LOG(LINFO, ("NonGPS Maps", AppInfo.sharedInfo.fullVersion.UTF8String));
  Engine().Start();
}

+ (void)stop
{
  Engine().Stop();
}

+ (MWMNoGpsStatus *)status
{
  auto status = Engine().GetStatus();
  // The core doesn't know about the pairing: iOS doesn't tell it, see Esp32BleTransport.isPairing.
  if (Delegate().IsBoxPairing())
    status.m_bleState = nogps::BleState::Pairing;
  return [[MWMNoGpsStatus alloc] initWithStatus:status];
}

+ (void)setMarkByTap:(BOOL)armed
{
  Engine().SetMarkByTap(armed);
}

+ (BOOL)placeMarkAt:(CLLocationCoordinate2D)coordinate
{
  // The framework calls the engine, which is created by the first call to it.
  Engine();
  return GetFramework().PlaceNoGpsMark(mercator::FromLatLon(coordinate.latitude, coordinate.longitude));
}

+ (BOOL)placeMarkByGps
{
  Engine();
  return GetFramework().PlaceNoGpsMarkByGps();
}

+ (void)reverseDirection
{
  Engine().ReverseDirection();
}

+ (void)switchMark
{
  Engine().SwitchMark();
}

+ (void)setGpsDisabled:(BOOL)disabled
{
  Engine().SetGpsDisabled(disabled);
}

+ (void)shareRouteWithMode:(MWMNoGpsRouteMode)mode
                    router:(NSInteger)router
                startPoint:(BOOL)startPoint
                    points:(NSArray<MWMRoutePoint *> *)points
{
  nogps::PeerRouteState state;
  state.m_mode = static_cast<nogps::RouteMode>(mode);
  state.m_router = static_cast<int>(router);
  state.m_startPoint = startPoint;
  for (MWMRoutePoint * point in points)
    state.m_points.push_back({ms::LatLon(point.latitude, point.longitude), point.title.UTF8String});
  Engine().ShareRoute(state);
}

+ (BOOL)isRouteShared
{
  return Engine().IsRouteShared();
}

+ (void)setRouteShared:(BOOL)shared
{
  Engine().SetRouteShared(shared);
}

+ (void)setInertialNavigationEnabled:(BOOL)enabled
{
  Engine().SetInertialNavigationEnabled(enabled);
}

+ (void)forgetBox
{
  Engine().SetInertialNavigationEnabled(false);
  Delegate().ForgetBoxes();
}

+ (void)retryBox
{
  Delegate().RetryBox();
}

+ (NSArray<MWMNoGpsCar *> *)cars
{
  NSMutableArray<MWMNoGpsCar *> * cars = [NSMutableArray array];
  for (auto const & car : Engine().GetCars())
    [cars addObject:[[MWMNoGpsCar alloc] initWithCar:car]];
  return cars;
}

+ (MWMNoGpsDrivingRating *)drivingRating
{
  return [[MWMNoGpsDrivingRating alloc] initWithRating:Engine().GetDrivingRating()];
}

+ (NSArray<MWMNoGpsSprint *> *)sprints
{
  NSMutableArray<MWMNoGpsSprint *> * sprints = [NSMutableArray array];
  for (auto const & sprint : Engine().GetSprints())
    [sprints addObject:[[MWMNoGpsSprint alloc] initWithSprint:sprint]];
  return sprints;
}

+ (NSArray<MWMNoGpsSprint *> *)sprintsOfCar:(NSString *)carId
{
  NSMutableArray<MWMNoGpsSprint *> * sprints = [NSMutableArray array];
  for (auto const & sprint : Engine().GetSprints(carId.UTF8String))
    [sprints addObject:[[MWMNoGpsSprint alloc] initWithSprint:sprint]];
  return sprints;
}

+ (NSInteger)maxCars
{
  return nogps::CarStorage::kMaxCars;
}

+ (void)selectCar:(NSString *)carId
{
  Engine().SelectCar(carId.UTF8String);
}

+ (void)renameCar:(NSString *)carId name:(NSString *)name
{
  Engine().RenameCar(carId.UTF8String, name.UTF8String);
}

+ (void)forgetCar:(NSString *)carId
{
  Delegate().ForgetBox(carId);
  Engine().ForgetCar(carId.UTF8String);
  // A box found later is new, even this one after a reset.
  if (Engine().GetCars().empty())
    Delegate().ForgetBoxes();
}

+ (void)listBoxPhones
{
  Engine().ListBoxPhones();
}

+ (void)forgetBoxPhone:(NSString *)address
{
  Engine().ForgetBoxPhone(address.UTF8String);
}

+ (void)factoryResetBox
{
  Engine().FactoryResetBox();
}

+ (BOOL)isAssemblyMode
{
  return Engine().IsAssemblyMode();
}

+ (void)finishAssembly
{
  Engine().FinishAssembly();
}

+ (void)startAddPhone
{
  Engine().StartAddPhone();
}

+ (void)endAddPhone
{
  Engine().EndAddPhone();
}

+ (BOOL)isBoxNearby:(NSString *)carId
{
  return Delegate().IsBoxNearby(carId);
}

+ (void)searchNewBox:(BOOL)newOnly
{
  Delegate().SearchNewBox(newOnly);
}

+ (void)calibrate
{
  Engine().Calibrate();
}

+ (void)calibrateWhenStill
{
  Engine().CalibrateWhenStill();
}

+ (void)declineAutoCalibration
{
  Engine().DeclineAutoCalibration();
}

+ (NSArray<NSNumber *> *)boxShake
{
  auto const shake = Engine().GetBoxShake();
  NSMutableArray<NSNumber *> * result = [NSMutableArray arrayWithCapacity:shake.size()];
  for (int const value : shake)
    [result addObject:@(value)];
  return result;
}

+ (void)clearSpeedCalibration
{
  Engine().ClearSpeedCalibration();
}

+ (void)startFirmwareUpdate
{
  Engine().StartFirmwareUpdate();
}

+ (void)firmwareOfferShown
{
  Engine().FirmwareOfferShown();
}

+ (void)cancelFirmwareUpdate
{
  Engine().CancelFirmwareUpdate();
}

+ (void)onEsp32BleBytes:(NSData *)data
{
  Engine().OnEsp32BleBytes({static_cast<char const *>(data.bytes), data.length});
}

+ (void)onEsp32BleState:(MWMNoGpsBleState)state bondLost:(BOOL)bondLost boxId:(nullable NSString *)boxId
{
  Engine().OnEsp32BleState(static_cast<nogps::BleState>(state), bondLost, boxId ? boxId.UTF8String : std::string());
}

@end
