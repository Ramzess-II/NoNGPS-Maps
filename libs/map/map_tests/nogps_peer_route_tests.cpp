#include "testing/testing.hpp"

#include "map/nogps/esp32_protocol.hpp"
#include "map/nogps/peer_route.hpp"

#include <algorithm>
#include <cstdio>
#include <deque>
#include <functional>
#include <string>
#include <vector>

namespace nogps_peer_route_tests
{
using namespace nogps;
using esp32::PeerRouteKind;
using esp32::PeerRouteMessage;

// The box starts at this time, the phones are told it by their clocks.
int64_t constexpr kDriveStartS = 1'000'000;
int64_t constexpr kStepMs = 10;

std::string WithCrc(std::string const & body)
{
  char crc[8];
  std::snprintf(crc, sizeof(crc), "%04X", esp32::Crc16(body));
  return "$" + body + "*" + crc;
}

// The message as the other phone hears it: through PEER, the box and the parsing of the line.
PeerRouteMessage ThroughTheBox(PeerRouteMessage const & message)
{
  std::string const command = esp32::PeerRouteCommand(message);
  TEST(command.starts_with("PEER,"), (command));
  std::string const payload = command.substr(5);
  TEST_LESS_OR_EQUAL(payload.size(), esp32::kMaxPeerPayload, (command));
  for (char const c : payload)
    TEST(c >= 0x20 && c <= 0x7E && c != '*' && c != '$', (command));
  auto const fields = esp32::Parse(WithCrc("NGX,1," + payload));
  TEST(fields, (command));
  auto const parsed = esp32::ParsePeerRoute(*fields);
  TEST(parsed, (command));
  TEST(*parsed == message, (command));
  return *parsed;
}

RoutePoint P(double lat, double lon, std::string name = {})
{
  return {{lat, lon}, std::move(name)};
}

PeerRouteState Planned(std::vector<RoutePoint> points, bool start = false, int router = 0)
{
  PeerRouteState state;
  state.m_mode = RouteMode::Planned;
  state.m_router = router;
  state.m_startPoint = start;
  state.m_points = std::move(points);
  return state;
}

PeerRouteState Started(std::vector<RoutePoint> points)
{
  auto state = Planned(std::move(points));
  state.m_mode = RouteMode::Navigating;
  return state;
}

struct Phone
{
  Phone()
    : m_route([this](PeerRouteMessage const & message) { m_out.push_back(message); },
              [this](PeerRouteState const & state)
  {
    m_applied.push_back(state);
    if (m_onApply)
      m_onApply(state);
  })
  {}

  PeerRoute m_route;
  std::deque<PeerRouteMessage> m_out;
  std::vector<PeerRouteState> m_applied;
  std::function<void(PeerRouteState const &)> m_onApply;
  std::vector<PeerRouteMessage> m_sent;
};

// Two phones on one box, the lines go through the checks of the line. Drop() makes a link that loses messages.
struct Link
{
  Link() { Connect(); }

  void Connect()
  {
    m_a.m_route.SetDriveStart(kDriveStartS, m_nowMs);
    m_b.m_route.SetDriveStart(kDriveStartS, m_nowMs);
    SetRoles(PeerRole::Leading, PeerRole::Following);
  }

  void SetRoles(PeerRole a, PeerRole b)
  {
    m_a.m_route.SetRole(a, m_nowMs);
    m_b.m_route.SetRole(b, m_nowMs);
  }

  int64_t UnixS() const { return kDriveStartS + 100 + m_nowMs / 1000; }

  bool Change(Phone & phone, PeerRouteState const & state) { return phone.m_route.Change(state, m_nowMs, UnixS()); }

  void Run(int64_t ms)
  {
    for (int64_t t = 0; t < ms; t += kStepMs)
    {
      m_nowMs += kStepMs;
      Deliver(m_a, m_b);
      Deliver(m_b, m_a);
    }
  }

  void Deliver(Phone & from, Phone & to)
  {
    from.m_route.Pump(m_nowMs);
    while (!from.m_out.empty())
    {
      auto const message = from.m_out.front();
      from.m_out.pop_front();
      from.m_sent.push_back(message);
      PeerRouteMessage const heard = ThroughTheBox(message);
      if (!m_linked || (m_drop && m_drop(&from == &m_a, message)))
        continue;
      to.m_route.OnMessage(heard, m_nowMs);
    }
  }

