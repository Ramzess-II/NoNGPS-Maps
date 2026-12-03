#include "testing/testing.hpp"

#include "map/nogps/accel_speed.hpp"
#include "map/nogps/speed_lag.hpp"
#include "map/nogps/speed_table.hpp"

#include <algorithm>
#include <cmath>
#include <string>

namespace nogps_speed_tests
{
using namespace nogps;

// The car accelerates to 15 m/s in 10 s, drives 10 s, brakes in 10 s and stands 10 s.
double TrueSpeed(double timeSec)
{
  double const t = std::fmod(std::fmod(timeSec, 40) + 40, 40);
  if (t < 10)
    return 1.5 * t;
  if (t < 20)
    return 15;
  if (t < 30)
    return 1.5 * (30 - t);
  return 0;
}

// Drives for the time: the car reports its speed 5 times a second rounded to 1 km/h and late by the lag,
// GPS measures the real speed every second.
void DriveWithLag(SpeedLag & lag, double lagSec, int seconds)
{
  for (int ms = 0; ms < seconds * 1000; ms += 200)
  {
    lag.OnCarSpeed(ms, std::floor(TrueSpeed(ms / 1000.0 - lagSec) * 3.6) / 3.6);
    if (ms % 1000 == 0)
      lag.OnGpsSpeed(ms, TrueSpeed(ms / 1000.0));
  }
}

UNIT_TEST(NoGps_SpeedLag_UsualLagUntilMeasured)
{
  SpeedLag lag;
  TEST(!lag.IsMeasured(), ());
  TEST_EQUAL(lag.Get(), SpeedLag::kDefaultLagSec, ());
  // A steady speed tells nothing.
  for (int ms = 0; ms < 600'000; ms += 200)
  {
    lag.OnCarSpeed(ms, 15);
    if (ms % 1000 == 0)
      lag.OnGpsSpeed(ms, 15);
  }
  TEST(!lag.IsMeasured(), ());
}

UNIT_TEST(NoGps_SpeedLag_MeasuresLag)
{
  for (double const lagSec : {0.4, 1.0, 1.4, 2.2})
  {
    SpeedLag lag;
    DriveWithLag(lag, lagSec, 400);
    TEST(lag.IsMeasured(), (lagSec));
    TEST_ALMOST_EQUAL_ABS(lag.Get(), lagSec, 0.2, ());
  }
}

UNIT_TEST(NoGps_SpeedLag_FollowsChangedLag)
{
  SpeedLag lag;
  DriveWithLag(lag, 0.5, 400);
  // Another adapter.
  DriveWithLag(lag, 1.5, 6000);
  TEST_ALMOST_EQUAL_ABS(lag.Get(), 1.5, 0.2, ());
}

UNIT_TEST(NoGps_SpeedLag_IsKeptBetweenTrips)
{
  SpeedLag lag;
  DriveWithLag(lag, 1.6, 400);
  SpeedLag restored;
  restored.Deserialize(lag.Serialize());
  TEST(restored.IsMeasured(), ());
  TEST_ALMOST_EQUAL_ABS(restored.Get(), lag.Get(), 0.01, ());
  restored.Deserialize("broken");
  TEST(!restored.IsMeasured(), ());
  restored.Deserialize(lag.Serialize());
  restored.Clear();
  TEST_EQUAL(restored.Get(), SpeedLag::kDefaultLagSec, ());
}

// Drives at a steady speed for |seconds|, GPS tells the real speed.
void DriveSteady(SpeedTable & table, double carKmh, double realKmh, int seconds)
{
  for (int i = 0; i < seconds; ++i)
    table.OnSample(carKmh, realKmh / 3.6, 1, 0);
}

UNIT_TEST(NoGps_SpeedTable_UnknownWithoutSamples)
{
  TEST(!SpeedTable().GetScale(50), ());
}

UNIT_TEST(NoGps_SpeedTable_MeasuresEveryRange)
{
  SpeedTable table;
  // The speedometer is 5% optimistic at 50 km/h and 2% at 90 km/h.
  DriveSteady(table, 52.5, 50, 60);
  DriveSteady(table, 91.8, 90, 60);
  TEST_ALMOST_EQUAL_ABS(*table.GetScale(55), 50 / 52.5, 1e-9, ());
  TEST_ALMOST_EQUAL_ABS(*table.GetScale(95), 90 / 91.8, 1e-9, ());
  TEST_EQUAL(table.GetKnownRanges(), 2, ());
}

UNIT_TEST(NoGps_SpeedTable_InterpolatesUnknownRanges)
{
  SpeedTable table;
  DriveSteady(table, 30, 27, 60);
  DriveSteady(table, 70, 70, 60);
  // 50 km/h is in the middle between the measured 30 and 70 km/h ranges.
  TEST_ALMOST_EQUAL_ABS(*table.GetScale(50), (0.9 + 1.0) / 2, 1e-9, ());
  // Outside the measured ranges the closest one is used.
  TEST_ALMOST_EQUAL_ABS(*table.GetScale(10), 0.9, 1e-9, ());
  TEST_ALMOST_EQUAL_ABS(*table.GetScale(120), 1.0, 1e-9, ());
}

UNIT_TEST(NoGps_SpeedTable_NeedsDistance)
{
  SpeedTable table;
  // 100 m only.
  DriveSteady(table, 36, 34, 10);
  TEST(!table.GetScale(36), ());
}

UNIT_TEST(NoGps_SpeedTable_Ranges)
{
  SpeedTable table;
  // 400 m at 50-60 km/h measure it, 100 m at 60-70 km/h don't.
  table.OnDistance(55, 400, 412);
  table.OnDistance(65, 100, 100);
  auto const ranges = table.GetRanges();
  TEST_EQUAL(ranges[5].m_carM, 400, ());
  TEST_ALMOST_EQUAL_ABS(ranges[5].m_scale, 1.03, 1e-9, ());
  TEST_EQUAL(ranges[6].m_carM, 100, ());
  // Not interpolated from the measured range.
  TEST_EQUAL(ranges[6].m_scale, 0, ());
  TEST_EQUAL(ranges[4].m_carM, 0, ());
  TEST_EQUAL(ranges[4].m_scale, 0, ());
}

UNIT_TEST(NoGps_SpeedTable_IgnoresBadSamples)
{
  SpeedTable table;
  for (int i = 0; i < 100; ++i)
  {
    // Too slow, accelerating, after a pause.
    table.OnSample(3, 1, 1, 0);
    table.OnSample(50, 20, 1, 2);
    table.OnSample(50, 20, 5, 0);
  }
  TEST_EQUAL(table.GetKnownRanges(), 0, ());
}

UNIT_TEST(NoGps_SpeedTable_IgnoresGpsFarFromCarSpeed)
{
  SpeedTable table;
  // 600 m at 7 km/h with the real speed, then spoofed GPS at 200 km/h, as on 2026-11-02.
  DriveSteady(table, 7, 7.1, 300);
  DriveSteady(table, 7, 200, 3);
  TEST_ALMOST_EQUAL_ABS(*table.GetScale(7), 7.1 / 7, 1e-9, ());
  // Over 3 km/h and over 15% of the car speed: dropped at either speed.
  DriveSteady(table, 7, 10.5, 600);
  DriveSteady(table, 60, 70, 600);
  TEST_ALMOST_EQUAL_ABS(*table.GetScale(7), 7.1 / 7, 1e-9, ());
  TEST(!table.GetRanges()[6].m_carM, ());
  // Closer than 3 km/h at a low speed and than 15% at a higher one: taken.
  DriveSteady(table, 15, 17.5, 100);
  DriveSteady(table, 60, 68, 100);
  TEST_GREATER(table.GetRanges()[1].m_carM, 0, ());
  TEST_GREATER(table.GetRanges()[6].m_carM, 0, ());
}

UNIT_TEST(NoGps_SpeedTable_ForgetsOldSamples)
{
  SpeedTable table;
  DriveSteady(table, 60, 54, 600);
  // Much longer with the new tyres: the old ratio fades away.
  DriveSteady(table, 60, 60, 3000);
  TEST_ALMOST_EQUAL_ABS(*table.GetScale(60), 1.0, 0.02, ());
}

UNIT_TEST(NoGps_SpeedTable_TakesDistancesAlongRoads)
{
  SpeedTable table;
  // 400 m by the speed of the car at 45 km/h were 412 m along the roads.
  table.OnDistance(45, 400, 412);
  TEST_ALMOST_EQUAL_ABS(*table.GetScale(45), 412.0 / 400, 1e-9, ());
  // Too short, too slow.
  SpeedTable other;
  other.OnDistance(45, 200, 206);
  other.OnDistance(3, 400, 412);
  TEST_EQUAL(other.GetKnownRanges(), 0, ());
}

UNIT_TEST(NoGps_SpeedTable_KeepsBetweenTrips)
{
  SpeedTable table;
  DriveSteady(table, 52.5, 50, 60);
  SpeedTable restored;
  restored.Deserialize(table.Serialize());
  TEST_ALMOST_EQUAL_ABS(*restored.GetScale(50), *table.GetScale(50), 1e-3, ());

  restored.Deserialize("broken");
  TEST_EQUAL(restored.GetKnownRanges(), 0, ());
}

double constexpr kSweepRatio = 1.01;

// The real speed goes from |fromKmh| to |toKmh| evenly, the car tells it 1% slower, cut down to whole km/h or rounded.
void DriveSweep(SpeedTable & table, bool cutDown, double fromKmh, double toKmh)
{
  for (double realKmh = fromKmh; realKmh < toKmh; realKmh += 0.01)
  {
    double const carKmh = realKmh / kSweepRatio;
    table.OnSample(cutDown ? std::floor(carKmh) : std::round(carKmh), realKmh / 3.6, 1, 0);
  }
}

UNIT_TEST(NoGps_SpeedTable_LearnsOffsetOfCutDownSpeed)
{
  SpeedTable table;
  DriveSweep(table, true /* cutDown */, 5 * kSweepRatio, 50 * kSweepRatio);
  TEST_ALMOST_EQUAL_ABS(table.GetOffsetKmh(), 0.5, 0.05, ());
  // The car telling these km/h drives on average half a km/h faster, 1% more.
  for (double const carKmh : {2, 7, 15, 45})
    TEST_ALMOST_EQUAL_ABS(*table.GetScale(carKmh) * carKmh, (carKmh + 0.5) * kSweepRatio, 0.01 * carKmh,
                          ("car speed", carKmh));
  // The sheet shows the ratio at the mean speed of a range.
  TEST_ALMOST_EQUAL_ABS(table.GetRanges()[0].m_scale, 7.5 / 7 * kSweepRatio, 0.01, ());

  SpeedTable restored;
  restored.Deserialize(table.Serialize());
  TEST_ALMOST_EQUAL_ABS(restored.GetOffsetKmh(), table.GetOffsetKmh(), 0.01, ());
  TEST_ALMOST_EQUAL_ABS(*restored.GetScale(2), *table.GetScale(2), 0.01, ());
}

UNIT_TEST(NoGps_SpeedTable_NoOffsetOfRoundedSpeed)
{
  SpeedTable table;
  DriveSweep(table, false /* cutDown */, 4.5 * kSweepRatio, 49.5 * kSweepRatio);
  TEST_ALMOST_EQUAL_ABS(table.GetOffsetKmh(), 0.0, 0.05, ());
  for (double const carKmh : {2, 7, 15, 45})
    TEST_ALMOST_EQUAL_ABS(*table.GetScale(carKmh), kSweepRatio, 0.01, ("car speed", carKmh));
}

UNIT_TEST(NoGps_SpeedTable_OffsetNeedsLowSpeeds)
{
  // Without the 5-10 km/h range a line through faster ranges goes too far to 0.
  SpeedTable table;
  DriveSweep(table, true /* cutDown */, 10 * kSweepRatio, 50 * kSweepRatio);
  TEST_EQUAL(table.GetOffsetKmh(), 0, ());
  // The roads don't learn it.
  SpeedTable rough(false /* learnsOffset */);
  DriveSweep(rough, true /* cutDown */, 5 * kSweepRatio, 50 * kSweepRatio);
  TEST_EQUAL(rough.GetOffsetKmh(), 0, ());
  TEST_EQUAL(rough.ToString().find("offset"), std::string::npos, ());
}

UNIT_TEST(NoGps_SpeedTable_ReadsTableWithoutTime)
{
  SpeedTable table;
  // 5-10 km/h: 8% faster, 10-20 km/h: 4% faster, the table of a cut down speed kept before the time.
  table.Deserialize("1000:1080;1000:1040;0:0;0:0;0:0;0:0;0:0;0:0;0:0;0:0;0:0;0:0;0:0;0:0");
  TEST_ALMOST_EQUAL_ABS(table.GetRanges()[0].m_scale, 1.08, 1e-9, ());
  TEST_GREATER(table.GetOffsetKmh(), 0.3, ());
  TEST_ALMOST_EQUAL_ABS(*table.GetScale(7.5), 1.08, 1e-9, ());
  TEST_ALMOST_EQUAL_ABS(*table.GetScale(15), 1.04, 1e-9, ());
}

UNIT_TEST(NoGps_SpeedFactor_FollowsStepChange)
{
  SpeedFactor factor;
  TEST_EQUAL(factor.Get(), 1, ());
  // Too short yet.
  factor.OnDistance(1000, 1010);
  TEST_EQUAL(factor.Get(), 1, ());
  factor.OnDistance(1000, 1010);
  TEST_ALMOST_EQUAL_ABS(factor.Get(), 1.01, 1e-9, ());
  // The error changes by 1.2% overnight: within 12 km the factor is that of the last ones.
  for (int i = 0; i < 120; ++i)
    factor.OnDistance(100, 98.8 * 1.01);
  TEST_ALMOST_EQUAL_ABS(factor.Get(), 0.988 * 1.01, 0.002, ());
}

UNIT_TEST(NoGps_SpeedFactor_TakesGpsNearTableOnly)
{
  // A change of the error by 2-3%.
  TEST(SpeedFactor::IsGoodSample(50, 51.5), ());
  TEST(SpeedFactor::IsGoodSample(100, 96.5), ());
  // The car speed of 20 km/h is 19.5-20.5.
  TEST(SpeedFactor::IsGoodSample(20, 21.4), ());
  // GPS 10% faster for a while, as on November 8.
  TEST(!SpeedFactor::IsGoodSample(44.9, 49.5), ());
  TEST(!SpeedFactor::IsGoodSample(30.7, 34.7), ());
}

UNIT_TEST(NoGps_SpeedFactor_LimitsAndKeepsBetweenTrips)
{
  SpeedFactor factor;
  factor.OnDistance(2000, 2400);
  TEST_EQUAL(factor.Get(), SpeedFactor::kMaxFactor, ());
  factor.Clear();
  factor.OnDistance(2000, 1980);
  SpeedFactor restored;
  restored.Deserialize(factor.Serialize());
  TEST_ALMOST_EQUAL_ABS(restored.Get(), 0.99, 1e-6, ());
  restored.Deserialize("broken");
  TEST_EQUAL(restored.Get(), 1, ());
}
UNIT_TEST(NoGps_SpeedUnit_LearnsMph)
{
  SpeedUnit unit;
  TEST_EQUAL(unit.Get(), 1, ());
  // The box says 62 mph while GPS drives 100 km/h: 27.8 m/s for 1 s.
  for (int i = 0; i < 40; ++i)
    unit.OnSample(62, 100 / 3.6, 1, 0);
  // 1100 m: too short yet.
  TEST_EQUAL(unit.Get(), 1, ());
  for (int i = 0; i < 20; ++i)
    unit.OnSample(62, 100 / 3.6, 1, 0);
  TEST_EQUAL(unit.Get(), SpeedUnit::kMph, ());

  SpeedUnit restored;
  restored.Deserialize(unit.Serialize());
  TEST_EQUAL(restored.Get(), SpeedUnit::kMph, ());
  restored.Deserialize("broken");
  TEST_EQUAL(restored.Get(), 1, ());
}

UNIT_TEST(NoGps_SpeedUnit_HasHysteresis)
{
  SpeedUnit unit;
  for (int i = 0; i < 60; ++i)
    unit.OnSample(62, 100 / 3.6, 1, 0);
  TEST_EQUAL(unit.Get(), SpeedUnit::kMph, ());
  // 25 % of km/h: the share is 75 %, below kMphShare, but mph stays.
  for (int i = 0; i < 20; ++i)
    unit.OnSample(100, 100 / 3.6, 1, 0);
  TEST_EQUAL(unit.Get(), SpeedUnit::kMph, ());
  // The unit the hysteresis keeps is restored as it is: the tables were learned in it.
  SpeedUnit held;
  held.Deserialize(unit.Serialize());
  TEST_EQUAL(held.Get(), SpeedUnit::kMph, ());
  for (int i = 0; i < 60; ++i)
    unit.OnSample(100, 100 / 3.6, 1, 0);
  TEST_EQUAL(unit.Get(), 1, ());
  SpeedUnit back;
  back.Deserialize(unit.Serialize());
  TEST_EQUAL(back.Get(), 1, ());
}

UNIT_TEST(NoGps_SpeedUnit_KeepsKmhCarsAndIgnoresBadSamples)
{
  SpeedUnit unit;
  // A car with the scale 1.2 is km/h.
  for (int i = 0; i < 100; ++i)
    unit.OnSample(83, 100 / 3.6, 1, 0);
  TEST_EQUAL(unit.Get(), 1, ());
  // Accelerating, slow, or a break between samples tell nothing.
  for (int i = 0; i < 100; ++i)
  {
    unit.OnSample(62, 100 / 3.6, 1, 2);
    unit.OnSample(10, 100 / 3.6 / 10, 1, 0);
    unit.OnSample(62, 100 / 3.6, 5, 0);
  }
  TEST_EQUAL(unit.Get(), 1, ());
  // Some mph-like spoofed GPS among the km/h ones is not a unit.
  for (int i = 0; i < 20; ++i)
    unit.OnSample(62, 100 / 3.6, 1, 0);
  TEST_EQUAL(unit.Get(), 1, ());
}
// An accelerometer fixed in a car somehow: its axes are turned against the car, the gravity is in it.
struct CarAccelerometer
{
  // The direction along the car and the vertical in the axes of the sensor.
  AccelSpeed::Vec3 m_forward = {0.8, -0.48, 0.36};
  AccelSpeed::Vec3 m_up = {0, 0.6, 0.8};
  // The part of the gravity along the car on a slope, m/s².
  double m_slope = 0;
  double m_lagSec = 1.2;
  int m_ms = 0;
  bool m_speedHeard = true;
  // How many times the accelerometer told the speed gain, and its largest error, m/s.
  int m_gains = 0;
  double m_maxError = 0;

  // Drives for the time: the sensor is read 50 times a second, the car reports its speed 5 times a second,
  // rounded to 1 km/h and late by the lag.
  void Drive(AccelSpeed & accel, int seconds)
  {
    m_gains = 0;
    m_maxError = 0;
    accel.SetLag(m_lagSec);
    for (int const end = m_ms + seconds * 1000; m_ms < end; m_ms += 20)
    {
      double const t = m_ms / 1000.0;
      double const along = (TrueSpeed(t + 0.01) - TrueSpeed(t - 0.01)) / 0.02 + m_slope;
      AccelSpeed::Vec3 a;
      for (size_t i = 0; i < 3; ++i)
        a[i] = m_forward[i] * along + m_up[i] * 9.81;
      accel.OnAccel(m_ms, a);
      if (m_ms % 200 == 0 && m_speedHeard)
        accel.OnCarSpeed(m_ms, std::floor(TrueSpeed(t - m_lagSec) * 3.6) / 3.6);
      if (auto const gain = accel.GetGain(m_ms))
      {
        ++m_gains;
        m_maxError = std::max(m_maxError, std::fabs(*gain - (TrueSpeed(t) - TrueSpeed(t - m_lagSec))));
      }
    }
  }
};

UNIT_TEST(NoGps_AccelSpeed_NothingUntilLearned)
{
  AccelSpeed accel;
  CarAccelerometer car;
  TEST(!accel.IsUsable(), ());
  TEST(!accel.GetGain(0), ());
  // The car has sped up once: too little to know where the sensor looks.
  car.Drive(accel, 20);
  TEST(!accel.IsUsable(), ());
  TEST_EQUAL(car.m_gains, 0, ());
}

UNIT_TEST(NoGps_AccelSpeed_TellsSpeedGain)
{
  AccelSpeed accel;
  CarAccelerometer car;
  car.Drive(accel, 200);
  TEST(accel.IsUsable(), ());
  TEST_GREATER(accel.GetCorrelation(), 0.95, ());
  // Learned: the car gains 1.8 m/s during the lag while it speeds up, the accelerometer tells that.
  car.Drive(accel, 200);
  TEST_GREATER(car.m_gains, 9000, ());
  TEST_LESS(car.m_maxError, 0.25, ());
}

UNIT_TEST(NoGps_AccelSpeed_KeepsBetweenStarts)
{
  AccelSpeed accel;
  CarAccelerometer car;
  car.Drive(accel, 200);
  TEST(accel.IsUsable(), ());

  // The application is started again: the sensor box is where it was.
  AccelSpeed restored;
  TEST(restored.Deserialize(accel.Serialize()), ());
  TEST(restored.IsUsable(), ());
  TEST_ALMOST_EQUAL_ABS(restored.GetCorrelation(), accel.GetCorrelation(), 1e-6, ());
  // It tells the speed gain as soon as it has the last seconds of the sensor and of the car speed.
  car.Drive(restored, 20);
  car.Drive(restored, 60);
  TEST_GREATER(car.m_gains, 2000, ());
  TEST_LESS(car.m_maxError, 0.25, ());

  TEST(!restored.Deserialize("broken"), ());
  TEST(!restored.Deserialize(""), ());
  TEST(!restored.Deserialize("1;2;3"), ());
  TEST(restored.IsUsable(), ());
}

UNIT_TEST(NoGps_AccelSpeed_ManeuveringCarIsNotLearnedFrom)
{
  AccelSpeed accel;
  accel.SetLearning(false);
  CarAccelerometer car;
  car.Drive(accel, 200);
  TEST(!accel.IsUsable(), ());
  TEST_EQUAL(accel.GetSamples(), 0.0, ());
  accel.SetLearning(true);
  car.Drive(accel, 200);
  TEST(accel.IsUsable(), ());
}

// The pull across a turning car the sensor feels is learned from its fast turns only.
namespace
{
void DriveTurning(AccelSpeed & accel, int & ms, int seconds, double rateRadPerSec, double scale)
{
  double const lagSec = 1.2;
  accel.SetLag(lagSec);
  for (int const end = ms + seconds * 1000; ms < end; ms += 20)
  {
    double const t = ms / 1000.0;
    double const along = (TrueSpeed(t + 0.01) - TrueSpeed(t - 0.01)) / 0.02;
    // The axes are across, along and up.
    accel.OnAccel(ms, {scale * TrueSpeed(t) * rateRadPerSec, along, 9.81});
    accel.OnRotation(ms, rateRadPerSec * 0.02, 0.02);
    if (ms % 200 == 0)
      accel.OnCarSpeed(ms, std::floor(TrueSpeed(t - lagSec) * 3.6) / 3.6);
  }
}
}  // namespace

UNIT_TEST(NoGps_AccelSpeed_LearnsSidewaysScaleFromFastTurns)
{
  AccelSpeed accel;
  int ms = 0;
  // Straight: the direction along the car is learned, no turn to learn the pull from.
  DriveTurning(accel, ms, 200, 0, -0.9);
  TEST(accel.IsDirectionKnown(), ());
  TEST(!accel.GetSideScale(), ());
  DriveTurning(accel, ms, 200, 0.15, -0.9);
  auto const scale = accel.GetSideScale();
  TEST(scale, ());
  // The across axis is the direction turned by 90 degrees: the sign is the one the sensor has it.
  TEST_ALMOST_EQUAL_ABS(*scale, 0.9, 0.05, ());

  // The pull of a turn: the same sign as the one learned, the scale times what driving forward gives.
  DriveTurning(accel, ms, 10, 0.15, -0.9);
  auto const pull = accel.GetSidePull(accel.GetSidePullReadyMs() - 8000, accel.GetSidePullReadyMs());
  TEST(pull, ());
  TEST_GREATER(pull->m_acrossAngle / (*scale * pull->m_expected), 0.9, ());
  TEST_LESS(pull->m_acrossAngle / (*scale * pull->m_expected), 1.1, ());

  // The scale is kept with the direction, and what is not learned is not in the string.
  AccelSpeed restored;
  TEST(restored.Deserialize(accel.Serialize()), ());
  TEST_ALMOST_EQUAL_ABS(*restored.GetSideScale(), *accel.GetSideScale(), 1e-6, ());
}

UNIT_TEST(NoGps_AccelSpeed_SidewaysScaleIsNotLearnedFromManeuvers)
{
  AccelSpeed accel;
  int ms = 0;
  DriveTurning(accel, ms, 200, 0, -0.9);
  accel.SetLearning(false);
  DriveTurning(accel, ms, 200, 0.15, -0.9);
  TEST(!accel.GetSideScale(), ());
  TEST_EQUAL(accel.GetSideWeight(), 0.0, ());
  // A turn slower than 3 degrees a second is not learned from either.
  accel.SetLearning(true);
  DriveTurning(accel, ms, 200, 0.03, -0.9);
  TEST(!accel.GetSideScale(), ());
}

UNIT_TEST(NoGps_AccelSpeed_SlopeDoesNotMatter)
{
  AccelSpeed accel;
  CarAccelerometer car;
  // A hill of 5 degrees all the way.
  car.m_slope = 0.85;
  car.Drive(accel, 200);
  TEST(accel.IsUsable(), ());
  car.Drive(accel, 200);
  TEST_GREATER(car.m_gains, 9000, ());
  TEST_LESS(car.m_maxError, 0.25, ());
  // The hill ends: the slope is forgotten in several seconds.
  car.m_slope = 0;
  car.Drive(accel, 20);
  car.Drive(accel, 200);
  TEST_LESS(car.m_maxError, 0.25, ());
}

UNIT_TEST(NoGps_AccelSpeed_MovedSensorIsLearnedAnew)
{
  AccelSpeed accel;
  CarAccelerometer car;
  car.Drive(accel, 200);
  TEST(accel.IsUsable(), ());
  // The phone is turned in its holder: what was forward is to the left now.
  car.m_forward = {0.6, 0.64, -0.48};
  bool lost = false;
  for (int i = 0; i < 40 && !lost; ++i)
  {
    car.Drive(accel, 1);
    lost = !accel.IsUsable();
  }
  TEST(lost, ());
  car.Drive(accel, 200);
  TEST(accel.IsUsable(), ());
  car.Drive(accel, 200);
  TEST_GREATER(car.m_gains, 9000, ());
  TEST_LESS(car.m_maxError, 0.25, ());
}

UNIT_TEST(NoGps_AccelSpeed_TurnedAroundSensorIsForgotten)
{
  AccelSpeed accel;
  CarAccelerometer car;
  car.Drive(accel, 400);
  TEST(accel.IsUsable(), ());
  auto const before = accel.GetDirection();
  TEST(before, ());

  // The box is put in again turned by 180 degrees, the application isn't restarted.
  for (auto & v : car.m_forward)
    v = -v;
  bool forgotten = false;
  for (int i = 0; i < 60 && !forgotten; ++i)
  {
    car.Drive(accel, 1);
    forgotten = !accel.IsDirectionKnown();
  }
  TEST(forgotten, ());

  car.Drive(accel, 200);
  TEST(accel.IsUsable(), ());
  auto const after = accel.GetDirection();
  TEST(after, ());
  double dot = 0;
  for (size_t i = 0; i < 3; ++i)
    dot += (*before)[i] * (*after)[i];
  TEST_LESS(dot, -0.95, ());
}

UNIT_TEST(NoGps_AccelSpeed_SilentSensorTellsNothing)
{
  AccelSpeed accel;
  CarAccelerometer car;
  car.Drive(accel, 200);
  TEST(accel.GetGain(car.m_ms - 20), ());
  // The sensor is silent for 2 s, the car reports its speed.
  for (int i = 0; i < 10; ++i)
  {
    car.m_ms += 200;
    accel.OnCarSpeed(car.m_ms, 10);
  }
  TEST(!accel.GetGain(car.m_ms), ());
}

UNIT_TEST(NoGps_AccelSpeed_FindsStartBeforeSpeedIsHeard)
{
  AccelSpeed accel;
  CarAccelerometer car;
  // It stands since 190 s, and its speed is not heard since 192 s. It starts at 200 s at 1.5 m/s².
  car.Drive(accel, 192);
  TEST(accel.IsUsable(), ());
  auto const stand = accel.GetAccelAlong(190'500, 191'500);
  TEST(stand, ());
  car.m_speedHeard = false;
  car.Drive(accel, 12);
  // Its speed is heard at 204 s, the one of 202.8 s.
  double const speedMps = std::floor(TrueSpeed(202.8) * 3.6) / 3.6;
  auto const start = accel.FindStart(191'500, 202'800, speedMps, *stand);
  TEST(start, ());
  TEST_ALMOST_EQUAL_ABS(static_cast<double>(start->m_timeMs), 200'000.0, 300.0, ());
  TEST_ALMOST_EQUAL_ABS(start->m_distanceM, 1.5 * 2.8 * 2.8 / 2, 0.5, ());

  // The car stood for sure till after the start.
  TEST(!accel.FindStart(200'500, 202'800, speedMps, *stand), ());
  // Too slow to tell.
  TEST(!accel.FindStart(191'500, 200'400, 0.6, *stand), ());
  // Too long ago.
  AccelSpeed::Params params;
  params.m_maxStartMs = 2000;
  AccelSpeed shortMemory(params);
  CarAccelerometer other;
  other.Drive(shortMemory, 192);
  other.m_speedHeard = false;
  other.Drive(shortMemory, 12);
  TEST(!shortMemory.FindStart(191'500, 202'800, speedMps, *stand), ());
}

UNIT_TEST(NoGps_AccelSpeed_SilentSensorFindsNoStart)
{
  AccelSpeed accel;
  CarAccelerometer car;
  car.Drive(accel, 192);
  auto const stand = accel.GetAccelAlong(190'500, 191'500);
  TEST(stand, ());
  car.m_speedHeard = false;
  car.Drive(accel, 8);
  // The sensor is silent for 2 s during the start.
  car.m_ms += 2000;
  car.Drive(accel, 2);
  TEST(!accel.FindStart(191'500, 202'800, std::floor(TrueSpeed(202.8) * 3.6) / 3.6, *stand), ());
}
}  // namespace nogps_speed_tests
