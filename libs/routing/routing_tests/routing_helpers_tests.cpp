#include "testing/testing.hpp"

#include "routing/road_graph.hpp"
#include "routing/route.hpp"
#include "routing/routing_helpers.hpp"
#include "routing/segment.hpp"
#include "routing/turns.hpp"

#include "routing/routing_tests/tools.hpp"

#include "indexer/feature_altitude.hpp"

#include "geometry/mercator.hpp"
#include "geometry/point2d.hpp"
#include "geometry/point_with_altitude.hpp"
#include "geometry/rect2d.hpp"

#include <algorithm>
#include <vector>

namespace routing_test
{
using namespace routing::turns;
using namespace routing;
using namespace std;

UNIT_TEST(FillSegmentInfoSmokeTest)
{
  vector<Segment> const segments = {{0 /* mwmId */, 1 /* featureId */, 0 /* segmentIdx */, true /* forward */}};
  vector<m2::PointD> const junctions = {m2::PointD(0.0 /* x */, 0.0 /* y */), m2::PointD(0.0 /* x */, 0.0 /* y */)};
  vector<turns::TurnItem> const & turnDirs = {{1 /* point index */, CarDirection::ReachedYourDestination}};
  vector<double> const times = {1.0};

  vector<RouteSegment> routeSegments;
  RouteSegmentsFrom(segments, junctions, turnDirs, {}, routeSegments);
  FillSegmentInfo(times, routeSegments);

  TEST_EQUAL(routeSegments.size(), 1, ());
  TEST_EQUAL(routeSegments[0].GetTurn().m_turn, CarDirection::ReachedYourDestination, ());
  TEST(routeSegments[0].GetRoadNameInfo().m_name.empty(), ());
}

UNIT_TEST(FillSegmentInfoTest)
{
  vector<Segment> const segments = {
      {0 /* mwmId */, 1 /* featureId */, 0 /* segmentIdx */, true /* forward */}, {0, 2, 0, true}, {0, 3, 0, true}};
  vector<m2::PointD> const junctions = {m2::PointD(0.0 /* x */, 0.0 /* y */), m2::PointD(0.0 /* x */, 0.0 /* y */),
                                        m2::PointD(0.1 /* x */, 0.0 /* y */), m2::PointD(0.2 /* x */, 0.0 /* y */)};
  vector<turns::TurnItem> const & turnDirs = {{1 /* point index */, CarDirection::None},
                                              {2 /* point index */, CarDirection::TurnRight},
                                              {3 /* point index */, CarDirection::ReachedYourDestination}};
  vector<RouteSegment::RoadNameInfo> const streets = {{"zero"}, {"first"}, {"second"}};
  vector<double> const times = {1.0, 2.0, 3.0};

  vector<RouteSegment> segmentInfo;
  RouteSegmentsFrom(segments, junctions, turnDirs, streets, segmentInfo);
  FillSegmentInfo(times, segmentInfo);

  TEST_EQUAL(segmentInfo.size(), 3, ());
  TEST_EQUAL(segmentInfo[1].GetTurn().m_turn, CarDirection::TurnRight, ());
  TEST_EQUAL(segmentInfo[1].GetRoadNameInfo().m_name, string("first"), ());
  TEST_EQUAL(segmentInfo[0].GetSegment(), segments[0], ());

  TEST_EQUAL(segmentInfo[2].GetTurn().m_turn, CarDirection::ReachedYourDestination, ());
  TEST_EQUAL(segmentInfo[2].GetRoadNameInfo().m_name, string("second"), ());
  TEST_EQUAL(segmentInfo[1].GetSegment(), segments[1], ());
}

UNIT_TEST(PolylineInRectTest)
{
  // Empty polyline.
  TEST(!RectCoversPolyline({}, m2::RectD()), ());
  TEST(!RectCoversPolyline({}, m2::RectD(0.0, 0.0, 2.0, 2.0)), ());

  // One point polyline outside the rect.
  {
    auto const junctions = IRoadGraph::PointWithAltitudeVec({{m2::PointD(3.0, 3.0), 0 /* altitude */}});
    TEST(!RectCoversPolyline(junctions, m2::RectD(0.0, 0.0, 2.0, 2.0)), ());
  }

  // One point polyline inside the rect.
  {
    auto const junctions = IRoadGraph::PointWithAltitudeVec({{m2::PointD(1.0, 1.0), 0 /* altitude */}});
    TEST(RectCoversPolyline(junctions, m2::RectD(0.0, 0.0, 2.0, 2.0)), ());
  }

  // One point polyline on the rect border.
  {
    auto const junctions = IRoadGraph::PointWithAltitudeVec({{m2::PointD(0.0, 0.0), 0 /* altitude */}});
    TEST(RectCoversPolyline(junctions, m2::RectD(0.0, 0.0, 2.0, 2.0)), ());
  }

  // Two point polyline touching the rect border.
  {
    auto const junctions = IRoadGraph::PointWithAltitudeVec({
        {m2::PointD(-1.0, -1.0), 0 /* altitude */},
        {m2::PointD(0.0, 0.0), 0 /* altitude */},
    });
    TEST(RectCoversPolyline(junctions, m2::RectD(0.0, 0.0, 2.0, 2.0)), ());
  }

  // Crossing rect by a segment but no polyline points inside the rect.
  {
    auto const junctions = IRoadGraph::PointWithAltitudeVec({
        {m2::PointD(-1.0, -1.0), 0 /* altitude */},
        {m2::PointD(5.0, 5.0), 0 /* altitude */},
    });
    TEST(RectCoversPolyline(junctions, m2::RectD(0.0, 0.0, 2.0, 2.0)), ());
  }

  {
    auto const junctions = IRoadGraph::PointWithAltitudeVec({
        {m2::PointD(0.0, 1.0), 0 /* altitude */},
        {m2::PointD(100.0, 2.0), 0 /* altitude */},
    });
    TEST(RectCoversPolyline(junctions, m2::RectD(0.0, 0.0, 100.0, 1.0)), ());
  }

  // Crossing a rect very close to a corner.
  {
    auto const junctions = IRoadGraph::PointWithAltitudeVec({
        {m2::PointD(-1.0, 0.0), 0 /* altitude */},
        {m2::PointD(1.0, 1.9), 0 /* altitude */},
    });
    TEST(RectCoversPolyline(junctions, m2::RectD(0.0, 0.0, 1.0, 1.0)), ());
  }

  // Three point polyline crossing the rect.
  {
    auto const junctions = IRoadGraph::PointWithAltitudeVec({
        {m2::PointD(0.0, -1.0), 0 /* altitude */},
        {m2::PointD(1.0, 0.01), 0 /* altitude */},
        {m2::PointD(2.0, -1.0), 0 /* altitude */},
    });
    TEST(RectCoversPolyline(junctions, m2::RectD(0.0, 0.0, 1.0, 1.0)), ());
  }
}
}  // namespace routing_test

