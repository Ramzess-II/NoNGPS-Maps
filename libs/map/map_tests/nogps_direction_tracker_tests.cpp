#include "testing/testing.hpp"

#include "map/map_tests/nogps_test_env.hpp"
#include "map/nogps/accel_speed.hpp"
#include "map/nogps/direction_tracker.hpp"
#include "map/nogps/speed_lag.hpp"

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
}  // namespace nogps_direction_tracker_tests
