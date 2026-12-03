#include "testing/testing.hpp"

#include "map/map_tests/nogps_test_env.hpp"
#include "map/nogps/accel_speed.hpp"
#include "map/nogps/direction_tracker.hpp"
#include "map/nogps/speed_lag.hpp"

#include <algorithm>
#include <cmath>
#include <functional>

namespace nogps_direction_tracker_tests
{
using namespace nogps;

// The tracker without the engine: the marks are replaced by counters.
struct Env
{
  nogps_test::TestClock m_clock;
  SpeedLag m_lag;
  AccelSpeed m_accel;
  int m_turned = 0;
  int m_forgotten = 0;
  DirectionTracker m_tracker{m_clock, m_lag, m_accel, [this](int turned) { m_turned += turned; },
                             [this]() { ++m_forgotten; }};
};

UNIT_TEST(NoGps_DirectionTracker_ForwardWithoutAccelerometer)
{
  Env env;
  // The accelerometer tells nothing about a start: it is a start forward.
  for (int i = 0; i < 20; ++i)
  {
    env.m_tracker.OnSpeed(10, 0);
    env.m_clock.Advance(100);
  }
  TEST_EQUAL(env.m_tracker.GetDirection(), 1, ());
  TEST(!env.m_tracker.IsDrivingBack(), ());
  TEST_EQUAL(env.m_turned, 0, ());
  TEST_EQUAL(env.m_forgotten, 0, ());
}

UNIT_TEST(NoGps_DirectionTracker_BackwardTurnsStartSegment)
{
  Env env;
  env.m_tracker.OnSpeed(3, 0);
  env.m_tracker.SetDirection(-1);
  // What was driven since the start was counted forward: it is turned to backward, i.e. by 2 of its length.
  TEST_EQUAL(env.m_turned, -2, ());
  TEST_EQUAL(env.m_forgotten, 1, ());
  TEST(env.m_tracker.IsDrivingBack(), ());
  // The same way again changes nothing.
  env.m_tracker.SetDirection(-1);
  TEST_EQUAL(env.m_turned, -2, ());
  TEST_EQUAL(env.m_forgotten, 1, ());
}

UNIT_TEST(NoGps_DirectionTracker_SegmentStartsAnewAndKeepsWay)
{
  Env env;
  env.m_tracker.OnSpeed(3, 0);
  env.m_tracker.SetDirection(-1);
  env.m_tracker.AddStartM(100);
  env.m_tracker.AddSegmentMarkM(90);
  env.m_tracker.StartSegment();
  TEST_EQUAL(env.m_tracker.GetSegmentM(), 0, ());
  TEST_EQUAL(env.m_tracker.GetSegmentMarkM(), 0, ());
  TEST(env.m_tracker.IsDrivingBack(), ());

  env.m_tracker.AddStartM(5);
  env.m_tracker.AddSegmentMarkM(4);
  TEST_EQUAL(env.m_tracker.GetSegmentM(), 5, ());
  TEST_EQUAL(env.m_tracker.GetSegmentMarkM(), 4, ());

  // The next start is a new segment too.
  env.m_tracker.OnSpeed(0, 0);
  env.m_tracker.OnSpeed(3, 0);
  TEST_EQUAL(env.m_tracker.GetSegmentM(), 0, ());
  TEST_EQUAL(env.m_tracker.GetSegmentMarkM(), 0, ());
}

UNIT_TEST(NoGps_DirectionTracker_MarkSegmentStartsCarSegment)
{
  Env env;
  env.m_tracker.OnSpeed(3, 0);
  env.m_tracker.AddStartM(8);
  env.m_tracker.StartMarkSegment();
  env.m_tracker.AddStartM(20);
  TEST_EQUAL(env.m_tracker.GetSegmentM(), 28, ());
  TEST_EQUAL(env.m_tracker.GetSegmentCarM(), 20, ());
  env.m_tracker.StartSegment();
  env.m_tracker.AddStartM(5);
  TEST_EQUAL(env.m_tracker.GetSegmentCarM(), 5, ());
}

UNIT_TEST(NoGps_DirectionTracker_SwappedMarksKeepTheirSegments)
{
  Env env;
  env.m_tracker.OnSpeed(3, 0);
  env.m_tracker.AddStartM(24);
  env.m_tracker.AddSegmentMarkM(24);
  // The shown mark is shifted: its segment starts anew, the one of the other marks goes on.
  env.m_tracker.StartMarkSegment();
  env.m_tracker.AddStartM(6);
  env.m_tracker.AddSegmentMarkM(6);
  DirectionTracker::MarkSegment other;
  TEST_EQUAL(env.m_tracker.GetSegmentMarkM(), 6, ());
  TEST_EQUAL(env.m_tracker.GetSegmentM(other), 30, ());
  auto const old = env.m_tracker.SwapMarkSegment(other);
  TEST_EQUAL(env.m_tracker.GetSegmentMarkM(), 30, ());
  TEST_EQUAL(env.m_tracker.GetSegmentM(old), 6, ());
  // A segment that starts anew for all the marks is whole for each.
  env.m_tracker.StartSegment();
  env.m_tracker.AddStartM(4);
  TEST_EQUAL(env.m_tracker.GetSegmentM(old), 4, ());
}

UNIT_TEST(NoGps_DirectionTracker_SegmentOfTheShownMarkIsSet)
{
  Env env;
  env.m_tracker.OnSpeed(3, 0);
  env.m_tracker.AddStartM(6);
  env.m_tracker.AddSegmentMarkM(6);
  // The other phone has driven the shown mark for 24 m since it was told: so does this one now, and the car with it.
  env.m_tracker.SetSegmentMarkM(24);
  TEST_EQUAL(env.m_tracker.GetSegmentMarkM(), 24, ());
  TEST_EQUAL(env.m_tracker.GetSegmentCarM(), 24, ());
  TEST_EQUAL(env.m_tracker.GetSegmentM(env.m_tracker.GetMarkSegment()), 24, ());
}

UNIT_TEST(NoGps_DirectionTracker_SwappedMarkTakesTheCarSegment)
{
  Env env;
  env.m_tracker.OnSpeed(3, 0);
  env.m_tracker.AddStartM(24);
  env.m_tracker.AddSegmentMarkM(24);
  // The shown mark is shifted, then another one is shown: the car goes with that one, not from the shift.
  env.m_tracker.StartMarkSegment();
  env.m_tracker.AddStartM(6);
  env.m_tracker.AddSegmentMarkM(6);
  env.m_tracker.SwapMarkSegment(DirectionTracker::MarkSegment());
  TEST_EQUAL(env.m_tracker.GetSegmentCarM(), 30, ());
}

UNIT_TEST(NoGps_DirectionTracker_MarksMadeOfShownAndCarKeepTheirSegments)
{
  Env env;
  env.m_tracker.OnSpeed(3, 0);
  env.m_tracker.AddStartM(10);
  env.m_tracker.AddSegmentMarkM(10);
  // The shown mark is shifted and drives 8 m more.
  env.m_tracker.StartMarkSegment();
  env.m_tracker.AddStartM(8);
  env.m_tracker.AddSegmentMarkM(8);
  // A mark made of the shown one has its segment, not the whole one.
  TEST_EQUAL(env.m_tracker.GetSegmentM(env.m_tracker.GetMarkSegment()), 8, ());
  // The car was told with the shown mark: its segment is the same here, and goes on after a mark is shifted again.
  TEST_EQUAL(env.m_tracker.GetSegmentM(env.m_tracker.GetCarSegment()), 8, ());
  env.m_tracker.StartMarkSegment();
  env.m_tracker.AddStartM(5);
  TEST_EQUAL(env.m_tracker.GetSegmentM(env.m_tracker.GetCarSegment()), 5, ());
  TEST_EQUAL(env.m_tracker.GetSegmentM(), 23, ());
}

UNIT_TEST(NoGps_DirectionTracker_StandAndFastDriveForward)
{
  Env env;
  env.m_tracker.OnSpeed(3, 0);
  env.m_tracker.SetDirection(-1);
  // A car that drives fast has driven forward since the start.
  env.m_tracker.OnSpeed(DirectionTracker::kMaxBackSpeedKmh, 0);
  TEST_EQUAL(env.m_tracker.GetDirection(), 1, ());
  TEST_EQUAL(env.m_turned, 0, ());

  env.m_tracker.SetDirection(-1);
  TEST(env.m_tracker.IsDrivingBack(), ());
  // A standing car is ready to drive forward.
  env.m_tracker.OnSpeed(0, 0);
  TEST_EQUAL(env.m_tracker.GetDirection(), 1, ());
  TEST(env.m_tracker.GetStandMs().has_value(), ());
}

UNIT_TEST(NoGps_DirectionTracker_DrivenBackLately)
{
  Env env;
  TEST(!env.m_tracker.HasDrivenBackLately(), ());
  env.m_tracker.OnDrivingBack(env.m_clock.NowMs());
  TEST(env.m_tracker.HasDrivenBackLately(), ());
  env.m_clock.Advance(DirectionTracker::kAccelAfterBackMs + 1);
  TEST(!env.m_tracker.HasDrivenBackLately(), ());
  env.m_tracker.OnDrivingBack(env.m_clock.NowMs());
  env.m_tracker.ForgetLastBack();
  TEST(!env.m_tracker.HasDrivenBackLately(), ());
}

// A sensor box with the car along its second axis and the vertical along its third, a car driving and turning.
// The sensor feels the pull across the car as |m_sideScale| times its speed with the sign times its rotation rate.
struct SideDrive
{
  Env & m_env;
  double m_sideScale = -0.9;
  int m_ms = 0;