namespace
{
IRoadGraph::FullRoadInfo MakeRoad(uint32_t index, m2::PointD const & from, m2::PointD const & to)
{
  IRoadGraph::RoadInfo info;
  info.m_junctions = {{from, 0 /* altitude */}, {to, 0 /* altitude */}};
  return {FeatureID(MwmSet::MwmId(), index), info};
}

std::vector<IRoadGraph::FullRoadInfo> FindRoadsIn(std::vector<IRoadGraph::FullRoadInfo> const & all,
                                                  m2::RectD const & rect)
{
  std::vector<IRoadGraph::FullRoadInfo> roads;
  for (auto const & road : all)
    if (RectCoversPolyline(road.m_roadInfo.m_junctions, rect))
      roads.push_back(road);
  return roads;
}

std::vector<uint32_t> Indexes(std::vector<IRoadGraph::FullRoadInfo> const & roads)
{
  std::vector<uint32_t> result;
  for (auto const & road : roads)
    result.push_back(road.m_featureId.m_index);
  std::sort(result.begin(), result.end());
  return result;
}

std::vector<uint32_t> Indexes(std::vector<IRoadGraph::FullRoadInfo const *> const & roads)
{
  std::vector<uint32_t> result;
  for (auto const * road : roads)
    result.push_back(road->m_featureId.m_index);
  std::sort(result.begin(), result.end());
  return result;
}
}  // namespace

UNIT_TEST(RoadsInRectCacheTest)
{
  // Ten roads along the equator, each 100 m long.
  auto const origin = mercator::FromLatLon(0.0, 0.0);
  std::vector<IRoadGraph::FullRoadInfo> all;
  for (uint32_t i = 0; i < 10; ++i)
  {
    all.push_back(
        MakeRoad(i, mercator::GetSmPoint(origin, i * 100.0, 0.0), mercator::GetSmPoint(origin, (i + 1) * 100.0, 0.0)));
  }

  size_t reads = 0;
  RoadsInRectCache cache([&](m2::RectD const & rect)
  {
    ++reads;
    return FindRoadsIn(all, rect);
  }, 250.0 /* halfSizeM */);
  auto const rectAt = [&](double x, double halfM)
  { return mercator::RectByCenterXYAndSizeInMeters(mercator::GetSmPoint(origin, x, 0.0), halfM); };

  // The cache answers as the source does at the edge of the square it keeps and after the position has moved to
  // the next square, forth and back.
  for (double x : {50.0, 60.0, 150.0, 240.0, 300.0, 340.0, 520.0, 700.0, 540.0, 900.0, 0.0})
    for (double halfM : {5.0, 40.0, 120.0})
      TEST_EQUAL(Indexes(cache.Find(rectAt(x, halfM))), Indexes(FindRoadsIn(all, rectAt(x, halfM))), (x, halfM));

  // The source is read again only when a rect leaves the square.
  cache.Clear();
  reads = 0;
  cache.Find(rectAt(100.0, 40.0));
  cache.Find(rectAt(150.0, 40.0));
  cache.Find(rectAt(300.0, 40.0));
  TEST_EQUAL(reads, 1, ());
  cache.Find(rectAt(800.0, 40.0));
  TEST_EQUAL(reads, 2, ());
  cache.Clear();
  cache.Find(rectAt(800.0, 40.0));
  TEST_EQUAL(reads, 3, ());
}