  Phone m_a;
  Phone m_b;
  int64_t m_nowMs = 5'000'000;
  bool m_linked = true;
  // Loses the message: true if it was sent by the phone A.
  std::function<bool(bool, PeerRouteMessage const &)> m_drop;
};

size_t Count(Phone const & phone, PeerRouteKind kind, uint32_t revision = 0)
{
  return std::count_if(phone.m_sent.begin(), phone.m_sent.end(),
                       [&](auto const & m) { return m.m_kind == kind && (revision == 0 || m.m_revision == revision); });
}

// What a phone has sent of the routes: the queries of a connection and their answers are not.
size_t Routes(Phone const & phone)
{
  return Count(phone, PeerRouteKind::State) + Count(phone, PeerRouteKind::Point);
}

UNIT_TEST(NoGps_PeerRoute_Format)
{
  PeerRouteMessage state{.m_kind = PeerRouteKind::State, .m_revision = 7, .m_stampS = 1794685760};
  state.m_router = 2;
  state.m_mode = 'N';
  state.m_startPoint = true;
  state.m_count = 3;
  TEST_EQUAL(esp32::PeerRouteCommand(state), "PEER,RS,7,1794685760,2,N,1,3", ());
  PeerRouteMessage point{.m_kind = PeerRouteKind::Point, .m_revision = 7};
  point.m_index = 1;
  point.m_latE7 = 501234567;
  point.m_lonE7 = -301234567;
  point.m_name = "Київ";
  TEST_EQUAL(esp32::PeerRouteCommand(point), "PEER,RP,7,1,501234567,-301234567,0JrQuNGX0LI", ());
  point.m_name.clear();
  TEST_EQUAL(esp32::PeerRouteCommand(point), "PEER,RP,7,1,501234567,-301234567,", ());
  TEST_EQUAL(esp32::PeerRouteCommand({.m_kind = PeerRouteKind::Ack, .m_revision = 7}), "PEER,RA,7", ());
  TEST_EQUAL(esp32::PeerRouteCommand({.m_kind = PeerRouteKind::Query, .m_revision = 7, .m_digest = 4000000000}),
             "PEER,RQ,7,4000000000", ());
  ThroughTheBox(state);
  ThroughTheBox(point);
}

UNIT_TEST(NoGps_PeerRoute_NamesFitTheLine)
{
  // The longest name of 2-byte letters and one of 4-byte symbols, cut at a character: the line is within 200
  // characters with the biggest numbers.
  std::string ukrainian;
  for (int i = 0; i < 100; ++i)
    ukrainian += "ї";
  std::string emoji;
  for (int i = 0; i < 100; ++i)
    emoji += "\xF0\x9F\x9A\x97";
  for (auto const & name : {ukrainian, emoji, std::string(300, 'x')})
  {
    auto const cut = esp32::CutPeerRouteName(name);
    TEST_LESS_OR_EQUAL(cut.size(), esp32::kMaxPeerRouteNameBytes, ());
    TEST_GREATER(cut.size(), esp32::kMaxPeerRouteNameBytes - 4, ());
    // Whole characters only: the first one of the name starts it.
    TEST(name.starts_with(cut), ());
    PeerRouteMessage point{.m_kind = PeerRouteKind::Point, .m_revision = 4294967295u};
    point.m_index = 9;
    point.m_latE7 = -900000000;
    point.m_lonE7 = -1800000000;
    point.m_name = cut;
    ThroughTheBox(point);
  }
  TEST_EQUAL(esp32::CutPeerRouteName("a\nb\tc"), "abc", ());
  TEST_EQUAL(esp32::CutPeerRouteName(""), "", ());
}

UNIT_TEST(NoGps_PeerRoute_ParseRejectsBadValues)
{
  auto const parse = [](std::string const & body) { return esp32::ParsePeerRoute(*esp32::Parse(WithCrc(body))); };
  TEST(parse("NGX,1,RS,7,1794685760,0,P,0,2"), ());
  TEST(parse("NGX,1,RS,7,1794685760,4,N,1,10"), ());
  TEST(parse("NGX,1,RS,7,1794685760,0,E,0,0"), ());
  TEST(parse("NGX,1,RP,7,0,501234567,-301234567,"), ());
  TEST(parse("NGX,1,RP,7,0,5,5,7Z-_"), ());  // U+D7FF, the last character before the surrogates.
  TEST(parse("NGX,1,RA,0"), ());
  TEST(parse("NGX,1,RQ,0,0"), ());
  for (auto const body :
       {// The version, the kind and the number of fields.
        "NGX,2,RS,7,1794685760,0,P,0,2", "NGD,1,RS,7,1794685760,0,P,0,2", "NGX,1,RX,7", "NGX,1,RS,7,1794685760,0,P,0",
        "NGX,1,RS,7,1794685760,0,P,0,2,1", "NGX,1,RA", "NGX,1,RA,7,7", "NGX,1,RQ,7", "NGX,1,RP,7,0,5,5",
        // The header: the revision, the stamp, the router, the mode, the start, the number of the points.
        "NGX,1,RS,0,1794685760,0,P,0,2", "NGX,1,RS,x,1794685760,0,P,0,2", "NGX,1,RS,-1,1794685760,0,P,0,2",
        "NGX,1,RS,7,-1,0,P,0,2", "NGX,1,RS,7,1794685760,5,P,0,2", "NGX,1,RS,7,1794685760,-1,P,0,2",
        "NGX,1,RS,7,1794685760,0,X,0,2", "NGX,1,RS,7,1794685760,0,PP,0,2", "NGX,1,RS,7,1794685760,0,P,2,2",
        "NGX,1,RS,7,1794685760,0,P,0,0", "NGX,1,RS,7,1794685760,0,P,0,11", "NGX,1,RS,7,1794685760,0,P,0,-1",
        "NGX,1,RS,7,1794685760,0,P,1,1", "NGX,1,RS,7,1794685760,0,E,0,1", "NGX,1,RS,7,1794685760,0,E,1,0",
        // A point: the number, the place and the name.
        "NGX,1,RP,0,0,5,5,", "NGX,1,RP,7,10,5,5,", "NGX,1,RP,7,-1,5,5,", "NGX,1,RP,7,0,910000000,5,",
        "NGX,1,RP,7,0,5,1810000000,", "NGX,1,RP,7,0,-2147483648,5,", "NGX,1,RP,7,0,5,5,a", "NGX,1,RP,7,0,5,5,!!!!",
        "NGX,1,RP,7,0,5,5,/w", "NGX,1,RP,7,0,5,5,gA", "NGX,1,RP,7,0,5,5,YQ==",
        // 97 bytes of the name, and a name with a NUL.
        "NGX,1,RP,7,0,5,5,"
        "eHh4eHh4eHh4eHh4eHh4eHh4eHh4eHh4eHh4eHh4eHh4eHh4eHh4eHh4eHh4eHh4eHh4eHh4eHh4eHh4eHh4eHh4eHh4eHh4eHh4eHh4eHh4eH"
        "h4eHh4eHh4eHh4eHh4eA",
        "NGX,1,RP,7,0,5,5,AA",
        // Not UTF-8: an overlong form (E0 80 80) and a surrogate (ED A0 80).
        "NGX,1,RP,7,0,5,5,4ICA", "NGX,1,RP,7,0,5,5,7aCA",
        // The revision and the digest of a query.
        "NGX,1,RA,x", "NGX,1,RA,-1", "NGX,1,RQ,x,0", "NGX,1,RQ,0,x", "NGX,1,RQ,0,-1", "NGX,1,RQ,0,4294967296"})
  {
    TEST(!parse(body), (body));
  }
}

UNIT_TEST(NoGps_PeerRoute_OldApplicationDropsTheNewKinds)
{
  // ParsePeer takes the place of a phone and nothing else: the older application drops a route line as an unknown one.
  for (auto const body : {"NGX,1,RS,7,1794685760,0,P,0,2", "NGX,1,RP,7,0,501234567,-301234567,0JrQuNGX0LI",
                          "NGX,1,RA,7", "NGX,1,RQ,7,12345"})
  {
    auto const fields = esp32::Parse(WithCrc(body));
    TEST(fields, (body));
    TEST(!esp32::ParsePeer(*fields), (body));
    TEST(esp32::ParsePeerRoute(*fields), (body));
  }
  // And a place is not a route.
  auto const place = esp32::Parse(WithCrc("NGX,1,A,123456,501234567,-301234567,9050,50,T"));
  TEST(esp32::ParsePeer(*place), ());
  TEST(!esp32::ParsePeerRoute(*place), ());
}

UNIT_TEST(NoGps_PeerRoute_DigestIsTheOneOfTheSimulator)
{
  // The same value is in tools/python/nogps_box_sim_test.py: the simulated phone settles equal revisions as this does.
  PeerRoute route([](PeerRouteMessage const &) {}, [](PeerRouteState const &) {});
  route.SetDriveStart(kDriveStartS, 0);
  PeerRouteState state = Started({P(50.45, 30.52, "Київ"), P(50.0, 36.25)});
  state.m_router = 2;
  state.m_startPoint = true;
  route.Change(state, 0, kDriveStartS);
  route.Change(state, 0, kDriveStartS);
  route.Change(state, 0, kDriveStartS);
  TEST_EQUAL(route.GetRevision(), 3, ());
  TEST_EQUAL(route.GetDigest(), 2451685175u, ());
}

UNIT_TEST(NoGps_PeerRoute_ChangeArrivesOnce)
{
  Link link;
  auto const route = Started({P(50.45, 30.52, "Київ"), P(50.0, 36.25, "Харків, вул. Сумська")});
  TEST(link.Change(link.m_a, route), ());
  link.Run(3000);
  TEST_EQUAL(link.m_b.m_applied.size(), 1, ());
  TEST(link.m_b.m_applied[0] == route, (DebugPrint(link.m_b.m_applied[0])));
  TEST(link.m_a.m_applied.empty(), ());
  TEST_EQUAL(link.m_b.m_route.GetRevision(), 1, ());
  // Acknowledged: not sent again.
  TEST_EQUAL(Count(link.m_a, PeerRouteKind::State), 1, ());
  TEST_EQUAL(Count(link.m_a, PeerRouteKind::Point), 2, ());
  TEST_EQUAL(Count(link.m_b, PeerRouteKind::Ack, 1), 1, ());
  TEST(!link.m_a.m_route.NextWakeMs(link.m_nowMs), ());
}

UNIT_TEST(NoGps_PeerRoute_StartFromPointAndStops)
{
  Link link;
  auto const route = Planned({P(50.0, 30.0, "A"), P(50.1, 30.1), P(50.2, 30.2, "C"), P(50.3, 30.3, "D")}, true, 2);
  TEST(link.Change(link.m_b, route), ());
  link.Run(3000);
  TEST_EQUAL(link.m_a.m_applied.size(), 1, ());
  TEST(link.m_a.m_applied[0] == route, ());
}

UNIT_TEST(NoGps_PeerRoute_LinesAreSpacedOut)
{
  Link link;
  link.Run(500);
  std::vector<int64_t> times;
  link.m_a.m_route.Change(Planned({P(1, 1), P(2, 2), P(3, 3), P(4, 4)}, true), link.m_nowMs, link.UnixS());
  TEST_EQUAL(link.m_a.m_out.size(), 1, ());
  // The header goes at once, a point a gap after the previous line.
  auto const gap = [&]() { return *link.m_a.m_route.NextWakeMs(link.m_nowMs); };
  TEST_EQUAL(gap(), kPeerRouteLineGapMs, ());
  size_t lines = link.m_a.m_sent.size() + link.m_a.m_out.size();
  for (int i = 0; i < 4; ++i)
  {
    link.Run(kPeerRouteLineGapMs - kStepMs);
    TEST_EQUAL(link.m_a.m_sent.size() + link.m_a.m_out.size(), lines, ());
    link.Run(kStepMs);
    ++lines;
    TEST_EQUAL(link.m_a.m_sent.size() + link.m_a.m_out.size(), lines, ());
  }
}

UNIT_TEST(NoGps_PeerRoute_LostMessageIsSentAgain)
{
  Link link;
  bool dropped = false;
  link.m_drop = [&](bool fromA, PeerRouteMessage const & m)
  {
    if (fromA && m.m_kind == PeerRouteKind::Point && m.m_index == 1 && !dropped)
    {
      dropped = true;
      return true;
    }
    return false;
  };
  auto const route = Started({P(50.45, 30.52), P(50.0, 36.25), P(49.0, 37.0)});
  link.Change(link.m_a, route);
  link.Run(900);
  TEST(link.m_b.m_applied.empty(), ());
  link.Run(1500);
  TEST_EQUAL(link.m_b.m_applied.size(), 1, ());
  TEST(link.m_b.m_applied[0] == route, ());
  TEST_EQUAL(Count(link.m_a, PeerRouteKind::State), 2, ());
}

UNIT_TEST(NoGps_PeerRoute_LostAckIsNotAppliedTwice)
{
  Link link;
  int acks = 0;
  link.m_drop = [&](bool fromA, PeerRouteMessage const & m)
  {
    // The first acknowledgement is lost.
    return !fromA && m.m_kind == PeerRouteKind::Ack && m.m_revision == 1 && ++acks == 1;
  };
  link.Change(link.m_a, Started({P(50.45, 30.52), P(50.0, 36.25)}));
  link.Run(5000);
  TEST_EQUAL(link.m_b.m_applied.size(), 1, ());
  TEST_EQUAL(Count(link.m_a, PeerRouteKind::State), 2, ());
  TEST_EQUAL(Count(link.m_b, PeerRouteKind::Ack, 1), 2, ());
  TEST(!link.m_a.m_route.NextWakeMs(link.m_nowMs), ());
}

UNIT_TEST(NoGps_PeerRoute_GivesUpAfterFiveSends)
{
  Link link;
  link.m_linked = false;
  link.Change(link.m_a, Planned({P(50.45, 30.52)}));
  link.Run(20'000);
  TEST_EQUAL(Count(link.m_a, PeerRouteKind::State), kPeerRouteMaxSends, ());
  TEST(!link.m_a.m_route.NextWakeMs(link.m_nowMs), ());
  // The other phone asks for the revision: the state is sent again, and arrives.
  link.m_linked = true;
  link.m_b.m_route.SetRole(PeerRole::None, link.m_nowMs);
  link.m_b.m_route.SetRole(PeerRole::Following, link.m_nowMs);
  link.Run(3000);
  TEST_EQUAL(link.m_b.m_applied.size(), 1, ());
}

UNIT_TEST(NoGps_PeerRoute_ReorderedAndRepeatedMessages)
{
  PeerRoute::Send const none = [](PeerRouteMessage const &) {};
  std::vector<PeerRouteState> applied;
  PeerRoute receiver(none, [&](PeerRouteState const & state) { applied.push_back(state); });
  receiver.SetDriveStart(kDriveStartS, 0);
  receiver.SetRole(PeerRole::Following, 0);

  // The messages of a state, made by a sender whose messages are caught.
  std::vector<PeerRouteMessage> sent;
  PeerRoute sender([&](PeerRouteMessage const & m) { sent.push_back(m); }, [](PeerRouteState const &) {});
  sender.SetDriveStart(kDriveStartS, 0);
  sender.SetRole(PeerRole::Leading, 0);
  auto const route = Started({P(1, 1, "a"), P(2, 2, "b"), P(3, 3, "c")});
  sender.Change(route, 0, kDriveStartS + 10);
  for (int64_t t = 0; t <= 400; t += kStepMs)
    sender.Pump(t);
  sent.erase(std::remove_if(sent.begin(), sent.end(), [](auto const & m) { return m.m_kind == PeerRouteKind::Query; }),
             sent.end());
  TEST_EQUAL(sent.size(), 4, ());
  // The points before the header, the last first, and every one twice.
  std::reverse(sent.begin(), sent.end());
  for (auto const & m : sent)
  {
    receiver.OnMessage(m, 1000);
    if (m.m_kind != PeerRouteKind::State)
      receiver.OnMessage(m, 1000);
  }
  TEST_EQUAL(applied.size(), 1, ());
  TEST(applied[0] == route, ());
  // The whole state again is a duplicate.
  for (auto const & m : sent)
    receiver.OnMessage(m, 2000);
  TEST_EQUAL(applied.size(), 1, ());
}

UNIT_TEST(NoGps_PeerRoute_NewerChangeDuringASend)
{
  Link link;
  link.Change(link.m_a, Planned({P(1, 1), P(2, 2), P(3, 3), P(4, 4)}, true));
  link.Run(150);
  auto const newer = Started({P(5, 5, "новий")});
  link.Change(link.m_a, newer);
  link.Run(5000);
  TEST(!link.m_b.m_applied.empty(), ());
  TEST(link.m_b.m_applied.back() == newer, ());
  TEST_EQUAL(link.m_b.m_route.GetRevision(), 2, ());
  TEST_EQUAL(link.m_a.m_route.GetRevision(), 2, ());
  TEST(!link.m_a.m_route.NextWakeMs(link.m_nowMs), ());
}

UNIT_TEST(NoGps_PeerRoute_BothChangeAtOnce)
{
  for (bool swapped : {false, true})
  {
    Link link;
    auto const fromA = Started({P(1, 1, "A")});
    auto const fromB = Started({P(2, 2, "B"), P(3, 3)});
    link.Change(swapped ? link.m_b : link.m_a, fromA);
    link.Change(swapped ? link.m_a : link.m_b, fromB);
    link.Run(5000);
    // Both have the same state and the same revision, whoever wins.
    TEST_EQUAL(link.m_a.m_route.GetRevision(), 1, ());
    TEST_EQUAL(link.m_b.m_route.GetRevision(), 1, ());
    TEST_EQUAL(link.m_a.m_route.GetDigest(), link.m_b.m_route.GetDigest(), ());
    TEST(link.m_a.m_route.GetState() == link.m_b.m_route.GetState(), ());
    // Not both of them are applied: the one that wins keeps its own state.
    TEST_EQUAL(link.m_a.m_applied.size() + link.m_b.m_applied.size(), 1, ());
    TEST(!link.m_a.m_route.NextWakeMs(link.m_nowMs), ());
    TEST(!link.m_b.m_route.NextWakeMs(link.m_nowMs), ());
  }
  // The winner is the same whoever has which: the bigger digest.
  Link one;
  one.Change(one.m_a, Started({P(1, 1, "A")}));
  one.Change(one.m_b, Started({P(2, 2, "B")}));
  one.Run(3000);
  Link two;
  two.Change(two.m_b, Started({P(1, 1, "A")}));
  two.Change(two.m_a, Started({P(2, 2, "B")}));
  two.Run(3000);
  TEST(one.m_a.m_route.GetState() == two.m_a.m_route.GetState(), ());
}

UNIT_TEST(NoGps_PeerRoute_ChangesInTurnTakeRevisions)
{
  Link link;
  link.Change(link.m_a, Planned({P(1, 1)}));
  link.Run(2000);
  link.Change(link.m_b, Started({P(2, 2)}));
  link.Run(2000);
  link.Change(link.m_a, Planned({P(3, 3)}));
  link.Run(2000);
  TEST_EQUAL(link.m_a.m_route.GetRevision(), 3, ());
  TEST_EQUAL(link.m_b.m_route.GetRevision(), 3, ());
  TEST_EQUAL(link.m_b.m_applied.size(), 2, ());
  TEST_EQUAL(link.m_a.m_applied.size(), 1, ());
  TEST(link.m_a.m_route.GetState() == link.m_b.m_route.GetState(), ());
}

UNIT_TEST(NoGps_PeerRoute_ReconnectAfterAChange)
{
  Link link;
  link.Change(link.m_a, Started({P(1, 1)}));
  link.Run(2000);
  // The link is lost, B changes the route, and the link is back.
  link.SetRoles(PeerRole::None, PeerRole::None);
  auto const newer = Started({P(2, 2, "B"), P(3, 3)});
  TEST(!link.Change(link.m_b, newer), ());
  link.Run(2000);
  TEST_EQUAL(link.m_a.m_applied.size(), 0, ());
  link.SetRoles(PeerRole::Leading, PeerRole::Following);
  link.Run(3000);
  TEST_EQUAL(link.m_a.m_applied.size(), 1, ());
  TEST(link.m_a.m_applied[0] == newer, ());
  TEST_EQUAL(link.m_a.m_route.GetRevision(), 2, ());
  // Equal revisions with equal states end it: nothing more is sent.
  size_t const sent = link.m_a.m_sent.size() + link.m_b.m_sent.size();
  link.Run(5000);
  TEST_EQUAL(link.m_a.m_sent.size() + link.m_b.m_sent.size(), sent, ());
}

UNIT_TEST(NoGps_PeerRoute_ReconnectAfterTheRouteEnded)
{
  Link link;
  link.Change(link.m_a, Started({P(1, 1), P(2, 2)}));
  link.Run(2000);
  link.SetRoles(PeerRole::None, PeerRole::None);
  // The route ends on A while the link is down: it is a state too.
  link.Change(link.m_a, PeerRouteState());
  link.SetRoles(PeerRole::Leading, PeerRole::Following);
  link.Run(3000);
  TEST_EQUAL(link.m_b.m_applied.size(), 2, ());
  TEST(link.m_b.m_applied.back().m_mode == RouteMode::Ended, ());
  TEST(link.m_b.m_applied.back().m_points.empty(), ());
  // The old route doesn't come back when the phones meet again.
  link.SetRoles(PeerRole::None, PeerRole::None);
  link.SetRoles(PeerRole::Leading, PeerRole::Following);
  link.Run(3000);
  TEST_EQUAL(link.m_a.m_applied.size(), 0, ());
  TEST_EQUAL(link.m_b.m_applied.size(), 2, ());
}

UNIT_TEST(NoGps_PeerRoute_ReconnectOfAPhoneWithNoState)
{
  // The application of B has restarted: it knows no state, A has one.
  Link again;
  again.m_a.m_route.SetDriveStart(kDriveStartS, again.m_nowMs);
  again.m_a.m_route.SetRole(PeerRole::None, again.m_nowMs);
  again.Change(again.m_a, Started({P(1, 1)}));
  again.Run(100);
  again.SetRoles(PeerRole::Leading, PeerRole::Following);
  again.Run(3000);
  TEST_EQUAL(again.m_b.m_applied.size(), 1, ());
}

UNIT_TEST(NoGps_PeerRoute_StateOfAnEarlierDriveIsNeverApplied)
{
  Link link;
  link.SetRoles(PeerRole::None, PeerRole::None);
  // A changed the route in the drive before: its time is before the start of the box.
  link.m_a.m_route.Reset();
  link.m_a.m_route.SetDriveStart(kDriveStartS - 10'000, link.m_nowMs);
  link.m_a.m_route.Change(Started({P(1, 1)}), link.m_nowMs, kDriveStartS - 9000);
  // The box has restarted: B knows when it started, A is told it in a moment.
  link.m_a.m_route.SetRole(PeerRole::Leading, link.m_nowMs);
  link.m_b.m_route.SetRole(PeerRole::Following, link.m_nowMs);
  link.Run(3000);
  TEST(link.m_b.m_applied.empty(), ());
  TEST_EQUAL(link.m_b.m_route.GetRevision(), 0, ());
  // The same state of A is dropped by A as soon as it knows the start of this drive.
  link.m_a.m_route.SetDriveStart(kDriveStartS, link.m_nowMs);
  TEST_EQUAL(link.m_a.m_route.GetRevision(), 0, ());
  // A state of this drive is applied.
  link.Change(link.m_a, Started({P(2, 2)}));
  link.Run(3000);
  TEST_EQUAL(link.m_b.m_applied.size(), 1, ());
  // The restart of the box leaves nothing of the drive.
  link.m_b.m_route.Reset();
  TEST_EQUAL(link.m_b.m_route.GetRevision(), 0, ());
}

UNIT_TEST(NoGps_PeerRoute_RoutePlannedBetweenDrivesSurvivesBoxRestart)
{
  Link link;
  link.SetRoles(PeerRole::None, PeerRole::None);
  link.m_a.m_route.SetDriveStart(kDriveStartS - 10'000, link.m_nowMs);
  // The first drive ended at kDriveStartS - 5000, a route is planned after it, the box restarts.
  link.m_a.m_route.Change(Started({P(1, 1)}), link.m_nowMs, kDriveStartS - 100);
  link.m_a.m_route.Reset(kDriveStartS - 5000);
  link.m_a.m_route.SetDriveStart(kDriveStartS, link.m_nowMs);
  TEST_EQUAL(link.m_a.m_route.GetRevision(), 1, ());
  // A route of the drive before is dropped.
  link.m_a.m_route.Reset(kDriveStartS + 5000);
  TEST_EQUAL(link.m_a.m_route.GetRevision(), 0, ());
}

UNIT_TEST(NoGps_PeerRoute_RouteTakenFromOtherPhoneDoesNotSurviveBoxRestart)
{
  Link link;
  link.Change(link.m_a, Started({P(1, 1)}));
  link.Run(3000);
  TEST_EQUAL(link.m_b.m_route.GetRevision(), 1, ());
  // The route of A is stamped by A's clock and is newer than the last data B saw: B must not make it its own.
  link.m_b.m_route.Reset(0);
  link.m_b.m_route.SetDriveStart(kDriveStartS, link.m_nowMs);
  TEST_EQUAL(link.m_b.m_route.GetRevision(), 0, ());
}

UNIT_TEST(NoGps_PeerRoute_NoEcho)
{
  Link link;
  // A platform that changes the route in the call of the callback, as showing the route would.
  link.m_b.m_onApply = [&](PeerRouteState const & state) { TEST(!link.Change(link.m_b, state), ()); };
  link.Change(link.m_a, Started({P(1, 1), P(2, 2)}));
  link.Run(3000);
  TEST_EQUAL(link.m_b.m_applied.size(), 1, ());
  TEST_EQUAL(link.m_b.m_route.GetRevision(), 1, ());
  TEST_EQUAL(Count(link.m_b, PeerRouteKind::State), 0, ());
  TEST(link.m_a.m_applied.empty(), ());
  // A change of the user after it is a new one.
  TEST(link.Change(link.m_b, Planned({P(3, 3)})), ());
  link.Run(3000);
  TEST_EQUAL(link.m_a.m_applied.size(), 1, ());
}

UNIT_TEST(NoGps_PeerRoute_NoRoleSendsNothing)
{
  Link link;
  link.SetRoles(PeerRole::None, PeerRole::None);
  link.Run(100);
  size_t const sent = link.m_a.m_sent.size();
  TEST(!link.Change(link.m_a, Started({P(1, 1)})), ());
  link.Run(5000);
  TEST_EQUAL(link.m_a.m_sent.size(), sent, ());
  TEST(link.m_b.m_applied.empty(), ());
  // What is sent to a phone with no role is not taken.
  link.SetRoles(PeerRole::Leading, PeerRole::None);
  link.Run(5000);
  TEST(link.m_b.m_applied.empty(), ());
}

UNIT_TEST(NoGps_PeerRoute_BothRolesChangeTheRoute)
{
  for (auto const roles :
       {std::pair{PeerRole::Leading, PeerRole::Following}, std::pair{PeerRole::Following, PeerRole::Leading},
        std::pair{PeerRole::Following, PeerRole::Following}})
  {
    Link link;
    link.SetRoles(roles.first, roles.second);
    link.Change(link.m_a, Started({P(1, 1)}));
    link.Change(link.m_b, Planned({P(2, 2)}));
    link.Run(5000);
    TEST(link.m_a.m_route.GetState() == link.m_b.m_route.GetState(), ());
    TEST_EQUAL(link.m_a.m_route.GetRevision(), link.m_b.m_route.GetRevision(), ());
  }
}

UNIT_TEST(NoGps_PeerRoute_Switch)
{
  Link link;
  link.m_a.m_route.SetEnabled(false, link.m_nowMs);
  link.Run(100);
  size_t const sent = link.m_a.m_sent.size();
  TEST(!link.Change(link.m_a, Started({P(1, 1)})), ());
  link.Run(5000);
  TEST_EQUAL(link.m_a.m_sent.size(), sent, ());
  TEST(link.m_b.m_applied.empty(), ());
  // Off on the receiving phone: nothing is applied, nothing is acknowledged.
  link.m_a.m_route.SetEnabled(true, link.m_nowMs);
  link.m_b.m_route.SetEnabled(false, link.m_nowMs);
  link.Change(link.m_a, Started({P(2, 2)}));
  link.Run(10'000);
  TEST(link.m_b.m_applied.empty(), ());
  TEST_EQUAL(Routes(link.m_b), 0, ());
  TEST_EQUAL(Count(link.m_b, PeerRouteKind::Ack, 2), 0, ());
  // On again: the phones compare their revisions and B takes the newest state.
  link.m_b.m_route.SetEnabled(true, link.m_nowMs);
  link.Run(3000);
  TEST_EQUAL(link.m_b.m_applied.size(), 1, ());
  TEST(link.m_b.m_applied[0] == Started({P(2, 2)}), ());
}

UNIT_TEST(NoGps_PeerRoute_NothingBeforeTheDriveIsKnown)
{
  Phone phone;
  phone.m_route.SetRole(PeerRole::Leading, 0);
  TEST(!phone.m_route.Change(Started({P(1, 1)}), 0, kDriveStartS + 5), ());
  TEST(phone.m_out.empty(), ());
  TEST(!phone.m_route.NextWakeMs(0), ());
  // The start is known: the phone asks, and the state it has is told in the answer.
  phone.m_route.SetDriveStart(kDriveStartS, 0);
  TEST_EQUAL(phone.m_out.size(), 1, ());
  TEST(phone.m_out[0].m_kind == PeerRouteKind::Query, ());
  TEST_EQUAL(phone.m_out[0].m_revision, 1, ());
}

UNIT_TEST(NoGps_PeerRoute_RouteBeforeTheBoxStartedIsShared)
{
  Phone a, b;
  auto const route = Started({P(50.45, 30.52, "Київ"), P(50.0, 36.25)});
  a.m_route.SetRole(PeerRole::Leading, 0);
  b.m_route.SetRole(PeerRole::Following, 0);
  // Planned two minutes before the box sent its first data.
  TEST(!a.m_route.Change(route, 0, kDriveStartS - 120), ());
  a.m_route.SetDriveStart(kDriveStartS, 0);
  b.m_route.SetDriveStart(kDriveStartS, 0);
  TEST_EQUAL(a.m_out.size(), 1, ());
  TEST_EQUAL(a.m_out[0].m_revision, 1, ());
  // The other phone is told the state and takes it.
  a.m_route.OnMessage({.m_kind = PeerRouteKind::Query}, 100);
  int64_t now = 100;
  for (int i = 0; i < 100; ++i)
  {
    now += 100;
    a.m_route.Pump(now);
    while (!a.m_out.empty())
    {
      auto const message = a.m_out.front();
      a.m_out.pop_front();
      b.m_route.OnMessage(ThroughTheBox(message), now);
    }
  }
  TEST_EQUAL(b.m_applied.size(), 1, ());
  TEST(b.m_applied[0] == route, ());
}

UNIT_TEST(NoGps_PeerRoute_TooManyPointsAreCut)
{
  Link link;
  std::vector<RoutePoint> points;
  for (int i = 0; i < 14; ++i)
    points.push_back(P(i, i));
  link.Change(link.m_a, Started(points));
  link.Run(5000);
  TEST_EQUAL(link.m_b.m_applied.size(), 1, ());
  auto const & got = link.m_b.m_applied[0];
  TEST_EQUAL(got.m_points.size(), esp32::kMaxPeerRoutePoints, ());
  // The start and the finish stay.
  TEST_EQUAL(got.m_points.front().m_position.m_lat, 0.0, ());
  TEST_EQUAL(got.m_points.back().m_position.m_lat, 13.0, ());
}
}  // namespace nogps_peer_route_tests
