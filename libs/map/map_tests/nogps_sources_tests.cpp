#include "testing/testing.hpp"

#include "map/map_tests/nogps_test_env.hpp"

#include "map/nogps/elm327_session.hpp"
#include "map/nogps/esp32_source.hpp"
#include "map/nogps/phone_motion.hpp"

#include "base/logging.hpp"
#include "base/math.hpp"
#include "base/string_utils.hpp"

#include <algorithm>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace nogps_sources_tests
{
using namespace nogps;
using namespace nogps_test;

class SpeedRecorder : public Elm327Session::Listener
{
public:
  void OnSpeed(int speedKmh, int64_t) override { m_speeds.push_back(speedKmh); }

  std::vector<int> m_speeds;
};

class MotionRecorder : public MotionSource::Listener
{
public:
  void OnSpeed(int speedKmh, int64_t) override { m_speeds.push_back(speedKmh); }
  void OnMotion(double yawDeltaDeg, double dtSec, int64_t) override
  {
    m_yawDeg += yawDeltaDeg;
    m_dtSec += dtSec;
    m_maxDtSec = std::max(m_maxDtSec, dtSec);
    ++m_motions;
  }

  void OnThisPhoneRemoved() override { ++m_thisPhoneRemoved; }
  void OnBoxRefused() override { ++m_boxRefused; }
  void OnBoxFactoryReset(std::string const & error) override { m_factoryResets.push_back(error); }
  void OnBoxAssemblyDone(std::string const & error) override { m_assemblyDones.push_back(error); }
  bool IsAssemblyMode() const override { return m_assembly; }
  void OnPeerRoute(PeerRouteState const & state, std::string const & senderName) override
  {
    m_peerRoutes.emplace_back(state, senderName);
  }
  bool IsPeerRouteShared() const override { return m_routeShared; }

  std::vector<std::pair<PeerRouteState, std::string>> m_peerRoutes;
  bool m_routeShared = true;
  std::vector<int> m_speeds;
  double m_yawDeg = 0;
  double m_dtSec = 0;
  double m_maxDtSec = 0;
  int m_motions = 0;
  int m_thisPhoneRemoved = 0;
  int m_boxRefused = 0;
  std::vector<std::string> m_factoryResets;
  bool m_assembly = false;
  std::vector<std::string> m_assemblyDones;
};

// Answers the initialization of the adapter.
void InitElm327(TestClock & clock, TestDelegate & delegate, Elm327Session & session)
{
  session.OnConnected();
  for (char const * command : {"ATZ", "ATE0", "ATL0", "ATS0", "ATH0", "ATSP0"})
  {
    TEST_EQUAL(delegate.m_elm327Writes.back(), std::string(command) + "\r", ());
    clock.Advance(50);
    session.OnBytes("OK\r\r>");
  }
}

UNIT_TEST(NoGps_Elm327Session_InitializesAndPollsSpeed)
{
  TestClock clock;
  TestDelegate delegate;
  SpeedRecorder listener;
  Elm327Session session(delegate, clock, clock, "AA:BB", listener);
  session.Start();
  TEST_EQUAL(delegate.m_elm327Connects, std::vector<std::string>{"AA:BB"}, ());
  TEST_EQUAL(session.GetState(), SourceState::Connecting, ());

  InitElm327(clock, delegate, session);
  TEST_EQUAL(session.GetState(), SourceState::NoCarData, ());
  TEST_EQUAL(delegate.m_elm327Writes.back(), "010D\r", ());

  // The response comes in pieces.
  session.OnBytes("SEARCHING...\r41 0D 3C\r\r");
  TEST(listener.m_speeds.empty(), ());
  session.OnBytes(">");
  TEST_EQUAL(listener.m_speeds, std::vector<int>{60}, ());
  TEST_EQUAL(session.GetState(), SourceState::Connected, ());

  // The next request waits a little not to flood the car bus.
  size_t const writes = delegate.m_elm327Writes.size();
  clock.Advance(Elm327Session::kRequestIntervalMs - 1);
  TEST_EQUAL(delegate.m_elm327Writes.size(), writes, ());
  clock.Advance(1);
  TEST_EQUAL(delegate.m_elm327Writes.size(), writes + 1, ());
  TEST_EQUAL(delegate.m_elm327Writes.back(), "010D\r", ());
}

UNIT_TEST(NoGps_Elm327Session_ReconnectsWithoutCarData)
{
  TestClock clock;
  TestDelegate delegate;
  SpeedRecorder listener;
  Elm327Session session(delegate, clock, clock, "AA:BB", listener);
  session.Start();
  InitElm327(clock, delegate, session);
  session.OnBytes("41 0D 10\r\r>");
  TEST_EQUAL(session.GetState(), SourceState::Connected, ());

  // The ignition is off: the car doesn't answer, the adapter is reset after several requests.
  for (int i = 0; i < Elm327Session::kMaxNoDataRequests; ++i)
  {
    clock.Advance(Elm327Session::kRequestIntervalMs);
    TEST_EQUAL(delegate.m_elm327Writes.back(), "010D\r", ());
    session.OnBytes("NO DATA\r\r>");
    TEST_EQUAL(delegate.m_elm327Closes, i + 1 == Elm327Session::kMaxNoDataRequests ? 1 : 0, ());
    if (i + 1 < Elm327Session::kMaxNoDataRequests)
      clock.Advance(Elm327Session::kReconnectDelayMs - Elm327Session::kRequestIntervalMs);
  }
  TEST_EQUAL(session.GetState(), SourceState::Disconnected, ());
  clock.Advance(Elm327Session::kReconnectDelayMs);
  TEST_EQUAL(delegate.m_elm327Connects.size(), 2, ());
  TEST_EQUAL(session.GetState(), SourceState::Connecting, ());
}

UNIT_TEST(NoGps_Elm327Session_NoAdapterOnTimeout)
{
  TestClock clock;
  TestDelegate delegate;
  SpeedRecorder listener;
  Elm327Session session(delegate, clock, clock, "AA:BB", listener);
  session.Start();
  session.OnConnected();
  // The adapter doesn't answer the reset.
  clock.Advance(Elm327Session::kResponseTimeoutMs);
  TEST_EQUAL(delegate.m_elm327Closes, 1, ());
  TEST_EQUAL(session.GetState(), SourceState::NoAdapter, ());

  // While the adapter doesn't answer, the reconnections don't blink with "connecting".
  clock.Advance(Elm327Session::kReconnectDelayMs);
  TEST_EQUAL(delegate.m_elm327Connects.size(), 2, ());
  TEST_EQUAL(session.GetState(), SourceState::NoAdapter, ());
  session.OnClosed("Connection refused");
  TEST_EQUAL(session.GetState(), SourceState::NoAdapter, ());
  clock.Advance(Elm327Session::kReconnectDelayMs);
  TEST_EQUAL(delegate.m_elm327Connects.size(), 3, ());

  session.Stop();
  TEST_EQUAL(session.GetState(), SourceState::Disconnected, ());
  clock.Advance(10 * Elm327Session::kReconnectDelayMs);
  TEST_EQUAL(delegate.m_elm327Connects.size(), 3, ());
}

int constexpr kCalibratedFlags = esp32::kFlagImuOk | esp32::kFlagBiasOk | esp32::kFlagUpOk | esp32::kFlagObdOk;

UNIT_TEST(NoGps_Esp32Source_SendsHelloAndReadsData)
{
  TestClock clock;
  TestDelegate delegate;
  MotionRecorder listener;
  Esp32Source source(delegate, clock, clock, listener);
  source.Start();
  TEST(delegate.m_esp32BleOpen, ());
  // The first HELLO had nobody to go to.
  source.OnBleState(BleState::Connected);
  TEST_EQUAL(delegate.m_esp32BleSent, std::vector<std::string>{esp32::Command(2, "HELLO")}, ());
  clock.Advance(Esp32Source::kHelloIntervalMs);
  TEST_EQUAL(delegate.m_esp32BleSent.back(), esp32::Command(3, "HELLO"), ());
  TEST_EQUAL(source.GetState(), SourceState::Connecting, ());

  source.OnBleBytes(BoxDataLine(1, 5000, 0, 36, kCalibratedFlags));
  clock.Advance(20);
  source.OnBleBytes(BoxDataLine(2, 5020, 500, 36, kCalibratedFlags));
  TEST_EQUAL(listener.m_speeds, std::vector<int>({36, 36}), ());
  TEST_ALMOST_EQUAL_ABS(listener.m_yawDeg, 0.5, 1e-9, ());
  TEST_ALMOST_EQUAL_ABS(listener.m_dtSec, 0.02, 1e-9, ());
  TEST_EQUAL(source.GetState(), SourceState::Connected, ());
  TEST(source.IsCalibrated(), ());
  TEST_EQUAL(source.GetCalibrationState(), CalibrationState::Done, ());

  // A lost line loses nothing: the box sends the totals.
  clock.Advance(40);
  source.OnBleBytes(BoxDataLine(4, 5060, 1500, 36, kCalibratedFlags));
  TEST_ALMOST_EQUAL_ABS(listener.m_yawDeg, 1.5, 1e-9, ());
  TEST_ALMOST_EQUAL_ABS(listener.m_dtSec, 0.06, 1e-9, ());

  // A broken line is ignored.
  source.OnBleBytes("$NGD,1,5,5080,1500,0,0,36,0,17*0000\r\n");
  TEST_EQUAL(listener.m_motions, 2, ());

  clock.Advance(Esp32Source::kDataTimeoutMs + 1);
  TEST_EQUAL(source.GetState(), SourceState::Connecting, ());
  TEST(!source.IsCalibrated(), ());
}

UNIT_TEST(NoGps_Esp32Source_TakesRotationOfPauseFromTotals)
{
  TestClock clock;
  TestDelegate delegate;
  MotionRecorder listener;
  Esp32Source source(delegate, clock, clock, listener);
  source.Start();
  source.OnBleState(BleState::Connected);
  source.OnBleBytes(BoxDataLine(1, 5000, 0, 36, kCalibratedFlags));

  // The lines of 1.5 s are lost in a turn: the pause comes as the lines the box would have sent.
  clock.Advance(1500);
  source.OnBleBytes(BoxDataLine(2, 6500, 15'000, 36, kCalibratedFlags));
  TEST_ALMOST_EQUAL_ABS(listener.m_yawDeg, 15.0, 1e-9, ());
  TEST_ALMOST_EQUAL_ABS(listener.m_dtSec, 1.5, 1e-9, ());
  TEST_EQUAL(listener.m_motions, 1500 / Esp32Source::kLineIntervalMs, ());
  TEST_ALMOST_EQUAL_ABS(listener.m_maxDtSec, 0.02, 1e-9, ());

  // Bluetooth has connected again: the box has counted on.
  source.OnBleState(BleState::Searching);
  clock.Advance(3000);
  source.OnBleState(BleState::Connected);
  source.OnBleBytes(BoxDataLine(3, 9500, 45'000, 36, kCalibratedFlags));
  TEST_ALMOST_EQUAL_ABS(listener.m_yawDeg, 45.0, 1e-9, ());
  TEST_ALMOST_EQUAL_ABS(listener.m_dtSec, 4.5, 1e-9, ());

  // The lines were late at the phone, not at the box.
  clock.Advance(Esp32Source::kDataTimeoutMs + 100);
  source.OnBleBytes(BoxDataLine(4, 9520, 45'500, 36, kCalibratedFlags));
  TEST_ALMOST_EQUAL_ABS(listener.m_yawDeg, 45.5, 1e-9, ());
  TEST_ALMOST_EQUAL_ABS(listener.m_dtSec, 4.52, 1e-9, ());

  // The calibration was lost in the pause: what the box has counted meanwhile is not known.
  int const motions = listener.m_motions;
  clock.Advance(1500);
  source.OnBleBytes(BoxDataLine(5, 11'020, 60'500, 36, kCalibratedFlags & ~esp32::kFlagBiasOk));
  TEST_EQUAL(listener.m_motions, motions, ());
  clock.Advance(1500);
  source.OnBleBytes(BoxDataLine(6, 12'520, 75'500, 36, kCalibratedFlags));
  TEST_EQUAL(listener.m_motions, motions, ());

  // The longest pause taken.
  clock.Advance(20);
  source.OnBleBytes(BoxDataLine(7, 12'540, 76'000, 36, kCalibratedFlags));
  clock.Advance(Esp32Source::kMaxBridgedPauseMs);
  source.OnBleBytes(BoxDataLine(8, 12'540 + Esp32Source::kMaxBridgedPauseMs, 86'000, 36, kCalibratedFlags));
  TEST_ALMOST_EQUAL_ABS(listener.m_yawDeg, 56.0, 1e-9, ());
  int const motions2 = listener.m_motions;

  // A longer pause may be a sleep of the box.
  clock.Advance(Esp32Source::kMaxBridgedPauseMs + 20);
  source.OnBleBytes(BoxDataLine(9, 17'540 + Esp32Source::kMaxBridgedPauseMs + 20, 90'500, 36, kCalibratedFlags));
  TEST_EQUAL(listener.m_motions, motions2, ());

  // The box has restarted in the pause and counts from the start.
  clock.Advance(1500);
  source.OnBleBytes(BoxDataLine(1, 1000, 1000, 36, kCalibratedFlags));
  TEST_EQUAL(listener.m_motions, motions2, ());
  TEST_ALMOST_EQUAL_ABS(listener.m_yawDeg, 56.0, 1e-9, ());
  clock.Advance(20);
  source.OnBleBytes(BoxDataLine(2, 1020, 1500, 36, kCalibratedFlags));
  TEST_ALMOST_EQUAL_ABS(listener.m_yawDeg, 56.5, 1e-9, ());
}

UNIT_TEST(NoGps_Esp32Source_ReadsLinesOfBluetoothStream)
{
  TestClock clock;
  TestDelegate delegate;
  MotionRecorder listener;
  Esp32Source source(delegate, clock, clock, listener);
  source.Start();
  TEST(delegate.m_esp32BleOpen, ());
  source.OnBleState(BleState::Connected);

  // Two lines in a piece.
  source.OnBleBytes(BoxDataLine(1, 5000, 0, 36, kCalibratedFlags) + BoxDataLine(2, 5020, 500, 36, kCalibratedFlags));
  TEST_EQUAL(listener.m_speeds, std::vector<int>({36, 36}), ());
  TEST_ALMOST_EQUAL_ABS(listener.m_yawDeg, 0.5, 1e-9, ());
  TEST_EQUAL(source.GetState(), SourceState::Connected, ());

  // A line in three pieces.
  std::string const line = BoxDataLine(3, 5040, 1000, 37, kCalibratedFlags);
  source.OnBleBytes(line.substr(0, 7));
  source.OnBleBytes(line.substr(7, 20));
  TEST_EQUAL(listener.m_speeds.size(), 2, ());
  source.OnBleBytes(line.substr(27));
  TEST_EQUAL(listener.m_speeds.back(), 37, ());
  TEST_ALMOST_EQUAL_ABS(listener.m_yawDeg, 1.0, 1e-9, ());

  // The end of a line whose start was lost, a line cut in the middle and a whole one after them.
  source.OnBleBytes("234,0,0,36,0,17*ABCD\r\n" + BoxDataLine(4, 5060, 1500, 38, kCalibratedFlags).substr(0, 12) +
                    BoxDataLine(5, 5080, 2000, 39, kCalibratedFlags));
  TEST_EQUAL(listener.m_speeds.back(), 39, ());
  TEST_EQUAL(listener.m_speeds.size(), 4, ());
  TEST_ALMOST_EQUAL_ABS(listener.m_yawDeg, 2.0, 1e-9, ());

  source.Stop();
  TEST(!delegate.m_esp32BleOpen, ());
}

UNIT_TEST(NoGps_Esp32Source_DoesNotCalibrateWithoutBox)
{
  TestClock clock;
  TestDelegate delegate;
  MotionRecorder listener;
  Esp32Source source(delegate, clock, clock, listener);
  source.Start();
  source.OnBleState(BleState::Searching);

  source.Calibrate();
  TEST(delegate.m_esp32BleSent.empty(), ());
  TEST_EQUAL(source.GetCalibrationState(), CalibrationState::None, ());
  clock.Advance(Esp32Source::kCalibrationTimeoutMs + 1);
  TEST_EQUAL(source.GetCalibrationState(), CalibrationState::None, ());
}

UNIT_TEST(NoGps_Esp32Source_CallsBoxWhileConnectedOnly)
{
  // Nothing is sent until the phone is connected, then HELLO goes at once and every second.
  TestClock clock;
  TestDelegate delegate;
  MotionRecorder listener;
  Esp32Source source(delegate, clock, clock, listener);
  source.Start();
  source.OnBleState(BleState::Searching);
  clock.Advance(Esp32Source::kHelloIntervalMs);
  TEST(delegate.m_esp32BleSent.empty(), ());
  TEST_EQUAL(source.GetBleState(), BleState::Searching, ());
  source.OnBleState(BleState::Connected);
  TEST_EQUAL(delegate.m_esp32BleSent.size(), 1, ());
  clock.Advance(Esp32Source::kHelloIntervalMs);
  TEST_EQUAL(delegate.m_esp32BleSent.size(), 2, ());
  source.OnBleState(BleState::Searching);
  clock.Advance(Esp32Source::kHelloIntervalMs);
  TEST_EQUAL(delegate.m_esp32BleSent.size(), 2, ());
}

UNIT_TEST(NoGps_Esp32Source_FailedPairingIsNotLinked)
{
  // A failed pairing, a box that has forgotten the phone and a box over the limit of cars end the link: no HELLO, no
  // calibration, the box is not taken for a sleeping one.
  for (auto const state : {BleState::PairingFailed, BleState::BondLost, BleState::CarLimit})
  {
    TestClock clock;
    TestDelegate delegate;
    MotionRecorder listener;
    Esp32Source source(delegate, clock, clock, listener);
    source.Start();
    source.OnBleState(BleState::Connected);
    TEST_EQUAL(delegate.m_esp32BleSent.size(), 1, ());

    source.OnBleState(state);
    TEST_EQUAL(source.GetBleState(), state, ());
    clock.Advance(Esp32Source::kHelloIntervalMs);
    TEST_EQUAL(delegate.m_esp32BleSent.size(), 1, ());
    source.Calibrate();
    TEST_EQUAL(delegate.m_esp32BleSent.size(), 1, ());
    TEST_EQUAL(source.GetCalibrationState(), CalibrationState::None, ());
    TEST_EQUAL(source.GetState(), SourceState::Connecting, ());
  }
}

UNIT_TEST(NoGps_Esp32Source_CountsDataLinesOfLastSecond)
{
  TestClock clock;
  TestDelegate delegate;
  MotionRecorder listener;
  Esp32Source source(delegate, clock, clock, listener);
  source.Start();
  source.OnBleState(BleState::Connected);
  TEST_EQUAL(source.GetDataRate().m_lines, 0, ());
  TEST_EQUAL(source.GetDataRate().m_maxGapMs, Esp32Source::kDataTimeoutMs, ());

  // 50 lines a second, then two lines are lost.
  int64_t boxTimeMs = 5000;
  for (int i = 0; i < 100; ++i)
  {
    clock.Advance(20);
    source.OnBleBytes(BoxDataLine(i, boxTimeMs += 20, 0, 36, kCalibratedFlags));
  }
  TEST_EQUAL(source.GetDataRate().m_lines, 50, ());
  TEST_EQUAL(source.GetDataRate().m_maxGapMs, 20, ());
  clock.Advance(60);
  source.OnBleBytes(BoxDataLine(100, boxTimeMs += 60, 0, 36, kCalibratedFlags));
  TEST_EQUAL(source.GetDataRate().m_lines, 48, ());
  TEST_EQUAL(source.GetDataRate().m_maxGapMs, 60, ());

  // The box is silent.
  clock.Advance(500);
  TEST_EQUAL(source.GetDataRate().m_maxGapMs, 500, ());
  clock.Advance(Esp32Source::kDataTimeoutMs);
  TEST_EQUAL(source.GetDataRate().m_lines, 0, ());
}

UNIT_TEST(NoGps_Esp32Source_CalibratesAndTimesOut)
{
  TestClock clock;
  TestDelegate delegate;
  MotionRecorder listener;
  Esp32Source source(delegate, clock, clock, listener);
  source.Start();
  source.OnBleState(BleState::Connected);
  source.OnBleBytes(BoxDataLine(1, 5000, 0, 0, kCalibratedFlags));

  source.Calibrate();
  TEST_EQUAL(delegate.m_esp32BleSent.back(), esp32::Command(1, "CAL_UP"), ());
  TEST_EQUAL(source.GetCalibrationState(), CalibrationState::Calibrating, ());
  // A reply to another command doesn't count.
  source.OnBleBytes(BoxLine("NGA,7,OK"));
  TEST_EQUAL(source.GetCalibrationState(), CalibrationState::Calibrating, ());
  source.OnBleBytes(BoxLine("NGA,1,PROGRESS,40"));
  TEST_EQUAL(source.GetCalibrationProgressPercent(), 40, ());
  source.OnBleBytes(BoxLine("NGA,1,OK"));
  TEST_EQUAL(source.GetCalibrationState(), CalibrationState::Done, ());

  source.Calibrate();
  TEST_EQUAL(delegate.m_esp32BleSent.back(), esp32::Command(2, "CAL_UP"), ());
  source.OnBleBytes(BoxLine("NGA,2,ERR,MOVING"));
  TEST_EQUAL(source.GetCalibrationState(), CalibrationState::FailedMoving, ());

  // The box doesn't answer: the car has not moved.
  source.Calibrate();
  TEST_EQUAL(source.GetCalibrationState(), CalibrationState::Calibrating, ());
  clock.Advance(Esp32Source::kCalibrationTimeoutMs + 1);
  TEST_EQUAL(source.GetCalibrationState(), CalibrationState::Failed, ());

  // Neither has it when the box can't measure.
  int id = 3;
  for (std::string const error : {"IMU", "ACCEL_SCALE", "BUSY"})
  {
    source.Calibrate();
    source.OnBleBytes(BoxLine("NGA," + std::to_string(++id) + ",ERR," + error));
    TEST_EQUAL(source.GetCalibrationState(), CalibrationState::Failed, (error));
  }
  source.Calibrate();
  source.OnBleBytes(BoxDataLine(2, 20000, 0, 0, kCalibratedFlags));
  source.OnBleBytes(BoxLine("NGA," + std::to_string(++id) + ",OK"));
  TEST_EQUAL(source.GetCalibrationState(), CalibrationState::Done, ());
}

UNIT_TEST(NoGps_Esp32Source_KeepsShakeOfThreeSeconds)
{
  TestClock clock;
  TestDelegate delegate;
  MotionRecorder listener;
  Esp32Source source(delegate, clock, clock, listener);
  source.Start();
  source.OnBleState(BleState::Connected);
  // An old box tells nothing.
  source.OnBleBytes(BoxDataLine(1, 5000, 0, 0, kCalibratedFlags));
  TEST(source.GetShake().empty(), ());
  for (int i = 0; i < 200; ++i)
  {
    clock.Advance(20);
    source.OnBleBytes(BoxDataLine(2 + i, 5020 + 20 * i, 0, 0, kCalibratedFlags, 0, i));
  }
  auto const shake = source.GetShake();
  TEST_EQUAL(shake.size(), Esp32Source::kShakeLines, ());
  TEST_EQUAL(shake.front(), 50, ());
  TEST_EQUAL(shake.back(), 199, ());
  // The link is lost: the next connection starts anew.
  source.OnBleState(BleState::Searching);
  TEST(source.GetShake().empty(), ());
}

UNIT_TEST(NoGps_Esp32Source_CalibrationEndsWhenLinkIsLost)
{
  TestClock clock;
  TestDelegate delegate;
  MotionRecorder listener;
  Esp32Source source(delegate, clock, clock, listener);
  source.Start();
  source.OnBleState(BleState::Connected);
  source.OnBleBytes(BoxDataLine(1, 5000, 0, 0, 0));

  // The box is out of reach at once, not as a moved car after the timeout.
  source.Calibrate();
  TEST_EQUAL(source.GetCalibrationState(), CalibrationState::Calibrating, ());
  source.OnBleState(BleState::Searching);
  TEST_EQUAL(source.GetCalibrationState(), CalibrationState::LinkLost, ());
  clock.Advance(Esp32Source::kCalibrationTimeoutMs + 1);
  TEST_EQUAL(source.GetCalibrationState(), CalibrationState::LinkLost, ());
  // The answer to the lost command doesn't count any more, nor the flags from before the link was lost.
  source.OnBleState(BleState::Connected);
  source.OnBleBytes(BoxLine("NGA,1,ERR,MOVING"));
  TEST_EQUAL(source.GetCalibrationState(), CalibrationState::LinkLost, ());
  // The first data after that: the flags of the box tell if it has finished the calibration.
  clock.Advance(20);
  source.OnBleBytes(BoxDataLine(2, 20000, 0, 0, kCalibratedFlags));
  TEST_EQUAL(source.GetCalibrationState(), CalibrationState::Done, ());

  // A short loss: the box was calibrated before, its old flags don't tell the result of the new calibration.
  source.Calibrate();
  source.OnBleBytes(BoxLine("NGA,2,PROGRESS,60"));
  source.OnBleState(BleState::Searching);
  TEST_EQUAL(source.GetCalibrationProgressPercent(), 0, ());
  source.OnBleState(BleState::Connected);
  TEST_EQUAL(source.GetCalibrationState(), CalibrationState::LinkLost, ());
  clock.Advance(20);
  source.OnBleBytes(BoxDataLine(3, 20020, 0, 0, 0));
  TEST_EQUAL(source.GetCalibrationState(), CalibrationState::None, ());

  // A new calibration forgets the lost one.
  source.Calibrate();
  source.OnBleState(BleState::Searching);
  source.Calibrate();
  TEST_EQUAL(source.GetCalibrationState(), CalibrationState::LinkLost, ());
  source.OnBleState(BleState::Connected);
  source.Calibrate();
  TEST_EQUAL(source.GetCalibrationState(), CalibrationState::Calibrating, ());
}

UNIT_TEST(NoGps_Esp32Source_RequestsLostEvents)
{
  TestClock clock;
  TestDelegate delegate;
  MotionRecorder listener;
  Esp32Source source(delegate, clock, clock, listener);
  source.Start();
  source.OnBleState(BleState::Connected);
  auto const sent = [&delegate] { return delegate.m_esp32BleSent.size(); };

  // The events before the connection are asked from the journal of the box.
  size_t count = sent();
  source.OnBleBytes(BoxLine("NGE,1,5,1000,W,OBD_LOST,no answer"));
  TEST_EQUAL(sent(), count + 1, ());
  TEST_EQUAL(delegate.m_esp32BleSent.back(), esp32::Command(1, "EVENTS,0"), ());
  // The next event in a row asks nothing.
  count = sent();
  source.OnBleBytes(BoxLine("NGE,1,6,1100,I,OBD_OK,"));
  TEST_EQUAL(sent(), count, ());
  // A gap is asked not more often than once in a while.
  source.OnBleBytes(BoxLine("NGE,1,8,1200,I,CAL_AUTO,-386"));
  TEST_EQUAL(sent(), count, ());
  clock.Advance(Esp32Source::kEventsRequestIntervalMs);
  source.OnBleBytes(BoxLine("NGE,1,10,1300,I,CAL_AUTO,-386"));
  TEST_EQUAL(delegate.m_esp32BleSent.back(), esp32::Command(2, "EVENTS,9"), ());
  // The status tells the last event of the box.
  clock.Advance(Esp32Source::kEventsRequestIntervalMs);
  source.OnBleBytes(BoxLine("NGS,1,0.2.0,ICM20602,500,OK,,12,331,0,OK,0x12,NONE,38400,-386,12"));
  TEST_EQUAL(delegate.m_esp32BleSent.back(), esp32::Command(3, "EVENTS,11"), ());
}

UNIT_TEST(NoGps_Esp32Source_TellsWhenBoxWasPoweredOn)
{
  std::string const poweredOn = BoxLine("NGE,1,1,40,I,BOOT,fw 0.3.3 reset POWERON");
  {
    TestClock clock;
    TestDelegate delegate;
    MotionRecorder listener;
    Esp32Source source(delegate, clock, clock, listener);
    source.Start();
    source.OnBleState(BleState::Connected);

    // The journal of the box tells how it has started.
    source.OnBleBytes(BoxDataLine(1, 5000, 0, 0, kCalibratedFlags));
    TEST(!source.GetPowerOn(), ());
    source.OnBleBytes(poweredOn);
    TEST(source.GetPowerOn(), ());
    TEST_EQUAL(source.GetPowerOn()->m_uptimeMs, 5000, ());
    TEST_EQUAL(source.GetPowerOn()->m_unixMs, clock.UnixNowMs() - 5000, ());

    // The same power-on later.
    clock.Advance(600);
    source.OnBleBytes(BoxDataLine(2, 5600, 900, 0, kCalibratedFlags));
    clock.Advance(300);
    TEST_EQUAL(source.GetPowerOn()->m_uptimeMs, 5900, ());
    TEST_EQUAL(source.GetPowerOn()->m_unixMs, clock.UnixNowMs() - 5900, ());
    TEST_EQUAL(listener.m_motions, 1, ());

    // The box has restarted by itself: it counts its time, rotation and events from the start. The car has not
    // turned back, and the box stays where it was.
    clock.Advance(400);
    source.OnBleBytes(BoxDataLine(1, 1200, 0, 0, kCalibratedFlags));
    TEST(!source.GetPowerOn(), ());
    TEST_EQUAL(listener.m_motions, 1, ());
    TEST_ALMOST_EQUAL_ABS(listener.m_yawDeg, 0.9, 1e-9, ());
    source.OnBleBytes(BoxLine("NGE,1,1,40,I,BOOT,fw 0.3.3 reset SW"));
    TEST(!source.GetPowerOn(), ());

    // It was taken out and plugged in again.
    clock.Advance(500);
    source.OnBleBytes(BoxDataLine(1, 800, 0, 0, kCalibratedFlags));
    TEST(!source.GetPowerOn(), ());
    source.OnBleBytes(poweredOn);
    TEST(source.GetPowerOn(), ());
    TEST_EQUAL(source.GetPowerOn()->m_uptimeMs, 800, ());

    // The box is not heard.
    clock.Advance(Esp32Source::kDataTimeoutMs + 1);
    TEST(!source.GetPowerOn(), ());
  }
  {
    // The time of the box is 32 bits and wraps around in 50 days: this is not a restart.
    TestClock clock;
    TestDelegate delegate;
    MotionRecorder listener;
    Esp32Source source(delegate, clock, clock, listener);
    source.Start();
    source.OnBleState(BleState::Connected);
    source.OnBleBytes(BoxDataLine(1, Esp32Source::kBoxTimeWrapMs - 10, 0, 0, kCalibratedFlags));
    source.OnBleBytes(poweredOn);
    clock.Advance(20);
    source.OnBleBytes(BoxDataLine(2, 10, 500, 0, kCalibratedFlags));
    TEST(source.GetPowerOn(), ());
    TEST_EQUAL(listener.m_motions, 1, ());
    TEST_ALMOST_EQUAL_ABS(listener.m_dtSec, 0.02, 1e-9, ());
  }
  {
    // Another box may be found after a connection is lost: its journal is read from the start.
    TestClock clock;
    TestDelegate delegate;
    MotionRecorder listener;
    Esp32Source source(delegate, clock, clock, listener);
    source.Start();
    source.OnBleState(BleState::Connected);
    source.OnBleBytes(BoxDataLine(1, 5000, 0, 0, kCalibratedFlags));
    source.OnBleBytes(poweredOn);
    TEST(source.GetPowerOn(), ());

    source.OnBleState(BleState::Searching);
    clock.Advance(3000);
    source.OnBleState(BleState::Connected);
    source.OnBleBytes(BoxDataLine(151, 8000, 0, 0, kCalibratedFlags));
    TEST(!source.GetPowerOn(), ());
    source.OnBleBytes(poweredOn);
    TEST(source.GetPowerOn(), ());
    TEST_EQUAL(source.GetPowerOn()->m_unixMs, clock.UnixNowMs() - 8000, ());
  }
}

UNIT_TEST(NoGps_Esp32Source_LogsRpmOnTheMove)
{
  static std::vector<std::string> s_rpmLines;
  static base::LogMessageFn s_saved;
  s_rpmLines.clear();
  s_saved = base::SetLogMessageFn([](base::LogLevel level, base::SrcPoint const & src, std::string const & message)
  {
    if (message.starts_with("RPM "))
      s_rpmLines.push_back(message);
    else
      s_saved(level, src, message);
  });

  TestClock clock;
  TestDelegate delegate;
  MotionRecorder listener;
  Esp32Source source(delegate, clock, clock, listener);
  source.Start();
  source.OnBleState(BleState::Connected);
  auto const status = [&source](std::string const & rpm)
  {
    source.OnBleBytes(
        BoxLine("NGS,1,0.2.0,ICM20602,500,OK,,12,331,0,OK,0x12,NONE,38400,-386,9,RUN," + rpm + ",14100,,"));
  };

  // Standing: the rpm is in the status but the speed is not there to compare with.
  source.OnBleBytes(BoxDataLine(1, 5000, 0, 0, kCalibratedFlags));
  status("812");
  TEST(s_rpmLines.empty(), (s_rpmLines));
  source.OnBleBytes(BoxDataLine(2, 5020, 0, 36, kCalibratedFlags));
  status("");
  TEST(s_rpmLines.empty(), (s_rpmLines));
  status("2100");
  TEST_EQUAL(s_rpmLines.size(), 1, ());
  TEST(s_rpmLines[0].find("2100") != std::string::npos, (s_rpmLines));
  TEST(s_rpmLines[0].find("36") != std::string::npos, (s_rpmLines));

  base::SetLogMessageFn(s_saved);
}

UNIT_TEST(NoGps_Esp32Source_TellsSleepingBox)
{
  TestClock clock;
  TestDelegate delegate;
  MotionRecorder listener;
  Esp32Source source(delegate, clock, clock, listener);
  source.Start();
  source.OnBleState(BleState::Connected);
  source.OnBleBytes(BoxDataLine(1, 5000, 0, 0, esp32::kFlagImuOk));
  TEST_EQUAL(source.GetState(), SourceState::NoCarData, ());
  source.OnBleBytes(BoxLine("NGS,1,0.2.0,ICM20602,500,NO_ADAPTER,,,331,0,OK,0x12,NO_ADAPTER,0,-386,4,,,"));
  TEST_EQUAL(source.GetState(), SourceState::NoAdapter, ());
  // The adapter is searched again: it is still missing.
  source.OnBleBytes(BoxLine("NGS,1,0.2.0,ICM20602,500,INIT,,,331,0,OK,0x12,NONE,0,-386,4,,,"));
  TEST_EQUAL(source.GetState(), SourceState::NoAdapter, ());
  source.OnBleBytes(BoxLine("NGS,1,0.2.0,ICM20602,500,SEARCHING,,,331,0,OK,0x12,NONE,0,-386,4,,,"));
  TEST_EQUAL(source.GetState(), SourceState::ObdConnecting, ());

  // The engine is stopped: the box switches its radio off later, it is not lost.
  source.OnBleBytes(BoxLine("NGS,1,0.2.0,ICM20602,500,OK,,12,331,0,OK,0x12,NONE,38400,-386,14,OFF,,12480"));
  TEST(source.GetCarInfo(), ());
  TEST_EQUAL(source.GetCarInfo()->m_engineRunning, false, ());
  clock.Advance(Esp32Source::kDataTimeoutMs + 1);
  TEST_EQUAL(source.GetState(), SourceState::BoxSleeping, ());
  TEST(!source.GetCarInfo(), ());

  source.Stop();
  TEST(!delegate.m_esp32BleOpen, ());
  TEST_EQUAL(source.GetState(), SourceState::Disconnected, ());
}

namespace
{
char const * const kRadioOffInfo =
    "NGI,1,0.7.0,2026-11-28T10:00,esp32s3,s3zero,C47D,4096,2031616,ota_0,VALID,BLE OTA CAR RADIO_OFF,5,R1";
char const * const kEngineOffStatus = "NGS,1,0.7.0,ICM20602,500,OK,,12,331,0,OK,0x12,NONE,38400,-386,14,OFF,,12480";
}  // namespace

UNIT_TEST(NoGps_Esp32Source_BoxIsAsleepOnlyAfterItToldRadioOff)
{
  TestClock clock;
  TestDelegate delegate;
  MotionRecorder listener;
  Esp32Source source(delegate, clock, clock, listener);
  source.Start();
  source.OnBleState(BleState::Connected);
  source.OnBleBytes(BoxLine(kRadioOffInfo));
  source.OnBleBytes(BoxLine(kEngineOffStatus));
  source.OnBleBytes(BoxDataLine(1, 5000, 0, 0, esp32::kFlagImuOk));
  // The link is lost without WIFI_OFF: the box was unplugged, flashed or crashed, not parked.
  source.OnBleState(BleState::Searching);
  clock.Advance(Esp32Source::kDataTimeoutMs + 1);
  TEST_EQUAL(source.GetState(), SourceState::Connecting, ());

  // The box is heard again, the engine is stopped and the radio goes off after its event.
  source.OnBleState(BleState::Connected);
  source.OnBleBytes(BoxDataLine(2, 6000, 0, 0, esp32::kFlagImuOk));
  source.OnBleBytes(BoxLine("NGE,1,7,6100,I,WIFI_OFF,engine off 60 s rpm 0 12450 mV"));
  // The box sends data for a second more: it is not back.
  clock.Advance(20);
  source.OnBleBytes(BoxDataLine(3, 6120, 0, 0, esp32::kFlagImuOk));
  source.OnBleState(BleState::Searching);
  clock.Advance(Esp32Source::kDataTimeoutMs + 1);
  TEST_EQUAL(source.GetState(), SourceState::BoxSleeping, ());
  source.OnBleState(BleState::Connecting);
  TEST_EQUAL(source.GetState(), SourceState::BoxSleeping, ());

  // The data of a link made after it clear the event: this link is lost without a new one.
  clock.Advance(Esp32Source::kWakingLinkGapMs + 1);
  source.OnBleState(BleState::Connected);
  source.OnBleBytes(BoxLine(kEngineOffStatus));
  source.OnBleBytes(BoxDataLine(4, 9000, 0, 0, esp32::kFlagImuOk));
  source.OnBleState(BleState::Searching);
  clock.Advance(Esp32Source::kDataTimeoutMs + Esp32Source::kWakingLinkGapMs + 1);
  TEST_EQUAL(source.GetState(), SourceState::Connecting, ());
}

UNIT_TEST(NoGps_Esp32Source_ReplayedRadioOffIsNotAnnouncement)
{
  TestClock clock;
  TestDelegate delegate;
  MotionRecorder listener;
  Esp32Source source(delegate, clock, clock, listener);
  source.Start();
  source.OnBleState(BleState::Connected);
  source.OnBleBytes(BoxLine(kRadioOffInfo));
  source.OnBleBytes(BoxLine(kEngineOffStatus));
  source.OnBleBytes(BoxDataLine(1, 600'000, 0, 0, esp32::kFlagImuOk));
  // The journal of an earlier parking comes with the new link.
  source.OnBleBytes(BoxLine("NGE,1,7,6100,I,WIFI_OFF,engine off 60 s rpm 0 12450 mV"));
  source.OnBleState(BleState::Searching);
  clock.Advance(Esp32Source::kDataTimeoutMs + 1);
  TEST_EQUAL(source.GetState(), SourceState::Connecting, ());
}

UNIT_TEST(NoGps_Esp32Source_BoxWithoutRadioOffAbilityIsAsleepAsBefore)
{
  TestClock clock;
  TestDelegate delegate;
  MotionRecorder listener;
  Esp32Source source(delegate, clock, clock, listener);
  source.Start();
  source.OnBleState(BleState::Connected);
  source.OnBleBytes(BoxLine("NGI,1,0.6.0,2026-11-14T21:35,esp32s3,s3zero,C47D,4096,2031616,ota_0,VALID,BLE OTA CAR,3"));
  source.OnBleBytes(BoxLine(kEngineOffStatus));
  source.OnBleBytes(BoxDataLine(1, 5000, 0, 0, esp32::kFlagImuOk));
  source.OnBleState(BleState::Searching);
  clock.Advance(Esp32Source::kDataTimeoutMs + 1);
  TEST_EQUAL(source.GetState(), SourceState::BoxSleeping, ());
}

UNIT_TEST(NoGps_Esp32Source_SilentCarIsNotSearchedAgain)
{
  TestClock clock;
  TestDelegate delegate;
  MotionRecorder listener;
  Esp32Source source(delegate, clock, clock, listener);
  source.Start();
  source.OnBleState(BleState::Connected);
  source.OnBleBytes(BoxDataLine(1, 5000, 0, 0, esp32::kFlagImuOk));
  auto const status = [&](std::string const & obdState)
  { source.OnBleBytes(BoxLine("NGS,1,0.4.0,ICM20602,500," + obdState + ",,,331,0,OK,0x12,NONE,0,-386,4,,,")); };
  status("SEARCHING");
  TEST_EQUAL(source.GetState(), SourceState::ObdConnecting, ());
  // The adapter answers, the car doesn't: the box searches the protocol again every few seconds.
  status("NO_CAR");
  TEST_EQUAL(source.GetState(), SourceState::NoCarData, ());
  status("SEARCHING");
  TEST_EQUAL(source.GetState(), SourceState::NoCarData, ());
  status("NO_DATA");
  status("SEARCHING");
  TEST_EQUAL(source.GetState(), SourceState::NoCarData, ());

  // The first search after the link is made again is shown.
  source.OnBleState(BleState::Searching);
  source.OnBleState(BleState::Connected);
  source.OnBleBytes(BoxDataLine(2, 9000, 0, 0, esp32::kFlagImuOk));
  status("SEARCHING");
  TEST_EQUAL(source.GetState(), SourceState::ObdConnecting, ());
  // The box repeats the state it had before the link was lost.
  status("NO_CAR");
  status("SEARCHING");
  TEST_EQUAL(source.GetState(), SourceState::NoCarData, ());

  // Another state of the adapter ends it.
  status("ERROR");
  TEST_EQUAL(source.GetState(), SourceState::ObdError, ());
  status("SEARCHING");
  TEST_EQUAL(source.GetState(), SourceState::ObdConnecting, ());
}

UNIT_TEST(NoGps_Esp32Source_BatteryLockedBox)
{
  TestClock clock;
  TestDelegate delegate;
  MotionRecorder listener;
  Esp32Source source(delegate, clock, clock, listener);
  source.Start();
  source.OnBleState(BleState::Connected);
  source.OnBleBytes(BoxLine("NGS,1,0.2.0,ICM20602,500,OK,,12,331,0,OK,0x12,NONE,38400,-386,14,OFF,,12480"));
  source.OnBleBytes(BoxDataLine(1, 5000, 0, 0, esp32::kFlagImuOk));
  // The engine is stopped and the box has gone without the event: it sleeps.
  source.OnBleState(BleState::Searching);
  clock.Advance(Esp32Source::kDataTimeoutMs + 1);
  TEST_EQUAL(source.GetState(), SourceState::BoxSleeping, ());

  // The box tells it is locked out, then it is gone: it doesn't come back with the engine.
  source.OnBleState(BleState::Connected);
  source.OnBleBytes(BoxDataLine(2, 6000, 0, 0, esp32::kFlagImuOk));
  source.OnBleBytes(BoxLine("NGE,1,5,6100,W,BATT_LOCK,10800 mV"));
  // The box switches off a second after the event and goes on sending data meanwhile: that is not a box that came
  // back.
  clock.Advance(20);
  source.OnBleBytes(BoxDataLine(3, 6020, 0, 0, esp32::kFlagImuOk));
  clock.Advance(20);
  source.OnBleBytes(BoxDataLine(4, 6040, 0, 0, esp32::kFlagImuOk));
  source.OnBleState(BleState::Searching);
  clock.Advance(Esp32Source::kDataTimeoutMs + 1);
  TEST_EQUAL(source.GetState(), SourceState::BoxBatteryLock, ());
  source.OnBleState(BleState::Connecting);
  TEST_EQUAL(source.GetState(), SourceState::BoxBatteryLock, ());

  // The box is plugged back in: its time starts anew, so it has restarted and the hint is dropped.
  source.OnBleState(BleState::Connected);
  source.OnBleBytes(BoxDataLine(5, 100, 0, 0, esp32::kFlagImuOk));
  TEST_NOT_EQUAL(source.GetState(), SourceState::BoxBatteryLock, ());
  source.OnBleState(BleState::Searching);
  clock.Advance(Esp32Source::kDataTimeoutMs + 1);
  TEST_NOT_EQUAL(source.GetState(), SourceState::BoxBatteryLock, ());
}

UNIT_TEST(NoGps_Esp32Source_ReplayedBootKeepsBatteryLock)
{
  TestClock clock;
  TestDelegate delegate;
  MotionRecorder listener;
  Esp32Source source(delegate, clock, clock, listener);
  source.Start();
  source.OnBleState(BleState::Connected);
  source.OnBleBytes(BoxDataLine(1, 9000, 0, 0, esp32::kFlagImuOk));
  // The lock is the first event the phone hears, so the journal of this power-on is asked and replayed after it: its
  // BOOT is older than the lock.
  source.OnBleBytes(BoxLine("NGE,1,9,9500,W,BATT_LOCK,10800 mV"));
  source.OnBleBytes(BoxLine("NGE,1,1,100,I,BOOT,fw 0.3.3 reset POWERON"));
  source.OnBleBytes(BoxLine("NGE,1,2,200,I,WIFI_ON,engine on 12900 mV"));
  source.OnBleState(BleState::Searching);
  clock.Advance(Esp32Source::kDataTimeoutMs + 1);
  TEST_EQUAL(source.GetState(), SourceState::BoxBatteryLock, ());

  // The box is plugged back in. Its BOOT comes only in the journal of the new link, after the events of this link,
  // so it can't be told from the replayed BOOT of the locked power-on: the data of the box drop the hint.
  source.OnBleState(BleState::Connected);
  source.OnBleBytes(BoxLine("NGE,1,2,200,I,PHONE_CONNECTED,ble"));
  source.OnBleBytes(BoxLine("NGE,1,1,100,I,BOOT,fw 0.3.3 reset POWERON"));
  TEST_EQUAL(source.GetState(), SourceState::BoxBatteryLock, ());
  source.OnBleBytes(BoxDataLine(2, 220, 0, 0, esp32::kFlagImuOk));
  TEST_NOT_EQUAL(source.GetState(), SourceState::BoxBatteryLock, ());
}

UNIT_TEST(NoGps_Esp32Source_BatteryLockedBoxHeardAgainWithoutTimeReset)
{
  TestClock clock;
  TestDelegate delegate;
  MotionRecorder listener;
  Esp32Source source(delegate, clock, clock, listener);
  source.Start();
  source.OnBleState(BleState::Connected);
  source.OnBleBytes(BoxLine("NGS,1,0.2.0,ICM20602,500,OK,,12,331,0,OK,0x12,NONE,38400,-386,14,OFF,,12480"));
  // The box was plugged into a car with a low battery and locked out 20 s after its power-on.
  source.OnBleBytes(BoxDataLine(1, 20'000, 0, 0, esp32::kFlagImuOk));
  source.OnBleBytes(BoxLine("NGE,1,5,20100,W,BATT_LOCK,10800 mV"));
  source.OnBleState(BleState::Searching);
  clock.Advance(Esp32Source::kDataTimeoutMs + 1);
  TEST_EQUAL(source.GetState(), SourceState::BoxBatteryLock, ());

  // The box is plugged back in and the phone hears it a minute after that power-on: the time of the box doesn't go
  // back, only the link made again tells that the box works.
  source.OnBleState(BleState::Connected);
  source.OnBleBytes(BoxLine("NGS,1,0.2.0,ICM20602,500,OK,,12,331,0,OK,0x12,NONE,38400,-386,14,OFF,,12480"));
  source.OnBleBytes(BoxDataLine(2, 60'000, 0, 0, esp32::kFlagImuOk));
  TEST_NOT_EQUAL(source.GetState(), SourceState::BoxBatteryLock, ());
  source.OnBleState(BleState::Searching);
  clock.Advance(Esp32Source::kDataTimeoutMs + 1);
  TEST_EQUAL(source.GetState(), SourceState::BoxSleeping, ());
}

UNIT_TEST(NoGps_Esp32Source_ReplayedBatteryLockAfterBootIsIgnored)
{
  TestClock clock;
  TestDelegate delegate;
  MotionRecorder listener;
  Esp32Source source(delegate, clock, clock, listener);
  source.Start();
  source.OnBleState(BleState::Connected);
  source.OnBleBytes(BoxLine("NGS,1,0.2.0,ICM20602,500,OK,,12,331,0,OK,0x12,NONE,38400,-386,14,OFF,,12480"));
  source.OnBleBytes(BoxDataLine(1, 5000, 0, 0, esp32::kFlagImuOk));
  source.OnBleBytes(BoxLine("NGE,1,6,100,I,BOOT,fw 0.3.3 reset POWERON"));
  // The journal replays the lock of the former power-on after the new boot.
  source.OnBleBytes(BoxLine("NGE,1,5,6100,W,BATT_LOCK,10800 mV"));
  source.OnBleState(BleState::Searching);
  clock.Advance(Esp32Source::kDataTimeoutMs + 1);
  TEST_EQUAL(source.GetState(), SourceState::BoxSleeping, ());
}

UNIT_TEST(NoGps_Esp32Source_WakingBoxIsConnecting)
{
  TestClock clock;
  TestDelegate delegate;
  MotionRecorder listener;
  Esp32Source source(delegate, clock, clock, listener);
  source.Start();
  source.OnBleState(BleState::Connected);
  source.OnBleBytes(BoxLine("NGS,1,0.2.0,ICM20602,500,OK,,12,331,0,OK,0x12,NONE,38400,-386,14,OFF,,12480"));
  source.OnBleBytes(BoxDataLine(1, 5000, 0, 0, esp32::kFlagImuOk));
  source.OnBleState(BleState::Searching);
  clock.Advance(Esp32Source::kDataTimeoutMs + 1);
  TEST_EQUAL(source.GetState(), SourceState::BoxSleeping, ());

  // The connection may be pending while the box sleeps.
  source.OnBleState(BleState::Connecting);
  TEST_EQUAL(source.GetState(), SourceState::BoxSleeping, ());
  // The engine is started: the box is connected again, but stays silent. It is connected again and again.
  source.OnBleState(BleState::Connected);
  TEST_EQUAL(source.GetState(), SourceState::Connecting, ());
  clock.Advance(Esp32Source::kWakingLinkGapMs);
  TEST_EQUAL(source.GetState(), SourceState::Connecting, ());
  source.OnBleState(BleState::Searching);
  clock.Advance(Esp32Source::kWakingLinkGapMs);
  TEST_EQUAL(source.GetState(), SourceState::Connecting, ());
  // The engine is stopped again before the box has talked: it has switched its radio off.
  clock.Advance(1);
  TEST_EQUAL(source.GetState(), SourceState::BoxSleeping, ());

  // The phone may have forgotten the box: it asks for its code.
  source.OnBleState(BleState::Pairing);
  TEST_EQUAL(source.GetState(), SourceState::Connecting, ());
  source.OnBleState(BleState::Connected);
  source.OnBleBytes(BoxDataLine(2, 60000, 0, 0, esp32::kFlagImuOk));
  TEST_EQUAL(source.GetState(), SourceState::NoCarData, ());
  // The box goes again after its data have told about the stopped engine.
  source.OnBleState(BleState::Searching);
  clock.Advance(Esp32Source::kDataTimeoutMs + 1);
  TEST_EQUAL(source.GetState(), SourceState::BoxSleeping, ());
}

UNIT_TEST(NoGps_Esp32Source_LostPairingProbeIsNoLink)
{
  TestClock clock;
  TestDelegate delegate;
  MotionRecorder listener;
  Esp32Source source(delegate, clock, clock, listener);
  source.Start();
  source.OnBleState(BleState::Connected);
  source.OnBleBytes(BoxLine("NGS,1,0.2.0,ICM20602,500,OK,,12,331,0,OK,0x12,NONE,38400,-386,14,OFF,,12480"));
  source.OnBleBytes(BoxDataLine(1, 5000, 0, 0, esp32::kFlagImuOk));
  source.OnBleState(BleState::BondLost, true);
  clock.Advance(Esp32Source::kDataTimeoutMs + 1);
  clock.Advance(Esp32Source::kWakingLinkGapMs);
  TEST_EQUAL(source.GetState(), SourceState::BoxSleeping, ());

  // Every retry connects for the HELLO the box waits for, and finds nothing: the box stays asleep.
  for (int i = 0; i < 3; ++i)
  {
    size_t const sent = delegate.m_esp32BleSent.size();
    source.OnBleState(BleState::Connected, true);
    TEST_EQUAL(delegate.m_esp32BleSent.size(), sent + 1, ());
    TEST(source.IsBondLost(), ());
    TEST_EQUAL(source.GetState(), SourceState::BoxSleeping, ());
    clock.Advance(Esp32Source::kWakingLinkGapMs);
    source.OnBleState(BleState::BondLost, true);
    clock.Advance(Esp32Source::kWakingLinkGapMs);
    TEST_EQUAL(source.GetState(), SourceState::BoxSleeping, ());
  }

  // The box is heard: the link is a link, with no new connection.
  source.OnBleState(BleState::Connected, true);
  source.OnBleState(BleState::Connected, false);
  TEST(!source.IsBondLost(), ());
  TEST_EQUAL(source.GetBleState(), BleState::Connected, ());
  TEST_EQUAL(source.GetState(), SourceState::Connecting, ());
  source.OnBleBytes(BoxDataLine(2, 60000, 0, 0, esp32::kFlagImuOk));
  TEST_EQUAL(source.GetState(), SourceState::NoCarData, ());
}

// The box connected over Bluetooth that has told about itself and takes firmwares.
class UpdatedBox
{
public:
  explicit UpdatedBox(size_t imageSize = 1000)
  {
    for (size_t i = 0; i < imageSize; ++i)
      m_image += static_cast<char>(i * 7 % 251);
    m_source.Start();
    Connect("0.3.2");
  }

  void Connect(std::string const & firmware)
  {
    m_source.OnBleState(BleState::Connected);
    Line("NGI,1," + firmware + ",2026-10-10T07:33,esp32s3,s3zero,C47D,4096,2031616,ota_0,VALID,WIFI BLE OTA");
  }

  void Line(std::string const & body) { m_source.OnBleBytes(BoxLine(body)); }

  void StartUpdate()
  {
    m_source.StartUpdate({"0.3.3", "esp32s3", "s3zero", [this] { return m_image; }});
  }

  /// The box accepts the last command.
  void Accept(std::string const & values = {}) { Line("NGA," + std::to_string(LastCommand().first) + ",OK" + values); }
  void Refuse(std::string const & error) { Line("NGA," + std::to_string(LastCommand().first) + ",ERR," + error); }

  /// \returns the id and the text of the last command but HELLO sent to the box.
  std::pair<int, std::string> LastCommand() const
  {
    for (auto it = m_delegate.m_esp32BleSent.rbegin(); it != m_delegate.m_esp32BleSent.rend(); ++it)
    {
      auto const fields = esp32::Parse(*it);
      TEST(fields && fields->size() >= 3 && (*fields)[0] == "NGC", (*it));
      if ((*fields)[2] == "HELLO")
        continue;
      int id = 0;
      TEST(strings::to_int((*fields)[1], id), ());
      std::string command = (*fields)[2];
      for (size_t i = 3; i < fields->size(); ++i)
        command += "," + (*fields)[i];
      return {id, command};
    }
    return {};
  }

  /// \returns where the pieces sent since the previous call start, and writes them to the firmware of the box.
  std::vector<size_t> TakePieces()
  {
    std::vector<size_t> offsets;
    for (auto const & piece : m_delegate.m_firmwarePieces)
    {
      TEST_GREATER(piece.size(), 4, ());
      size_t offset = 0;
      for (size_t i = 0; i < 4; ++i)
        offset |= static_cast<size_t>(static_cast<unsigned char>(piece[i])) << (8 * i);
      offsets.push_back(offset);
      if (m_written.size() < offset + piece.size() - 4)
        m_written.resize(offset + piece.size() - 4);
      m_written.replace(offset, piece.size() - 4, piece, 4);
    }
    m_delegate.m_firmwarePieces.clear();
    return offsets;
  }

  Esp32Update const & Update() const { return m_source.GetUpdate(); }

  /// The whole firmware is sent and accepted, the box restarts.
  void SendAllAndRestart()
  {
    StartUpdate();
    Accept(",240,4096");
    Line("NGO,1," + std::to_string(m_image.size()) + ",RECV");
    TEST_EQUAL(LastCommand().second, "OTA_END", ());
    Accept();
    m_source.OnBleState(BleState::Searching);
  }

  TestClock m_clock;
  TestDelegate m_delegate;
  MotionRecorder m_listener;
  Esp32Source m_source{m_delegate, m_clock, m_clock, m_listener};
  std::string m_image;
  // The firmware as the box has got it.
  std::string m_written;
};

// The box of a firmware that knows its phones.
class PhonesBox : public UpdatedBox
{
public:
  PhonesBox()
  {
    m_source.OnBleState(BleState::Searching);
    ConnectWithPhones();
  }

  void ConnectWithPhones()
  {
    m_source.OnBleState(BleState::Connected);
    Line("NGI,1,0.6.0,2026-11-14T21:35,esp32s3,s3zero,C47D,4096,2031616,ota_0,VALID,BLE OTA CAR PHONES MULTI,3");
  }

  /// The box lists two phones, this one and an old one, and tells if this one changes the box.
  void List(bool changesBox = true)
  {
    TEST_EQUAL(LastCommand().second, "BT_LIST", ());
    Accept(",BC:D0:74:A9:71:92|SM-G970F|1794685760|1;D0:56:FB:11:00:88|||0," + std::string(changesBox ? "1" : "0"));
  }

  size_t SentCount() const { return m_delegate.m_esp32BleSent.size(); }

  /// \returns how many times the list was asked among the commands sent after the first \a from of them.
  size_t ListsSince(size_t from) const
  {
    size_t lists = 0;
    for (size_t i = from; i < SentCount(); ++i)
      lists += m_delegate.m_esp32BleSent[i].find(",BT_LIST*") != std::string::npos ? 1 : 0;
    return lists;
  }
};

UNIT_TEST(NoGps_Esp32Source_ListsAndForgetsPhones)
{
  // A box of an older firmware is not asked.
  UpdatedBox old;
  TEST(!old.m_source.HasPhones(), ());
  old.m_source.ListPhones();
  TEST_NOT_EQUAL(old.LastCommand().second, "BT_LIST", ());

  // The box is asked for its phones when it tells it knows them.
  PhonesBox box;
  TEST(box.m_source.HasPhones(), ());
  TEST(!box.m_source.GetPhones(), ());
  box.List();
  auto const & phones = box.m_source.GetPhones()->m_phones;
  TEST_EQUAL(phones.size(), 2, ());
  TEST_EQUAL(phones[0].m_name, "SM-G970F", ());
  TEST(phones[0].m_thisPhone, ());
  TEST(!box.m_source.IsReadOnly(), ());

  // Another phone is removed, the list is asked again.
  box.m_source.ForgetPhone("D0:56:FB:11:00:88");
  TEST_EQUAL(box.LastCommand().second, "BT_FORGET,D0:56:FB:11:00:88", ());
  box.Accept();
  TEST_EQUAL(box.LastCommand().second, "BT_LIST", ());
  TEST_EQUAL(box.m_listener.m_thisPhoneRemoved, 0, ());
  box.List();

  // A phone the box hasn't listed is not removed.
  size_t const sent = box.SentCount();
  box.m_source.ForgetPhone("11:22:33:44:55:66");
  TEST_EQUAL(box.SentCount(), sent, ());

  // This phone is removed: the box answers and drops the link.
  box.m_source.ForgetPhone("BC:D0:74:A9:71:92");
  box.Accept();
  TEST_EQUAL(box.m_listener.m_thisPhoneRemoved, 1, ());
  // The link drops before the answer comes: the phone may be still known to the box.
  box.List();
  box.m_source.ForgetPhone("BC:D0:74:A9:71:92");
  box.m_source.OnBleState(BleState::Searching);
  TEST_EQUAL(box.m_listener.m_thisPhoneRemoved, 1, ());
  TEST(!box.m_source.GetPhones(), ());

  // A lost reply doesn't stop the list from being asked again.
  box.ConnectWithPhones();
  TEST_EQUAL(box.LastCommand().second, "BT_LIST", ());
  size_t const asked = box.SentCount();
  box.m_source.ListPhones();
  TEST_EQUAL(box.SentCount(), asked, ());
  box.m_clock.Advance(Esp32Source::kCarReplyTimeoutMs + Esp32Source::kHelloIntervalMs);
  box.m_source.ListPhones();
  TEST_EQUAL(box.LastCommand().second, "BT_LIST", ());
  TEST_GREATER(box.SentCount(), asked, ());
}

namespace
{
// The route messages this phone has sent to the other one: what follows "PEER,".
std::vector<std::string> PeerRouteSent(UpdatedBox const & box)
{
  std::vector<std::string> sent;
  for (auto const & line : box.m_delegate.m_esp32BleSent)
  {
    auto const fields = esp32::Parse(line);
    TEST(fields && fields->size() >= 3, (line));
    if ((*fields)[2] != "PEER" || fields->size() < 4 || (*fields)[3].size() != 2)
      continue;
    std::string payload = (*fields)[3];
    for (size_t i = 4; i < fields->size(); ++i)
      payload += "," + (*fields)[i];
    sent.push_back(payload);
  }
  return sent;
}

size_t CountSent(UpdatedBox const & box, std::string_view command)
{
  size_t count = 0;
  for (auto const & line : box.m_delegate.m_esp32BleSent)
    count += line.find("," + std::string(command) + "*") != std::string::npos ? 1 : 0;
  return count;
}
}  // namespace

UNIT_TEST(NoGps_Esp32Source_FactoryResetIsForTheOwnerPhone)
{
  PhonesBox box;
  // Another phone is first: the box would answer BUSY, nothing is sent.
  box.List(false);
  box.m_source.FactoryReset();
  TEST_EQUAL(CountSent(box, "FACTORY_RESET"), 0, ());

  // The other phone leaves, this one is the owner now.
  box.Line("NGE,1,0,1000,I,PHONE_LOST,D0:56:FB:11:00:88");
  box.List(true);
  box.m_source.FactoryReset();
  TEST_EQUAL(CountSent(box, "FACTORY_RESET"), 1, ());
  TEST_EQUAL(box.LastCommand().second, "FACTORY_RESET", ());
  // Asked once while the reply is awaited.
  box.m_source.FactoryReset();
  TEST_EQUAL(CountSent(box, "FACTORY_RESET"), 1, ());
  box.Accept("");
  TEST_EQUAL(box.m_listener.m_factoryResets, (std::vector<std::string>{""}), ());

  // A refusal tells the box's error.
  box.m_source.FactoryReset();
  TEST_EQUAL(CountSent(box, "FACTORY_RESET"), 2, ());
  box.Refuse("BUSY");
  TEST_EQUAL(box.m_listener.m_factoryResets, (std::vector<std::string>{"", "BUSY"}), ());

  // No reply is a failure too, not a wait that never ends.
  box.m_source.FactoryReset();
  box.m_clock.Advance(Esp32Source::kCarReplyTimeoutMs + Esp32Source::kHelloIntervalMs);
  TEST_EQUAL(box.m_listener.m_factoryResets.back(), "NOREPLY", ());
}

UNIT_TEST(NoGps_Esp32Source_DroppedPhoneAsksTheListAgain)
{
  PhonesBox box;
  box.List(true);
  box.Line("NGE,1,8,5000,I,PHONE_CONNECTED,BC:D0:74:A9:71:92");
  size_t const sent = box.SentCount();
  // The journal of the box brings a drop of a full box that was answered before: the phones stay as the list told
  // them.
  box.Line("NGE,1,3,2000,W,BT_DROP,D0:56:FB:11:00:88");
  TEST_EQUAL(box.ListsSince(sent), 0, ());
  TEST(box.m_source.GetPhones().has_value(), ());
  // A drop that happens now is answered.
  box.Line("NGE,1,9,6000,W,BT_DROP,D0:56:FB:11:00:88");
  TEST_EQUAL(box.ListsSince(sent), 1, ());
}

UNIT_TEST(NoGps_Esp32Source_OldFirmwareDrivesNoSession)
{
  UpdatedBox box;
  box.Connect("0.5.1");
  TEST(box.m_source.IsBoxTooOld(), ());
  TEST(!box.m_source.HasPhones(), ());
  TEST(!box.m_source.CanStoreCarValues(), ());
  TEST(!box.m_source.CanPeer(), ());
  // Only the update is left to do with it.
  TEST(box.m_source.CanUpdate(), ());
  box.m_source.ListPhones();
  box.m_source.FactoryReset();
  TEST_EQUAL(CountSent(box, "BT_LIST"), 0, ());
  TEST_EQUAL(CountSent(box, "FACTORY_RESET"), 0, ());
  // The one of the minimal firmware drives a session.
  box.Connect("0.6.0");
  TEST(!box.m_source.IsBoxTooOld(), ());
  TEST(box.m_source.HasPhones(), ());
}

UNIT_TEST(NoGps_Esp32Source_LostListReplyIsAskedAgain)
{
  // The reply to the first list of the connection is lost: without it the role of this phone is unknown.
  PhonesBox box;
  TEST_EQUAL(box.LastCommand().second, "BT_LIST", ());
  TEST(!box.m_source.GetPhones(), ());
  size_t asked = box.SentCount();
  box.m_clock.Advance(Esp32Source::kCarReplyTimeoutMs + Esp32Source::kHelloIntervalMs);
  TEST_EQUAL(box.ListsSince(asked), 1, ());

  // The reply to the second ask comes and the role follows it.
  box.List(false);
  TEST(box.m_source.IsReadOnly(), ());

  // The other phone leaves, the list is asked and its reply is lost too.
  box.Line("NGE,1,0,1000,I,PHONE_LOST,D0:56:FB:11:00:88");
  TEST_EQUAL(box.LastCommand().second, "BT_LIST", ());
  asked = box.SentCount();
  box.m_clock.Advance(Esp32Source::kCarReplyTimeoutMs + Esp32Source::kHelloIntervalMs);
  TEST_EQUAL(box.ListsSince(asked), 1, ());

  // This phone changes the box now, the new list says so.
  box.List();
  TEST(!box.m_source.IsReadOnly(), ());
}

UNIT_TEST(NoGps_Esp32Source_AddsPhoneWithCode)
{
  PhonesBox box;
  box.List();
  box.m_source.StartAddPhone();
  TEST_EQUAL(box.m_source.GetAddPhoneState(), Esp32Source::AddPhone::Opening, ());
  auto const code = box.m_source.GetAddPhoneCode();
  TEST_EQUAL(code.size(), esp32::kPairingCodeDigits, ());
  TEST(std::all_of(code.begin(), code.end(), [](char c) { return c >= '0' && c <= '9'; }), (code));
  TEST_EQUAL(box.LastCommand().second, "BT_PAIR," + code, ());

  // The box takes the code for two minutes. A phone paired before is not the new one.
  box.Accept();
  TEST_EQUAL(box.m_source.GetAddPhoneState(), Esp32Source::AddPhone::Open, ());
  TEST_EQUAL(box.m_source.GetAddPhoneMsLeft(), esp32::kPairingWindowMs, ());
  box.m_clock.Advance(60'000);
  TEST_EQUAL(box.m_source.GetAddPhoneMsLeft(), 60'000, ());
  box.Line("NGE,1,0,1000,I,BT_PAIRED,AA:BB:CC:DD:EE:FF bonds 2");
  box.Line("NGE,1,1,2000,I,BT_PAIR_OPEN,120 s code");
  TEST_EQUAL(box.m_source.GetAddPhoneState(), Esp32Source::AddPhone::Open, ());
  box.Line("NGE,1,2,61000,I,BT_PAIRED,00:FA:21:19:26:A0 bonds 3");
  TEST_EQUAL(box.m_source.GetAddPhoneState(), Esp32Source::AddPhone::Added, ());
  TEST_EQUAL(box.LastCommand().second, "BT_LIST", ());
  box.m_source.EndAddPhone();
  TEST_EQUAL(box.m_source.GetAddPhoneState(), Esp32Source::AddPhone::None, ());
  TEST(box.m_source.GetAddPhoneCode().empty(), ());

  // Every code is new. Nobody pairs in time.
  box.List();
  box.m_source.StartAddPhone();
  TEST_NOT_EQUAL(box.m_source.GetAddPhoneCode(), code, ());
  box.Accept();
  box.m_clock.Advance(esp32::kPairingWindowMs);
  TEST_EQUAL(box.m_source.GetAddPhoneState(), Esp32Source::AddPhone::Expired, ());

  // The box has no room.
  box.m_source.StartAddPhone();
  box.Refuse("FULL");
  TEST_EQUAL(box.m_source.GetAddPhoneState(), Esp32Source::AddPhone::Full, ());
  // The link is lost before the box answers.
  box.m_source.StartAddPhone();
  box.m_source.OnBleState(BleState::Searching);
  TEST_EQUAL(box.m_source.GetAddPhoneState(), Esp32Source::AddPhone::Failed, ());
}

UNIT_TEST(NoGps_Esp32Source_SecondPhoneOnlyGetsData)
{
  PhonesBox box;
  box.List(false /* changesBox */);
  TEST(box.m_source.IsReadOnly(), ());
  TEST(!box.m_source.CanUpdate(), ());
  // The commands that change the box are not sent: the other phone changes it.
  size_t const sent = box.SentCount();
  box.m_source.Calibrate();
  box.m_source.StartAddPhone();
  box.m_source.ForgetPhone("D0:56:FB:11:00:88");
  TEST_EQUAL(box.SentCount(), sent, ());
  TEST_EQUAL(box.m_source.GetAddPhoneState(), Esp32Source::AddPhone::None, ());

  // The first phone has gone: this one changes the box now.
  box.m_clock.Advance(Esp32Source::kListIntervalMs);
  box.Line("NGE,1,0,9000,I,PHONE_LOST,ble");
  box.List(true);
  TEST(!box.m_source.IsReadOnly(), ());
  TEST(box.m_source.CanUpdate(), ());

  // The other phone takes the role without this link lost: the list tells.
  box.m_clock.Advance(Esp32Source::kListIntervalMs);
  box.Line("NGE,1,1,9500,I,PHONE_CONNECTED,ble");
  box.List(false);
  TEST(box.m_source.IsReadOnly(), ());
  // The role passes again at once: the event is not throttled.
  size_t const sentBefore = box.SentCount();
  box.Line("NGE,1,2,9600,I,PHONE_LOST,ble");
  TEST_EQUAL(box.SentCount(), sentBefore + 1, ());
  TEST_EQUAL(box.LastCommand().second, "BT_LIST", ());
  box.List(true);

  // Another link, another order of the phones.
  box.m_source.OnBleState(BleState::Searching);
  box.ConnectWithPhones();
  TEST(!box.m_source.IsReadOnly(), ());
}

UNIT_TEST(NoGps_Esp32Source_BusyAsksListOnly)
{
  PhonesBox box;
  box.List(true);
  box.m_clock.Advance(Esp32Source::kListIntervalMs);
  // A calibration runs already: BUSY is not another phone.
  box.m_source.Calibrate();
  box.Refuse("BUSY");
  TEST_EQUAL(box.LastCommand().second, "BT_LIST", ());
  box.List(true);
  TEST(!box.m_source.IsReadOnly(), ());
  TEST(box.m_source.CanUpdate(), ());

  // One more BUSY within kListIntervalMs asks nothing: the box has just listed its phones.
  box.m_source.Calibrate();
  size_t const sent = box.SentCount();
  auto const command = box.LastCommand();
  box.Refuse("BUSY");
  TEST_EQUAL(box.SentCount(), sent, ());
  TEST_EQUAL(box.LastCommand(), command, ());
  TEST(!box.m_source.IsReadOnly(), ());

  // An update runs already.
  box.m_clock.Advance(Esp32Source::kListIntervalMs);
  box.StartUpdate();
  box.Refuse("BUSY");
  TEST_EQUAL(box.LastCommand().second, "BT_LIST", ());
  box.List(true);
  TEST(!box.m_source.IsReadOnly(), ());

  // Another phone has come first: the list says so.
  box.m_clock.Advance(Esp32Source::kListIntervalMs);
  box.m_source.Calibrate();
  box.Refuse("BUSY");
  box.List(false);
  TEST(box.m_source.IsReadOnly(), ());
}

UNIT_TEST(NoGps_Esp32Source_PairWithoutReplyFails)
{
  PhonesBox box;
  box.List();
  box.m_source.StartAddPhone();
  TEST_EQUAL(box.m_source.GetAddPhoneState(), Esp32Source::AddPhone::Opening, ());
  box.m_clock.Advance(Esp32Source::kCarReplyTimeoutMs + Esp32Source::kHelloIntervalMs);
  TEST_EQUAL(box.m_source.GetAddPhoneState(), Esp32Source::AddPhone::Failed, ());
}

UNIT_TEST(NoGps_Esp32Source_HelloTellsNameOfPhone)
{
  TestClock clock;
  TestDelegate delegate;
  delegate.m_phoneName = "Pixel 8";
  MotionRecorder listener;
  Esp32Source source(delegate, clock, clock, listener);
  source.Start();
  source.OnBleState(BleState::Connected);
  TEST_EQUAL(delegate.m_esp32BleSent.back(), esp32::Command(2, esp32::Hello("Pixel 8", clock.UnixNowMs())), ());
  TEST(delegate.m_esp32BleSent.back().starts_with("$NGC,2,HELLO,Pixel 8,"), (delegate.m_esp32BleSent.back()));
}

UNIT_TEST(NoGps_Esp32Update_SendsFirmwareInPieces)
{
  UpdatedBox box;
  TEST(box.m_source.CanUpdate(), ());
  TEST_EQUAL(box.m_source.GetInfo()->m_firmware, "0.3.2", ());

  box.StartUpdate();
  auto const begin = box.LastCommand().second;
  TEST(begin.starts_with("OTA_BEGIN,1000,") && begin.ends_with(",0.3.3"), (begin));
  TEST_EQUAL(box.Update().GetState(), Esp32Update::State::Starting, ());
  TEST_EQUAL(box.m_source.GetState(), SourceState::Updating, ());
  TEST(!box.m_source.CanUpdate(), ());
  TEST(box.TakePieces().empty(), ());

  // The box takes pieces of 240 bytes not farther than 480 bytes from what it has written.
  box.Accept(",240,480");
  TEST_EQUAL(box.Update().GetState(), Esp32Update::State::Sending, ());
  TEST_EQUAL(box.TakePieces(), std::vector<size_t>({0, 240}), ());
  box.Line("NGO,1,240,RECV");
  TEST_EQUAL(box.TakePieces(), std::vector<size_t>({480}), ());
  TEST_EQUAL(box.Update().GetProgressPercent(), 24, ());
  // The same again: nothing new fits.
  box.Line("NGO,1,240,RECV");
  TEST(box.TakePieces().empty(), ());

  // The piece at 240 was lost: the box has dropped the one after it and tells where it stays.
  box.Line("NGO,1,240,RESEND");
  TEST_EQUAL(box.TakePieces(), std::vector<size_t>({240, 480}), ());
  box.Line("NGO,1,720,RECV");
  TEST_EQUAL(box.TakePieces(), std::vector<size_t>({720, 960}), ());
  TEST_EQUAL(box.m_written, box.m_image, ());

  box.Line("NGO,1,1000,RECV");
  TEST_EQUAL(box.LastCommand().second, "OTA_END", ());
  TEST_EQUAL(box.Update().GetState(), Esp32Update::State::Verifying, ());
  box.Line("NGO,1,1000,VERIFY");
  box.Line("NGO,1,1000,DONE");
  TEST_EQUAL(box.Update().GetState(), Esp32Update::State::Restarting, ());
  box.Accept();
  TEST_EQUAL(box.Update().GetProgressPercent(), 100, ());

  // The box restarts and comes back with the new firmware.
  box.m_source.OnBleState(BleState::Searching);
  TEST(!box.m_source.GetInfo(), ());
  TEST_EQUAL(box.m_source.GetState(), SourceState::Updating, ());
  box.Connect("0.3.3");
  TEST_EQUAL(box.Update().GetState(), Esp32Update::State::Done, ());
  TEST_EQUAL(box.m_source.GetState(), SourceState::Connecting, ());
  TEST(box.m_source.CanUpdate(), ());
  TEST(box.TakePieces().empty(), ());
}

UNIT_TEST(NoGps_Esp32Update_CancelWhileRestartingDoesNothing)
{
  UpdatedBox box;
  box.SendAllAndRestart();
  TEST_EQUAL(box.Update().GetState(), Esp32Update::State::Restarting, ());
  auto const commands = box.m_delegate.m_esp32BleSent.size();

  // The box is installing the new firmware: it can't be stopped, and the update isn't reported as failed.
  box.m_source.CancelUpdate();
  TEST_EQUAL(box.m_delegate.m_esp32BleSent.size(), commands, ());
  TEST_EQUAL(box.Update().GetState(), Esp32Update::State::Restarting, ());
  TEST(box.Update().GetError().empty(), ());

  box.Connect("0.3.3");
  TEST_EQUAL(box.Update().GetState(), Esp32Update::State::Done, ());
}

UNIT_TEST(NoGps_Esp32Update_CancelWhileVerifyingDoesNothing)
{
  UpdatedBox box;
  box.StartUpdate();
  box.Accept(",240,4096");
  box.Line("NGO,1,1000,RECV");
  TEST_EQUAL(box.Update().GetState(), Esp32Update::State::Verifying, ());
  auto const commands = box.m_delegate.m_esp32BleSent.size();

  // The box ignores OTA_ABORT after OTA_END and restarts with the new firmware.
  box.m_source.CancelUpdate();
  TEST_EQUAL(box.m_delegate.m_esp32BleSent.size(), commands, ());
  TEST_EQUAL(box.Update().GetState(), Esp32Update::State::Verifying, ());
}

UNIT_TEST(NoGps_Esp32Update_AbortsWhenBoxDoesNotAnswerBegin)
{
  UpdatedBox box;
  box.StartUpdate();
  box.m_clock.Advance(Esp32Update::kReplyTimeoutMs + Esp32Update::kCheckIntervalMs);
  TEST_EQUAL(box.Update().GetError(), "NO_REPLY", ());
  TEST_EQUAL(box.LastCommand().second, "OTA_ABORT", ());
}

UNIT_TEST(NoGps_Esp32Update_LateNewFirmwareAfterTimeoutIsDone)
{
  {
    // The box took longer than the application waited for it to restart.
    UpdatedBox box;
    box.SendAllAndRestart();
    box.m_clock.Advance(Esp32Update::kRestartTimeoutMs + Esp32Update::kCheckIntervalMs);
    TEST_EQUAL(box.Update().GetError(), "NO_RESTART", ());
    box.Connect("0.3.3");
    TEST_EQUAL(box.Update().GetState(), Esp32Update::State::Done, ());
    TEST(box.Update().GetError().empty(), ());
  }
  {
    // The verification took longer than the application waited for the reply.
    UpdatedBox box;
    box.StartUpdate();
    box.Accept(",240,4096");
    box.Line("NGO,1,1000,RECV");
    box.m_clock.Advance(Esp32Update::kVerifyTimeoutMs + Esp32Update::kCheckIntervalMs);
    TEST_EQUAL(box.Update().GetState(), Esp32Update::State::Failed, ());
    box.m_source.OnBleState(BleState::Searching);
    box.Connect("0.3.3");
    TEST_EQUAL(box.Update().GetState(), Esp32Update::State::Done, ());
  }
  {
    // The previous firmware stays a failure.
    UpdatedBox box;
    box.SendAllAndRestart();
    box.m_clock.Advance(Esp32Update::kRestartTimeoutMs + Esp32Update::kCheckIntervalMs);
    box.Connect("0.3.2");
    TEST_EQUAL(box.Update().GetState(), Esp32Update::State::Failed, ());
    TEST_EQUAL(box.Update().GetError(), "NO_RESTART", ());

    // A timeout before OTA_END is not turned into success: the box answered nothing to OTA_BEGIN and has the new
    // version only because another phone or a cable gave it the firmware.
    UpdatedBox early;
    early.StartUpdate();
    early.m_clock.Advance(Esp32Update::kReplyTimeoutMs + Esp32Update::kCheckIntervalMs);
    TEST_EQUAL(early.Update().GetError(), "NO_REPLY", ());
    early.m_source.OnBleState(BleState::Searching);
    early.Connect("0.3.3");
    TEST_EQUAL(early.Update().GetState(), Esp32Update::State::Failed, ());
    TEST_EQUAL(early.Update().GetError(), "NO_REPLY", ());

    // A refusal of the box is not turned into success either.
    UpdatedBox refused;
    refused.StartUpdate();
    refused.Refuse("MOVING");
    refused.m_source.OnBleState(BleState::Searching);
    refused.Connect("0.3.3");
    TEST_EQUAL(refused.Update().GetError(), "MOVING", ());

    // An error of the box after OTA_END stays a failure even when the same version is reported later.
    UpdatedBox rejected;
    rejected.StartUpdate();
    rejected.Accept(",240,4096");
    rejected.Line("NGO,1," + std::to_string(rejected.m_image.size()) + ",RECV");
    TEST_EQUAL(rejected.LastCommand().second, "OTA_END", ());
    rejected.Line("NGO,1," + std::to_string(rejected.m_image.size()) + ",ERR_SIGNATURE");
    TEST_EQUAL(rejected.Update().GetState(), Esp32Update::State::Failed, ());
    rejected.m_source.OnBleState(BleState::Searching);
    rejected.Connect("0.3.3");
    TEST_EQUAL(rejected.Update().GetState(), Esp32Update::State::Failed, ());
  }
}

UNIT_TEST(NoGps_Esp32Update_IgnoresSuffixOfVersion)
{
  {
    // The build of the box names itself "0.3.3-dirty", the firmware of the application 0.3.3: it is the new one.
    UpdatedBox box;
    box.SendAllAndRestart();
    box.Connect("0.3.3-dirty");
    TEST_EQUAL(box.Update().GetState(), Esp32Update::State::Done, ());
  }
  {
    // The box runs another build of the version the application brings: the same text back means it kept it.
    UpdatedBox box;
    box.m_source.OnBleState(BleState::Searching);
    box.Connect("0.3.3-rc1");
    box.SendAllAndRestart();
    box.Connect("0.3.3-rc1");
    TEST_EQUAL(box.Update().GetState(), Esp32Update::State::Failed, ());
    TEST_EQUAL(box.Update().GetError(), "ROLLBACK", ());
  }
  {
    // A debug build sends the same firmware again: the box tells the same version when it has taken it.
    UpdatedBox box;
    box.m_source.OnBleState(BleState::Searching);
    box.Connect("0.3.3");
    box.SendAllAndRestart();
    box.Connect("0.3.3");
    TEST_EQUAL(box.Update().GetState(), Esp32Update::State::Done, ());
  }
}

UNIT_TEST(NoGps_Esp32Update_TellsSizeAndHashOfFirmware)
{
  UpdatedBox box;
  box.m_image = "abc";
  box.StartUpdate();
  TEST_EQUAL(box.LastCommand().second,
             "OTA_BEGIN,3,ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad,0.3.3", ());
  box.Accept(",240,4096");
  TEST_EQUAL(box.m_delegate.m_firmwarePieces, std::vector<std::string>({std::string("\0\0\0\0abc", 7)}), ());

  // A firmware that can't be read is not sent.
  UpdatedBox noFile;
  noFile.m_image.clear();
  noFile.StartUpdate();
  TEST_EQUAL(noFile.Update().GetState(), Esp32Update::State::Failed, ());
  TEST_EQUAL(noFile.Update().GetError(), "NO_FILE", ());
  TEST(noFile.m_delegate.m_firmwarePieces.empty(), ());
}

UNIT_TEST(NoGps_Esp32Update_FailsAndStartsAgain)
{
  UpdatedBox box;
  auto const testFailed = [&box](std::string const & error)
  {
    TEST_EQUAL(box.Update().GetState(), Esp32Update::State::Failed, ());
    TEST_EQUAL(box.Update().GetError(), error, ());
    TEST(box.m_source.GetState() != SourceState::Updating, ());
  };

  // The car drives: the box doesn't take a firmware.
  box.StartUpdate();
  box.Refuse("MOVING");
  testFailed("MOVING");
  TEST(box.m_source.CanUpdate(), ());

  // The box finds the firmware made for another chip by its first piece.
  box.StartUpdate();
  box.Accept(",240,4096");
  TEST_EQUAL(box.TakePieces().size(), 5, ());
  box.Line("NGO,1,0,ERR_CHIP");
  testFailed("CHIP");

  // The firmware has come damaged.
  box.StartUpdate();
  box.Accept(",240,4096");
  box.Line("NGO,1,1000,RECV");
  box.Refuse("HASH");
  testFailed("HASH");

  // The connection is lost on the way: the update is not continued.
  box.StartUpdate();
  box.Accept(",240,4096");
  box.m_source.OnBleState(BleState::Searching);
  testFailed("LINK");
  TEST(!box.m_source.CanUpdate(), ());
  box.Connect("0.3.2");

  // The user stops it.
  box.StartUpdate();
  box.Accept(",240,4096");
  box.m_source.CancelUpdate();
  TEST_EQUAL(box.LastCommand().second, "OTA_ABORT", ());
  testFailed("CANCELED");

  // The new firmware didn't start: the box has come back with the previous one.
  box.SendAllAndRestart();
  TEST_EQUAL(box.Update().GetState(), Esp32Update::State::Restarting, ());
  box.Connect("0.3.2");
  testFailed("ROLLBACK");

  // The reply to the end is lost with the connection of the restarting box.
  box.StartUpdate();
  box.Accept(",240,4096");
  box.Line("NGO,1,1000,RECV");
  box.m_source.OnBleState(BleState::Searching);
  TEST_EQUAL(box.Update().GetState(), Esp32Update::State::Restarting, ());
  box.Connect("0.3.3");
  TEST_EQUAL(box.Update().GetState(), Esp32Update::State::Done, ());
}

UNIT_TEST(NoGps_Esp32Update_SendsAgainAndGivesUp)
{
  {
    // The pieces are lost without a word of the box: they are sent again, then the update is given up.
    UpdatedBox box;
    box.StartUpdate();
    box.Accept(",240,480");
    TEST_EQUAL(box.TakePieces(), std::vector<size_t>({0, 240}), ());
    box.m_clock.Advance(Esp32Update::kResendMs + Esp32Update::kCheckIntervalMs);
    TEST_EQUAL(box.TakePieces(), std::vector<size_t>({0, 240}), ());
    box.m_clock.Advance(Esp32Update::kStallMs);
    TEST_EQUAL(box.Update().GetState(), Esp32Update::State::Failed, ());
    TEST_EQUAL(box.Update().GetError(), "TIMEOUT", ());
    TEST_EQUAL(box.LastCommand().second, "OTA_ABORT", ());
  }
  {
    // The box doesn't answer.
    UpdatedBox box;
    box.StartUpdate();
    box.m_clock.Advance(Esp32Update::kReplyTimeoutMs + Esp32Update::kCheckIntervalMs);
    TEST_EQUAL(box.Update().GetError(), "NO_REPLY", ());
  }
  {
    // The box doesn't come back after it has taken the firmware.
    UpdatedBox box;
    box.SendAllAndRestart();
    box.m_clock.Advance(Esp32Update::kRestartTimeoutMs + Esp32Update::kCheckIntervalMs);
    TEST_EQUAL(box.Update().GetError(), "NO_RESTART", ());
  }
}

UNIT_TEST(NoGps_Esp32Source_AsksBoxAboutItself)
{
  TestClock clock;
  TestDelegate delegate;
  MotionRecorder listener;
  Esp32Source source(delegate, clock, clock, listener);
  source.Start();
  source.OnBleState(BleState::Connected);
  auto const infoRequests = [&delegate]
  {
    return std::count_if(delegate.m_esp32BleSent.begin(), delegate.m_esp32BleSent.end(),
                         [](std::string const & line) { return line.find(",INFO*") != std::string::npos; });
  };
  // The box has been talking to the application before it was restarted: it doesn't tell about itself again.
  int64_t seq = 0;
  auto const hear = [&](int64_t ms)
  {
    for (int64_t t = 0; t < ms; t += 20)
    {
      clock.Advance(20);
      ++seq;
      source.OnBleBytes(BoxDataLine(seq, 5000 + seq * 20, 0, 0, kCalibratedFlags));
    }
  };
  hear(Esp32Source::kHelloIntervalMs * Esp32Source::kInfoRequestHellos);
  TEST_EQUAL(infoRequests(), 1, ());
  TEST(!source.CanUpdate(), ());
  source.OnBleBytes(BoxLine("NGI,1,0.6.0,2026-10-10T07:33,esp32s3,s3zero,C47D,4096,2031616,ota_0,VALID,WIFI BLE OTA"));
  TEST(source.CanUpdate(), ());
  hear(Esp32Source::kHelloIntervalMs * Esp32Source::kInfoRequestHellos * 2);
  TEST_EQUAL(infoRequests(), 1, ());

  // An old firmware doesn't know the question: it is not asked forever.
  source.OnBleState(BleState::Searching);
  source.OnBleState(BleState::Connected);
  hear(Esp32Source::kHelloIntervalMs * Esp32Source::kInfoRequestHellos * (Esp32Source::kMaxInfoRequests + 3));
  TEST_EQUAL(infoRequests(), 1 + Esp32Source::kMaxInfoRequests, ());
}

UNIT_TEST(NoGps_Esp32Source_TellsItsName)
{
  TestClock clock;
  TestDelegate delegate;
  MotionRecorder listener;
  Esp32Source source(delegate, clock, clock, listener);
  source.Start();
  source.OnBleState(BleState::Connected);
  TEST_EQUAL(source.GetDeviceName(), "NonGPS-OBD", ());
  source.OnBleBytes(BoxLine("NGS,1,0.2.0,ICM20602,500,OK,,12,331,0,OK,0x12,NONE,38400,-386,12"));
  TEST_EQUAL(source.GetDeviceName(), "NonGPS-OBD · ICM20602", ());
}

UNIT_TEST(NoGps_Esp32Source_BoxValuesWhileConnected)
{
  using V = esp32::BoxValue;
  size_t constexpr kAll = static_cast<size_t>(V::LastEvent) + 1;
  auto const value = [](esp32::BoxValues const & values, V id) { return values[static_cast<size_t>(id)]; };
  TestClock clock;
  TestDelegate delegate;
  MotionRecorder listener;
  Esp32Source source(delegate, clock, clock, listener);
  source.Start();
  TEST(source.GetBoxValues().empty(), ());
  source.OnBleState(BleState::Pairing);
  TEST(source.GetBoxValues().empty(), ());

  // Every value in the order of the page, empty until the box sends it.
  source.OnBleState(BleState::Connected);
  auto values = source.GetBoxValues();
  TEST_EQUAL(values.size(), kAll, ());
  for (size_t i = 0; i < kAll; ++i)
    TEST_EQUAL(values[i], esp32::BoxValues::value_type(static_cast<V>(i), ""), ());

  source.OnBleBytes(BoxLine("NGS,1,0.3.5,ICM20602,500,OK,,12,331,0,OK,0x12,NONE,38400,-386,9,RUN,812,17200,12400,"));
  values = source.GetBoxValues();
  TEST_EQUAL(values.size(), kAll, ());
  TEST_EQUAL(value(values, V::Engine), esp32::BoxValues::value_type(V::Engine, "RUN"), ());
  // The voltage mismatch told by the box.
  TEST_EQUAL(value(values, V::VoltageMismatch), esp32::BoxValues::value_type(V::VoltageMismatch, "1"), ());
  TEST_EQUAL(value(values, V::LastEvent), esp32::BoxValues::value_type(V::LastEvent, "9"), ());
  TEST_EQUAL(value(values, V::Id), esp32::BoxValues::value_type(V::Id, ""), ());

  source.OnBleBytes(BoxLine("NGI,1,0.6.0,2026-10-10T10:35,esp32s3,s3zero,C47D,4096,2031616,ota_0,VALID,BLE OTA,7,R1"));
  values = source.GetBoxValues();
  TEST_EQUAL(values.size(), kAll, ());
  TEST_EQUAL(value(values, V::Id), esp32::BoxValues::value_type(V::Id, "C47D"), ());
  TEST_EQUAL(value(values, V::PowerOns), esp32::BoxValues::value_type(V::PowerOns, "7"), ());
  TEST_EQUAL(value(values, V::Revision), esp32::BoxValues::value_type(V::Revision, "R1"), ());
  TEST_EQUAL(value(values, V::Engine), esp32::BoxValues::value_type(V::Engine, "RUN"), ());

  source.OnBleState(BleState::Searching);
  TEST(source.GetBoxValues().empty(), ());

  // A status of an older firmware tells nothing about the car.
  source.OnBleState(BleState::Connected);
  source.OnBleBytes(BoxLine("NGS,1,0.2.0,ICM20602,500,OK,,12,331,0,OK,0x12,NONE,38400,-386,12"));
  values = source.GetBoxValues();
  TEST_EQUAL(values.size(), kAll, ());
  TEST_EQUAL(value(values, V::ImuName), esp32::BoxValues::value_type(V::ImuName, "ICM20602"), ());
  TEST_EQUAL(value(values, V::Engine), esp32::BoxValues::value_type(V::Engine, ""), ());
  TEST_EQUAL(value(values, V::VoltageMismatch), esp32::BoxValues::value_type(V::VoltageMismatch, ""), ());
  source.Stop();
  TEST(source.GetBoxValues().empty(), ());
}

UNIT_TEST(NoGps_PhoneMotion_CalibratesAndTurns)
{
  TestClock clock;
  TestDelegate delegate;
  MotionRecorder listener;
  PhoneMotion phone(delegate, clock, clock, {} /* elm327Address */, listener);
  phone.Start();
  TEST_EQUAL(phone.GetState(), SourceState::Disconnected, ());
  // The phone lies flat screen up.
  phone.OnAccel({0, 0, 9.81});
  Vec3 const bias = {0.001, -0.002, 0.003};

  phone.Calibrate();
  for (int i = 0; i <= GyroCalibrator::kRequiredSamples; ++i)
  {
    clock.Advance(20);
    phone.OnGyro(clock.NowMs() * 1'000'000, bias);
  }
  TEST_EQUAL(phone.GetCalibrationState(), CalibrationState::Done, ());
  TEST(phone.IsCalibrated(), ());

  // Turning right at 10 deg/s is a negative rotation around the screen normal.
  double const yawBefore = listener.m_yawDeg;
  for (int i = 0; i < 50; ++i)
  {
    clock.Advance(20);
    phone.OnGyro(clock.NowMs() * 1'000'000, {bias[0], bias[1], bias[2] - math::DegToRad(10.0)});
  }
  TEST_ALMOST_EQUAL_ABS(listener.m_yawDeg - yawBefore, 10.0, 1e-6, ());

  // A break of the sensor is not a rotation.
  clock.Advance(1000);
  int const motions = listener.m_motions;
  phone.OnGyro(clock.NowMs() * 1'000'000, bias);
  TEST_EQUAL(listener.m_motions, motions, ());
}

UNIT_TEST(NoGps_PhoneMotion_CalibrationFailsWhileDriving)
{
  TestClock clock;
  TestDelegate delegate;
  MotionRecorder listener;
  PhoneMotion phone(delegate, clock, clock, std::string("AA:BB"), listener);
  phone.Start();
  TEST_EQUAL(delegate.m_elm327Connects, std::vector<std::string>{"AA:BB"}, ());
  phone.OnAccel({0, 9.81, 0});

  // The car drives straight: the phone is as still as in a standing car, but the speed tells it moves.
  auto * elm327 = phone.GetElm327();
  TEST(elm327, ());
  InitElm327(clock, delegate, *elm327);
  elm327->OnBytes("41 0D 28\r\r>");
  phone.Calibrate();
  for (int i = 0; i <= GyroCalibrator::kRequiredSamples; ++i)
  {
    clock.Advance(20);
    phone.OnGyro(clock.NowMs() * 1'000'000, {0, 0, 0});
  }
  TEST_EQUAL(phone.GetCalibrationState(), CalibrationState::FailedMoving, ());
  TEST(!phone.IsCalibrated(), ());
}

UNIT_TEST(NoGps_PhoneMotion_Elm327Speed255IsNotMoving)
{
  TestClock clock;
  TestDelegate delegate;
  MotionRecorder listener;
  PhoneMotion phone(delegate, clock, clock, std::string("AA:BB"), listener);
  phone.Start();
  phone.OnAccel({0, 9.81, 0});
  auto * elm327 = phone.GetElm327();
  TEST(elm327, ());
  InitElm327(clock, delegate, *elm327);
  // The ECU that wakes answers 255 while the car stands.
  elm327->OnBytes("41 0D FF\r\r>");
  phone.Calibrate();
  for (int i = 0; i <= GyroCalibrator::kRequiredSamples; ++i)
  {
    clock.Advance(20);
    phone.OnGyro(clock.NowMs() * 1'000'000, {0, 0, 0});
  }
  TEST_EQUAL(phone.GetCalibrationState(), CalibrationState::Done, ());
}

// Keeps the keys of the boxes in a map, each with the mark of a confirmed one, as the engine keeps them with the cars.
class AuthRecorder : public MotionRecorder
{
public:
  std::string GetBoxAuthKey(std::string const & id, bool & confirmed) override
  {
    auto const it = m_keys.find(id);
    if (it == m_keys.end())
      return "";
    confirmed = it->second.second;
    return it->second.first;
  }
  void OnBoxAuthKey(std::string const & id, std::string const & key, bool confirmed) override
  {
    m_keys[id] = {key, confirmed};
  }
  void OnBoxHeard(std::string const & id, std::string const &) override { m_heard.push_back(id); }

  std::map<std::string, std::pair<std::string, bool>> m_keys;
  std::vector<std::string> m_heard;
};

std::string const kAuthKey = "000102030405060708090a0b0c0d0e0f";
std::string const kAuthInfo =
    "NGI,1,0.6.0,2026-11-23T10:00,esp32s3,s3zero,C47D,4096,2031616,ota_0,VALID,BLE OTA CAR PHONES AUTH,5,R1";
std::string const kOldInfo =
    "NGI,1,0.5.1,2026-11-23T10:00,esp32s3,s3zero,C47D,4096,2031616,ota_0,VALID,BLE OTA CAR PHONES AUTH,5,R1";

// The text after "AUTH," or "AUTH_SET," of the last command of the phone that has it, empty if there is none.
std::string LastAuthArgument(TestDelegate const & delegate, std::string const & command, int & id)
{
  for (auto it = delegate.m_esp32BleSent.rbegin(); it != delegate.m_esp32BleSent.rend(); ++it)
  {
    auto const at = it->find("," + command + ",");
    if (at == std::string::npos)
      continue;
    id = std::atoi(it->c_str() + 5);
    auto const start = at + command.size() + 2;
    return it->substr(start, it->find('*', start) - start);
  }
  return {};
}

struct ProvedBox
{
  ProvedBox()
  {
    delegate.m_boxMustProveItself = true;
    source.Start();
    source.OnBleState(BleState::Connected);
  }

  size_t Sent(std::string const & command) const
  {
    return std::count_if(delegate.m_esp32BleSent.begin(), delegate.m_esp32BleSent.end(),
                         [&](std::string const & line) { return line.find("," + command + ",") != std::string::npos; });
  }

  // 50 lines of data, as of a second of the box.
  void SendData()
  {
    for (int i = 0; i < 5; ++i)
    {
      clock.Advance(20);
      source.OnBleBytes(BoxDataLine(++seq, 5000 + seq * 20, 0, 36, kCalibratedFlags));
    }
  }

  TestClock clock;
  TestDelegate delegate;
  AuthRecorder listener;
  Esp32Source source{delegate, clock, clock, listener};
  int64_t seq = 0;
};

UNIT_TEST(NoGps_Esp32Source_NewBoxTakesKeyBeforeItsLinesAreTaken)
{
  ProvedBox box;
  box.SendData();
  TEST(!box.source.IsBoxProven(), ());
  TEST_EQUAL(box.listener.m_speeds.size(), 0, ());

  // The info is kept, not taken: the car of the box is not heard yet.
  box.source.OnBleBytes(BoxLine(kAuthInfo));
  TEST(box.listener.m_heard.empty(), ());
  TEST(!box.source.GetInfo(), ());
  int id = 0;
  auto const key = LastAuthArgument(box.delegate, "AUTH_SET", id);
  TEST_EQUAL(key.size(), 32, (key));
  TEST_EQUAL(box.Sent("AUTH"), 0, ());
  box.SendData();
  TEST_EQUAL(box.listener.m_speeds.size(), 0, ());
  // The key is kept at once, unconfirmed: the box may take it and its reply be lost.
  TEST_EQUAL(box.listener.m_keys["C47D"], std::make_pair(key, false), ());

  // The reply of another command is not the answer.
  box.source.OnBleBytes(BoxLine("NGA," + std::to_string(id + 1) + ",OK"));
  TEST(!box.source.IsBoxProven(), ());
  box.source.OnBleBytes(BoxLine("NGA," + std::to_string(id) + ",OK"));
  TEST(box.source.IsBoxProven(), ());
  TEST_EQUAL(box.listener.m_keys["C47D"], std::make_pair(key, true), ());
  TEST_EQUAL(box.listener.m_heard, std::vector<std::string>{"C47D"}, ());
  TEST(box.source.GetInfo(), ());
  box.SendData();
  TEST_EQUAL(box.listener.m_speeds.size(), 5, ());
}

UNIT_TEST(NoGps_Esp32Source_KnownBoxProvesItselfWithKey)
{
  ProvedBox box;
  box.listener.m_keys["C47D"] = {kAuthKey, true};
  box.source.OnBleBytes(BoxLine(kAuthInfo));
  int id = 0;
  auto const nonce = LastAuthArgument(box.delegate, "AUTH", id);
  TEST_EQUAL(nonce.size(), 16, (nonce));
  TEST_EQUAL(box.Sent("AUTH_SET"), 0, ());
  box.SendData();
  TEST_EQUAL(box.listener.m_speeds.size(), 0, ());

  // The proof of another nonce is not one.
  box.source.OnBleBytes(BoxLine("NGA," + std::to_string(id) + ",OK," + esp32::AuthProof(kAuthKey, "0000000000000000")));
  TEST(box.source.IsBoxRefused(), ());
  box.SendData();
  TEST_EQUAL(box.listener.m_speeds.size(), 0, ());
  TEST(box.listener.m_heard.empty(), ());
  // A refused box is not asked again, even with the right proof, and the user is told once.
  box.source.OnBleBytes(BoxLine("NGA," + std::to_string(id) + ",OK," + esp32::AuthProof(kAuthKey, nonce)));
  TEST(!box.source.IsBoxProven(), ());
  TEST_EQUAL(box.listener.m_boxRefused, 1, ());

  // A new connection starts anew: the nonce is another one, the proof of it is taken.
  box.source.OnBleState(BleState::Searching);
  box.source.OnBleState(BleState::Connected);
  TEST(!box.source.IsBoxRefused(), ());
  box.source.OnBleBytes(BoxLine(kAuthInfo));
  int id2 = 0;
  auto const nonce2 = LastAuthArgument(box.delegate, "AUTH", id2);
  TEST_NOT_EQUAL(id, id2, ());
  std::string proof = esp32::AuthProof(kAuthKey, nonce2);
  for (auto & c : proof)
    c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  box.source.OnBleBytes(BoxLine("NGA," + std::to_string(id2) + ",OK," + proof));
  TEST(box.source.IsBoxProven(), ());
  TEST_EQUAL(box.listener.m_heard, std::vector<std::string>{"C47D"}, ());
  box.SendData();
  TEST_EQUAL(box.listener.m_speeds.size(), 5, ());
}

UNIT_TEST(NoGps_Esp32Source_RefusesBoxThatAnswersWithError)
{
  for (std::string const error : {"ERR,NOKEY", "ERR,UNKNOWN"})
  {
    ProvedBox box;
    box.listener.m_keys["C47D"] = {kAuthKey, true};
    box.source.OnBleBytes(BoxLine(kAuthInfo));
    int id = 0;
    LastAuthArgument(box.delegate, "AUTH", id);
    box.source.OnBleBytes(BoxLine("NGA," + std::to_string(id) + "," + error));
    TEST(box.source.IsBoxRefused(), (error));
    TEST_EQUAL(box.listener.m_boxRefused, 1, (error));
    box.SendData();
    TEST_EQUAL(box.listener.m_speeds.size(), 0, ());
  }

  // The box keeps a key the phone has lost.
  ProvedBox box;
  box.source.OnBleBytes(BoxLine(kAuthInfo));
  int id = 0;
  LastAuthArgument(box.delegate, "AUTH_SET", id);
  box.source.OnBleBytes(BoxLine("NGA," + std::to_string(id) + ",ERR,EXISTS"));
  TEST(box.source.IsBoxRefused(), ());
}

UNIT_TEST(NoGps_Esp32Source_BoxOfOldFirmwareIsTakenForTheUpdateOnly)
{
  // A box below esp32::kMinFirmware has no proof to give: it is taken, and nothing else of it is.
  {
    ProvedBox box;
    box.source.OnBleBytes(BoxLine(kOldInfo));
    TEST(box.source.IsBoxProven(), ());
    TEST(box.source.IsBoxTooOld(), ());
    TEST_EQUAL(box.Sent("AUTH"), 0, ());
    TEST_EQUAL(box.Sent("AUTH_SET"), 0, ());
    TEST_EQUAL(box.listener.m_heard, std::vector<std::string>{"C47D"}, ());
    // It drives no session: its data tell nothing to the core.
    box.SendData();
    TEST_EQUAL(box.listener.m_speeds.size(), 0, ());
    TEST(box.source.CanUpdate(), ());
  }
  // The same for a car whose box has proved itself before: it is the update that brings it back, and the key stays.
  {
    ProvedBox box;
    box.listener.m_keys["C47D"] = {kAuthKey, true};
    box.source.OnBleBytes(BoxLine(kOldInfo));
    TEST(!box.source.IsBoxRefused(), ());
    TEST(box.source.IsBoxTooOld(), ());
    TEST_EQUAL(box.listener.m_heard, std::vector<std::string>{"C47D"}, ());
    box.SendData();
    TEST_EQUAL(box.listener.m_speeds.size(), 0, ());
    TEST_EQUAL(box.listener.m_keys["C47D"], std::make_pair(kAuthKey, true), ());
  }
}

UNIT_TEST(NoGps_Esp32Source_RefusalOfALostKeyOffersPairingAgain)
{
  auto const refuse = [](std::string const & command, std::string const & error, bool confirmed)
  {
    ProvedBox box;
    if (command == "AUTH")
      box.listener.m_keys["C47D"] = {kAuthKey, confirmed};
    box.source.OnBleBytes(BoxLine(kAuthInfo));
    int id = 0;
    LastAuthArgument(box.delegate, command, id);
    box.source.OnBleBytes(BoxLine("NGA," + std::to_string(id) + ",ERR," + error));
    TEST(box.source.IsBoxRefused(), ());
    // No key is changed: a fake box could answer the same.
    if (command == "AUTH")
      TEST_EQUAL(box.listener.m_keys["C47D"], std::make_pair(std::string(kAuthKey), confirmed), ());
    return box.source.CanPairAgain();
  };
  // The box has lost the key it confirmed, or keeps a key the phone has lost.
  TEST(refuse("AUTH", "NOKEY", true /* confirmed */), ());
  TEST(refuse("AUTH_SET", "EXISTS", false), ());
  // Others are not mended by a new pairing.
  TEST(!refuse("AUTH", "UNKNOWN", true), ());
  TEST(!refuse("AUTH_SET", "NVS", false), ());

  // A wrong proof is a box that is not the one of the car.
  ProvedBox box;
  box.listener.m_keys["C47D"] = {kAuthKey, true};
  box.source.OnBleBytes(BoxLine(kAuthInfo));
  int id = 0;
  auto const nonce = LastAuthArgument(box.delegate, "AUTH", id);
  box.source.OnBleBytes(
      BoxLine("NGA," + std::to_string(id) + ",OK," + esp32::AuthProof("ffeeddccbbaa99887766554433221100", nonce)));
  TEST(box.source.IsBoxRefused(), ());
  TEST(!box.source.CanPairAgain(), ());
  // A link made again forgets the refusal.
  box.source.OnBleState(BleState::Searching);
  box.source.OnBleState(BleState::Connected);
  TEST(!box.source.IsBoxRefused() && !box.source.CanPairAgain(), ());
}

UNIT_TEST(NoGps_Esp32Source_RefusalIsToldAgainAfterAWhile)
{
  ProvedBox box;
  box.listener.m_keys["C47D"] = {kAuthKey, true};
  box.source.OnBleBytes(BoxLine(kAuthInfo));
  int id = 0;
  LastAuthArgument(box.delegate, "AUTH", id);
  box.source.OnBleBytes(BoxLine("NGA," + std::to_string(id) + ",ERR,NOKEY"));
  TEST(box.source.IsBoxRefused(), ());
  TEST_EQUAL(box.listener.m_boxRefused, 1, ());
  // A link that drops and comes back is refused again without a new notice.
  box.source.OnBleState(BleState::Searching);
  box.source.OnBleState(BleState::Connected);
  box.source.OnBleBytes(BoxLine(kAuthInfo));
  LastAuthArgument(box.delegate, "AUTH", id);
  box.source.OnBleBytes(BoxLine("NGA," + std::to_string(id) + ",ERR,NOKEY"));
  TEST(box.source.IsBoxRefused(), ());
  TEST_EQUAL(box.listener.m_boxRefused, 1, ());
  // Still refused after a while: told again, in case no screen showed the first notice.
  box.clock.Advance(Esp32Source::kRefusalRepeatMs);
  box.source.OnBleState(BleState::Searching);
  box.source.OnBleState(BleState::Connected);
  box.source.OnBleBytes(BoxLine(kAuthInfo));
  LastAuthArgument(box.delegate, "AUTH", id);
  box.source.OnBleBytes(BoxLine("NGA," + std::to_string(id) + ",ERR,NOKEY"));
  TEST_EQUAL(box.listener.m_boxRefused, 2, ());
}

UNIT_TEST(NoGps_Esp32Source_RefusalIsToldAgainOnALinkThatStaysUp)
{
  ProvedBox box;
  box.listener.m_keys["C47D"] = {kAuthKey, true};
  box.source.OnBleBytes(BoxLine(kAuthInfo));
  int id = 0;
  LastAuthArgument(box.delegate, "AUTH", id);
  box.source.OnBleBytes(BoxLine("NGA," + std::to_string(id) + ",ERR,NOKEY"));
  TEST_EQUAL(box.listener.m_boxRefused, 1, ());
  box.clock.Advance(Esp32Source::kRefusalRepeatMs - Esp32Source::kHelloIntervalMs);
  TEST_EQUAL(box.listener.m_boxRefused, 1, ());
  box.clock.Advance(2 * Esp32Source::kHelloIntervalMs);
  TEST(box.source.IsBoxRefused(), ());
  TEST_EQUAL(box.listener.m_boxRefused, 2, ());
}

UNIT_TEST(NoGps_Esp32Source_AuthIsSentAgainThenRefused)
{
  ProvedBox box;
  box.listener.m_keys["C47D"] = {kAuthKey, true};
  box.source.OnBleBytes(BoxLine(kAuthInfo));
  TEST_EQUAL(box.Sent("AUTH"), 1, ());
  for (int i = 1; i < Esp32Source::kMaxAuthSends; ++i)
  {
    box.clock.Advance(Esp32Source::kHelloIntervalMs * 3);
    TEST_EQUAL(box.Sent("AUTH"), i + 1, ());
    TEST(!box.source.IsBoxRefused(), ());
  }
  box.clock.Advance(Esp32Source::kHelloIntervalMs * 3);
  TEST(box.source.IsBoxRefused(), ());
  TEST_EQUAL(box.Sent("AUTH"), Esp32Source::kMaxAuthSends, ());
}

UNIT_TEST(NoGps_Esp32Source_BoxCanNotBecomeAnotherBox)
{
  // A device that has been taken for a box of a car without a key can not say later that it is another box.
  {
    ProvedBox box;
    box.source.OnBleBytes(
        BoxLine("NGI,1,0.5.1,2026-11-23T10:00,esp32s3,s3zero,42FD,4096,2031616,ota_0,VALID,BLE OTA CAR PHONES,5,R1"));
    TEST(box.source.IsBoxProven(), ());
    box.source.OnBleBytes(BoxLine(kOldInfo));
    TEST(box.source.IsBoxRefused(), ());
    TEST_EQUAL(box.listener.m_heard, std::vector<std::string>{"42FD"}, ());
    box.SendData();
    TEST_EQUAL(box.listener.m_speeds.size(), 0, ());
  }
  // The same with the proof: the info that comes while it waits is not another box's.
  {
    ProvedBox box;
    box.listener.m_keys["C47D"] = {kAuthKey, true};
    box.source.OnBleBytes(BoxLine(
        "NGI,1,0.6.0,2026-11-23T10:00,esp32s3,s3zero,42FD,4096,2031616,ota_0,VALID,BLE OTA CAR PHONES AUTH,5,R1"));
    int id = 0;
    auto const key = LastAuthArgument(box.delegate, "AUTH_SET", id);
    TEST_EQUAL(key.size(), 32, (key));
    box.source.OnBleBytes(BoxLine(kAuthInfo));
    TEST(box.source.IsBoxRefused(), ());
    // The answer of the device proves the box it has given its id for, and that one is not taken either.
    box.source.OnBleBytes(BoxLine("NGA," + std::to_string(id) + ",OK"));
    TEST(!box.source.IsBoxProven(), ());
    TEST(box.listener.m_heard.empty(), ());
  }
}

UNIT_TEST(NoGps_Esp32Source_BoxTakesTheSameKeyAgainWhenItHasNone)
{
  ProvedBox box;
  box.source.OnBleBytes(BoxLine(kAuthInfo));
  int id = 0;
  auto const key = LastAuthArgument(box.delegate, "AUTH_SET", id);
  // The reply is lost with the link: the key stays unconfirmed, the box may have taken it.
  box.source.OnBleState(BleState::Searching);
  box.source.OnBleState(BleState::Connected);
  TEST_EQUAL(box.listener.m_keys["C47D"], std::make_pair(key, false), ());

  // The next session asks for the proof of that key, not for a new one the box would refuse.
  box.source.OnBleBytes(BoxLine(kAuthInfo));
  int authId = 0;
  auto const nonce = LastAuthArgument(box.delegate, "AUTH", authId);
  TEST_EQUAL(nonce.size(), 16, (nonce));
  TEST_EQUAL(box.Sent("AUTH_SET"), 1, ());
  // The box has not got it after all: it is given the same key, and the car keeps it when the box has taken it.
  box.source.OnBleBytes(BoxLine("NGA," + std::to_string(authId) + ",ERR,NOKEY"));
  TEST(!box.source.IsBoxRefused(), ());
  int setId = 0;
  TEST_EQUAL(LastAuthArgument(box.delegate, "AUTH_SET", setId), key, ());
  TEST_EQUAL(box.Sent("AUTH_SET"), 2, ());
  box.source.OnBleBytes(BoxLine("NGA," + std::to_string(setId) + ",OK"));
  TEST(box.source.IsBoxProven(), ());
  TEST_EQUAL(box.listener.m_keys["C47D"], std::make_pair(key, true), ());

  // A box that says it has no key the car has proved it with is refused.
  box.source.OnBleState(BleState::Searching);
  box.source.OnBleState(BleState::Connected);
  box.source.OnBleBytes(BoxLine(kAuthInfo));
  int lastId = 0;
  LastAuthArgument(box.delegate, "AUTH", lastId);
  box.source.OnBleBytes(BoxLine("NGA," + std::to_string(lastId) + ",ERR,NOKEY"));
  TEST(box.source.IsBoxRefused(), ());
  TEST_EQUAL(box.Sent("AUTH_SET"), 2, ());
}

UNIT_TEST(NoGps_Esp32Source_WrongProofOfUnconfirmedKeyGivesTheKeyAgain)
{
  auto const wrongProof = [](ProvedBox & box, std::string & key)
  {
    box.listener.m_keys["C47D"] = {kAuthKey, false};
    box.source.OnBleBytes(BoxLine(kAuthInfo));
    int id = 0;
    auto const nonce = LastAuthArgument(box.delegate, "AUTH", id);
    box.source.OnBleBytes(
        BoxLine("NGA," + std::to_string(id) + ",OK," + esp32::AuthProof("ffeeddccbbaa99887766554433221100", nonce)));
    key = kAuthKey;
  };
  std::string key;
  // On a pairing link the box replaces its key: the car keeps the key as confirmed.
  {
    ProvedBox box;
    wrongProof(box, key);
    TEST(!box.source.IsBoxRefused(), ());
    int setId = 0;
    TEST_EQUAL(LastAuthArgument(box.delegate, "AUTH_SET", setId), key, ());
    box.source.OnBleBytes(BoxLine("NGA," + std::to_string(setId) + ",OK"));
    TEST(box.source.IsBoxProven(), ());
    TEST_EQUAL(box.listener.m_keys["C47D"], std::make_pair(key, true), ());
  }
  // Elsewhere the box answers ERR,EXISTS: the key is dropped and pairing again is offered.
  {
    ProvedBox box;
    wrongProof(box, key);
    int setId = 0;
    LastAuthArgument(box.delegate, "AUTH_SET", setId);
    box.source.OnBleBytes(BoxLine("NGA," + std::to_string(setId) + ",ERR,EXISTS"));
    TEST(box.source.IsBoxRefused(), ());
    TEST(box.source.CanPairAgain(), ());
  }
  // A confirmed key is never replaced on a wrong proof.
  {
    ProvedBox box;
    box.listener.m_keys["C47D"] = {kAuthKey, true};
    box.source.OnBleBytes(BoxLine(kAuthInfo));
    int id = 0;
    auto const nonce = LastAuthArgument(box.delegate, "AUTH", id);
    box.source.OnBleBytes(
        BoxLine("NGA," + std::to_string(id) + ",OK," + esp32::AuthProof("ffeeddccbbaa99887766554433221100", nonce)));
    TEST(box.source.IsBoxRefused(), ());
    TEST_EQUAL(box.Sent("AUTH_SET"), 0, ());
  }
}

UNIT_TEST(NoGps_Esp32Source_AsksInfoBeforeProof)
{
  ProvedBox box;
  for (int i = 0; i < Esp32Source::kInfoRequestHellos; ++i)
    box.clock.Advance(Esp32Source::kHelloIntervalMs);
  TEST(std::any_of(box.delegate.m_esp32BleSent.begin(), box.delegate.m_esp32BleSent.end(),
                   [](std::string const & line) { return line.find(",INFO*") != std::string::npos; }),
       ());
}

namespace
{
// The box has this phone and a Pixel 8, and this phone changes it: it leads. A data line tells when the box started.
void ListTwoPhones(PhonesBox & box)
{
  TEST_EQUAL(box.LastCommand().second, "BT_LIST", ());
  box.Accept(",BC:D0:74:A9:71:92|SM-G970F|1794685760|1;D0:56:FB:11:00:88|Pixel 8|1794685760|0,1");
  box.Line("NGD,1,5,5080,1500,0,0,36,0,17");
}
}  // namespace

UNIT_TEST(NoGps_Esp32Source_SharesTheRoute)
{
  PhonesBox box;
  ListTwoPhones(box);
  // A phone that can reach the other one asks for its revision first.
  TEST_EQUAL(PeerRouteSent(box), std::vector<std::string>{"RQ,0,0"}, ());

  PeerRouteState route;
  route.m_mode = RouteMode::Navigating;
  route.m_points = {{{50.45, 30.52}, "Київ"}, {{50.0, 36.25}, ""}};
  TEST(box.m_source.SendPeerRoute(route), ());
  // The lines go one gap apart, the first one a gap after the query.
  TEST_EQUAL(PeerRouteSent(box).size(), 1, ());
  for (int i = 0; i < 3; ++i)
    box.m_clock.Advance(kPeerRouteLineGapMs);
  auto const sent = PeerRouteSent(box);
  TEST_EQUAL(sent.size(), 4, ());
  TEST(sent[1].starts_with("RS,1,"), (sent[1]));
  TEST(sent[1].ends_with(",0,N,0,2"), (sent[1]));
  TEST_EQUAL(sent[2], "RP,1,0,504500000,305200000,0JrQuNGX0LI", ());
  TEST_EQUAL(sent[3], "RP,1,1,500000000,362500000,", ());

  // The other phone has a newer state: it is taken, with its name.
  int64_t const unixS = box.m_clock.UnixNowMs() / 1000;
  box.Line("NGX,1,RS,2," + std::to_string(unixS) + ",1,P,0,1");
  TEST(box.m_listener.m_peerRoutes.empty(), ());
  box.Line("NGX,1,RP,2,0,501234567,-301234567,0JrQuNGX0LI");
  TEST_EQUAL(box.m_listener.m_peerRoutes.size(), 1, ());
  auto const & [state, name] = box.m_listener.m_peerRoutes[0];
  TEST_EQUAL(name, "Pixel 8", ());
  TEST(state.m_mode == RouteMode::Planned, ());
  TEST_EQUAL(state.m_router, 1, ());
  TEST_EQUAL(state.m_points.size(), 1, ());
  TEST_EQUAL(state.m_points[0].m_name, "Київ", ());

  // A line that is a place and not a route doesn't reach it.
  box.Line("NGX,1,A,123456,501234567,-301234567,9050,50,T");
  TEST_EQUAL(box.m_listener.m_peerRoutes.size(), 1, ());
}

UNIT_TEST(NoGps_Esp32Source_RouteSwitchAndLink)
{
  PhonesBox box;
  ListTwoPhones(box);
  box.m_listener.m_routeShared = false;
  box.m_source.SyncPeerRoute();
  PeerRouteState route;
  route.m_mode = RouteMode::Planned;
  route.m_points = {{{50.0, 36.25}, ""}};
  size_t const sent = PeerRouteSent(box).size();
  TEST(!box.m_source.SendPeerRoute(route), ());
  int64_t const unixS = box.m_clock.UnixNowMs() / 1000;
  box.Line("NGX,1,RS,9," + std::to_string(unixS) + ",0,P,0,1");
  box.Line("NGX,1,RP,9,0,501234567,-301234567,");
  box.m_clock.Advance(5000);
  TEST(box.m_listener.m_peerRoutes.empty(), ());
  TEST_EQUAL(PeerRouteSent(box).size(), sent, ());

  // On again: the phones compare revisions. The link is lost: nothing is sent into it.
  box.m_listener.m_routeShared = true;
  box.m_source.SyncPeerRoute();
  TEST_GREATER(PeerRouteSent(box).size(), sent, ());
  box.m_source.OnBleState(BleState::Searching);
  size_t const lost = PeerRouteSent(box).size();
  box.m_clock.Advance(10'000);
  TEST_EQUAL(PeerRouteSent(box).size(), lost, ());
}
UNIT_TEST(NoGps_Esp32Source_AssemblyBoxNeedsNoProofAndKeepsNoKey)
{
  ProvedBox box;
  box.listener.m_assembly = true;
  // The link is made after the mode is on: the box is taken as it is.
  box.source.OnBleState(BleState::Searching);
  box.source.OnBleState(BleState::Connected);
  TEST(box.source.IsBoxProven(), ());
  box.source.OnBleBytes(BoxLine(kAuthInfo));
  TEST_EQUAL(box.Sent("AUTH"), 0, ());
  TEST_EQUAL(box.Sent("AUTH_SET"), 0, ());
  TEST(box.listener.m_keys.empty(), ());
  TEST(box.source.GetInfo(), ());
  // The box is heard for the engine to ignore it, no list of phones is asked.
  TEST_EQUAL(box.listener.m_heard, std::vector<std::string>{"C47D"}, ());
  TEST_EQUAL(box.Sent("BT_LIST"), 0, ());
  box.SendData();
  TEST_EQUAL(box.listener.m_speeds.size(), 5, ());

  // The mode off: the next link proves the box again.
  box.listener.m_assembly = false;
  box.source.OnBleState(BleState::Searching);
  box.source.OnBleState(BleState::Connected);
  TEST(!box.source.IsBoxProven(), ());
  box.source.OnBleBytes(BoxLine(kAuthInfo));
  TEST_EQUAL(box.Sent("AUTH_SET"), 1, ());
}

UNIT_TEST(NoGps_Esp32Source_FinishAssemblySendsAssemblyDone)
{
  PhonesBox box;
  // Not at the bench: the box would answer ERR,UNKNOWN, nothing is sent.
  box.m_source.FinishAssembly();
  TEST_EQUAL(CountSent(box, "ASSEMBLY_DONE"), 0, ());

  box.m_listener.m_assembly = true;
  box.m_source.FinishAssembly();
  TEST_EQUAL(CountSent(box, "ASSEMBLY_DONE"), 1, ());
  TEST_EQUAL(box.LastCommand().second, "ASSEMBLY_DONE", ());
  // The line is a command of the protocol, with its id and CRC.
  TEST_EQUAL(box.m_delegate.m_esp32BleSent.back(), esp32::Command(box.LastCommand().first, "ASSEMBLY_DONE"), ());
  // Asked once while the reply is awaited.
  box.m_source.FinishAssembly();
  TEST_EQUAL(CountSent(box, "ASSEMBLY_DONE"), 1, ());
  box.Accept();
  TEST_EQUAL(box.m_listener.m_assemblyDones, (std::vector<std::string>{""}), ());

  // A refusal tells the box's error.
  box.m_source.FinishAssembly();
  TEST_EQUAL(CountSent(box, "ASSEMBLY_DONE"), 2, ());
  box.Refuse("UNKNOWN");
  TEST_EQUAL(box.m_listener.m_assemblyDones, (std::vector<std::string>{"", "UNKNOWN"}), ());

  // No reply is a failure too, and so is a link lost before it.
  box.m_source.FinishAssembly();
  box.m_clock.Advance(Esp32Source::kCarReplyTimeoutMs + Esp32Source::kHelloIntervalMs);
  TEST_EQUAL(box.m_listener.m_assemblyDones.back(), "NOREPLY", ());
  box.m_source.FinishAssembly();
  size_t const done = box.m_listener.m_assemblyDones.size();
  box.m_source.OnBleState(BleState::Searching);
  TEST_EQUAL(box.m_listener.m_assemblyDones.size(), done + 1, ());
  TEST_EQUAL(box.m_listener.m_assemblyDones.back(), "NOREPLY", ());
}
}  // namespace nogps_sources_tests