  // The car has the speed |speed| (negative backward) and the rotation rate |rate| (rad/s) at the second since the
  // start. The sensor feels the acceleration along the car only if |along|.
  void Run(int seconds, std::function<double(double)> const & speed, std::function<double(double)> const & rate,
           bool along)
  {
    double const lagSec = 1.2;
    for (int const end = m_ms + seconds * 1000; m_ms < end; m_ms += 20)
    {
      double const t = m_ms / 1000.0;
      int64_t const now = m_env.m_clock.NowMs();
      double const a = along ? (speed(t + 0.01) - speed(t - 0.01)) / 0.02 : 0;
      double const w = rate(t);
      m_env.m_accel.OnAccel(now, {m_sideScale * speed(t) * w, a, 0});
      m_env.m_accel.OnRotation(now, w * 0.02, 0.02);
      if (m_ms % 200 == 0)
      {
        // The car has no sign and reports it late, rounded down to 1 km/h.
        int const kmh = static_cast<int>(std::fabs(speed(t - lagSec)) * 3.6 + 1e-6);
        m_env.m_accel.OnCarSpeed(now, kmh / 3.6);
        m_env.m_tracker.OnSpeed(kmh, 0);
      }
      m_env.m_clock.Advance(20);
    }
  }

  // The sensor learns where the car is and how it is pulled: it drives fast and speeds up and brakes, turning.
  void Learn()
  {
    auto const speed = [](double t)
    {
      double const x = std::fmod(t, 40);
      return x < 10 ? 1.5 * x : x < 20 ? 15.0 : x < 30 ? 1.5 * (30 - x) : 0.0;
    };
    Run(400, speed, [](double) { return 0.15; }, true /* along */);
    TEST(m_env.m_accel.IsDirectionKnown(), ());
    // The car stands for a while: what the sensor feels then is its stand.
    Run(6, [](double) { return 0.0; }, [](double) { return 0.0; }, true /* along */);
  }

