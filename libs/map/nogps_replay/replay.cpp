#include "map/nogps_replay/replay.hpp"

#include "map/extrapolation/extrapolator.hpp"
#include "map/nogps/clock.hpp"
#include "map/nogps/delegate.hpp"
#include "map/nogps/engine.hpp"
#include "map/nogps/esp32_protocol.hpp"
#include "map/nogps/geo.hpp"
#include "map/nogps/map_api.hpp"
#include "map/nogps/scheduler.hpp"
#include "map/nogps/service.hpp"
#include "map/nogps/storage.hpp"
#include "map/routing_manager.hpp"

#include "routing/checkpoints.hpp"
#include "routing/router_delegate.hpp"
#include "routing/routing_session.hpp"

#include "platform/location.hpp"
#include "platform/platform.hpp"

#include "geometry/mercator.hpp"

#include "base/logging.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace nogps
{
namespace
{

class ReplayClock
  : public Clock
  , public Scheduler
{
public:
  int64_t NowMs() const override { return m_nowMs; }
  int64_t UnixNowMs() const override { return m_nowMs + 1'700'000'000'000; }

  // Far from zero, as the time since the boot of a phone.
  static int64_t constexpr kStartMs = 86'400'000LL * 1000;

  void Post(int64_t delayMs, Task && task) override
  {
    m_tasks.push_back({m_nowMs + delayMs, m_nextId++, std::move(task)});
  }

  // Moves the time on, running the tasks that come due on the way in their order.
  void AdvanceTo(int64_t target)
  {
    while (true)
    {
      auto const next = std::min_element(m_tasks.begin(), m_tasks.end(), [](Pending const & a, Pending const & b)
      { return a.m_dueMs != b.m_dueMs ? a.m_dueMs < b.m_dueMs : a.m_id < b.m_id; });
      if (next == m_tasks.end() || next->m_dueMs > target)
        break;
      m_nowMs = std::max(m_nowMs, next->m_dueMs);
      auto task = std::move(next->m_task);
      m_tasks.erase(next);
      task();
    }
    m_nowMs = std::max(m_nowMs, target);
  }

  // The time between two trips: nothing happens in it, the tasks waiting run once after it.
  void JumpTo(int64_t target) { m_nowMs = std::max(m_nowMs, target); }

private:
  struct Pending
  {
    int64_t m_dueMs;
    uint64_t m_id;
    Task m_task;
  };

  int64_t m_nowMs = kStartMs;
  uint64_t m_nextId = 0;
  std::vector<Pending> m_tasks;
};

// What the navigation has learned about the current car is taken from the settings of the application, nothing is
// written back to them. A trip driven again as the first one knows no speed errors yet: the lag of the speed and the
// accelerometer, learned apart from them, are still taken. The unit of the car speed is not: the GYRO lines the trip
// is driven from carry the speed of the car already converted by it, see InertialNavigator::OnSpeed().
class ReplayStorage : public Storage
{
public:
  explicit ReplayStorage(bool firstTrip) : m_firstTrip(firstTrip)
  {
    SettingsStorage app;
    CarStorage const settings(app);
    for (auto const key : {kSpeedScale, kSpeedTable, kRoughSpeedTable, kSpeedLag, kBoxAccel})
    {
      if (IsSpeedError(key))
        continue;
      if (auto const value = settings.GetString(key))
        m_values[std::string(key)] = *value;
    }
    Set(kInertialEnabled, true);
    Set(kEsp32Source, true);
  }

  std::optional<std::string> GetString(std::string_view key) const override
  {
    auto const it = m_values.find(std::string(key));
    if (it == m_values.end())
      return {};
    return it->second;
  }

  void SetString(std::string_view key, std::string const & value) override { m_values[std::string(key)] = value; }
  void Remove(std::string_view key) override { m_values.erase(std::string(key)); }

  // What a trip driven as the first one does not know.
  bool IsSpeedError(std::string_view key) const
  {
    return m_firstTrip && (key == kSpeedScale || key == kSpeedTable || key == kRoughSpeedTable);
  }

private:
  bool m_firstTrip;
  std::map<std::string, std::string> m_values;
};

class ReplayDelegate : public Delegate
{
public:
  using PositionFn = std::function<void(Fix const &)>;

  explicit ReplayDelegate(PositionFn && onPosition) : m_onPosition(std::move(onPosition)) {}

  void StartMotionSensors(bool) override {}
  void StopMotionSensors() override {}
  void Elm327Connect(std::string const &) override {}
  void Elm327Write(std::string const &) override {}
  void Elm327Close() override {}
  void Esp32BleOpen() override {}
  void Esp32BleSend(std::string const &) override {}
  void Esp32BleSendFirmware(std::string const &) override {}
  void Esp32BleClose() override {}
  // The boxes of the recorded days did not prove themselves.
  bool Esp32BoxMustProveItself() override { return false; }
  void OnPosition(Fix const & fix) override { m_onPosition(fix); }
  void OnEvent(Event event) override { LOG(LINFO, ("EVENT", DebugPrint(event))); }

private:
  PositionFn m_onPosition;
};

// The route of the trip: a routing session of its own with a router as the one of the application, so the route
// of the user is not touched. It is built where the trip log tells the user has asked for it. From then on it
// lives as the route of the application does: it is given the positions the navigation shows, as Framework and
// RoutingManager give them, it is rebuilt when the car leaves it, and its alternative is followed when the car
// turns to one. So it is the route the application would have with the mark driven again, which is not the route
// of the trip where that mark goes another way.
class ReplayRoute
{
public:
  using LogFn = std::function<void(std::string const &)>;

  ReplayRoute(RoutingManager const & routing, ReplayClock & clock, LogFn && log)
    : m_clock(clock)
    , m_log(std::move(log))
    , m_route(m_session, std::bind_front(&ReplayRoute::OnBuilt, this, "rebuilt"),
              [this](size_t idx) { return m_session.SwapActiveAlternative(idx); })
  {
    m_session.Init(nullptr /* pointCheckCallback */);
    m_session.SetRoutingCallbacks(
        std::bind_front(&ReplayRoute::OnBuilt, this, "built"), std::bind_front(&ReplayRoute::OnBuilt, this, "rebuilt"),
        [this](uint64_t, std::set<std::string> const &) { m_log("ROUTE needs more maps"); },
        [this](routing::RouterResultCode code) { m_log("ROUTE is removed: " + DebugPrint(code)); });
    m_session.SetChangeSessionStateCallback(std::bind_front(&ReplayRoute::OnState, this));
    m_session.SetSpeedCamShowCallback([](m2::PointD const &, double) {});
    m_session.SetSpeedCamClearCallback([] {});
    routing.InitSession(m_session, routing::RouterType::Vehicle);
  }

  SessionRoute & Get() { return m_route; }

  // The router works in its own thread and its route comes later: the trip waits for it. The state of the session
  // does not tell it: a car that has left the route for a road beside it is on the old route for the session again
  // at its next position.
  bool IsBuilding() const { return m_isBuilding; }

  // The states of the session are logged by the session while the trip is driven, see Replay::RunChunk().
  void SetDriving(bool driving) { m_driving = driving; }

  // As RoutingManager::BuildRoute() does.
  void Build(std::vector<m2::PointD> && points)
  {
    if (points.size() < 2)
      return;
    if (m_session.IsActive())
      Close();
    m_session.ClearPositionAccumulator();
    m_session.SetUserCurrentPosition(points.front());
    m_session.BuildRoute(routing::Checkpoints(std::move(points)), routing::RouterDelegate::kNoTimeout);
  }

  // As RoutingManager::FollowRoute() and CloseRouting() do.
  void Follow() { m_session.EnableFollowMode(); }

  void Close()
  {
    m_session.Reset();
    m_isBuilding = false;
  }

  // A position the navigation shows. The application gives the route every position 10 times in 2 seconds, moved
  // on from the previous one, see extrapolation::Extrapolator: so many positions off the route rebuild it.
  void OnPosition(Fix const & fix)
  {
    location::GpsInfo info;
    info.m_source = location::EAndroidNative;
    info.m_timestamp = fix.m_unixTimeMs / 1000.0;
    info.m_latitude = fix.m_position.m_lat;
    info.m_longitude = fix.m_position.m_lon;
    if (fix.m_accuracyM > 0)
      info.m_horizontalAccuracy = fix.m_accuracyM;
    if (fix.m_bearingDeg)
      info.m_bearing = *fix.m_bearingDeg;
    if (fix.m_speedMps)
      info.m_speed = *fix.m_speedMps;
    m_beforeLast = m_last;
    m_last = info;
    m_runs = 0;
    // The application gives it to the route after the navigation is done with it.
    m_clock.Post(0, [this, generation = ++m_generation] { Extrapolate(generation); });
  }

private:
  void Extrapolate(uint64_t generation)
  {
    using extrapolation::Extrapolator;
    uint64_t const afterMs = Extrapolator::kExtrapolationPeriodMs * m_runs;
    if (generation != m_generation || afterMs >= Extrapolator::kMaxExtrapolationTimeMs)
      return;
    ++m_runs;
    bool const moved = extrapolation::AreCoordsGoodForExtrapolation(m_beforeLast, m_last);
    Give(moved ? extrapolation::LinearExtrapolation(m_beforeLast, m_last, afterMs) : m_last);
    m_clock.Post(Extrapolator::kExtrapolationPeriodMs, [this, generation] { Extrapolate(generation); });
  }

  // As RoutingManager::GetRouteMatchingInfo() and Framework::OnUserPositionChanged() do.
  void Give(location::GpsInfo info)
  {
    m_route.CheckLocationForRouting(info);
    if (m_session.IsActive())
    {
      location::RouteMatchingInfo matching;
      // A car followed apart is matched on a copy: it is not moved to the route or to a road.
      if (m_route.IsFollowedApart())
      {
        location::GpsInfo unmoved = info;
        m_session.MatchLocationToRoute(unmoved, matching);
      }
      else if (!m_session.MatchLocationToRoute(info, matching))
        m_session.MatchLocationToRoadGraph(info);
    }
    // The map tells back the position it shows: on the route, if the car is on it.
    m2::PointD const shown = mercator::FromLatLon(info.m_latitude, info.m_longitude);
    m_session.PushPositionAccumulator(shown);
    if (m_session.IsActive())
      m_session.SetUserCurrentPosition(shown);
  }

  void OnBuilt(char const * what, routing::RoutesResult const & result, routing::RouterResultCode code)
  {
    m_isBuilding = false;
    std::ostringstream out;
    out << "ROUTE is " << what << ": " << DebugPrint(code);
    // The session has taken the route by now.
    if (auto const * route = m_session.GetRoute(); code == routing::RouterResultCode::NoError && route != nullptr)
    {
      out << ", " << std::lround(route->GetTotalDistanceMeters()) << " m, " << route->GetPoly().GetPoints().size()
          << " points, routes = " << result.m_routes.size();
    }
    m_log(out.str());
  }

  void OnState(routing::SessionState from, routing::SessionState to)
  {
    if (to == routing::SessionState::RouteBuilding || to == routing::SessionState::RouteRebuilding)
      m_isBuilding = true;
    // A failed rebuild keeps the route without OnBuilt().
    else if (from == routing::SessionState::RouteRebuilding &&
             (to == routing::SessionState::RouteNotStarted || to == routing::SessionState::NoValidRoute))
      m_isBuilding = false;
    if (!m_driving)
      m_log("Routing session state: " + DebugPrint(from) + " -> " + DebugPrint(to));
  }

  ReplayClock & m_clock;
  LogFn m_log;
  routing::RoutingSession m_session;
  SessionRoute m_route;
  bool m_driving = false;
  bool m_isBuilding = false;
  location::GpsInfo m_beforeLast;
  location::GpsInfo m_last;
  uint64_t m_runs = 0;
  uint64_t m_generation = 0;
};

Replay::Impl * g_logTo = nullptr;
base::LogMessageFn g_previousLog = nullptr;
std::thread::id g_replayThread;

void ReplayLogMessage(base::LogLevel level, base::SrcPoint const & src, std::string const & message);

// The first record of the input, "D <MM-DD> [fresh]": "fresh" tells to drive the trip as the first one.
bool IsFresh(std::string const & inputPath)
{
  std::ifstream in(inputPath);
  std::string line;
  std::getline(in, line);
  std::istringstream head(line);
  std::string kind, date, flag;
  head >> kind >> date >> flag;
  return kind == "D" && flag == "fresh";
}
}  // namespace

class Replay::Impl
{
public:
  Impl(RoutingManager & routing, DataSource const & dataSource, std::string const & inputPath,
       std::string const & outputPath)
    : m_input(inputPath)
    , m_output(outputPath, std::ios::trunc)
    , m_donePath(outputPath + ".done")
    , m_storage(IsFresh(inputPath))
    , m_route(routing, m_clock, [this](std::string const & text) { Write(text); })
    , m_delegate([this](Fix const & fix) { m_route.OnPosition(fix); })
    , m_map(m_route.Get(), dataSource, m_clock, [](double) {})
  {
    std::remove(m_donePath.c_str());
    NewEngine();
  }

  // Drives on for a part of a second of the phone. \returns false when the trip is over.
  bool RunChunk()
  {
    // The time of the trip stands while the router builds a route: on the trip it took a part of a second.
    if (m_route.IsBuilding())
    {
      auto const now = std::chrono::steady_clock::now();
      if (!m_waitsSince)
        m_waitsSince = now;
      if (now - *m_waitsSince < std::chrono::seconds(60))
      {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        return true;
      }
      Write("ROUTE is not built in a minute, it is closed");
      m_route.Close();
    }
    m_waitsSince.reset();

    g_logTo = this;
    g_replayThread = std::this_thread::get_id();
    g_previousLog = base::SetLogMessageFn(&ReplayLogMessage);
    m_route.SetDriving(true);
    auto const started = std::chrono::steady_clock::now();
    bool more = true;
    std::string line;
    while (std::chrono::steady_clock::now() - started < std::chrono::milliseconds(120) && !m_route.IsBuilding())
    {
      if (!std::getline(m_input, line))
      {
        more = false;
        break;
      }
      OnRecord(line);
    }
    if (!more)
    {
      m_engine->Stop();
      m_output.flush();
    }
    m_route.SetDriving(false);
    base::SetLogMessageFn(g_previousLog);
    g_logTo = nullptr;
    if (!more)
    {
      std::ofstream(m_donePath) << m_records << " records\n";
      LOG(LINFO, ("The trip is driven again:", m_records, "records, written to", m_donePath));
    }
    return more;
  }

  void Write(std::string const & text)
  {
    int64_t const ms = m_clock.NowMs() % 86'400'000;
    char stamp[48];
    std::snprintf(stamp, sizeof(stamp), "%s %02d:%02d:%02d.%03d (replay) I/OMcore: ", m_date.c_str(),
                  static_cast<int>(ms / 3'600'000), static_cast<int>(ms / 60'000 % 60),
                  static_cast<int>(ms / 1000 % 60), static_cast<int>(ms % 1000));
    m_output << stamp << text << '\n';
  }

private:
  void OnRecord(std::string const & line)
  {
    std::istringstream in(line);
    char kind = 0;
    int64_t ms = 0;
    in >> kind;
    if (kind == 'D')
    {
      in >> m_date;
      return;
    }
    if (!(in >> ms))
      return;
    ++m_records;
    ms += ReplayClock::kStartMs;
    // The time of a part of the box is its end, the time goes on through it.
    int64_t durationMs = 0;
    if (kind == 'B' && !(in >> durationMs))
      return;
    if (kind == 'J' || !m_timeSet)
      m_clock.JumpTo(ms - durationMs);
    else
      m_clock.AdvanceTo(ms - durationMs);
    m_timeSet = true;
    Engine & engine = *m_engine;
    switch (kind)
    {
    case 'B': OnBox(in, ms, durationMs); break;
    case 'S':
    {
      int state = 0;
      in >> state;
      if (state == 2)
      {
        // The application started anew has no route until the user asks for one.
        m_route.Close();
        NewEngine();
      }
      else if (state == 1)
      {
        m_started = true;
        engine.Start();
      }
      else
        engine.Stop();
      break;
    }
    case 'C':
    {
      double lat = 0;
      double lon = 0;
      std::string bearing;
      int manual = 0;
      int64_t ageMs = 0;
      double wayM = 0;
      double accuracyM = 0;
      // Of the car the engine has heard, as the engine reads it.
      CarStorage cars(m_storage);
      if ((in >> lat >> lon >> bearing >> manual >> ageMs) && !cars.GetString(Storage::kCarPosition))
      {
        // The way since the known place and its accuracy follow in a car saved by the core of today.
        bool const withWay = static_cast<bool>(in >> wayM >> accuracyM);
        char buf[128];
        auto const unixMs = static_cast<long long>(m_clock.UnixNowMs() - ageMs);
        if (withWay)
          std::snprintf(buf, sizeof(buf), "%.7f,%.7f,%s,%d,%.0f,%.0f,%lld", lat, lon, bearing.c_str(), manual, wayM,
                        accuracyM, unixMs);
        else
          std::snprintf(buf, sizeof(buf), "%.7f,%.7f,%s,%d,%lld", lat, lon, bearing.c_str(), manual, unixMs);
        cars.SetString(Storage::kCarPosition, buf);
      }
      break;
    }
    case 'L':
    {
      std::string name;
      int bondLost = 0;
      in >> name;
      // The flag of a pairing thought lost is the last field: the records of the trips driven before it have none.
      if (!(in >> bondLost))
        bondLost = 0;
      for (auto const state :
           {BleState::Off, BleState::NoPermission, BleState::Disabled, BleState::Searching, BleState::PairingClosed,
            BleState::Connecting, BleState::Pairing, BleState::Connected, BleState::PairingFailed, BleState::BondLost})
      {
        if (DebugPrint(state) == name)
          engine.OnEsp32BleState(state, bondLost != 0);
      }
      break;
    }
    case 'K': OnCalibration(in); break;
    case 'I':
    {
      // The box the trip was driven with: what the navigation has learned about another box is not taken.
      std::string id;
      if (in >> id)
        OnBoxInfo(id);
      break;
    }
    case 'G':
    {
      Fix fix;
      std::string speed;
      std::string bearing;
      if (!(in >> fix.m_position.m_lat >> fix.m_position.m_lon >> fix.m_accuracyM >> speed >> bearing))
        break;
      if (speed != "-")
        fix.m_speedMps = std::stod(speed);
      if (bearing != "-")
        fix.m_bearingDeg = std::stod(bearing);
      if (std::string accuracy; (in >> accuracy) && accuracy != "-")
        fix.m_bearingAccuracyDeg = std::stod(accuracy);
      fix.m_timeMs = m_clock.NowMs();
      fix.m_unixTimeMs = m_clock.UnixNowMs();
      engine.OnFix(fix);
      break;
    }
    case 'X':
    {
      int disabled = 0;
      if (in >> disabled)
        engine.SetGpsDisabled(disabled != 0);
      break;
    }
    case 'A':
    {
      int enabled = 0;
      if (in >> enabled)
        engine.SetManualMode(enabled != 0);
      break;
    }
    case 'T':
    {
      // The buttons and the taps of the manual mode do nothing without it, as in the application.
      double lat = 0;
      double lon = 0;
      if ((in >> lat >> lon) && engine.IsManualMode())
        engine.PlaceMarkByTap({lat, lon});
      break;
    }
    case 'H':
    {
      double bearing = 0;
      auto const heading = GetHeading();
      if ((in >> bearing) && engine.IsManualMode() && heading && std::fabs(AngleDiff(*heading, bearing)) > 90)
        engine.ReverseDirection();
      break;
    }
    case 'R':
      if (engine.IsManualMode())
        engine.ReverseDirection();
      break;
    case 'W':
      if (engine.IsManualMode())
        engine.SwitchMark();
      break;
    case 'M':
    {
      double meters = 0;
      if ((in >> meters) && engine.IsManualMode())
        engine.ShiftPosition(meters);
      break;
    }
    case 'N':
    {
      std::vector<m2::PointD> points;
      double lat = 0;
      double lon = 0;
      while (in >> lat >> lon)
        points.push_back(mercator::FromLatLon(lat, lon));
      LOG(LINFO, ("ROUTE is asked for through", points.size(), "points"));
      m_route.Build(std::move(points));
      break;
    }
    case 'F':
    {
      int follow = 0;
      if (!(in >> follow))
        break;
      if (follow != 0)
        m_route.Follow();
      else
        m_route.Close();
      break;
    }
    default: break;
    }
  }

  // Where the car looks, as the trip log tells it.
  std::optional<double> GetHeading() const
  {
    std::string const line = m_engine->GetTripLine();
    auto const pos = line.find(" hdg=");
    if (pos == std::string::npos || pos + 5 >= line.size() || line[pos + 5] < '0' || line[pos + 5] > '9')
      return {};
    return std::atof(line.c_str() + pos + 5);
  }

  // The application started anew has a new navigation: what it keeps is in the storage.
  void NewEngine()
  {
    m_engine.reset();
    m_started = false;
    m_engine = std::make_unique<Engine>(m_delegate, m_map, m_storage, m_clock, m_clock);
  }

  // The car the trip started with, as its CALIBRATION line of the log: "K <ms> car=C47D scale=1.04 table=…". The box
  // is heard first, so the values are of its car. The line leaves out what the car has not learned: that is not taken
  // from the settings either, which are the state of the day they were pulled. The speed unit is not taken, see
  // ReplayStorage. Comes before the start of the application: the engine reads it then. The one of a car that comes
  // under the running engine (another box heard) leaves the current car as it is: the engine switches to the car
  // itself, on the I record that follows, and takes the values of its slot then.
  void OnCalibration(std::istringstream & in)
  {
    static std::pair<std::string_view, std::string_view> constexpr kKeys[] = {
        {"scale", Storage::kSpeedScale},   {"table", Storage::kSpeedTable}, {"rough", Storage::kRoughSpeedTable},
        {"factor", Storage::kSpeedFactor}, {"lag", Storage::kSpeedLag},     {"accel", Storage::kBoxAccel}};
    CarStorage cars(m_storage);
    std::string token;
    std::map<std::string, std::string> values;
    while (in >> token)
    {
      auto const eq = token.find('=');
      if (eq != std::string::npos)
        values[token.substr(0, eq)] = token.substr(eq + 1);
    }
    std::string const current = cars.GetCurrentCar();
    bool switched = false;
    if (auto const car = values.find("car"); car != values.end() && car->second != "-")
    {
      cars.OnBoxHeard(car->second, "", m_clock.UnixNowMs());
      switched = m_started && !current.empty() && cars.GetCurrentCar() != current;
    }
    for (auto const & [name, key] : kKeys)
      if (m_storage.IsSpeedError(key))
        continue;  // The trip is driven as the first one: it learned no speed errors yet.
      else if (auto const it = values.find(std::string(name)); it != values.end())
        cars.SetString(key, it->second);
      else
        cars.Remove(key);
    if (switched)
      cars.SelectCar(current);
  }

  void OnBoxInfo(std::string const & id)
  {
    // The firmware is the oldest one that drives: an older box is taken for the update only, see Info::IsTooOld().
    std::string const body = "NGI,1," + std::string(esp32::kMinFirmware) + ",0,esp32,box," + id;
    char crc[8];
    std::snprintf(crc, sizeof(crc), "%04X", esp32::Crc16(body));
    m_engine->OnEsp32BleBytes("$" + body + "*" + crc + "\r\n");
  }

  // The box sends its data 50 times a second, the log keeps 5 parts of a second: every part is sent as 10 lines.
  void OnBox(std::istringstream & in, int64_t ms, int64_t durationMs)
  {
    static int constexpr kLines = 10;
    int64_t yawMdeg = 0;
    int speedKmh = 0;
    std::string flags;
    std::string h1;
    if (!(in >> yawMdeg >> speedKmh >> flags >> h1))
      return;
    int h2 = 0;
    int up = 0;
    int jolt = 0;
    bool const hasAccel = h1 != "-" && (in >> h2 >> up);
    // Older inputs have no jolt.
    if (hasAccel && !(in >> jolt))
      jolt = 0;
    int64_t const startMdeg = m_yawMdeg;
    for (int i = 1; i <= kLines; ++i)
    {
      // The time of the box goes on by itself: a record driven in the middle of the part has moved the clock.
      int64_t const boxMs = ms - durationMs + durationMs * i / kLines;
      m_clock.AdvanceTo(boxMs);
      char body[200];
      int const length =
          std::snprintf(body, sizeof(body), "NGD,1,%lld,%lld,%lld,0,0,%d,0,%s", static_cast<long long>(++m_seq),
                        static_cast<long long>(boxMs), static_cast<long long>(startMdeg + yawMdeg * i / kLines),
                        speedKmh, flags.c_str());
      if (hasAccel)
        std::snprintf(body + length, sizeof(body) - length, ",%s,%d,%d,%d", h1.c_str(), h2, up, jolt);
      char crc[8];
      std::snprintf(crc, sizeof(crc), "%04X", esp32::Crc16(body));
      m_engine->OnEsp32BleBytes(std::string("$") + body + "*" + crc + "\r\n");
    }
    m_yawMdeg = startMdeg + yawMdeg;
  }

  std::ifstream m_input;
  std::ofstream m_output;
  std::string const m_donePath;
  std::string m_date = "01-01";
  ReplayClock m_clock;
  ReplayStorage m_storage;
  ReplayRoute m_route;
  ReplayDelegate m_delegate;
  RoutingMapApi m_map;
  std::unique_ptr<Engine> m_engine;
  // Since when the router builds a route, by the time of the phone.
  std::optional<std::chrono::steady_clock::time_point> m_waitsSince;
  bool m_timeSet = false;
  // The application has been started since the engine was made.
  bool m_started = false;
  int64_t m_seq = 0;
  int64_t m_yawMdeg = 0;
  int64_t m_records = 0;
};

namespace
{
void ReplayLogMessage(base::LogLevel level, base::SrcPoint const & src, std::string const & message)
{
  // The other threads and the errors go where they went.
  if (g_logTo != nullptr && level < base::g_LogAbortLevel && std::this_thread::get_id() == g_replayThread)
    g_logTo->Write(DebugPrint(src) + message);
  else
    g_previousLog(level, src, message);
}
}  // namespace

Replay::Replay(RoutingManager & routing, DataSource const & dataSource, std::string const & inputPath,
               std::string const & outputPath)
  : m_impl(std::make_unique<Impl>(routing, dataSource, inputPath, outputPath))
{}

Replay::~Replay() = default;

bool Replay::RunChunk()
{
  return m_impl->RunChunk();
}
}  // namespace nogps
