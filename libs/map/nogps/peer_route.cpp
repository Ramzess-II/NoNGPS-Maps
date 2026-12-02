#include "map/nogps/peer_route.hpp"

#include "base/assert.hpp"
#include "base/logging.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <sstream>

namespace nogps
{
using esp32::PeerRouteKind;
using esp32::PeerRouteMessage;

namespace
{
char ModeLetter(RouteMode mode)
{
  switch (mode)
  {
  case RouteMode::Ended: return 'E';
  case RouteMode::Planned: return 'P';
  case RouteMode::Navigating: return 'N';
  }
  UNREACHABLE();
}

RouteMode ModeOf(char letter)
{
  return letter == 'N' ? RouteMode::Navigating : letter == 'P' ? RouteMode::Planned : RouteMode::Ended;
}

bool IsStateLine(PeerRouteMessage const & m)
{
  return m.m_kind == PeerRouteKind::State || m.m_kind == PeerRouteKind::Point;
}

// FNV-1a.
class Hash
{
public:
  void Add(int64_t value)
  {
    for (int i = 0; i < 8; ++i)
      AddByte(static_cast<unsigned char>((static_cast<uint64_t>(value) >> (8 * i)) & 255));
  }
  void Add(std::string_view text)
  {
    Add(static_cast<int64_t>(text.size()));
    for (unsigned char const c : text)
      AddByte(c);
  }
  uint32_t Get() const { return m_value; }

private:
  void AddByte(unsigned char byte) { m_value = (m_value ^ byte) * 16777619u; }