  // Starts at |startSec|, speeds up to |mps| in 3 s and drives, the sensor doesn't feel the start along the car: on
  // a slope its pull and the one of the start are the same.
  std::function<double(double)> Maneuver(double mps, double startSec) const
  {
    return [mps, startSec](double t)
    { return std::copysign(std::min(std::fabs(mps), std::fabs(mps) / 3 * (t - startSec)), mps) * (t >= startSec); };
  }
};

UNIT_TEST(NoGps_DirectionTracker_SidewaysPullTurnsBackwardArc)
{
  Env env;
  SideDrive drive{env};
  drive.Learn();
  TEST(env.m_accel.GetSideScale().has_value(), ());
  TEST_ALMOST_EQUAL_ABS(std::fabs(*env.m_accel.GetSideScale()), 0.9, 0.1, ());
  TEST_EQUAL(env.m_tracker.GetDirection(), 1, ());

  // A car backing in an arc at 3 m/s, which the start didn't tell: forward until the pull has been summed.
  double const start = drive.m_ms / 1000.0;
  drive.Run(2, drive.Maneuver(-3, start), [](double) { return 0.4; }, false /* along */);
  TEST_EQUAL(env.m_tracker.GetDirection(), 1, ());
  drive.Run(12, drive.Maneuver(-3, start), [](double) { return 0.4; }, false /* along */);
  TEST_EQUAL(env.m_tracker.GetDirection(), -1, ());
  TEST(env.m_turned < 0, ());
}

UNIT_TEST(NoGps_DirectionTracker_SidewaysPullKeepsForwardArc)
{
  Env env;
  SideDrive drive{env};
  drive.Learn();
  double const start = drive.m_ms / 1000.0;
  drive.Run(15, drive.Maneuver(3, start), [](double) { return 0.4; }, false /* along */);
  TEST_EQUAL(env.m_tracker.GetDirection(), 1, ());
  TEST_EQUAL(env.m_turned, 0, ());
  TEST_EQUAL(env.m_forgotten, 0, ());
}

UNIT_TEST(NoGps_DirectionTracker_SidewaysPullTurnsForwardArcToldBackward)
{
  Env env;
  SideDrive drive{env};
  drive.Learn();
  double const start = drive.m_ms / 1000.0;
  // The start was told backward, e.g. a jerk of the car: the pull across has the other sign.
  // The car stands until the lag of its speed is over; the wrong way is set once the start has been judged (felt
  // after kStartFeltAfterMs of the first speed), or the start judgment turns it forward and not the pull.
  drive.Run(3, drive.Maneuver(3, start), [](double) { return 0.4; }, false /* along */);
  env.m_tracker.SetDirection(-1);
  TEST_EQUAL(env.m_tracker.GetDirection(), -1, ());
  TEST_EQUAL(env.m_turned, -2, ());
  drive.Run(12, drive.Maneuver(3, start), [](double) { return 0.4; }, false /* along */);
  TEST_EQUAL(env.m_tracker.GetDirection(), 1, ());
  TEST_EQUAL(env.m_turned, 0, ());
}

UNIT_TEST(NoGps_DirectionTracker_SidewaysPullTellsNothingStraightOrCrawling)
{
  Env env;
  SideDrive drive{env};
  drive.Learn();
  double start = drive.m_ms / 1000.0;
  // Backing straight: no rotation, no pull.
  drive.Run(15, drive.Maneuver(-3, start), [](double) { return 0.0; }, false /* along */);
  TEST_EQUAL(env.m_tracker.GetDirection(), 1, ());
  drive.Run(8, [](double) { return 0.0; }, [](double) { return 0.0; }, true /* along */);
  // 1-2 km/h in an arc: the pull is too small to tell.
  start = drive.m_ms / 1000.0;
  drive.Run(15, drive.Maneuver(-0.5, start), [](double) { return 0.2; }, false /* along */);
  TEST_EQUAL(env.m_tracker.GetDirection(), 1, ());
  TEST_EQUAL(env.m_turned, 0, ());
}

UNIT_TEST(NoGps_DirectionTracker_SidewaysPullDoesNotTurnClearStart)
{
  Env env;
  SideDrive drive{env};
  drive.Learn();
  double const start = drive.m_ms / 1000.0;
  // The start is felt clearly forward, the pull across says backward: the start wins.
  drive.m_sideScale = 0.9;
  auto const speed = drive.Maneuver(3, start);
  drive.Run(15, speed, [](double) { return 0.4; }, true /* along */);
  TEST_EQUAL(env.m_tracker.GetDirection(), 1, ());
  TEST_EQUAL(env.m_turned, 0, ());
}
}  // namespace nogps_direction_tracker_tests
