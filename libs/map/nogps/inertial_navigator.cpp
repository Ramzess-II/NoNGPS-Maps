#include "map/nogps/inertial_navigator.hpp"

#include "map/nogps/clock.hpp"
#include "map/nogps/esp32_source.hpp"
#include "map/nogps/geo.hpp"
#include "map/nogps/log_line.hpp"
#include "map/nogps/phone_motion.hpp"
#include "map/nogps/road_walker.hpp"
#include "map/nogps/roads.hpp"
#include "map/nogps/storage.hpp"
#include "map/nogps/turn_matcher.hpp"

#include "base/assert.hpp"
#include "base/logging.hpp"
#include "base/math.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace nogps
{
InertialNavigator::InertialNavigator(Delegate & delegate, Scheduler & scheduler, Clock const & clock, Storage & storage,
                                     Roads & roads, Listener & listener)
  : m_delegate(delegate)
  , m_scheduler(scheduler)
  , m_clock(clock)
  , m_storage(storage)
  , m_roads(roads)
  , m_listener(listener)
  , m_direction(m_clock, m_speedLag, m_boxAccelSpeed, [this](int turned) { MoveStartSegment(turned); },
                [this]() { ForgetWay(); })
{}

InertialNavigator::~InertialNavigator()
{
  Stop();
}

void InertialNavigator::Start()
{
  if (m_started)
  {
    // A restart with the car moving, e.g. another source, does not end the turn.
    bool const turning = m_turning;
    Stop();
    m_turning = turning;
  }
  m_started = true;
  // The source may have changed: a sensor box with another gyroscope or the phone.
  m_turnSignChecker = {};
  m_bendMatcher = {};
  m_gentleBendMatcher = BendMatcher(GentleBendParams());
  bool const esp32 = m_storage.IsEsp32Source();
  MotionSource::Listener & listener = *this;
  if (esp32)
  {
    auto source = std::make_unique<Esp32Source>(m_delegate, m_scheduler, m_clock, listener);
    m_esp32 = source.get();
    m_source = std::move(source);
  }
  else
  {
    std::optional<std::string> address;
    if (auto const saved = m_storage.Get<std::string>(Storage::kElm327Address, ""); !saved.empty())
      address = saved;
    auto source = std::make_unique<PhoneMotion>(m_delegate, m_scheduler, m_clock, address, listener);
    m_phone = source.get();
    m_source = std::move(source);
  }
  m_source->Start();
  // The accelerometer goes to the trip log with any source.
  m_accelLog.Reset();
  m_gyroLog.Reset();
  RestoreCalibration();
  // The phone may be put into the holder another way. The box stays in its place: what is learned about it goes on.
  m_phoneAccelSpeed.Reset();
  ResetLag();
  m_direction.Reset();
  m_direction.ForgetLastBack();
  m_standRotation.clear();
  m_unheardStand.reset();
  m_delegate.StartMotionSensors(!esp32 /* gyroscope */);
}

void InertialNavigator::Stop()
{
  if (!m_started)
    return;
  m_started = false;
  // No gyroscope data ends the turn from now on, and at the next start the car stands somewhere else, maybe.
  m_turning = false;
  SaveSpeedTable();
  if (m_esp32)
  {
    SaveBoxAccel();
    m_listener.OnBoxStopping();
  }
  m_delegate.StopMotionSensors();
  m_source->Stop();
  m_phone = nullptr;
  m_esp32 = nullptr;
  m_source.reset();
  m_speedKmh = -1;
  m_rawSpeedKmh = -1;
}

void InertialNavigator::Calibrate()
{
  LOG(LINFO, ("Calibrate"));
  if (m_source)
    m_source->Calibrate();
  // The learned accelerometer is kept: a power-on of the box is not a new way of putting it. If it was turned, the
  // check of AccelSpeed forgets the direction while driving.
  if (m_esp32)
    LOG(LINFO, ("The learned accelerometer of the box is kept"));
}

void InertialNavigator::OnGpsPosition(Fix const & gps)
{
  DropOtherMarks();
  EndFollowingApart();
  m_direction.StartSegment();
  m_deadReckoning.SetPosition(gps.m_position);
  SetRoadPoint(gps.m_position);
  m_turning = false;
  m_steadyRoad.reset();
  if (HasGoodBearing(gps))
  {
    CheckTurnSign(gps);
    SetHeading(*gps.m_bearingDeg, HeadingSource::Gps);
  }
  else
  {
    m_turnSignChecker.OnNoGpsBearing();
  }
  StartRoughStretch(0);
}

bool InertialNavigator::HasGoodBearing(Fix const & gps)
{
  // GPS bearing is noisy at low speeds, unless GPS tells it is accurate.
  return gps.m_bearingDeg && gps.m_speedMps &&
         (*gps.m_speedMps >= kMinGpsHeadingSpeedMps ||
          (*gps.m_speedMps >= kMinAccurateGpsHeadingSpeedMps && gps.m_bearingAccuracyDeg &&
           *gps.m_bearingAccuracyDeg <= kMaxGpsHeadingErrorDeg));
}

void InertialNavigator::CheckTurnSign(Fix const & gps)
{
  auto const result = m_turnSignChecker.OnGpsBearing(*gps.m_bearingDeg, gps.m_timeMs);
  if (!result)
    return;
  if (*result == TurnSignChecker::Result::Reversed)
  {
    LOG(LERROR, ("The gyroscope turns the car the other way than GPS, same turns =", m_turnSignChecker.GetSameTurns(),
                 "opposite turns =", m_turnSignChecker.GetOppositeTurns()));
    m_listener.OnTurnsReversed();
  }
  else
  {
    LOG(LINFO, ("The gyroscope turns the car as GPS does, same turns =", m_turnSignChecker.GetSameTurns(),
                "opposite turns =", m_turnSignChecker.GetOppositeTurns()));
  }
}

void InertialNavigator::SetRoadPosition(ms::LatLon const & position, double bearingDeg, bool keepHeading)
{
  // The car is where it is told to be, not where it has maneuvered to by the calculation.
  EndFollowingApart();
  m_deadReckoning.SetPosition(position);
  SetRoadPoint(position);
  m_turning = false;
  LeaveRoundabout();
  if (!keepHeading)
    SetHeading(bearingDeg, HeadingSource::Road);
  else if (m_deadReckoning.HasHeading())
    m_headingSource = HeadingSource::Gyro;
  m_steadyRoad = SteadyRoad{bearingDeg, position, m_pathM, m_clock.NowMs(), m_rotationDeg, m_speedKmh, m_speedKmh};
  StartRoughStretch(0);
}

void InertialNavigator::SetMarkOnRoad(ms::LatLon const & position, double bearingDeg, bool told)
{
  // The rest of the turn the car is making: from where it looks to along the road, the way it was turning.
  std::optional<double> restOfTurn;
  if (m_turning && m_deadReckoning.HasHeading())
  {
    double const heading = m_deadReckoning.GetHeading();
    double const rest = AngleDiff(bearingDeg, heading);
    double const turned = AngleDiff(heading, m_turnFromBearing);
    if (rest * turned > 0 && std::fabs(rest) + std::fabs(turned) <= 180)
      restOfTurn = rest;
  }
  DropOtherMarks();
  if (told)
    m_direction.StartSegment();
  SetRoadPosition(position, bearingDeg);
  // The user marks by eye, not as precisely as the roads tell.
  m_roughStretch.reset();
  if (!restOfTurn || std::fabs(*restOfTurn) < kMinMarkTurnDeg)
    return;
  m_markTurnLeftDeg = restOfTurn;
  m_markTurnCalmPathM.reset();
  LOG(LINFO, ("The car is marked while it turns: the rest of the turn,", std::round(*restOfTurn),
              "degrees, doesn't turn the mark away from its road"));
}

double InertialNavigator::AbsorbMarkTurn(double yawDeltaDeg, double dtSec)
{
  if (!m_markTurnLeftDeg)
    return yawDeltaDeg;
  // The turn is over when the car has driven straight for some meters.
  if (std::fabs(yawDeltaDeg / dtSec) >= kTurnEndRateDeg)
  {
    m_markTurnCalmPathM.reset();
  }
  else if (!m_markTurnCalmPathM)
  {
    m_markTurnCalmPathM = m_pathM;
  }
  else if (m_pathM - *m_markTurnCalmPathM >= kMarkTurnEndM)
  {
    m_markTurnLeftDeg.reset();
    return yawDeltaDeg;
  }
  // The car rotating the way the turn went on is making the rest of it. Another way, or farther than the road
  // goes, it turns away from the road.
  double & left = *m_markTurnLeftDeg;
  if (yawDeltaDeg * left <= 0)
    return yawDeltaDeg;
  double const absorbed = std::fabs(yawDeltaDeg) < std::fabs(left) ? yawDeltaDeg : left;
  left -= absorbed;
  return yawDeltaDeg - absorbed;
}

void InertialNavigator::OnPositionCorrected(ms::LatLon const & position, double bearingDeg, double appliedM)
{
  m_speedScale.OnCorrection(appliedM);
  m_storage.Set(Storage::kSpeedScale, m_speedScale.Get());
  LOG(LINFO, ("Corrected by", std::round(appliedM), "m, speed scale =", m_speedScale.Get()));
  // The other marks are kept and were not shifted: they are still moved by all the segment.
  m_direction.StartMarkSegment();
  SetRoadPosition(position, bearingDeg);
  // The user corrects by eye, not as precisely as the roads tell.
  m_roughStretch.reset();
}

double InertialNavigator::GetSpeedScale() const
{
  return GetSpeedScale(std::max(0, m_speedKmh));
}

bool InertialNavigator::IsSpeedScaleMeasured() const
{
  int const speedKmh = std::max(0, m_speedKmh);
  return m_speedTable.GetScale(speedKmh) || m_roughSpeedTable.GetScale(speedKmh);
}

double InertialNavigator::GetSpeedScale(int speedKmh) const
{
  if (auto const scale = m_speedTable.GetScale(speedKmh))
    return *scale * m_speedFactor.Get();
  return m_roughSpeedTable.GetScale(speedKmh).value_or(m_speedScale.Get());
}

SpeedTable::Ranges InertialNavigator::GetSpeedTable() const
{
  if (m_speedTable.GetKnownRanges() == 0)
    return m_roughSpeedTable.GetRanges();
  return GetGpsSpeedTable();
}

SpeedTable::Ranges InertialNavigator::GetGpsSpeedTable() const
{
  auto ranges = m_speedTable.GetRanges();
  for (auto & range : ranges)
    range.m_scale *= m_speedFactor.Get();
  return ranges;
}

void InertialNavigator::StartRoughStretch(double errorM)
{
  m_roughStretch = RoughStretch{};
  m_roughStretch->m_errorM = errorM;
  m_roughStretch->m_lastPosition = m_deadReckoning.GetPosition();
}

void InertialNavigator::TrackRoughRoad()
{
  if (!m_roughStretch)
    return;
  auto const position = m_deadReckoning.GetPosition();
  auto & stretch = *m_roughStretch;
  double const movedM = Distance(stretch.m_lastPosition, position);
  if (movedM > 0)
  {
    double const alongDeg = AngleDiff(Bearing(stretch.m_lastPosition, position), m_deadReckoning.GetHeading());
    stretch.m_roadM += movedM * std::cos(math::DegToRad(alongDeg));
  }
  stretch.m_lastPosition = position;
}

void InertialNavigator::TrackRoughStretch(double stepM)
{
  if (!m_roughStretch)
    return;
  m_roughStretch->m_calculatedTotalM += stepM;
  // As by GPS, slower speeds tell nothing.
  if (m_speedKmh < SpeedTable::kMinSpeedKmh)
    return;
  int const i = SpeedTable::Range(m_speedKmh);
  m_roughStretch->m_calculatedM[i] += stepM;
  m_roughStretch->m_carM[i] += stepM / GetSpeedScale(m_speedKmh);
  m_roughStretch->m_tableM += stepM / m_speedFactor.Get();
}

bool InertialNavigator::LearnRoughSpeed(double aheadM, char const * where)
{
  if (!m_roughStretch)
    return true;
  TrackRoughRoad();
  auto const & stretch = *m_roughStretch;
  bool const byGps = m_speedTable.GetKnownRanges() > 0;
  double const calculatedM = stretch.m_calculatedTotalM;
  // A bend is told again and again while the car drives through its window: the stretch goes on to the next one.
  if (calculatedM < (byGps ? kMinRoadFactorStretchM : kMinRoughStretchM))
    return false;
  // The way of the position along the roads, the snapping to them included, and the errors at both ends.
  double const realM = stretch.m_roadM - (aheadM - stretch.m_errorM);
  double const errorM = calculatedM - realM;
  if (std::fabs(errorM) > calculatedM * (byGps ? kMaxRoadFactorStretchError : kMaxRoughStretchError))
    return true;
  double const real = realM / calculatedM;
  if (byGps)
  {
    // GPS has measured the stretch better, e.g. switched off for the mark in the sheet.
    if (stretch.m_gpsSampled)
      return true;
    m_speedFactor.OnDistance(stretch.m_tableM * kRoadFactorWeight, realM * kRoadFactorWeight);
    m_storage.Set(Storage::kSpeedFactor, m_speedFactor.Serialize());
    LOG(LINFO,
        (LogHead(m_clock, "EVENT", "speed_factor"), "Speed factor: the", where, "tells the calculated distance is",
         std::round(errorM), "m off in", std::round(calculatedM), "m, factor =", m_speedFactor.Get()));
    return true;
  }
  for (int i = 0; i < SpeedTable::kRanges; ++i)
    m_roughSpeedTable.OnDistance((i + 0.5) * SpeedTable::kRangeKmh, stretch.m_carM[i], stretch.m_calculatedM[i] * real);
  m_storage.Set(Storage::kRoughSpeedTable, m_roughSpeedTable.Serialize());
  LOG(LINFO, (LogHead(m_clock, "EVENT", "speed_rough_table"), "Rough speed table: the", where,
              "tells the calculated distance is", std::round(errorM), "m off in", std::round(calculatedM),
              "m, table =", m_roughSpeedTable.ToString()));
  return true;
}

void InertialNavigator::OnSpeedTableGps(Fix const & gps)
{
  // Reversing is slow stop-and-go maneuvering, the noise kMinSpeedKmh keeps out, as in AccelSpeed.
  if (!gps.m_speedMps || !IsSpeedFresh() || m_direction.HasDrivenBackLately())
  {
    m_speedTableGpsMs.reset();
    return;
  }
  // Several providers give the same position.
  if (m_speedTableGpsMs && gps.m_timeMs <= *m_speedTableGpsMs)
    return;
  m_speedLag.OnGpsSpeed(gps.m_timeMs, *gps.m_speedMps);
  if (m_speedTableGpsMs)
  {
    double const dt = (gps.m_timeMs - *m_speedTableGpsMs) / 1000.0;
    double const accelerationMps2 = (*gps.m_speedMps - m_speedTableGpsSpeedMps) / dt;
    SpeedUnit const was = m_speedUnit;
    m_speedUnit.OnSample(m_rawSpeedKmh, *gps.m_speedMps, dt, accelerationMps2);
    if (was.Get() != m_speedUnit.Get())
    {
      LOG(LINFO, ("Speed unit factor", was.Get(), "->", m_speedUnit.Get()));
      // Learned in the other unit.
      ClearSpeedCalibration(true /* keepUnit */);
      m_speedKmh = ConvertSpeed(m_rawSpeedKmh);
    }
    // Compared with the table before the sample is in it.
    if (auto const scale = m_speedTable.GetScale(m_speedKmh);
        scale && SpeedTable::IsGoodSample(m_speedKmh, *gps.m_speedMps, dt, accelerationMps2) &&
        SpeedFactor::IsGoodSample(m_speedKmh * *scale, *gps.m_speedMps * 3.6))
    {
      m_speedFactor.OnDistance(m_speedKmh / 3.6 * dt * *scale, *gps.m_speedMps * dt);
      if (m_roughStretch)
        m_roughStretch->m_gpsSampled = true;
    }
    m_speedTable.OnSample(m_speedKmh, *gps.m_speedMps, dt, accelerationMps2);
    if (++m_unsavedSpeedSamples >= kSpeedTableSaveSamples)
      SaveSpeedTable();
  }
  m_speedTableGpsMs = gps.m_timeMs;
  m_speedTableGpsSpeedMps = *gps.m_speedMps;
}

void InertialNavigator::SaveSpeedTable()
{
  m_unsavedSpeedSamples = 0;
  m_storage.Set(Storage::kSpeedTable, m_speedTable.Serialize());
  m_storage.Set(Storage::kSpeedFactor, m_speedFactor.Serialize());
  m_storage.Set(Storage::kSpeedUnit, m_speedUnit.Serialize());
  m_storage.Set(Storage::kSpeedLag, m_speedLag.Serialize());
  LogSpeedCalibration();
}

void InertialNavigator::LogSpeedCalibration() const
{
  // For the trip log: the path of a trip is calculated again with these.
  LOG(LINFO, (LogHead(m_clock, "EVENT", "speed_table"), "Speed table =", m_speedTable.ToString(),
              "factor =", m_speedFactor.Get(), "unit =", m_speedUnit.Get(), "lag =", m_speedLag.Get(), "measured =",
              m_speedLag.IsMeasured(), "scale =", m_speedScale.Get(), "rough =", m_roughSpeedTable.ToString()));
}

std::string InertialNavigator::GetCalibrationLine() const
{
  auto const car = m_storage.IsEsp32Source() ? m_storage.Get<std::string>(Storage::kCurrentCar, "") : std::string();
  std::string line = LogHead(m_clock, "CALIBRATION") + " car=" + (car.empty() ? "-" : car);
  auto const add = [&line](char const * name, std::string const & value, std::string const & notLearned)
  {
    if (value != notLearned)
      line += std::string(" ") + name + "=" + value;
  };
  add("scale", settings::ToString(m_speedScale.Get()), settings::ToString(SpeedScale().Get()));
  add("table", m_speedTable.Serialize(), SpeedTable().Serialize());
  add("rough", m_roughSpeedTable.Serialize(), SpeedTable().Serialize());
  add("factor", m_speedFactor.Serialize(), SpeedFactor().Serialize());
  add("unit", m_speedUnit.Serialize(), SpeedUnit().Serialize());
  add("lag", m_speedLag.Serialize(), SpeedLag().Serialize());
  if (!m_boxAccelId.empty() && m_boxAccelSpeed.GetSamples() > 0)
    line += " accel=" + m_boxAccelId + ":" + m_boxAccelSpeed.Serialize();
  return line;
}

void InertialNavigator::LogCalibration() const
{
  LOG(LINFO, (GetCalibrationLine()));
}

void InertialNavigator::ClearSpeedCalibration(bool keepUnit)
{
  LOG(LINFO, (LogHead(m_clock, "EVENT", "speed_table_cleared"), "Speed table was", m_speedTable.ToString(), "factor",
              m_speedFactor.Get(), "rough", m_roughSpeedTable.ToString(), "unit", m_speedUnit.Get()));
  m_speedTable.Clear();
  m_speedFactor.Clear();
  m_speedLag.Clear();
  if (!keepUnit)
  {
    // The user resets the calibration of a car whose speed is wrong, e.g. after the box was moved to another car:
    // a learned unit of the car before takes tens of kilometers of GPS to unlearn.
    m_speedUnit.Clear();
    if (m_rawSpeedKmh >= 0)
      m_speedKmh = ConvertSpeed(m_rawSpeedKmh);
  }
  // The next trip learns the rough table again, as the first one.
  m_roughSpeedTable.Clear();
  m_roughStretch.reset();
  m_storage.Set(Storage::kRoughSpeedTable, m_roughSpeedTable.Serialize());
  SaveSpeedTable();
  m_speedScale.Reset();
  m_storage.Set(Storage::kSpeedScale, 1.0);
  LogCalibration();
}

void InertialNavigator::SaveCalibration()
{
  // Saved when it was stopped.
  if (!m_started)
    return;
  SaveSpeedTable();
  if (m_esp32)
    SaveBoxAccel();
}

void InertialNavigator::RestoreCalibration()
{
  m_boxAccelSpeed.Reset();
  m_boxAccelId.clear();
  if (m_esp32)
    RestoreBoxAccel();
  RestoreSpeedCalibration();
}

void InertialNavigator::RestoreSpeedCalibration()
{
  m_speedTable.Deserialize(m_storage.Get<std::string>(Storage::kSpeedTable, ""));
  m_roughSpeedTable.Deserialize(m_storage.Get<std::string>(Storage::kRoughSpeedTable, ""));
  m_speedFactor.Deserialize(m_storage.Get<std::string>(Storage::kSpeedFactor, ""));
  m_speedUnit.Deserialize(m_storage.Get<std::string>(Storage::kSpeedUnit, ""));
  // Another car may have another unit.
  if (m_rawSpeedKmh >= 0)
    m_speedKmh = ConvertSpeed(m_rawSpeedKmh);
  m_speedLag.Deserialize(m_storage.Get<std::string>(Storage::kSpeedLag, ""));
  // The speedometer error is the same on every trip.
  m_speedScale.Set(m_storage.Get<double>(Storage::kSpeedScale, 1));
  m_unsavedSpeedSamples = 0;
  // Measured with another table.
  m_roughStretch.reset();
  LogSpeedCalibration();
  LogCalibration();
}

void InertialNavigator::OnBoxHeard(std::string const & id, std::string const & firmware)
{
  m_listener.OnBoxHeard(id, firmware);
}

void InertialNavigator::OnBoxCarValues(std::map<std::string, std::string> const & values)
{
  m_listener.OnBoxCarValues(values);
}

void InertialNavigator::OnBoxCarWritten(std::string const & key, std::string const & value, std::string const & error)
{
  m_listener.OnBoxCarWritten(key, value, error);
}

void InertialNavigator::SetPosition(ms::LatLon const & position, double distanceSinceFixM, double accuracyM)
{
  DropOtherMarks();
  EndFollowingApart();
  m_direction.StartSegment();
  m_steadyRoad.reset();
  m_roughStretch.reset();
  m_deadReckoning.SetPosition(position, distanceSinceFixM);
  m_deadReckoning.WidenAccuracy(accuracyM);
  SetRoadPoint(position);
  if (m_deadReckoning.HasHeading())
    return;
  // Without GPS and marks the car looks along its road either way, the user turns it around if it is wrong.
  if (auto const road = m_roads.Snap(position, {}, kMaxSnapRadiusM))
    SetHeading(road->m_bearingDeg, HeadingSource::Road);
}

void InertialNavigator::TurnAround(double headingDeg)
{
  // The other roads were the car's way, not the other one.
  DropOtherMarks();
  // Counted along the new heading, the segment driven along the old one would move the mark the wrong way.
  m_direction.StartSegment();
  SetHeading(headingDeg, HeadingSource::Road);
}

void InertialNavigator::SetHeading(double headingDeg, HeadingSource source)
{
  m_deadReckoning.SetHeading(headingDeg);
  m_headingSource = source;
  m_markTurnLeftDeg.reset();
  m_pathMatcher.SetHeading(headingDeg);
  m_steadyRoad.reset();
  // A heading set anew, e.g. the car reversed by the user, is not the way the stretch was driven.
  m_roughStretch.reset();
}

std::optional<double> InertialNavigator::GetHeading() const
{
  if (!m_deadReckoning.HasHeading())
    return {};
  return m_deadReckoning.GetHeading();
}

bool InertialNavigator::IsReady() const
{
  return m_started && m_source->IsCalibrated() && IsSpeedFresh() && m_deadReckoning.IsReady();
}

std::optional<Fix> InertialNavigator::GetLocation() const
{
  if (!m_deadReckoning.HasPosition())
    return {};
  Fix fix;
  fix.m_provider = Provider::Inertial;
  fix.m_position = m_deadReckoning.GetPosition();
  fix.m_accuracyM = m_deadReckoning.GetAccuracy();
  fix.m_bearingDeg = GetHeading();
  fix.m_speedMps = m_deadReckoning.GetSpeed();
  fix.m_timeMs = m_clock.NowMs();
  fix.m_unixTimeMs = m_clock.UnixNowMs();
  return fix;
}

std::optional<CarInfo> InertialNavigator::GetCarInfo() const
{
  return m_source ? m_source->GetCarInfo() : std::nullopt;
}

SourceState InertialNavigator::GetSourceState() const
{
  return m_source ? m_source->GetState() : SourceState::Disconnected;
}

std::string InertialNavigator::GetDeviceName() const
{
  return m_source ? m_source->GetDeviceName() : std::string();
}

int InertialNavigator::GetSpeedKmh() const
{
  return IsSpeedFresh() ? m_speedKmh : -1;
}

CalibrationState InertialNavigator::GetCalibrationState()
{
  return m_source ? m_source->GetCalibrationState() : CalibrationState::None;
}

int InertialNavigator::GetCalibrationProgressPercent() const
{
  return m_source ? m_source->GetCalibrationProgressPercent() : 0;
}

int64_t InertialNavigator::GetSpeedAgeMs() const
{
  return m_speedKmh >= 0 ? m_clock.NowMs() - m_speedTimeMs : -1;
}

bool InertialNavigator::IsSpeedFresh() const
{
  return m_speedKmh >= 0 && m_clock.NowMs() - m_speedTimeMs < kSpeedStaleMs;
}

void InertialNavigator::SetRoadPoint(ms::LatLon const & position)
{
  m_roadPoint = position;
  m_offRoadM = 0;
  ResetOffRoadSpeed();
  m_roadLost = false;
  m_roadLostDrivenM = 0;
  m_lostCar.reset();
  m_lostCandidate.reset();
  m_waitAhead.reset();
}

void InertialNavigator::TrackOffRoad(double distanceM, int64_t timestampNs)
{
  // A turn is not counted: the car is aside from both roads for a while, and the turn is matched to its crossing
  // afterwards. Nor is a roundabout.
  if (m_onRoad || m_turning || m_atRoundabout || !m_roadPoint || m_roadLost)
    return;
  m_offRoadM += distanceM;
  // A car driving along a road aside is put on it in a moment, see SnapToRoad(): it is not followed apart meanwhile.
  if (TrackOffRoadSpeed() && m_offRoadMaxSpeedMps <= kMaxManeuverSpeedMps &&
      (m_offRoadM >= kLostRoadM || (m_offRoadM >= kManeuverOffRoadM && !m_roadCandidate)))
  {
    StartFollowingApart();
    return;
  }
  if (m_offRoadM < kLostRoadM || MatchLateTurn(timestampNs) || JumpToRoadGoingCarWay())
    return;
  LoseRoad(std::to_string(std::lround(m_offRoadM)) + " m");
}

void InertialNavigator::ResetOffRoadSpeed()
{
  m_offRoadMaxSpeedMps = 0;
  m_offRoadCountsFromMs.reset();
  m_offRoadSpeedCounts = false;
  m_offRoadBrakeFromKmh = 0;
  m_offRoadBrakeToKmh = std::numeric_limits<int>::max();
}

bool InertialNavigator::TrackOffRoadSpeed()
{
  int64_t const now = m_clock.NowMs();
  if (!m_offRoadCountsFromMs)
    m_offRoadCountsFromMs = now + std::llround(m_speedLag.Get() * 1000);
  int64_t const afterLagMs = now - *m_offRoadCountsFromMs;
  if (afterLagMs < 0)
    return false;
  if (!m_offRoadSpeedCounts)
  {
    // The rounded speed a car reports at a steady speed changes by 1 km/h.
    bool const rises = m_speedKmh - kOffRoadRiseKmh >= m_offRoadBrakeToKmh;
    if (afterLagMs < kOffRoadBrakeMs && !rises)
    {
      m_offRoadBrakeFromKmh = std::max(m_offRoadBrakeFromKmh, m_speedKmh);
      m_offRoadBrakeToKmh = std::min(m_offRoadBrakeToKmh, m_speedKmh);
    }
    else
    {
      m_offRoadSpeedCounts = true;
    }
    // The speeds the car has braked with are dropped: while it brakes, it is followed apart by its speed.
    if (m_offRoadBrakeFromKmh - m_offRoadBrakeToKmh >= kOffRoadBrakeKmh)
      m_offRoadMaxSpeedMps = 0;
  }
  m_offRoadMaxSpeedMps = std::max(m_offRoadMaxSpeedMps, m_deadReckoning.GetSpeed());
  return true;
}

bool InertialNavigator::JumpToRoadGoingCarWay()
{
  // A road a turn has fitted is taken first, see LoseRoad().
  if (FindOtherMarkOnRoad())
    return false;
  auto const rotated = m_bendMatcher.GetRotationDeg(kLostRoadM);
  if (!rotated || std::fabs(*rotated) >= kWaitStraightDeg)
    return false;
  double const heading = m_deadReckoning.GetHeading();
  auto const position = m_deadReckoning.GetPosition();
  double const searchM = std::clamp(m_deadReckoning.GetAccuracy(), kJumpSearchM, kMaxJumpSearchM);
  std::vector<RoadPoint> roads;
  for (auto const & road : m_roads.SnapAll(position, heading, searchM))
  {
    if (Distance(position, road.m_point) <= searchM &&
        std::fabs(AngleDiff(Orient(road.m_bearingDeg, heading), heading)) <= DeadReckoning::kMaxSnapHeadingDiffDeg)
    {
      roads.push_back(road);
    }
  }
  if (roads.empty())
    return false;
  std::sort(roads.begin(), roads.end(), [&](RoadPoint const & a, RoadPoint const & b)
  { return Distance(position, a.m_point) < Distance(position, b.m_point); });
  auto const & nearest = roads.front();
  double const nearestM = Distance(position, nearest.m_point);
  bool const jumped = nearestM <= kJumpSearchM;
  LOG(LINFO, (LogHead(m_clock, "RULE", "road_lost"), "m=" + std::to_string(std::lround(m_offRoadM)),
              std::string("jump=") + (jumped ? "1" : "0"), "The road is lost after", std::lround(m_offRoadM),
              "m, a road goes the car's way", std::lround(nearestM), "m aside, roads going so", roads.size(), "within",
              std::lround(searchM), "m"));
  if (jumped)
    PutOnRoad(nearest.m_point, Orient(nearest.m_bearingDeg, heading));
  for (size_t i = jumped ? 1 : 0; i < roads.size(); ++i)
  {
    bool const far = Distance(position, roads[i].m_point) > kJumpSearchM;
    AddOtherMark(roads[i], heading, far ? "going the car's way far" : "going the car's way", far);
  }
  // LoseRoad() shows a far one then, the nearest added first.
  return jumped;
}

bool InertialNavigator::MatchLateTurn(int64_t timestampNs)
{
  if (!m_steadyRoad || m_pathM - m_steadyRoad->m_pathM > kLateTurnFromRoadM)
    return false;
  // Once per departure from the road.
  auto const steady = *m_steadyRoad;
  m_steadyRoad.reset();
  double const turnDeg = std::fabs(AngleDiff(m_deadReckoning.GetHeading(), steady.m_bearingDeg));
  if (turnDeg < TurnMatcher::kMinTurnDeg || turnDeg > TurnMatcher::kMaxTurnDeg)
    return false;
  LOG(LINFO,
      (LogHead(m_clock, "RULE", "late_turn"), "deg=" + std::to_string(std::lround(turnDeg)), "The car has turned by",
       std::lround(turnDeg), "degrees from its road without a turn matched, it is matched now"));
  m_turnFromBearing = steady.m_bearingDeg;
  m_turnStart = steady.m_point;
  m_turnEnd = m_deadReckoning.GetPosition();
  m_turnFromRoad = true;
  m_turnLeftRoad = true;
  m_turnSteadyFromBearing.reset();
  // A roundabout or a winding road is told by the rotation, see kMaxExtraTurnRotationDeg.
  m_turnRotationDeg = m_rotationDeg - steady.m_rotationDeg;
  m_turnStartNs = timestampNs - (m_clock.NowMs() - steady.m_timeMs) * 1'000'000;
  m_turnStartPathM = steady.m_pathM;
  m_turnMinKmh = steady.m_minKmh;
  m_turnMaxKmh = steady.m_maxKmh;
  // The other marks have rotated with the car: they turn from the heading they had before, where the shown mark
  // was steady.
  auto const here = m_deadReckoning.GetPosition();
  double const rotatedDeg = AngleDiff(m_deadReckoning.GetHeading(), steady.m_bearingDeg);
  for (auto & mark : m_otherMarks)
  {
    auto const position = mark.m_deadReckoning.GetPosition();
    mark.m_turnStart = ms::LatLon(position.m_lat + steady.m_point.m_lat - here.m_lat,
                                  position.m_lon + steady.m_point.m_lon - here.m_lon);
    mark.m_turnEnd = position;
    mark.m_turnFromBearing = Normalize(mark.m_deadReckoning.GetHeading() - rotatedDeg);
    mark.m_turnFromRoad = mark.m_onRoad;
  }
  MatchTurn(timestampNs);
  // Moved to a crossing, or to another mark: the road point is set anew.
  return m_offRoadM < kLostRoadM;
}

void InertialNavigator::LoseRoad(std::string const & after, std::optional<ms::LatLon> const & car)
{
  // The car is on another road the turn has fitted. A mark off its road for a moment lives too, see
  // FollowOtherMarks(): the road is lost when none is left.
  auto other = FindOtherMarkOnRoad();
  if (!other && !m_otherMarks.empty())
  {
    auto const closest =
        std::min_element(m_otherMarks.begin(), m_otherMarks.end(), [](OtherMark const & a, OtherMark const & b)
    { return a.m_far != b.m_far ? b.m_far : a.m_offRoadM < b.m_offRoadM; });
    other = static_cast<size_t>(std::distance(m_otherMarks.begin(), closest));
  }
  if (other)
  {
    TakeOtherMark(*other, false /* keepShown */, "mark_switched_road_lost",
                  "the road of the shown one is lost after " + after);
    return;
  }
  LOG(LINFO, (LogHead(m_clock, "RULE", "road_lost"), "jump=0", "The road is lost after", after + ",", "stopping at",
              *m_roadPoint));
  m_roadLost = true;
  m_roadLostDrivenM = 0;
  m_lostCar = car ? *car : m_deadReckoning.GetPosition();
  m_lostCandidate.reset();
  m_roughStretch.reset();
  m_deadReckoning.MoveTo(*m_roadPoint);
  NotifyRoadLost();
}

bool InertialNavigator::IsDrivingStraight() const
{
  auto const rotated = m_bendMatcher.GetRotationDeg(kWaitStraightM);
  return rotated && std::fabs(*rotated) < kWaitStraightDeg;
}

void InertialNavigator::StartWaitAhead(double limitM, ms::LatLon const & at, std::string_view name,
                                       std::string const & why)
{
  LOG(LINFO, (LogHead(m_clock, "RULE", name), why, "after", std::round(GetDistanceSinceFix()),
              "m without a known place: the mark is ahead, it waits up to", std::round(limitM), "m at", at));
  m_waitAhead = WaitAheadState{limitM};
  // The car is not off the roads, and a turn starts from where the mark waits.
  m_deadReckoning.MoveTo(at);
  m_onRoad = true;
  m_roughStretch.reset();
}

bool InertialNavigator::WaitAhead(double rotatedDeg, double distanceM)
{
  if (!m_waitAhead)
    return false;
  m_waitAhead->m_rotatedDeg += rotatedDeg;
  // The car has come to the bend, or to a crossing it turns at: the mark goes on from where it waited, and the turn
  // is moved to its crossing from there.
  bool const turned = m_waitAhead->m_probe ? std::fabs(m_waitAhead->m_rotatedDeg) >= kRoundaboutWaitTurnDeg
                                           : m_turning || std::fabs(m_waitAhead->m_rotatedDeg) >= kWaitStraightDeg;
  if (turned)
  {
    LOG(LINFO, ("The car turns after the mark has waited", std::round(m_waitAhead->m_waitedM), "m for it"));
    m_waitAhead.reset();
    return false;
  }
  m_waitAhead->m_waitedM += distanceM;
  if (m_waitAhead->m_probe)
    m_waitAhead->m_probe = Move(*m_waitAhead->m_probe, m_deadReckoning.GetHeading(), distanceM);
  if (m_waitAhead->m_waitedM >= m_waitAhead->m_limitM)
  {
    double const waitedM = m_waitAhead->m_waitedM;
    // The mark stood still while the car drove on: the car is where the probe went.
    auto const car = m_waitAhead->m_probe;
    m_waitAhead.reset();
    m_onRoad = false;
    LoseRoad("waiting " + std::to_string(std::lround(waitedM)) + " m for the car going straight", car);
  }
  return true;
}

void InertialNavigator::CheckRoadPastRoundabout()
{
  auto & wait = *m_waitAhead;
  if (wait.m_throughRoundabout)
    return;
  ms::LatLon const probe = *wait.m_probe;
  if (m_roads.IsRoundaboutNear(probe, kPastRoundaboutM))
  {
    wait.m_throughRoundabout = true;
    m_exitCandidate.reset();
    return;
  }
  if (m_roads.IsRoundaboutNear(probe, kRoundaboutRadiusM))
    return;
  double const heading = m_deadReckoning.GetHeading();
  auto const road = m_roads.Snap(probe, heading, kSnapRadiusM);
  if (!road || Distance(probe, road->m_point) > kSnapRadiusM)
  {
    m_exitCandidate.reset();
    return;
  }
  if (!IsRoadConfirmed(*road, heading, m_exitCandidate))
    return;
  LOG(LINFO, (LogHead(m_clock, "RULE", "roundabout_exit"),
              "The car drives along a road past the roundabout after the mark has waited", std::round(wait.m_waitedM),
              "m for it, it is put there"));
  m_exitCandidate.reset();
  PutOnRoad(road->m_point, Orient(road->m_bearingDeg, heading));
}

std::optional<double> InertialNavigator::GetWaitedAheadM() const
{
  if (!m_waitAhead)
    return {};
  return m_waitAhead->m_waitedM;
}

void InertialNavigator::CheckRoundabout()
{
  if (m_onRoad)
  {
    LeaveRoundabout();
    return;
  }
  auto const position = m_deadReckoning.GetPosition();
  if (m_roads.IsRoundaboutNear(position, kRoundaboutRadiusM))
    m_roundaboutPathM = m_pathM;
  bool const atRoundabout = m_roundaboutPathM && m_pathM - *m_roundaboutPathM <= kRoundaboutExitM;
  if (!atRoundabout)
  {
    LeaveRoundabout();
    return;
  }
  if (!m_atRoundabout)
  {
    // See kRoundaboutExitM.
    if (!m_turning && m_roadPoint && m_deadReckoning.GetSpeed() > kMaxManeuverSpeedMps && IsDrivingStraight())
    {
      // The mark waits where it is: the map may have no road for the last metres before the roundabout, and
      // a mark moved back to its road would go around the roundabout behind the car.
      LeaveRoundabout();
      StartWaitAhead(kMaxWaitAheadM, position, "wait_at_roundabout",
                     "The mark has come to a roundabout before the car driving straight");
      m_waitAhead->m_probe = position;
      return;
    }
    LOG(LINFO, (LogHead(m_clock, "EVENT", "off_roads_at_roundabout"), "The car is off the roads at a roundabout after",
                std::round(m_offRoadM), "m off them, it is not lost until it has left it"));
  }
  m_atRoundabout = true;

  // The road the car leaves the roundabout by.
  double const heading = m_deadReckoning.GetHeading();
  auto const road = m_roads.Snap(position, heading, kMaxSnapRadiusM);
  if (!road || Distance(position, road->m_point) > kMaxSnapRadiusM)
  {
    m_exitCandidate.reset();
    return;
  }
  if (!IsRoadConfirmed(*road, heading, m_exitCandidate))
    return;
  LOG(LINFO, (LogHead(m_clock, "RULE", "roundabout_exit"), "The car has left the roundabout along a road",
              std::round(Distance(position, road->m_point)), "m aside, it is put there"));
  PutOnRoad(road->m_point, Orient(road->m_bearingDeg, heading));
  LeaveRoundabout();
}

void InertialNavigator::LeaveRoundabout()
{
  m_atRoundabout = false;
  m_roundaboutPathM.reset();
  m_exitCandidate.reset();
}

void InertialNavigator::NotifyRoadLost()
{
  m_roadLostNotifiedMs = m_clock.NowMs();
  m_listener.OnRoadLost();
}

void InertialNavigator::RestoreBoxAccel()
{
  auto const saved = m_storage.Get<std::string>(Storage::kBoxAccel, "");
  auto const colon = saved.find(':');
  if (colon == std::string::npos || !m_boxAccelSpeed.Deserialize(saved.substr(colon + 1)))
    return;
  m_boxAccelId = saved.substr(0, colon);
  LOG(LINFO, ("The accelerometer of the box", m_boxAccelId, "is known: usable =", m_boxAccelSpeed.IsUsable(),
              "correlation =", m_boxAccelSpeed.GetCorrelation()));
}

void InertialNavigator::SaveBoxAccel()
{
  m_boxAccelSavedMs = m_clock.NowMs();
  if (m_boxAccelSpeed.GetSamples() > 0)
    m_storage.Set(Storage::kBoxAccel, m_boxAccelId + ":" + m_boxAccelSpeed.Serialize());
}

void InertialNavigator::CheckBoxAccel()
{
  if (!m_esp32)
    return;
  if (auto const & info = m_esp32->GetInfo(); info && info->m_id != m_boxAccelId)
  {
    if (!m_boxAccelId.empty())
    {
      LOG(LINFO, ("The accelerometer was learned with the box", m_boxAccelId, "this one is", info->m_id));
      m_boxAccelSpeed.Reset();
    }
    m_boxAccelId = info->m_id;
  }
  int64_t const now = m_clock.NowMs();
  if (now - m_boxAccelSavedMs < kBoxAccelSaveMs)
    return;
  // For the trip log: where the accelerometer looks in its axes and how well it follows the car.
  char direction[64] = "-";
  if (auto const d = m_boxAccelSpeed.GetDirection())
    std::snprintf(direction, sizeof(direction), "%.3f,%.3f,%.3f", (*d)[0], (*d)[1], (*d)[2]);
  // The sideways pull the sensor feels of a turning car: its scale and what it was learned from, (m/s2)2*s.
  char side[32] = "-";
  if (auto const scale = m_boxAccelSpeed.GetSideScale())
    std::snprintf(side, sizeof(side), "%+.2f/%.0f", *scale, m_boxAccelSpeed.GetSideWeight());
  char buf[192];
  std::snprintf(buf, sizeof(buf), "dir=%s n=%.0f corr=%.2f recent=%.2f/%.2f usable=%d side=%s", direction,
                m_boxAccelSpeed.GetSamples(), m_boxAccelSpeed.GetCorrelation(), m_boxAccelSpeed.GetRecentCorrelation(),
                m_boxAccelSpeed.GetRecentScale(), m_boxAccelSpeed.IsUsable() ? 1 : 0, side);
  LOG(LINFO, (LogHead(m_clock, "BOXACC"), buf));
  if (m_boxAccelSpeed.IsUsable())
    SaveBoxAccel();
  else
    m_boxAccelSavedMs = now;
}

void InertialNavigator::MoveStartSegment(int turned)
{
  double const heading = m_deadReckoning.GetHeading();
  if (m_offRoadCar)
    m_offRoadCar = Move(*m_offRoadCar, heading, turned * m_direction.GetSegmentCarM());
  else if (m_lostCar)
    m_lostCar = Move(*m_lostCar, heading, turned * m_direction.GetSegmentCarM());
  else if (m_deadReckoning.IsReady() && !m_roadLost)
    m_deadReckoning.MoveTo(Move(m_deadReckoning.GetPosition(), heading, turned * m_direction.GetSegmentMarkM()));
  for (auto & mark : m_otherMarks)
  {
    auto & reckoning = mark.m_deadReckoning;
    reckoning.MoveTo(
        Move(reckoning.GetPosition(), reckoning.GetHeading(), turned * m_direction.GetSegmentM(mark.m_segment)));
  }
}

void InertialNavigator::ForgetWay()
{
  // A turn of a car driving backwards is not a turn at a crossing, and the road doesn't bend as the car rotates.
  // Nor does it drive to the mark waiting ahead: the mark drives back from there.
  m_turning = false;
  m_waitAhead.reset();
  m_bendMatcher.Reset();
  m_gentleBendMatcher.Reset();
  m_pathMatcher.Reset();
}

void InertialNavigator::RememberUnheardStand()
{
  // The car has reported 0 the lag after it stood.
  int64_t const toMs = m_speedTimeMs - static_cast<int64_t>(m_speedLag.Get() * 1000);
  int64_t const fromMs = std::max(*m_direction.GetStandMs(), toMs - DirectionTracker::kMaxStandFeltMs);
  m_unheardStand = UnheardStand{toMs, {}};
  if (toMs - fromMs >= DirectionTracker::kMinStandFeltMs)
    m_unheardStand->m_accel = m_boxAccelSpeed.GetAccelAlong(fromMs, toMs);
}

void InertialNavigator::CatchUpStart(double speedMps)
{
  auto const stand = *m_unheardStand;
  m_unheardStand.reset();
  if (speedMps <= 0)
    return;
  // It has driven with the speed for the lag, as at any start.
  m_lagSpeedMps = 0;
  int64_t const reportedMs = m_clock.NowMs() - static_cast<int64_t>(m_speedLag.Get() * 1000);
  std::optional<AccelSpeed::Start> start;
  if (stand.m_accel)
    start = m_boxAccelSpeed.FindStart(stand.m_toMs, reportedMs, speedMps, *stand.m_accel);
  int64_t const startMs = start ? start->m_timeMs : reportedMs;
  // It has turned since the start, the rotation before it is the drift of the gyroscope.
  while (!m_standRotation.empty() && m_standRotation.front().first < startMs - DirectionTracker::kStandMarginMs)
    m_standRotation.pop_front();
  if (!start)
  {
    LOG(LINFO,
        ("The car speed is heard again, the car drives: the accelerometer tells nothing about its start,",
         "the stand is known =", stand.m_accel.has_value(), "the sensor is usable =", m_boxAccelSpeed.IsUsable()));
    return;
  }
  m_lagPendingM += start->m_distanceM;
  LOG(LINFO,
      ("The car speed is heard again, the car drives: it has started", (reportedMs - startMs) / 1000.0,
       "s before its speed of", speedMps, "m/s, the accelerometer tells, and has driven", start->m_distanceM, "m"));
}

void InertialNavigator::ResetLag()
{
  m_lagSpeedMps.reset();
  m_lagPendingM = 0;
  m_accelAheadM = 0;
  m_phoneAheadM = 0;
}

void InertialNavigator::StartFollowingApart()
{
  LOG(LINFO, (LogHead(m_clock, "RULE", "followed_apart"), "The car maneuvers", std::round(m_offRoadM),
              "m off the roads at up to", std::round(m_offRoadMaxSpeedMps * 3.6),
              "km/h, it is followed apart, the mark waits at", *m_roadPoint));
  m_fastWithoutRoad = false;
  m_fastSinceMs.reset();
  m_turning = false;
  // The car is followed from where it is, its mark waits where it has left the roads.
  m_steadyRoad.reset();
  m_roughStretch.reset();
  m_offRoadCar = m_deadReckoning.GetPosition();
  m_deadReckoning.MoveTo(*m_roadPoint);
}

void InertialNavigator::EndFollowingApart()
{
  if (!m_offRoadCar)
    return;
  LOG(LINFO, ("The car is not followed apart any more after", std::round(m_offRoadM), "m off the roads"));
  m_offRoadCar.reset();
  m_roadCandidate.reset();
  m_fastSinceMs.reset();
}

bool InertialNavigator::IsRoadConfirmed(RoadPoint const & road, double headingDeg)
{
  return IsRoadConfirmed(road, headingDeg, m_roadCandidate);
}

bool InertialNavigator::IsRoadConfirmed(RoadPoint const & road, double headingDeg,
                                        std::optional<RoadCandidate> & candidate, double confirmM)
{
  double const bearing = Orient(road.m_bearingDeg, headingDeg);
  if (std::fabs(AngleDiff(bearing, headingDeg)) > DeadReckoning::kMaxSnapHeadingDiffDeg)
  {
    candidate.reset();
    return false;
  }
  // Another road, or the car has turned: it is counted anew.
  if (!candidate || std::fabs(AngleDiff(bearing, candidate->m_bearingDeg)) > kMaxRoadConfirmBearingDiffDeg ||
      std::fabs(AngleDiff(headingDeg, candidate->m_headingDeg)) > kMaxRoadConfirmTurnDeg)
  {
    candidate = RoadCandidate{bearing, m_pathM, headingDeg};
    return false;
  }
  return m_pathM - candidate->m_pathM >= confirmM;
}

void InertialNavigator::PutOnRoad(ms::LatLon const & point, double bearingDeg, bool aside)
{
  EndFollowingApart();
  // Not a known place along the road: the accuracy is not what it is after a mark of the user.
  m_deadReckoning.MoveTo(point);
  SetRoadPoint(point);
  m_roadCandidate.reset();
  m_turning = false;
  m_onRoad = true;
  m_roadSincePathM = m_pathM;
  m_lastSnapResult = SnapResult::OnRoad;
  // The car drives along the road: what the gyroscope has counted through the maneuver is less sure. A road far
  // aside of a maneuvering car may be a wrong one: a heading that differs from it stays, the regular snapping pulls
  // it later.
  if (!aside || std::fabs(AngleDiff(bearingDeg, m_deadReckoning.GetHeading())) <= DeadReckoning::kMaxHeadingPullDiffDeg)
    SetHeading(bearingDeg, HeadingSource::Road);
  else
    m_deadReckoning.SetHeading(m_deadReckoning.GetHeading());  // Forgets the aside state of the road left behind.
  // The steady road follows the heading the car has, as it is the one the car drives steadily.
  m_steadyRoad =
      SteadyRoad{m_deadReckoning.GetHeading(), point, m_pathM, m_clock.NowMs(), m_rotationDeg, m_speedKmh, m_speedKmh};
}

void InertialNavigator::CheckBackOnRoad()
{
  double const heading = m_deadReckoning.GetHeading();
  auto const road = m_roads.Snap(*m_offRoadCar, heading, kSnapRadiusM);
  if (!road)
  {
    m_lastSnapShiftM.reset();
    m_lastSnapBearingDiffDeg.reset();
    m_lastSnapResult = SnapResult::NoRoad;
    m_roadCandidate.reset();
    return;
  }
  double const shift = Distance(*m_offRoadCar, road->m_point);
  m_lastSnapShiftM = shift;
  m_lastSnapBearingDiffDeg = AngleDiff(heading, Orient(road->m_bearingDeg, heading));
  // A car driving backwards along a road is not driving along it yet.
  if (shift > kSnapRadiusM || m_direction.IsDrivingBack())
  {
    m_lastSnapResult = shift > kSnapRadiusM ? SnapResult::Far : SnapResult::Unconfirmed;
    m_roadCandidate.reset();
    return;
  }
  if (!IsRoadConfirmed(*road, heading))
  {
    m_lastSnapResult = std::fabs(*m_lastSnapBearingDiffDeg) > DeadReckoning::kMaxSnapHeadingDiffDeg
                         ? SnapResult::Angle
                         : SnapResult::Unconfirmed;
    return;
  }
  LOG(LINFO, (LogHead(m_clock, "RULE", "back_on_road"), "The car drives along a road again", std::round(shift),
              "m aside, after", std::round(m_offRoadM), "m off the roads"));
  PutOnRoad(road->m_point, Orient(road->m_bearingDeg, heading),
            shift > kMaxManeuverSnapM && m_deadReckoning.GetSpeed() <= kMaxManeuverSpeedMps);
}

void InertialNavigator::CheckRoadAfterLost()
{
  double const heading = m_deadReckoning.GetHeading();
  double const searchM = std::min(kMaxLostSearchM, kLostSearchBaseM + kLostSearchShare * m_roadLostDrivenM);
  std::vector<RoadPoint> roads;
  for (auto const & road : m_roads.SnapAll(*m_lostCar, heading, searchM))
  {
    if (Distance(*m_lostCar, road.m_point) <= searchM &&
        std::fabs(AngleDiff(Orient(road.m_bearingDeg, heading), heading)) <= DeadReckoning::kMaxSnapHeadingDiffDeg)
    {
      roads.push_back(road);
    }
  }
  if (roads.empty())
  {
    m_lostCandidate.reset();
    return;
  }
  auto const nearest = std::min_element(roads.begin(), roads.end(), [&](RoadPoint const & a, RoadPoint const & b)
  { return Distance(*m_lostCar, a.m_point) < Distance(*m_lostCar, b.m_point); });
  // Where another road is across the first one's line, any of them may be the car's: the one it is put on is not
  // told by the way driven.
  for (auto const & road : roads)
  {
    double const toM = Distance(nearest->m_point, road.m_point);
    double const acrossM =
        toM * std::sin(math::DegToRad(Bearing(nearest->m_point, road.m_point) - nearest->m_bearingDeg));
    if (std::fabs(acrossM) > kLostSameRoadM)
    {
      m_lostCandidate.reset();
      return;
    }
  }
  if (!IsRoadConfirmed(*nearest, heading, m_lostCandidate, kLostRoadConfirmM))
    return;
  LOG(LINFO,
      (LogHead(m_clock, "RULE", "back_on_road_lost"), "The car drives along a road again, the only one going its way",
       std::round(Distance(*m_lostCar, nearest->m_point)), "m aside, within", std::round(searchM), "m, after",
       std::round(m_roadLostDrivenM), "m driven without a road"));
  PutOnRoad(nearest->m_point, Orient(nearest->m_bearingDeg, heading));
}

std::optional<double> InertialNavigator::GetRoadCandidateM() const
{
  if (!m_roadCandidate)
    return {};
  return m_pathM - m_roadCandidate->m_pathM;
}

void InertialNavigator::OnGyro(int64_t timestampNs, Vec3 const & gyro)
{
  if (m_phone)
    m_phone->OnGyro(timestampNs, gyro);
}

void InertialNavigator::OnAccel(int64_t timestampNs, Vec3 const & accel)
{
  if (!m_started)
    return;
  if (m_phone)
    m_phone->OnAccel(accel);
  // The time of the car speed, not of the sensor: they are compared.
  m_phoneAccelSpeed.OnAccel(m_clock.NowMs(), accel);
  // The log is to check on real trips what the accelerometer can tell.
  auto const line = m_accelLog.OnSample(timestampNs, accel[0], accel[1], accel[2]);
  if (line && m_moving)
    LOG(LINFO, (LogHead(m_clock, "ACC"), *line));
}

void InertialNavigator::OnElm327Connected()
{
  if (m_phone && m_phone->GetElm327())
    m_phone->GetElm327()->OnConnected();
}

void InertialNavigator::OnElm327Bytes(std::string_view data)
{
  if (m_phone && m_phone->GetElm327())
    m_phone->GetElm327()->OnBytes(data);
}

void InertialNavigator::OnElm327Closed(std::string const & reason)
{
  if (m_phone && m_phone->GetElm327())
    m_phone->GetElm327()->OnClosed(reason);
}

void InertialNavigator::OnEsp32BleBytes(std::string_view bytes)
{
  if (m_esp32)
    m_esp32->OnBleBytes(bytes);
}

void InertialNavigator::OnEsp32BleState(BleState state, bool bondLost, std::string const & boxId)
{
  if (m_esp32)
    m_esp32->OnBleState(state, bondLost, boxId);
}

bool InertialNavigator::IsBleBondLost() const
{
  return m_esp32 && m_esp32->IsBondLost();
}

BleState InertialNavigator::GetBleState() const
{
  return m_esp32 ? m_esp32->GetBleState() : BleState::Off;
}

std::optional<Esp32Source::DataRate> InertialNavigator::GetEsp32DataRate() const
{
  if (!m_esp32)
    return {};
  return m_esp32->GetDataRate();
}

int InertialNavigator::ConvertSpeed(int rawSpeedKmh) const
{
  return static_cast<int>(std::lround(rawSpeedKmh * m_speedUnit.Get()));
}

bool InertialNavigator::IsObdNoSpeed(int rawSpeedKmh) const
{
  return rawSpeedKmh == kObdNoSpeedKmh && !(IsSpeedFresh() && m_rawSpeedKmh >= kObdNoSpeedPrevKmh);
}

void InertialNavigator::OnSpeed(int rawSpeedKmh, int64_t timeMs)
{
  // The speed stays as it was and goes stale: the mark waits instead of driving 70 m a second.
  if (IsObdNoSpeed(rawSpeedKmh))
    return;
  m_rawSpeedKmh = rawSpeedKmh;
  int const speedKmh = ConvertSpeed(rawSpeedKmh);
  m_speedKmh = speedKmh;
  m_speedTimeMs = timeMs;
  m_moving = speedKmh > 0;
  // The box repeats the last speed it has heard while it doesn't hear the car: that speed tells nothing of now.
  if (!IsSpeedFresh())
    return;
  // The time the position is calculated with this speed since, not the time the car measured it at.
  int64_t const now = m_clock.NowMs();
  double const speedMps = speedKmh / 3.6 * GetSpeedScale(speedKmh);
  // The runs are timed by the time the car measured the speed at: the lag is the same for the whole run.
  for (auto const & result : m_sprintTimer.OnSample(speedMps * 3.6, timeMs))
    m_listener.OnSprint(result);
  m_speedLag.OnCarSpeed(now, speedMps);
  CheckBoxAccel();
  for (AccelSpeed * accelSpeed : {&m_boxAccelSpeed, &m_phoneAccelSpeed})
  {
    accelSpeed->SetLag(m_speedLag.Get());
    // A car driving backwards slows down when its speed grows, and its start backward is not always told.
    accelSpeed->SetLearning(!m_offRoadCar && !m_direction.HasDrivenBackLately() && speedKmh >= kNotManeuveringSpeedKmh);
    accelSpeed->OnCarSpeed(now, speedMps);
  }
  if (m_unheardStand)
    CatchUpStart(speedMps);
  if (!m_offRoadCar)
    return;
  if (speedKmh < kNotManeuveringSpeedKmh)
  {
    m_fastSinceMs.reset();
    return;
  }
  if (!m_fastSinceMs)
    m_fastSinceMs = timeMs;
  if (timeMs - *m_fastSinceMs < kNotManeuveringMs)
    return;
  // Nobody maneuvers that fast: the car is on a road. With no road going its way around, the calculation has gone
  // wrong, and the mark waits for the user.
  double const heading = m_deadReckoning.GetHeading();
  auto const road = m_roads.Snap(*m_offRoadCar, heading, kMaxSnapRadiusM);
  if (road &&
      std::fabs(AngleDiff(Orient(road->m_bearingDeg, heading), heading)) <= DeadReckoning::kMaxSnapHeadingDiffDeg)
  {
    LOG(LINFO, ("The car drives fast again, a road is", std::round(Distance(*m_offRoadCar, road->m_point)),
                "m aside, after", std::round(m_offRoadM), "m off the roads"));
    PutOnRoad(road->m_point, Orient(road->m_bearingDeg, heading));
  }
  else
  {
    m_fastWithoutRoad = true;
    if (now - m_roadLostNotifiedMs >= kRoadLostReminderMs)
    {
      LOG(LINFO, ("The car drives fast, but no road goes its way around"));
      NotifyRoadLost();
    }
  }
}

void InertialNavigator::OnJolt(double joltMs2, int rawSpeedKmh)
{
  // A bump at the bogus 255 would be a pothole at 255 km/h.
  if (IsObdNoSpeed(rawSpeedKmh))
    return;
  // The box of the car may tell mph: the potholes take the speed as everything else does.
  m_listener.OnJolt(joltMs2, ConvertSpeed(rawSpeedKmh));
}

void InertialNavigator::OnMotion(double yawDeltaDeg, double dtSec, int64_t timestampNs)
{
  if (dtSec <= 0 || dtSec > kMaxMotionDtSec)
    return;

  // The car reports that it moves a second late: a second with a rotation is written too.
  auto const gyroLine = m_gyroLog.OnSample(timestampNs, yawDeltaDeg, IsSpeedFresh() ? m_speedKmh : -1);
  if (gyroLine && (m_moving || m_gyroLog.GetLineRotationDeg() >= kGyroLogMinRotationDeg))
    LOG(LINFO, (LogHead(m_clock, "GYRO"), *gyroLine));

  m_boxAccelSpeed.OnRotation(m_clock.NowMs(), yawDeltaDeg * math::pi / 180, dtSec);

  bool const speedFresh = IsSpeedFresh();
  m_deadReckoning.SetSpeed(speedFresh ? m_speedKmh / 3.6 * GetSpeedScale(m_speedKmh) : 0);
  if (speedFresh)
  {
    m_direction.OnSpeed(m_speedKmh, m_pathM);
  }
  else
  {
    if (m_direction.GetStandMs() && m_speedKmh == 0)
      RememberUnheardStand();
    m_direction.Reset();
  }
  bool const back = m_direction.IsDrivingBack();
  // The mark stands where it is while the car maneuvering off the roads is followed apart, and after the road is lost.
  bool const stopped = m_offRoadCar || m_roadLost;
  int64_t const now = m_clock.NowMs();
  // A standing car can't turn, so the remaining gyroscope drift doesn't rotate the heading at stops. The car
  // reports 0 km/h standing, and 1 km/h, which is below kMovingSpeedMps, while it turns crawling in a jam.
  bool const calibrated = m_source && m_source->IsCalibrated() && speedFresh;
  bool const rotates = calibrated && m_deadReckoning.GetSpeed() > 0;
  double rotatedDeg = 0;
  if (rotates)
  {
    bool const trackTurn = !stopped && !back;
    if (!m_standRotation.empty())
    {
      // The car has started before it has reported that.
      double startDeg = 0;
      for (auto const & rotation : m_standRotation)
        startDeg += rotation.second;
      double const startSec = std::max(dtSec, (now - m_standRotation.front().first) / 1000.0);
      m_standRotation.clear();
      rotatedDeg += Rotate(startDeg, startSec, timestampNs, trackTurn);
    }
    rotatedDeg += Rotate(yawDeltaDeg, dtSec, timestampNs, trackTurn);
  }
  else if (calibrated || (m_unheardStand && m_source && m_source->IsCalibrated()))
  {
    m_standRotation.emplace_back(now, yawDeltaDeg);
    int64_t const keepMs = static_cast<int64_t>(m_speedLag.Get() * 1000) + DirectionTracker::kStandMarginMs +
                           (m_unheardStand ? m_boxAccelSpeed.GetMaxStartMs() : 0);
    while (now - m_standRotation.front().first > keepMs)
      m_standRotation.pop_front();
  }
  else
  {
    m_standRotation.clear();
  }
  if (speedFresh)
  {
    double const step = m_deadReckoning.GetSpeed() * dtSec;
    m_pathM += step;
    m_direction.AddStartM(step);
    if (m_offRoadCar)
    {
      m_offRoadCar = Move(*m_offRoadCar, m_deadReckoning.GetHeading(), step * m_direction.GetDirection());
      m_offRoadM += step;
    }
  }
  if (back)
    m_direction.OnDrivingBack(now);
  // The other marks drive as the shown one does, or as the car drives while the shown one stands.
  double othersDistanceM = 0;
  double othersStepM = 0;
  if (speedFresh && !stopped)
  {
    double const step = m_deadReckoning.GetSpeed() * dtSec;
    double const distance = DistanceWithLag(dtSec);
    othersDistanceM = distance;
    othersStepM = step;
    if (back)
    {
      m_direction.AddSegmentMarkM(distance);
      m_deadReckoning.ReverseBy(distance);
      m_pathMatcher.Reset();
      m_roughStretch.reset();
    }
    else
    {
      if (!WaitAhead(rotatedDeg, distance))
      {
        m_direction.AddSegmentMarkM(distance);
        m_deadReckoning.AdvanceBy(distance);
        if (m_turning)
          m_turnEnd = Move(m_turnEnd, m_deadReckoning.GetHeading(), distance);
      }
      // The way of the car waited for is the way to the mark: the bends and the way behind it.
      m_bendMatcher.OnMotion(rotatedDeg, distance);
      m_gentleBendMatcher.OnMotion(rotatedDeg, distance);
      m_pathMatcher.OnMotion(rotatedDeg, distance, m_deadReckoning.GetHeading());
      TrackRoughStretch(step);
    }
    if (!back)
      m_speedScale.OnDistance(step);
    if (IsReady())
      TrackOffRoad(step, timestampNs);
  }
  else
  {
    ResetLag();
    // The way of a car not followed is not known.
    m_pathMatcher.Reset();
    if (speedFresh)
    {
      othersDistanceM = othersStepM = m_deadReckoning.GetSpeed() * dtSec;
      if (m_roadLost)
      {
        m_roadLostDrivenM += othersStepM;
        m_lostCar = Move(*m_lostCar, m_deadReckoning.GetHeading(), othersStepM * m_direction.GetDirection());
      }
    }
  }
  MoveOtherMarks(rotatedDeg, othersDistanceM, othersStepM);

  if (m_roadLost && m_deadReckoning.GetSpeed() > kMovingSpeedMps && now - m_roadLostNotifiedMs >= kRoadLostReminderMs)
    NotifyRoadLost();
  if (IsReady() && m_offRoadCar && m_deadReckoning.GetSpeed() > kMovingSpeedMps &&
      now - m_lastSnapMs >= kSnapIntervalMs)
  {
    m_lastSnapMs = now;
    CheckBackOnRoad();
  }
  if (IsReady() && m_roadLost && m_lostCar && m_deadReckoning.GetSpeed() > kMovingSpeedMps &&
      now - m_lastSnapMs >= kSnapIntervalMs)
  {
    m_lastSnapMs = now;
    CheckRoadAfterLost();
  }
  if (IsReady() && !stopped && m_waitAhead && m_waitAhead->m_probe && m_deadReckoning.GetSpeed() > kMovingSpeedMps &&
      now - m_lastSnapMs >= kSnapIntervalMs)
  {
    m_lastSnapMs = now;
    CheckRoadPastRoundabout();
  }
  // The mark waiting ahead stands on its road, or has lost it just now.
  if (IsReady() && !stopped && !m_waitAhead && !m_roadLost && m_deadReckoning.GetSpeed() > kMovingSpeedMps &&
      now - m_lastSnapMs >= kSnapIntervalMs)
  {
    m_lastSnapMs = now;
    SnapToRoad();
    if (m_turning && !m_onRoad)
      m_turnLeftRoad = true;
    CheckRoundabout();
    if (m_onRoad && !m_turning && now - m_lastBendMatchMs >= kBendMatchIntervalMs)
    {
      m_lastBendMatchMs = now;
      MatchBend();
    }
  }
  TrackRoughRoad();
  if (IsReady() && !m_otherMarks.empty() && m_deadReckoning.GetSpeed() > kMovingSpeedMps &&
      now - m_lastOtherSnapMs >= kSnapIntervalMs)
  {
    m_lastOtherSnapMs = now;
    FollowOtherMarks();
  }
  if (IsReady() && !m_otherMarks.empty() && !m_turning && m_deadReckoning.GetSpeed() > kMovingSpeedMps &&
      now - m_lastMarksWayCheckMs >= kMarksWayCheckMs)
  {
    m_lastMarksWayCheckMs = now;
    CheckMarksByWay();
  }
  if (IsReady() && now - m_lastOutputMs >= kOutputIntervalMs)
  {
    m_lastOutputMs = now;
    if (auto const location = GetLocation())
      m_listener.OnInertialLocation(*location);
  }
}

double InertialNavigator::Rotate(double yawDeltaDeg, double dtSec, int64_t timestampNs, bool trackTurn)
{
  // The gyroscope is compared with GPS by all it has measured.
  m_turnSignChecker.OnGyro(yawDeltaDeg);
  yawDeltaDeg = AbsorbMarkTurn(yawDeltaDeg, dtSec);
  if (trackTurn)
    TrackTurn(yawDeltaDeg, dtSec, timestampNs);
  m_deadReckoning.Rotate(yawDeltaDeg);
  return yawDeltaDeg;
}

double InertialNavigator::DistanceWithLag(double dtSec)
{
  // The car reports its speed late: by the time the speed has changed, the car has already driven with the new one
  // for the time of the lag.
  double const speed = m_deadReckoning.GetSpeed();
  double const bySpeed = m_lagSpeedMps ? m_speedLag.Get() * (speed - *m_lagSpeedMps) : 0;
  m_lagSpeedMps = speed;
  // The accelerometer of the box knows how much faster the car is now than it reports. Without it, or after the
  // car drove backwards, the same distance is added when the car reports the new speed at last.
  int64_t const now = m_clock.NowMs();
  double const fadePart = std::min(1.0, dtSec / kAccelFadeSec);
  double ahead = bySpeed;
  std::optional<double> gain;
  if (!m_direction.HasDrivenBackLately())
    gain = m_boxAccelSpeed.GetGain(now);
  if (gain)
  {
    ahead = *gain * dtSec;
    m_accelAheadM += ahead - bySpeed;
  }
  double const fade = m_accelAheadM * fadePart;
  m_accelAheadM -= fade;
  m_lagPendingM += ahead - fade;
  if (auto const phoneGain = m_phoneAccelSpeed.GetGain(now))
    m_phoneAheadM += *phoneGain * dtSec - bySpeed;
  m_phoneAheadM -= m_phoneAheadM * fadePart;
  double const distance = speed * dtSec + m_lagPendingM;
  m_lagPendingM = std::min(0.0, distance);
  return std::max(0.0, distance);
}

void InertialNavigator::OnSourceAccel(std::array<double, 3> const & accel)
{
  m_boxAccelSpeed.OnAccel(m_clock.NowMs(), accel);
}

void InertialNavigator::OnShake(std::vector<int> const & shakePct, bool still)
{
  int const speedKmh = GetSpeedKmh();
  // To tune the scale and the limit of the stillness, not while driving: the trip log stays small.
  if (shakePct.empty() || !(m_calibrationArmed || still || speedKmh == 0))
    return;
  auto sorted = shakePct;
  std::sort(sorted.begin(), sorted.end());
  size_t const n = sorted.size();
  char buf[128];
  std::snprintf(buf, sizeof(buf), "n=%zu max=%d p90=%d p50=%d still=%d armed=%d speed=%d", n, sorted.back(),
                sorted[std::min(n - 1, n * 9 / 10)], sorted[n / 2], still ? 1 : 0, m_calibrationArmed ? 1 : 0,
                speedKmh);
  LOG(LINFO, (LogHead(m_clock, "SHAKE"), buf));
}

std::optional<double> InertialNavigator::GetPhoneAccelAheadM() const
{
  if (!m_phoneAccelSpeed.IsUsable())
    return {};
  return m_phoneAheadM;
}

std::optional<RoadPoint> InertialNavigator::ChooseBranch(ms::LatLon const & position, double headingDeg)
{
  auto const roads = m_roads.SnapAll(position, headingDeg, kSnapRadiusM);
  bool forks = false;
  for (size_t i = 0; i < roads.size() && !forks; ++i)
  {
    for (size_t j = i + 1; j < roads.size() && !forks; ++j)
    {
      double const apart =
          std::fabs(AngleDiff(Orient(roads[i].m_bearingDeg, headingDeg), Orient(roads[j].m_bearingDeg, headingDeg)));
      forks = apart >= kMinForkDeg && apart <= kMaxForkDeg;
    }
  }
  if (!forks)
    return {};

  RoadPoint const * best = nullptr;
  double bestCost = 0;
  for (auto const & road : roads)
  {
    double const bearing = Orient(road.m_bearingDeg, headingDeg);
    double angle = std::fabs(AngleDiff(bearing, headingDeg));
    if (angle <= kMaxForkBentDeg)
    {
      if (auto const behind =
              RoadWalker::Walk(m_roads, road.m_point, bearing, -kForkBehindM, false /* stopAtCrossing */))
        angle = std::min(angle, std::fabs(AngleDiff(behind->m_bearingDeg, headingDeg)));
    }
    double const cost = Distance(position, road.m_point) + kForkMetersPerDeg * angle;
    if (best == nullptr || cost < bestCost)
    {
      best = &road;
      bestCost = cost;
    }
  }
  return *best;
}

void InertialNavigator::SnapToRoad()
{
  auto const position = m_deadReckoning.GetPosition();
  double const heading = m_deadReckoning.GetHeading();
  auto snapped = m_roads.Snap(position, heading, kSnapRadiusM);
  // A maneuvering car is among the driveways of a yard, they are not branches of its road.
  bool atFork = false;
  if (snapped && m_deadReckoning.GetSpeed() > kMaxManeuverSpeedMps)
  {
    if (auto const branch = ChooseBranch(position, heading))
    {
      atFork = true;
      if (Distance(branch->m_point, snapped->m_point) > kSameForkBranchM)
      {
        LOG(LINFO, (LogHead(m_clock, "RULE", "fork_branch"), "FORK the car goes along the branch",
                    std::round(Distance(position, branch->m_point)), "m aside,",
                    std::round(AngleDiff(Orient(branch->m_bearingDeg, heading), heading)),
                    "degrees off its heading, not along the one", std::round(Distance(position, snapped->m_point)),
                    "m aside,", std::round(AngleDiff(Orient(snapped->m_bearingDeg, heading), heading)), "degrees off"));
      }
      snapped = branch;
    }
  }
  if (!snapped)
  {
    m_onRoad = false;
    m_lastSnapShiftM.reset();
    m_lastSnapBearingDiffDeg.reset();
    m_lastSnapResult = SnapResult::NoRoad;
    m_roadCandidate.reset();
    return;
  }
  // Roads are searched in a square, its corners are farther than the radius.
  double const shift = Distance(position, snapped->m_point);
  m_lastSnapShiftM = shift;
  m_lastSnapBearingDiffDeg = AngleDiff(heading, Orient(snapped->m_bearingDeg, heading));
  bool const otherWay = std::fabs(*m_lastSnapBearingDiffDeg) > DeadReckoning::kMaxSnapHeadingDiffDeg;
  // A maneuvering car is not thrown to a road far aside at once: it is put there after it has driven along it.
  if (shift > kMaxManeuverSnapM && shift <= kSnapRadiusM && m_deadReckoning.GetSpeed() <= kMaxManeuverSpeedMps)
  {
    m_onRoad = false;
    m_lastSnapResult = otherWay ? SnapResult::Angle : SnapResult::Unconfirmed;
    // A car driving backwards along a road is not driving along it yet.
    if (m_direction.IsDrivingBack())
    {
      m_roadCandidate.reset();
      return;
    }
    if (!IsRoadConfirmed(*snapped, heading))
      return;
    LOG(LINFO, (LogHead(m_clock, "RULE", "back_on_road"), "The maneuvering car has driven along a road",
                std::round(shift), "m aside, it is put there"));
    PutOnRoad(snapped->m_point, Orient(snapped->m_bearingDeg, heading), true /* aside */);
    return;
  }
  m_roadCandidate.reset();
  bool const wasOnRoad = m_onRoad;
  m_onRoad = shift <= kSnapRadiusM && m_deadReckoning.SnapToRoad(snapped->m_point, snapped->m_bearingDeg, !atFork);
  m_lastSnapResult = m_onRoad ? SnapResult::OnRoad : shift > kSnapRadiusM ? SnapResult::Far : SnapResult::Angle;
  // See kMaxWaitAheadM. A maneuvering car leaving its road is followed apart.
  if (m_lastSnapResult == SnapResult::Angle && wasOnRoad && !m_turning && m_roadPoint &&
      m_deadReckoning.GetSpeed() > kMaxManeuverSpeedMps && m_deadReckoning.GetAlongErrorM() >= kLostRoadM &&
      IsDrivingStraight())
  {
    // The mark waits on its road.
    StartWaitAhead(std::min(kMaxWaitAheadM, m_deadReckoning.GetAlongErrorM()), *m_roadPoint, "wait_ahead",
                   "The road goes away from the car driving straight");
    return;
  }
  if (m_onRoad)
  {
    m_roadPoint = snapped->m_point;
    m_offRoadM = 0;
    ResetOffRoadSpeed();
    if (std::fabs(*m_lastSnapBearingDiffDeg) <= DeadReckoning::kMaxHeadingPullDiffDeg)
      m_steadyRoad = SteadyRoad{Orient(snapped->m_bearingDeg, heading),
                                snapped->m_point,
                                m_pathM,
                                m_clock.NowMs(),
                                m_rotationDeg,
                                m_speedKmh,
                                m_speedKmh};
  }
}

BendMatcher::Params InertialNavigator::GentleBendParams()
{
  return {kGentleWindowM,    kGentleStepM,       kGentleSmoothM,         kGentleMinBendDeg,
          kGentleMaxDiffDeg, kGentleClearAsideM, kGentleMinAsideDiffDeg, kGentleMaxBendDeg};
}

void InertialNavigator::MatchBend()
{
  // The calculated distance is wrong by tens of meters, and the road bends more often than the car turns at a
  // crossing: the car is moved along the road to where the bends of the road fit its rotation.
  auto const position = m_deadReckoning.GetPosition();
  double const heading = m_deadReckoning.GetHeading();
  // After a long way the along error is larger than that, see TurnMatcher::kMaxFarSearchM.
  double const nearShiftM = std::min(kMaxBendShiftM, std::max(kMinBendSearchM, m_deadReckoning.GetAccuracy()));
  double const maxShiftM =
      std::max(nearShiftM, std::min(TurnMatcher::kMaxFarSearchM, m_deadReckoning.GetAlongErrorM()));
  std::string whyNot;
  auto const aheadM = m_bendMatcher.Match(m_roads, position, heading, maxShiftM, &whyNot);
  if (!aheadM)
  {
    if (!whyNot.empty() && (!m_bendWhyNotPathM || m_pathM - *m_bendWhyNotPathM >= m_bendMatcher.GetWindowM()))
    {
      m_bendWhyNotPathM = m_pathM;
      LOG(LINFO, (LogHead(m_clock, "EVENT", "bend_told_nothing"), "Bend: tells nothing, searched",
                  std::round(maxShiftM), "m:", whyNot));
    }
    if (m_clock.NowMs() - m_lastGentleBendMatchMs >= kGentleBendMatchIntervalMs)
    {
      m_lastGentleBendMatchMs = m_clock.NowMs();
      MatchGentleBend();
    }
    return;
  }
  ApplyBend(*aheadM, false /* gentle */);
}

void InertialNavigator::MatchGentleBend()
{
  auto const position = m_deadReckoning.GetPosition();
  double const heading = m_deadReckoning.GetHeading();
  // The search reaches farther than the clear-aside distance on both sides of the best fit: the check is empty
  // otherwise.
  double const maxShiftM = std::max(2 * kGentleClearAsideM,
                                    std::min(kMaxBendShiftM, std::max(kMinBendSearchM, m_deadReckoning.GetAccuracy())));
  std::string whyNot;
  auto const aheadM = m_gentleBendMatcher.Match(m_roads, position, heading, maxShiftM, &whyNot);
  if (!aheadM)
  {
    m_lastGentleBend.reset();
    if (!whyNot.empty() && (!m_gentleWhyNotPathM || m_pathM - *m_gentleWhyNotPathM >= m_gentleBendMatcher.GetWindowM()))
    {
      m_gentleWhyNotPathM = m_pathM;
      LOG(LINFO, (LogHead(m_clock, "EVENT", "gentle_bend_told_nothing"), "Gentle bend: tells nothing, searched",
                  std::round(maxShiftM), "m:", whyNot));
    }
    return;
  }
  ApplyBend(*aheadM, true /* gentle */);
}

void InertialNavigator::ApplyBend(double aheadM, bool gentle)
{
  auto const position = m_deadReckoning.GetPosition();
  double const heading = m_deadReckoning.GetHeading();
  std::string const tag = gentle ? "Gentle bend:" : "Bend:";
  // The kind goes into the head, the sentences keep their tag.
  std::string const kind = gentle ? "kind=gentle" : "kind=bend";
  char const * const where = gentle ? "gentle bend" : "bend";
  // Two gentle comparisons agree only when no ordinary answer comes between them.
  if (!gentle)
    m_lastGentleBend.reset();
  if (std::fabs(aheadM) < kMinBendShiftM)
  {
    LOG(LINFO, (LogHead(m_clock, "RULE", "bend_confirmed"), kind, tag, "the position fits the road, ahead by",
                std::round(aheadM), "m"));
    m_lastGentleBend.reset();
    // The place along the road is confirmed: the distance error is gone as after a move.
    m_deadReckoning.SetPosition(position);
    // The long window tells the place within some meters: too rough for the speed error of the stretches between
    // the bends.
    if (!gentle && LearnRoughSpeed(aheadM, where))
      StartRoughStretch(aheadM);
    return;
  }
  bool const slow = m_deadReckoning.GetSpeed() < kMinBendMoveSpeedMps;
  // A far place is moved to only when the bends tell it repeatedly: a far road may have a similar bend.
  bool const far = std::fabs(aheadM) > kFarBendShiftM;
  if ((slow || far) && !IsSlowBendConfirmed(aheadM))
  {
    LOG(LINFO, (tag, "ahead by", std::round(aheadM), "m, but", slow ? "the car is too slow" : "it is far",
                "to trust it at once"));
    return;
  }
  // The long window is rough: a large shift is moved only when the next comparison tells the same.
  if (gentle && std::fabs(aheadM) >= kGentleBigShiftM)
  {
    auto const previous = m_lastGentleBend;
    m_lastGentleBend = GentleBend{m_deadReckoning.GetFixCount(), aheadM};
    if (!previous || previous->m_fixCount != m_deadReckoning.GetFixCount() ||
        std::fabs(aheadM - previous->m_aheadM) > kGentleAgreeM)
    {
      LOG(LINFO, (tag, "ahead by", std::round(aheadM), "m, waits for the next comparison"));
      return;
    }
  }
  // Through the crossings on the way: the bends were compared with the road going straight on through them, and
  // they fit it. A car back on a road after a parking lot was 32 m behind its mark by the bends, as GPS told
  // too, and was left there because of a crossing on these 32 m.
  auto const walked = RoadWalker::Walk(m_roads, position, heading, -aheadM, false /* stopAtCrossing */);
  if (!walked || std::fabs(walked->m_appliedM + aheadM) > 1)
  {
    LOG(LINFO, (tag, "ahead by", std::round(aheadM), "m, but the road is not followed that far"));
    return;
  }
  // Told repeatedly: by a slow car, or because the place is far, which a fast car tells too.
  if (slow || far)
    LOG(LINFO, (LogHead(m_clock, "RULE", "bend_moved_repeated"), kind, tag, "moved along the road by",
                std::round(-aheadM), "m, told repeatedly"));
  else
    LOG(LINFO,
        (LogHead(m_clock, "RULE", "bend_moved"), kind, tag, "moved along the road by", std::round(-aheadM), "m"));
  m_lastGentleBend.reset();
  LearnRoughSpeed(aheadM, where);
  SetRoadPosition(walked->m_position, walked->m_bearingDeg);
}

bool InertialNavigator::IsSlowBendConfirmed(double aheadM)
{
  double const distanceM = m_deadReckoning.GetDistanceSinceFix();
  if (!m_slowBends || m_slowBends->m_fixCount != m_deadReckoning.GetFixCount() ||
      std::fabs(aheadM - m_slowBends->m_firstAheadM) > kSlowBendAgreeM)
  {
    m_slowBends = SlowBends{m_deadReckoning.GetFixCount(), aheadM, distanceM, 1};
    return false;
  }
  ++m_slowBends->m_count;
  return m_slowBends->m_count >= kSlowBendCount && distanceM - m_slowBends->m_firstDistanceM >= kSlowBendDriveM;
}

void InertialNavigator::TrackTurn(double yawDeltaDeg, double dtSec, int64_t timestampNs)
{
  // When the turn is over, the car is moved to the crossing it has turned at.
  if (!IsReady())
    return;
  double const yawRateDeg = yawDeltaDeg / dtSec;
  m_turnRotationDeg += std::fabs(yawDeltaDeg);
  m_rotationDeg += std::fabs(yawDeltaDeg);
  if (m_steadyRoad)
  {
    m_steadyRoad->m_minKmh = std::min(m_steadyRoad->m_minKmh, m_speedKmh);
    m_steadyRoad->m_maxKmh = std::max(m_steadyRoad->m_maxKmh, m_speedKmh);
  }
  if (!m_turning)
  {
    if (std::fabs(yawRateDeg) < kTurnStartRateDeg)
      return;
    m_turning = true;
    m_turnFromBearing = m_deadReckoning.GetHeading();
    m_turnStart = m_deadReckoning.GetPosition();
    m_turnEnd = m_turnStart;
    m_turnFromRoad = m_onRoad;
    m_turnLeftRoad = false;
    m_turnSteadyFromBearing.reset();
    if (m_steadyRoad && m_pathM - m_steadyRoad->m_pathM <= kTurnFromRoadM && m_offRoadM <= kTurnFromRoadOffM)
      m_turnSteadyFromBearing = m_steadyRoad->m_bearingDeg;
    m_turnCalmSinceNs.reset();
    m_turnRotationDeg = 0;
    m_turnStartNs = timestampNs;
    m_turnStartPathM = m_pathM;
    m_turnMinKmh = m_turnMaxKmh = m_speedKmh;
    for (auto & mark : m_otherMarks)
    {
      mark.m_turnStart = mark.m_deadReckoning.GetPosition();
      mark.m_turnEnd = mark.m_turnStart;
      mark.m_turnFromBearing = mark.m_deadReckoning.GetHeading();
      mark.m_turnFromRoad = mark.m_onRoad;
    }
    return;
  }
  m_turnMinKmh = std::min(m_turnMinKmh, m_speedKmh);
  m_turnMaxKmh = std::max(m_turnMaxKmh, m_speedKmh);

  if (std::fabs(yawRateDeg) >= kTurnEndRateDeg)
  {
    m_turnCalmSinceNs.reset();
    return;
  }
  if (!m_turnCalmSinceNs)
  {
    m_turnCalmSinceNs = timestampNs;
    return;
  }
  if (timestampNs - *m_turnCalmSinceNs < kTurnEndCalmNs)
    return;

  m_turning = false;
  MatchTurn(timestampNs);
}

void InertialNavigator::MatchTurn(int64_t timestampNs)
{
  // See kTurnFromRoadM.
  if (m_turnSteadyFromBearing && (m_turnFromRoad || m_turnMaxKmh / 3.6 > kMaxManeuverSpeedMps))
  {
    LOG(LINFO, ("The turn starts on the road the car was on, from", std::round(*m_turnSteadyFromBearing), "not",
                std::round(m_turnFromBearing), m_turnFromRoad ? "" : "off the roads"));
    m_turnFromRoad = true;
    m_turnFromBearing = *m_turnSteadyFromBearing;
  }
  double const toBearing = m_deadReckoning.GetHeading();
  double const turnDeg = std::fabs(AngleDiff(toBearing, m_turnFromBearing));
  auto const corner = Move(m_turnStart, m_turnFromBearing, kTurnCornerAheadM);
  auto const [farAheadM, farBehindM] =
      m_turnFromRoad ? GetFarCrossingM(m_deadReckoning, m_roadSincePathM) : std::pair<double, double>();
  // The road the car came by ends at a turn, a bend goes on along it.
  bool const turned = turnDeg >= TurnMatcher::kMinTurnDeg;
  if (turned)
    m_roadSincePathM = m_pathM;
  // For the trip log, to try other rules on real trips: the turn with the second the car went straight after it,
  // and the crossings around where it has started by the calculation.
  char buf[160];
  std::snprintf(buf, sizeof(buf),
                "from=%ld to=%ld rot=%ld sec=%.1f m=%ld kmh=%d-%d road=%d acc=%ld cr=", std::lround(m_turnFromBearing),
                std::lround(toBearing), std::lround(m_turnRotationDeg), (timestampNs - m_turnStartNs) / 1e9,
                std::lround(m_pathM - m_turnStartPathM), m_turnMinKmh, m_turnMaxKmh, m_turnFromRoad ? 1 : 0,
                std::lround(m_deadReckoning.GetAccuracy()));
  LOG(LINFO,
      (LogHead(m_clock, "TURN"), buf + TurnMatcher::DescribeCrossings(m_roads, corner, m_turnFromBearing, toBearing)));
  if (m_turnRotationDeg - turnDeg > kMaxExtraTurnRotationDeg)
  {
    LOG(LINFO,
        (LogHead(m_clock, "EVENT", "turn_winding"), "Turn from", std::round(m_turnFromBearing), "to",
         std::round(toBearing), "rotating by", std::round(m_turnRotationDeg), "is a roundabout or a winding road"));
    if (turned)
      ResetOtherRoadSince();
    return;
  }
  // A car maneuvering off the roads turns where it is, in a yard or at a parking place, not at a crossing of the
  // streets around. Of 3 such turns moved to a crossing on October 11 two were moved away from the car, by 17 and
  // 28 m. Moving only to a single crossing that fits did not help: that day driven again, one of the two had a
  // single crossing left by a meter, and was moved 26 m away.
  bool const maneuvering = !m_turnFromRoad && m_turnMaxKmh / 3.6 <= kMaxManeuverSpeedMps;
  // A turn around has no crossing: the car turns on its road, or a ramp loops onto another one.
  if (!maneuvering && turnDeg > TurnMatcher::kMaxTurnDeg && MatchLoop(toBearing))
  {
    ResetOtherRoadSince();
    return;
  }

  auto const position = m_deadReckoning.GetPosition();
  auto const here = RoadGoing(position, toBearing);
  std::string whyNot;
  std::vector<ms::LatLon> crossings;
  std::vector<ms::LatLon> far;
  auto const crossing = TurnMatcher::FindCrossing(
      m_roads, corner, m_turnFromBearing, toBearing, m_deadReckoning.GetAccuracy(), &whyNot,
      !m_turnFromRoad /* onlyOne */, &crossings, farAheadM, farBehindM, &far, m_deadReckoning.GetAlongErrorM());
  // The whole turn is moved to a crossing: the car has driven the same way after it. The way of the turn is moved as
  // it was driven: the snapping may have taken the car to a road aside meanwhile, on October 16 to a street 38 m from
  // the right one, and the turn moved from there was not on the right one either.
  auto const movedTo = [&](ms::LatLon const & to) -> std::optional<TurnPlace>
  {
    ms::LatLon const moved(m_turnEnd.m_lat + to.m_lat - corner.m_lat, m_turnEnd.m_lon + to.m_lon - corner.m_lon);
    auto road = m_roads.Snap(moved, toBearing, kTurnSnapRadiusM);
    if (!road)
      return {};
    road->m_bearingDeg = Orient(road->m_bearingDeg, toBearing);
    double const shiftM = Distance(corner, to);
    double const aheadM = shiftM * std::cos(math::DegToRad(AngleDiff(Bearing(to, corner), m_turnFromBearing)));
    return TurnPlace{*road, shiftM, aheadM};
  };
  auto const stay = here ? std::optional<TurnPlace>(TurnPlace{*here, {}}) : std::nullopt;

  TurnPlaces places;
  if (maneuvering)
  {
    LOG(LINFO, (LogHead(m_clock, "EVENT", "turn_not_at_crossing"), "Turn from", std::round(m_turnFromBearing), "to",
                std::round(toBearing), "is not at a crossing: the car was maneuvering off the roads at up to",
                m_turnMaxKmh, "km/h"));
    places.m_chosen = stay;
  }
  else if (!crossing)
  {
    LOG(LINFO, (LogHead(m_clock, "EVENT", "turn_not_at_crossing"), "Turn from", std::round(m_turnFromBearing), "to",
                std::round(toBearing), "is not at a crossing:", whyNot));
    places.m_chosen = stay;
  }
  else if (auto const moved = movedTo(*crossing); !moved)
  {
    LOG(LINFO, ("No road after the turn at the crossing", *crossing));
    places.m_chosen = stay;
  }
  else if (m_turnFromRoad && !m_turnLeftRoad && here &&
           Distance(here->m_point, moved->m_road.m_point) > kMaxFollowedTurnMoveM)
  {
    // The road the regular snapping keeps the car on, or takes it to in a moment.
    LOG(LINFO, (LogHead(m_clock, "RULE", "turn_followed_roads"), "Turn from", std::round(m_turnFromBearing), "to",
                std::round(toBearing), "has followed the roads, the crossing", std::round(Distance(corner, *crossing)),
                "m away would move the car by", std::round(Distance(here->m_point, moved->m_road.m_point)), "m"));
    places.m_chosen = stay;
  }
  else
  {
    places.m_chosen = moved;
  }

  // The other places the turn fits, on other roads than the chosen one.
  std::vector<TurnPlace> fitting;
  if (stay)
    fitting.push_back(*stay);
  // Where the car is put at each crossing the turn fits, the chosen one too.
  std::vector<ms::LatLon> atCrossings;
  for (auto const & to : crossings)
  {
    if (auto const moved = movedTo(to))
    {
      fitting.push_back(*moved);
      atCrossings.push_back(moved->m_road.m_point);
    }
  }
  for (auto const & to : far)
  {
    if (auto moved = movedTo(to))
    {
      moved->m_far = true;
      fitting.push_back(*moved);
    }
  }
  for (auto const & place : fitting)
  {
    auto const sameRoad = [&](TurnPlace const & other)
    { return AsideM(place.m_road.m_point, other.m_road.m_point, toBearing) <= kOtherRoadAsideM; };
    if ((!places.m_chosen || !sameRoad(*places.m_chosen)) &&
        std::none_of(places.m_others.begin(), places.m_others.end(), sameRoad))
    {
      places.m_others.push_back(place);
    }
  }
  std::string byWay;
  if (CheckPlacesByWay(position, places, byWay))
    LOG(LINFO, (LogHead(m_clock, "EVENT", "turn_told_by_way"), "Turn from", std::round(m_turnFromBearing), "to",
                std::round(toBearing), byWay));

  // The other marks turn too, a mark whose road has no road the new way is not where the car is.
  bool const atCrossing = !maneuvering && turnDeg >= TurnMatcher::kMinTurnDeg && turnDeg <= TurnMatcher::kMaxTurnDeg;
  auto const otherWithRoad = TurnOtherMarks(toBearing, atCrossing, turned);
  if (!places.m_chosen && atCrossing && otherWithRoad)
  {
    TakeOtherMark(*otherWithRoad, false /* keepShown */, "mark_switched_turn",
                  "the car has turned where the road of the shown one has no road that way");
  }
  else if (places.m_chosen && places.m_chosen->m_shiftM)
  {
    auto const & chosen = *places.m_chosen;
    m_lastTurnShiftM = chosen.m_shiftM;
    // The car may be at any crossing the turn fits: the next turns and bends search that far. On November 11 at
    // 12:48:46 the nearest of 6 crossings was the wrong one, and the next turn searched 25 m only and found nothing.
    double spreadM = 0;
    for (auto const & point : atCrossings)
      spreadM = std::max(spreadM, Distance(point, chosen.m_road.m_point));
    // A car turning slowly where the way driven misses the roads may be in a yard missing on the map: its place is
    // known no better than before. On November 11 at 19:18:51 such a turn in a yard was moved by 21 m, 24 m from GPS.
    std::optional<double> keptAccuracyM;
    if (m_turnMaxKmh / 3.6 <= kMaxManeuverSpeedMps)
      if (auto const misses = m_pathMatcher.CountMissesAt(m_roads, chosen.m_road.m_point);
          misses && *misses > kWayFitMisses)
        keptAccuracyM = m_deadReckoning.GetAccuracy();
    bool const known = spreadM <= TurnMatcher::kSameCrossingM && !keptAccuracyM;
    double const accuracyM = std::max(spreadM, keptAccuracyM.value_or(0));
    LOG(LINFO, (LogHead(m_clock, "RULE", "turn_moved_to_crossing"), "Turn from", std::round(m_turnFromBearing), "to",
                std::round(toBearing), "is moved to the crossing by", std::round(*m_lastTurnShiftM), "m",
                known ? "" : ", the car may be farther from it by",
                known ? "" : std::to_string(std::lround(accuracyM)) + " m"));
    // The crossing is a known place, the distance error is gone. The heading stays the gyroscope's: the road found
    // for the turn was 31° off on October 21, and a turn still going on was counted twice on October 23.
    if (known)
      LearnRoughSpeed(chosen.m_aheadM, "turn");
    SetRoadPosition(chosen.m_road.m_point, chosen.m_road.m_bearingDeg, true /* keepHeading */);
    m_deadReckoning.TrustRoad();
    if (!known)
    {
      // Neither the stretch ending here nor the one starting tells the speed error.
      m_roughStretch.reset();
      m_deadReckoning.WidenAccuracy(accuracyM);
    }
  }
  for (auto const & place : places.m_others)
  {
    AddOtherMark(place.m_road, toBearing,
                 place.m_far      ? "at a far crossing the turn fits"
                 : place.m_shiftM ? "at a crossing the turn fits"
                                  : "where the turn has ended",
                 place.m_far);
  }
}

std::optional<RoadPoint> InertialNavigator::RoadGoing(ms::LatLon const & position, double bearingDeg)
{
  auto road = m_roads.Snap(position, bearingDeg, kSnapRadiusM);
  if (!road || Distance(position, road->m_point) > kSnapRadiusM)
    return {};
  road->m_bearingDeg = Orient(road->m_bearingDeg, bearingDeg);
  if (std::fabs(AngleDiff(road->m_bearingDeg, bearingDeg)) > DeadReckoning::kMaxSnapHeadingDiffDeg)
    return {};
  return road;
}

double InertialNavigator::AsideM(ms::LatLon const & a, ms::LatLon const & b, double bearingDeg)
{
  return std::fabs(Distance(a, b) * std::sin(math::DegToRad(AngleDiff(Bearing(a, b), bearingDeg))));
}

bool InertialNavigator::CheckPlacesByWay(ms::LatLon const & position, TurnPlaces & places, std::string & why)
{
  if (places.m_others.empty())
    return false;
  auto const chosenMisses =
      m_pathMatcher.CountMissesAt(m_roads, places.m_chosen ? places.m_chosen->m_road.m_point : position);
  if (!chosenMisses)
    return false;
  std::vector<int> misses;
  std::string list;
  for (auto const & place : places.m_others)
  {
    misses.push_back(m_pathMatcher.CountMissesAt(m_roads, place.m_road.m_point).value_or(*chosenMisses));
    list += (list.empty() ? "" : ",") + std::to_string(misses.back());
  }
  why = "WAY misses the roads at " + std::to_string(*chosenMisses) + " points where the rules put the car, " + list +
        " at the other places";
  auto const best = std::min_element(misses.begin(), misses.end());
  // The way lies on no roads, e.g. through a parking lot missing on the map: it tells nothing.
  if (std::min(*best, *chosenMisses) > kWayFitMisses)
    return true;
  std::optional<size_t> better;
  for (size_t i = 0; i < misses.size(); ++i)
    if (IsWayBetterAt(*chosenMisses, misses[i], places.m_others[i].m_far) && (!better || misses[i] < misses[*better]))
      better = i;
  if (better)
  {
    auto const index = *better;
    auto const taken = places.m_others[index];
    if (places.m_chosen)
      places.m_others[index] = *places.m_chosen;
    else
      places.m_others.erase(places.m_others.begin() + index);
    places.m_chosen = taken;
    why += ", the car is put where the way lies on the roads";
  }
  return true;
}

void InertialNavigator::MoveOtherMarks(double rotatedDeg, double distanceM, double stepM)
{
  for (auto & mark : m_otherMarks)
  {
    auto & reckoning = mark.m_deadReckoning;
    reckoning.Rotate(rotatedDeg);
    if (m_direction.IsDrivingBack())
    {
      reckoning.ReverseBy(distanceM);
    }
    else
    {
      reckoning.AdvanceBy(distanceM);
      if (m_turning)
        mark.m_turnEnd = Move(mark.m_turnEnd, reckoning.GetHeading(), distanceM);
    }
    // A turn takes a car aside from both roads for a while, as the shown one.
    if (!mark.m_onRoad && !m_turning)
      mark.m_offRoadM += stepM;
  }
}

void InertialNavigator::FollowOtherMarks()
{
  auto const shown = m_offRoadCar ? *m_offRoadCar : m_deadReckoning.GetPosition();
  double const shownHeading = m_deadReckoning.GetHeading();
  for (size_t i = 0; i < m_otherMarks.size();)
  {
    auto & mark = m_otherMarks[i];
    auto & reckoning = mark.m_deadReckoning;
    auto const position = reckoning.GetPosition();
    auto const road = m_roads.Snap(position, reckoning.GetHeading(), kSnapRadiusM);
    mark.m_onRoad = road && Distance(position, road->m_point) <= kSnapRadiusM &&
                    reckoning.SnapToRoad(road->m_point, road->m_bearingDeg);
    if (mark.m_onRoad)
    {
      // As the shown one, which is followed apart after that much.
      if (mark.m_offRoadM >= kManeuverOffRoadM)
        mark.m_roadSincePathM = m_pathM;
      mark.m_offRoadM = 0;
    }
    std::string dropped;
    if (!mark.m_onRoad && mark.m_offRoadM >= kLostRoadM)
    {
      dropped = "its road has ended " + std::to_string(std::lround(mark.m_offRoadM)) + " m behind";
    }
    else if (Distance(reckoning.GetPosition(), shown) <= kSameMarkM &&
             std::fabs(AngleDiff(reckoning.GetHeading(), shownHeading)) <= DeadReckoning::kMaxSnapHeadingDiffDeg)
    {
      dropped = "it is where the shown one is";
    }
    else if (mark.m_onRoad && m_onRoad && !m_offRoadCar && !m_turning &&
             std::fabs(AngleDiff(reckoning.GetHeading(), shownHeading)) <= DeadReckoning::kMaxSnapHeadingDiffDeg &&
             IsOnShownRoad(reckoning.GetPosition()))
    {
      double const awayM = Distance(reckoning.GetPosition(), shown);
      dropped = "it is on the road of the shown one " + std::to_string(std::lround(awayM)) + " m away";
      // Two marks of one road tell the error of the way: the car may be there still.
      if (!mark.m_far)
        m_deadReckoning.WidenAccuracy(awayM);
    }
    else
    {
      for (size_t j = 0; j < i && dropped.empty(); ++j)
        if (Distance(reckoning.GetPosition(), m_otherMarks[j].m_deadReckoning.GetPosition()) <= kSameMarkM)
          dropped = "it is where another one is";
    }
    if (dropped.empty())
    {
      ++i;
      continue;
    }
    LOG(LINFO, (LogHead(m_clock, "EVENT", "other_mark_dropped"), "Other mark dropped:", dropped, ", left",
                m_otherMarks.size() - 1));
    m_otherMarks.erase(m_otherMarks.begin() + i);
  }
  // The shown mark stands lost while the car may be on another road.
  if (m_roadLost)
  {
    if (auto const other = FindOtherMarkOnRoad())
      TakeOtherMark(*other, false /* keepShown */, "mark_switched_stand_lost", "the shown one stands lost");
  }
}

bool InertialNavigator::IsOnShownRoad(ms::LatLon const & position)
{
  auto const shown = m_deadReckoning.GetPosition();
  double const distanceM = Distance(shown, position);
  if (distanceM > kSameRoadCheckM)
    return false;
  double const heading = m_deadReckoning.GetHeading();
  double const aheadM = distanceM * std::cos(math::DegToRad(AngleDiff(Bearing(shown, position), heading)));
  // Through the crossings: the road going straight on is the same road.
  auto const walked = RoadWalker::Walk(m_roads, shown, heading, aheadM, false /* stopAtCrossing */);
  return walked && Distance(walked->m_position, position) <= kSameRoadAsideM;
}

void InertialNavigator::CheckMarksByWay()
{
  auto const shownMisses = m_pathMatcher.CountMissesAt(m_roads, m_deadReckoning.GetPosition());
  if (!shownMisses)
    return;
  std::vector<int> misses;
  for (auto const & mark : m_otherMarks)
    misses.push_back(m_pathMatcher.CountMissesAt(m_roads, mark.m_deadReckoning.GetPosition()).value_or(*shownMisses));
  auto const best = std::min_element(misses.begin(), misses.end());
  if (std::min(*best, *shownMisses) > kWayFitMisses)
    return;
  std::optional<size_t> better;
  for (size_t i = 0; i < misses.size(); ++i)
    if (IsWayBetterAt(*shownMisses, misses[i], m_otherMarks[i].m_far) && (!better || misses[i] < misses[*better]))
      better = i;
  if (better)
  {
    TakeOtherMark(*better, !m_roadLost /* keepShown */,
                  m_otherMarks[*better].m_far ? "far_mark_taken" : "mark_switched_by_way",
                  "WAY misses the roads at " + std::to_string(*shownMisses) + " points where it was shown, at " +
                      std::to_string(misses[*better]) + " there" + (m_otherMarks[*better].m_far ? " far" : ""));
  }
}

bool InertialNavigator::IsWayBetterAt(int shownMisses, int misses, bool far) const
{
  if (far)
    return !m_atRoundabout && shownMisses >= kFarMarkMisses && misses == 0;
  return shownMisses >= misses + kWayMoreMisses;
}

std::optional<size_t> InertialNavigator::FindOtherMarkOnRoad() const
{
  std::optional<size_t> found;
  for (size_t i = 0; i < m_otherMarks.size(); ++i)
    if (m_otherMarks[i].m_onRoad && (!found || (m_otherMarks[*found].m_far && !m_otherMarks[i].m_far)))
      found = i;
  return found;
}

void InertialNavigator::ResetOtherRoadSince()
{
  for (auto & mark : m_otherMarks)
    mark.m_roadSincePathM = m_pathM;
}

std::optional<size_t> InertialNavigator::TurnOtherMarks(double toBearingDeg, bool atCrossing, bool turned)
{
  std::optional<size_t> withRoad;
  // The roads after the far crossings of the marks, they are other marks then.
  std::vector<RoadPoint> farRoads;
  for (size_t i = 0; i < m_otherMarks.size();)
  {
    auto & mark = m_otherMarks[i];
    auto & reckoning = mark.m_deadReckoning;
    auto const position = reckoning.GetPosition();
    auto const here = RoadGoing(position, toBearingDeg);
    std::optional<RoadPoint> road;
    if (atCrossing)
    {
      auto const corner = Move(mark.m_turnStart, mark.m_turnFromBearing, kTurnCornerAheadM);
      auto const movedTo = [&](ms::LatLon const & crossing)
      {
        ms::LatLon const moved(mark.m_turnEnd.m_lat + crossing.m_lat - corner.m_lat,
                               mark.m_turnEnd.m_lon + crossing.m_lon - corner.m_lon);
        return m_roads.Snap(moved, toBearingDeg, kTurnSnapRadiusM);
      };
      auto const [farAheadM, farBehindM] =
          mark.m_turnFromRoad ? GetFarCrossingM(reckoning, mark.m_roadSincePathM) : std::pair<double, double>();
      std::vector<ms::LatLon> far;
      if (auto const crossing = TurnMatcher::FindCrossing(
              m_roads, corner, mark.m_turnFromBearing, toBearingDeg, reckoning.GetAccuracy(), nullptr,
              !mark.m_turnFromRoad, nullptr, farAheadM, farBehindM, &far, reckoning.GetAlongErrorM()))
      {
        road = movedTo(*crossing);
        // As the shown one: a mark that has followed the roads is where they have taken it.
        if (road && mark.m_turnFromRoad && here && Distance(here->m_point, road->m_point) > kMaxFollowedTurnMoveM)
          road.reset();
      }
      for (auto const & crossing : far)
      {
        if (auto farRoad = movedTo(crossing))
        {
          farRoad->m_bearingDeg = Orient(farRoad->m_bearingDeg, toBearingDeg);
          farRoads.push_back(*farRoad);
        }
      }
    }
    // As the shown one, on every turn: after a U-turn the road behind is the road the car has left.
    if (turned)
      mark.m_roadSincePathM = m_pathM;
    if (road)
    {
      reckoning.MoveTo(road->m_point);
      reckoning.SetHeading(Orient(road->m_bearingDeg, toBearingDeg));
      mark.m_onRoad = true;
      mark.m_offRoadM = 0;
    }
    else if (!here && atCrossing)
    {
      LOG(LINFO, (LogHead(m_clock, "EVENT", "other_mark_dropped"),
                  "Other mark dropped: the car has turned where its road has no road that way, left",
                  m_otherMarks.size() - 1));
      m_otherMarks.erase(m_otherMarks.begin() + i);
      continue;
    }
    // A far mark is taken only by the way, see IsWayBetterAt(): on October 22 at 21:07:33 a car turning into a yard
    // missing on the map took one 150 m away.
    if ((road || here) && !mark.m_far && !withRoad)
      withRoad = i;
    ++i;
  }
  for (auto const & road : farRoads)
    AddOtherMark(road, toBearingDeg, "at a far crossing another one fits", true /* far */);
  return withRoad;
}

std::pair<double, double> InertialNavigator::GetFarCrossingM(DeadReckoning const & reckoning,
                                                             double roadSincePathM) const
{
  // Measured to where the turn has started.
  double const turnM = m_pathM - m_turnStartPathM;
  double const aheadM = std::max(0.0, std::min(kMaxFarCrossingM, reckoning.GetDistanceSinceFix() - turnM));
  return {aheadM, std::max(0.0, std::min(aheadM, m_turnStartPathM - roadSincePathM))};
}

void InertialNavigator::AddOtherMark(RoadPoint const & road, double headingDeg, std::string const & why, bool far)
{
  auto const sameRoad = [&](ms::LatLon const & other)
  { return AsideM(road.m_point, other, headingDeg) <= kOtherRoadAsideM; };
  if (sameRoad(m_deadReckoning.GetPosition()) ||
      std::any_of(m_otherMarks.begin(), m_otherMarks.end(),
                  [&](OtherMark const & mark) { return sameRoad(mark.m_deadReckoning.GetPosition()); }))
  {
    return;
  }
  if (m_otherMarks.size() + 1 >= kMaxMarks)
  {
    LOG(LINFO, ("Other mark not added", why, ": there are", kMaxMarks, "marks already"));
    return;
  }
  OtherMark mark;
  mark.m_deadReckoning = m_deadReckoning;
  mark.m_deadReckoning.MoveTo(road.m_point);
  mark.m_deadReckoning.SetHeading(Orient(road.m_bearingDeg, headingDeg));
  mark.m_turnStart = mark.m_turnEnd = road.m_point;
  mark.m_turnFromBearing = mark.m_deadReckoning.GetHeading();
  mark.m_roadSincePathM = m_pathM;
  mark.m_far = far;
  mark.m_segment = m_direction.GetMarkSegment();
  m_otherMarks.push_back(mark);
  LOG(LINFO, (LogHead(m_clock, "EVENT", "other_mark_added"), "Other mark added", why, ",",
              std::round(AsideM(road.m_point, m_deadReckoning.GetPosition(), headingDeg)),
              "m aside of the shown one at", road.m_point, ", marks", m_otherMarks.size() + 1));
}

void InertialNavigator::TakeOtherMark(size_t index, bool keepShown, std::string_view name, std::string const & why)
{
  CHECK_LESS(index, m_otherMarks.size(), ());
  auto const taken = m_otherMarks[index];
  m_otherMarks.erase(m_otherMarks.begin() + index);
  auto const carSegment = m_direction.GetCarSegment();
  auto const shownSegment = m_direction.SwapMarkSegment(taken.m_segment);
  if (keepShown)
  {
    OtherMark shown;
    shown.m_deadReckoning = m_deadReckoning;
    if (m_offRoadCar)
      shown.m_deadReckoning.MoveTo(*m_offRoadCar);
    shown.m_onRoad = m_onRoad && !m_offRoadCar;
    shown.m_offRoadM = shown.m_onRoad ? 0 : m_offRoadM;
    shown.m_roadSincePathM = m_roadSincePathM;
    shown.m_turnStart = m_turnStart;
    shown.m_turnEnd = m_turnEnd;
    shown.m_turnFromBearing = m_turnFromBearing;
    shown.m_turnFromRoad = m_turnFromRoad;
    // The car followed apart has driven its own way since it was told.
    shown.m_segment = m_offRoadCar ? carSegment : shownSegment;
    m_otherMarks.push_back(shown);
  }
  EndFollowingApart();
  m_deadReckoning = taken.m_deadReckoning;
  m_headingSource = HeadingSource::Road;
  m_pathMatcher.SetHeading(m_deadReckoning.GetHeading());
  SetRoadPoint(m_deadReckoning.GetPosition());
  m_onRoad = taken.m_onRoad;
  m_offRoadM = taken.m_offRoadM;
  m_roadSincePathM = taken.m_roadSincePathM;
  m_turnStart = taken.m_turnStart;
  m_turnEnd = taken.m_turnEnd;
  m_turnFromBearing = taken.m_turnFromBearing;
  m_turnFromRoad = taken.m_turnFromRoad;
  m_roadCandidate.reset();
  m_slowBends.reset();
  m_lastGentleBend.reset();
  m_markTurnLeftDeg.reset();
  m_steadyRoad.reset();
  m_turnSteadyFromBearing.reset();
  m_roughStretch.reset();
  LeaveRoundabout();
  LOG(LINFO, (LogHead(m_clock, "RULE", name), "The car is shown on another road it may be on:", why, ", marks",
              m_otherMarks.size() + 1, "at", m_deadReckoning.GetPosition()));
  m_listener.OnMarkSwitched();
}

std::vector<ms::LatLon> InertialNavigator::GetOtherMarkPositions() const
{
  std::vector<ms::LatLon> positions;
  for (auto const & mark : m_otherMarks)
    positions.push_back(mark.m_deadReckoning.GetPosition());
  return positions;
}

bool InertialNavigator::SwitchMark()
{
  if (m_otherMarks.empty())
    return false;
  TakeOtherMark(0, !m_roadLost /* keepShown */, "mark_switched_by_user", "the user has switched the marks");
  return true;
}

void InertialNavigator::DropOtherMarks()
{
  if (m_otherMarks.empty())
    return;
  LOG(LINFO, ("Other marks dropped, the place of the car is known:", m_otherMarks.size()));
  m_otherMarks.clear();
}

bool InertialNavigator::MatchLoop(double toBearingDeg)
{
  auto const position = m_deadReckoning.GetPosition();
  std::string why;
  auto const road = m_pathMatcher.Match(m_roads, position, &why);
  if (!road)
  {
    LOG(LINFO, ("Loop: not moved,", why));
    return false;
  }
  LOG(LINFO, (LogHead(m_clock, "RULE", "loop"), "Loop: the way driven lies on the roads",
              std::round(Distance(position, road->m_point)), "m away, moved there,", why));
  SetRoadPosition(road->m_point, Orient(road->m_bearingDeg, toBearingDeg));
  return true;
}

std::string DebugPrint(InertialNavigator::HeadingSource source)
{
  switch (source)
  {
  case InertialNavigator::HeadingSource::None: return "NONE";
  case InertialNavigator::HeadingSource::Gps: return "GPS";
  case InertialNavigator::HeadingSource::Road: return "ROAD";
  case InertialNavigator::HeadingSource::Gyro: return "GYRO";
  }
  UNREACHABLE();
}

std::string DebugPrint(InertialNavigator::SnapResult result)
{
  switch (result)
  {
  case InertialNavigator::SnapResult::None: return "NONE";
  case InertialNavigator::SnapResult::OnRoad: return "ROAD";
  case InertialNavigator::SnapResult::NoRoad: return "NOROAD";
  case InertialNavigator::SnapResult::Far: return "FAR";
  case InertialNavigator::SnapResult::Angle: return "ANGLE";
  case InertialNavigator::SnapResult::Unconfirmed: return "WAIT";
  }
  UNREACHABLE();
}
}  // namespace nogps