  uint32_t m_value = 2166136261u;
};
}  // namespace

std::string DebugPrint(RouteMode mode)
{
  switch (mode)
  {
  case RouteMode::Ended: return "ended";
  case RouteMode::Planned: return "planned";
  case RouteMode::Navigating: return "navigating";
  }
  UNREACHABLE();
}

bool RoutePoint::operator==(RoutePoint const & rhs) const
{
  auto const e7 = [](double degrees) { return std::llround(degrees * 1e7); };
  return e7(m_position.m_lat) == e7(rhs.m_position.m_lat) && e7(m_position.m_lon) == e7(rhs.m_position.m_lon) &&
         m_name == rhs.m_name;
}

std::string DebugPrint(PeerRouteState const & state)
{
  std::ostringstream out;
  out << DebugPrint(state.m_mode) << " router=" << state.m_router << " start=" << state.m_startPoint << " points=";
  for (auto const & point : state.m_points)
    out << "(" << point.m_position.m_lat << "," << point.m_position.m_lon << ")";
  return out.str();
}

PeerRoute::PeerRoute(Send send, Apply apply) : m_send(std::move(send)), m_apply(std::move(apply)) {}

bool PeerRoute::IsActive() const
{
  return m_enabled && m_role != PeerRole::None && m_driveStartS.has_value();
}

void PeerRoute::Clear()
{
  m_queue.clear();
  m_assembly = {};
  m_inFlight = 0;
  m_sends = 0;
  m_resendMs.reset();
  m_querying = false;
  m_querySends = 0;
  m_queryResendMs.reset();
}

void PeerRoute::SetRole(PeerRole role, int64_t nowMs)
{
  bool const wasActive = IsActive();
  m_role = role;
  if (!IsActive())
    Clear();
  else if (!wasActive)
    SendQuery(nowMs);
}

void PeerRoute::SetEnabled(bool enabled, int64_t nowMs)
{
  bool const wasActive = IsActive();
  m_enabled = enabled;
  if (!IsActive())
    Clear();
  else if (!wasActive)
    SendQuery(nowMs);
}

void PeerRoute::SetDriveStart(int64_t unixS, int64_t nowMs)
{
  bool const wasActive = IsActive();
  bool const hadStart = m_driveStartS.has_value();
  m_driveStartS = unixS;
  if (m_current.m_header.m_revision != 0 && m_current.m_header.m_stampS < unixS - kPeerRouteDriveSlackS)
  {
    if (hadStart)
      m_current = {};
    // Planned here before the first data of the box: nothing is received while the start is unknown, so it is this
    // drive's route, and the stamp must not make the other phone drop it.
    else
      m_current.m_header.m_stampS = unixS;
  }
  if (!wasActive && IsActive())
    SendQuery(nowMs);
}

void PeerRoute::Reset(int64_t keepSinceS)
{
  m_driveStartS.reset();
  Clear();
  // A state taken from the other phone is stamped by its clock: it is not kept.
  if (!m_currentIsLocal || m_current.m_header.m_stampS <= keepSinceS)
    m_current = {};
}

PeerRoute::Wire PeerRoute::MakeWire(PeerRouteState const & state, uint32_t revision, int64_t stampS)
{
  auto points = state.m_points;
  if (state.m_mode == RouteMode::Ended || points.empty())
    points.clear();
  // The platform keeps a route within the limit: what is over it is the stops in the middle.
  while (points.size() > static_cast<size_t>(esp32::kMaxPeerRoutePoints))
    points.erase(points.end() - 2);
  bool const ended = points.empty();
  Wire wire;
  auto & header = wire.m_header;
  header.m_kind = PeerRouteKind::State;
  header.m_revision = revision;
  header.m_stampS = stampS;
  header.m_router = std::clamp(state.m_router, 0, esp32::kPeerRouteRouterTypes - 1);
  header.m_mode = ended ? 'E' : ModeLetter(state.m_mode);
  header.m_startPoint = !ended && state.m_startPoint && points.size() >= 2;
  header.m_count = static_cast<int>(points.size());
  for (size_t i = 0; i < points.size(); ++i)
  {
    PeerRouteMessage point;
    point.m_kind = PeerRouteKind::Point;
    point.m_revision = revision;
    point.m_index = static_cast<int>(i);
    point.m_latE7 = static_cast<int32_t>(std::lround(std::clamp(points[i].m_position.m_lat, -90.0, 90.0) * 1e7));
    point.m_lonE7 = static_cast<int32_t>(std::lround(std::clamp(points[i].m_position.m_lon, -180.0, 180.0) * 1e7));
    point.m_name = esp32::CutPeerRouteName(points[i].m_name);
    wire.m_points.push_back(std::move(point));
  }
  wire.m_digest = Digest(wire);
  return wire;
}

uint32_t PeerRoute::Digest(Wire const & wire)
{
  auto const & header = wire.m_header;
  Hash hash;
  hash.Add(int64_t{header.m_revision});
  hash.Add(int64_t{header.m_router});
  hash.Add(int64_t{header.m_mode});
  hash.Add(int64_t{header.m_startPoint ? 1 : 0});
  hash.Add(int64_t{header.m_count});
  for (auto const & point : wire.m_points)
  {
    hash.Add(int64_t{point.m_latE7});
    hash.Add(int64_t{point.m_lonE7});
    hash.Add(std::string_view(point.m_name));
  }
  return hash.Get();
}

PeerRouteState PeerRoute::GetState() const
{
  PeerRouteState state;
  auto const & header = m_current.m_header;
  state.m_mode = ModeOf(header.m_mode);
  state.m_router = header.m_router;
  state.m_startPoint = header.m_startPoint;
  for (auto const & point : m_current.m_points)
    state.m_points.push_back({{point.m_latE7 / 1e7, point.m_lonE7 / 1e7}, point.m_name});
  return state;
}

bool PeerRoute::Change(PeerRouteState const & state, int64_t nowMs, int64_t unixS)
{
  // What the platform changes while it takes a state of the other phone is not the user's: no echo.
  if (!m_enabled || m_applying)
    return false;
  m_current = MakeWire(state, m_current.m_header.m_revision + 1, unixS);
  m_currentIsLocal = true;
  LOG(LINFO, ("Route changed here, revision =", m_current.m_header.m_revision, DebugPrint(state)));
  if (!IsActive())
    return false;
  m_sends = 0;
  QueueState();
  Pump(nowMs);
  return true;
}

void PeerRoute::Enqueue(PeerRouteMessage message)
{
  if (std::find(m_queue.begin(), m_queue.end(), message) != m_queue.end())
    return;
  // An acknowledgement or a query is short and the other phone waits for it: it goes before the lines of a state.
  if (IsStateLine(message))
    m_queue.push_back(std::move(message));
  else
    m_queue.push_front(std::move(message));
}

void PeerRoute::QueueState()
{
  std::erase_if(m_queue, IsStateLine);
  m_queue.push_back(m_current.m_header);
  for (auto const & point : m_current.m_points)
    m_queue.push_back(point);
  m_inFlight = m_current.m_header.m_revision;
  ++m_sends;
  m_resendMs.reset();
}

void PeerRoute::SendQuery(int64_t nowMs)
{
  PeerRouteMessage query;
  query.m_kind = PeerRouteKind::Query;
  query.m_revision = m_current.m_header.m_revision;
  query.m_digest = m_current.m_digest;
  m_querying = true;
  m_querySends = 1;
  m_queryResendMs.reset();
  Enqueue(query);
  Pump(nowMs);
}

void PeerRoute::OnMessage(PeerRouteMessage const & message, int64_t nowMs)
{
  if (!IsActive())
    return;
  // The other phone is there and has the query.
  m_querying = false;
  m_queryResendMs.reset();
  switch (message.m_kind)
  {
  case PeerRouteKind::State: OnState(message); break;
  case PeerRouteKind::Point: OnPoint(message); break;
  case PeerRouteKind::Query: OnQuery(message); break;
  case PeerRouteKind::Ack:
    if (message.m_revision != 0 && message.m_revision == m_inFlight)
    {
      m_inFlight = 0;
      m_resendMs.reset();
      std::erase_if(m_queue, IsStateLine);
    }
    break;
  }
  Pump(nowMs);
}

void PeerRoute::OnState(PeerRouteMessage const & header)
{
  if (header.m_revision < m_current.m_header.m_revision)
  {
    // Dealt with, and the other phone is behind: it gets the newer state.
    Enqueue({.m_kind = PeerRouteKind::Ack, .m_revision = header.m_revision});
    if (m_inFlight != m_current.m_header.m_revision)
    {
      m_sends = 0;
      QueueState();
    }
    return;
  }
  if (m_assembly.m_revision > header.m_revision)
    return;
  if (m_assembly.m_revision < header.m_revision)
    m_assembly = {header.m_revision, {}, {}};
  m_assembly.m_header = header;
  TryComplete();
}

void PeerRoute::OnPoint(PeerRouteMessage const & point)
{
  if (point.m_index < 0 || point.m_index >= esp32::kMaxPeerRoutePoints ||
      point.m_revision < m_current.m_header.m_revision || m_assembly.m_revision > point.m_revision)
  {
    return;
  }
  if (m_assembly.m_revision < point.m_revision)
    m_assembly = {point.m_revision, {}, {}};
  m_assembly.m_points.resize(esp32::kMaxPeerRoutePoints);
  m_assembly.m_points[point.m_index] = point;
  TryComplete();
}

void PeerRoute::TryComplete()
{
  if (!m_assembly.m_header)
    return;
  int const count = m_assembly.m_header->m_count;
  m_assembly.m_points.resize(esp32::kMaxPeerRoutePoints);
  for (int i = 0; i < count; ++i)
    if (!m_assembly.m_points[i])
      return;
  Wire wire;
  wire.m_header = *m_assembly.m_header;
  for (int i = 0; i < count; ++i)
    wire.m_points.push_back(*m_assembly.m_points[i]);
  m_assembly = {};
  OnComplete(std::move(wire));
}

void PeerRoute::OnComplete(Wire wire)
{
  auto const & header = wire.m_header;
  wire.m_digest = Digest(wire);
  Enqueue({.m_kind = PeerRouteKind::Ack, .m_revision = header.m_revision});
  if (m_driveStartS && header.m_stampS < *m_driveStartS - kPeerRouteDriveSlackS)
  {
    LOG(LINFO, ("Route of an earlier drive is dropped, revision =", header.m_revision));
    return;
  }
  auto const & current = m_current;
  // The same revision with another state: the bigger digest wins on both phones.
  bool const newer = header.m_revision > current.m_header.m_revision ||
                     (header.m_revision == current.m_header.m_revision && wire.m_digest > current.m_digest);
  if (!newer)
    return;
  m_current = std::move(wire);
  m_currentIsLocal = false;
  if (m_inFlight != 0 && m_inFlight <= m_current.m_header.m_revision)
  {
    m_inFlight = 0;
    m_resendMs.reset();
    std::erase_if(m_queue, IsStateLine);
  }
  LOG(LINFO, ("Route taken, revision =", m_current.m_header.m_revision));
  m_applying = true;
  m_apply(GetState());
  m_applying = false;
}

void PeerRoute::OnQuery(PeerRouteMessage const & query)
{
  uint32_t const revision = m_current.m_header.m_revision;
  bool const behind = query.m_revision < revision;
  bool const differs = query.m_revision == revision && revision != 0 && query.m_digest != m_current.m_digest;
  if (behind || differs)
  {
    if (m_inFlight != revision)
    {
      m_sends = 0;
      QueueState();
    }
  }
  else if (query.m_revision > revision)
  {
    // The other phone has the newer state: it sends it when it sees how old this one is.
    Enqueue({.m_kind = PeerRouteKind::Query, .m_revision = revision, .m_digest = m_current.m_digest});
  }
  else
  {
    Enqueue({.m_kind = PeerRouteKind::Ack, .m_revision = revision});
  }
}

void PeerRoute::Pump(int64_t nowMs)
{
  if (!IsActive())
    return;
  if (m_queue.empty())
  {
    if (m_inFlight != 0 && m_resendMs && nowMs >= *m_resendMs)
    {
      m_resendMs.reset();
      if (m_sends >= kPeerRouteMaxSends)
      {
        LOG(LINFO, ("Route not acknowledged, revision =", m_inFlight));
        m_inFlight = 0;
      }
      else
      {
        QueueState();
      }
    }
    if (m_querying && m_queryResendMs && nowMs >= *m_queryResendMs)
    {
      m_queryResendMs.reset();
      if (m_querySends >= kPeerRouteMaxSends)
      {
        m_querying = false;
      }
      else
      {
        ++m_querySends;
        Enqueue({.m_kind = PeerRouteKind::Query,
                 .m_revision = m_current.m_header.m_revision,
                 .m_digest = m_current.m_digest});
      }
    }
  }
  if (m_queue.empty() || nowMs < m_nextLineMs)
    return;
  auto const message = std::move(m_queue.front());
  m_queue.pop_front();
  m_nextLineMs = nowMs + kPeerRouteLineGapMs;
  m_send(message);
  if (m_queue.empty())
  {
    if (m_inFlight != 0 && IsStateLine(message))
      m_resendMs = nowMs + kPeerRouteResendMs;
    if (m_querying && message.m_kind == PeerRouteKind::Query)
      m_queryResendMs = nowMs + kPeerRouteResendMs;
  }
}

std::optional<int64_t> PeerRoute::NextWakeMs(int64_t nowMs) const
{
  if (!IsActive())
    return {};
  if (!m_queue.empty())
    return std::max<int64_t>(0, m_nextLineMs - nowMs);
  std::optional<int64_t> wake;
  for (auto const & at : {m_inFlight != 0 ? m_resendMs : std::nullopt, m_querying ? m_queryResendMs : std::nullopt})
    if (at)
      wake = std::min(wake.value_or(INT64_MAX), std::max<int64_t>(0, *at - nowMs));
  return wake;
}
}  // namespace nogps
