#pragma once

#include "map/nogps/esp32_protocol.hpp"
#include "map/nogps/peer_sync.hpp"

#include "geometry/latlon.hpp"

#include <cstdint>
#include <deque>
#include <functional>
#include <limits>
#include <optional>
#include <string>
#include <vector>

namespace nogps
{
// A state is sent again when nothing has told it is dealt with for this long, up to kPeerRouteMaxSends sends in all.
// Then the sender waits for the next query of the other phone.
int64_t constexpr kPeerRouteResendMs = 1000;
int constexpr kPeerRouteMaxSends = 5;
// One message in flight: the lines of a route go this far apart, so a route doesn't crowd the place and CAR_SET out of
// the queue of the box.
int64_t constexpr kPeerRouteLineGapMs = 100;
// A state made this long before the box has started is of an earlier drive: the clocks of the phones differ a little.
int64_t constexpr kPeerRouteDriveSlackS = 30;

enum class RouteMode
{
  // There is no route.
  Ended,
  // The route is built or being planned.
  Planned,
  Navigating,
};

std::string DebugPrint(RouteMode mode);

struct RoutePoint
{
  ms::LatLon m_position;
  // What the user sees of the point, empty if it has none.
  std::string m_name;

  // Equal as the other phone gets it: to 1e-7 degrees. With -ffast-math the division of the line's degrees x 1e7 may
  // differ from the original in the last bit.
  bool operator==(RoutePoint const & rhs) const;
};

/// The route of a phone as it is shared with the other phone: the points, not the line.
struct PeerRouteState
{
  RouteMode m_mode = RouteMode::Ended;
  // routing::RouterType as a number, less than esp32::kPeerRouteRouterTypes.
  int m_router = 0;
  // The first point is the start. Otherwise the start is the position of the phone that gets the state.
  bool m_startPoint = false;
  // The start if there is one, the stops in their order, the finish last. At most esp32::kMaxPeerRoutePoints, none
  // for an ended route.
  std::vector<RoutePoint> m_points;

  bool operator==(PeerRouteState const &) const = default;
};

std::string DebugPrint(PeerRouteState const & state);

/// The route of two phones on one box: either one changes it, the last change wins. Each change is a full state with a
/// revision, sent as a header and a message per point, and applied by the other phone when all of them have come. It
/// is acknowledged and, until it is, sent again. A duplicate or an older state is acknowledged and not applied. After
/// a reconnect the phones compare their revisions and the newer state wins; equal revisions with different states are
/// settled by the digest: the bigger one wins on both phones. Independent of PeerSync: the role matters here only as
/// whether the other phone can be reached.
///
/// Time comes from the caller. Messages go out through the `send` callback at most one per kPeerRouteLineGapMs: the
/// caller calls Pump() at the time NextWakeMs() tells.
class PeerRoute
{
public:
  using Send = std::function<void(esp32::PeerRouteMessage const &)>;
  using Apply = std::function<void(PeerRouteState const &)>;

  PeerRoute(Send send, Apply apply);

  /// The role of this phone: with None nobody can be reached and nothing is sent or taken. A phone that can reach the
  /// other one asks it for its revision.
  void SetRole(PeerRole role, int64_t nowMs);
  /// The switch "Share the route": off, this phone neither sends nor applies routes. On, it asks for the revision.
  void SetEnabled(bool enabled, int64_t nowMs);
  /// The box has started `unixS` seconds since the Unix epoch by this phone's clock: nothing is sent or taken before
  /// it is known, a state older than the box is of an earlier drive and is dropped.
  void SetDriveStart(int64_t unixS, int64_t nowMs);
  bool HasDriveStart() const { return m_driveStartS.has_value(); }
  /// A new drive, the box has restarted: nothing of the earlier one stays, except a route changed here after
  /// `keepSinceS` (Unix seconds, the last data of the earlier drive): it was planned before the box started, and
  /// SetDriveStart() restamps it.
  void Reset(int64_t keepSinceS = std::numeric_limits<int64_t>::max());

  /// The user has changed the route on this phone: it is the newest state now.
  /// \returns true if it was sent, false if it only waits for the link or the switch or this is a change that the
  /// other phone has just made, see Apply.
  bool Change(PeerRouteState const & state, int64_t nowMs, int64_t unixS);
  /// A route message of the other phone.
  void OnMessage(esp32::PeerRouteMessage const & message, int64_t nowMs);
  /// Sends what is due.
  void Pump(int64_t nowMs);
  /// \returns in how many ms Pump() has something to do, nothing if it has none.
  std::optional<int64_t> NextWakeMs(int64_t nowMs) const;

  uint32_t GetRevision() const { return m_current.m_header.m_revision; }
  uint32_t GetDigest() const { return m_current.m_digest; }
  PeerRouteState GetState() const;

private:
  struct Wire
  {
    // The header, kind State. Revision 0 is no state at all.
    esp32::PeerRouteMessage m_header;
    std::vector<esp32::PeerRouteMessage> m_points;
    uint32_t m_digest = 0;
  };

  struct Assembly
  {
    uint32_t m_revision = 0;
    std::optional<esp32::PeerRouteMessage> m_header;
    std::vector<std::optional<esp32::PeerRouteMessage>> m_points;
  };

  bool IsActive() const;
  void Clear();
  void SendQuery(int64_t nowMs);
  void QueueState();
  void Enqueue(esp32::PeerRouteMessage message);
  void OnState(esp32::PeerRouteMessage const & header);
  void OnPoint(esp32::PeerRouteMessage const & point);
  void TryComplete();
  void OnComplete(Wire wire);
  void OnQuery(esp32::PeerRouteMessage const & query);
  static Wire MakeWire(PeerRouteState const & state, uint32_t revision, int64_t stampS);
  static uint32_t Digest(Wire const & wire);

  Send m_send;
  Apply m_apply;
  PeerRole m_role = PeerRole::None;
  bool m_enabled = true;
  bool m_applying = false;
  std::optional<int64_t> m_driveStartS;

  // The newest state this phone knows, made here or taken from the other phone.
  Wire m_current;
  // m_current was made here: only such a state is on this phone's clock, so only it can outlive a box restart.
  bool m_currentIsLocal = false;
  Assembly m_assembly;

  // The messages waiting to go, and when the next one may.
  std::deque<esp32::PeerRouteMessage> m_queue;
  int64_t m_nextLineMs = 0;
  // The state of this revision is not acknowledged yet: when it is sent again and how many times it has been sent.
  uint32_t m_inFlight = 0;
  int m_sends = 0;
  std::optional<int64_t> m_resendMs;
  // The query is not answered yet, the same way.
  bool m_querying = false;
  int m_querySends = 0;
  std::optional<int64_t> m_queryResendMs;
};
}  // namespace nogps
