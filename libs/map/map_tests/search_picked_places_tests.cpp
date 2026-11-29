#include "testing/testing.hpp"

#include "map/search_api.hpp"

#include "geometry/mercator.hpp"

#include "platform/platform.hpp"

#include "base/file_name_utils.hpp"

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

namespace search_picked_places_tests
{
using namespace search;

int64_t constexpr kNow = 1'800'000'000;
int64_t constexpr kDay = 24 * 3600;
m2::PointD const kPivot = mercator::FromLatLon(0, 0);

Result MakePlace(std::string const & name, double eastKm)
{
  Result result(mercator::FromLatLon(0, eastKm / 111.2), name);
  result.SetType(Result::Type::Feature);
  result.SetNameScore(NameScore::FULL_MATCH);
  result.SetErrorsMade(ErrorsMade(0));
  return result;
}

std::vector<std::string> Order(PickedPlaces const & picked, std::vector<Result> places, int64_t now = kNow)
{
  Results results;
  for (auto & place : places)
    results.AddResultNoChecks(std::move(place));
  OrderNearestFirst(kPivot, false /* isCategory */, results, {}, &picked, now);
  std::vector<std::string> names;
  for (auto const & result : results)
    names.push_back(result.GetString());
  return names;
}

UNIT_TEST(PickedPlaces_PickedFarComesBeforeNear)
{
  PickedPlaces picked;
  picked.Add(MakePlace("home", 3), kNow);
  // 3 km / 1.5 = 2 km, still farther than 1.5 km: needs a second pick, 3 / 2 = 1.5 is a tie, a third wins.
  TEST_EQUAL(Order(picked, {MakePlace("near", 1.5), MakePlace("home", 3)}), (std::vector<std::string>{"near", "home"}),
             ());
  picked.Add(MakePlace("home", 3), kNow);
  picked.Add(MakePlace("home", 3), kNow);
  TEST_EQUAL(Order(picked, {MakePlace("near", 1.5), MakePlace("home", 3)}), (std::vector<std::string>{"home", "near"}),
             ());
}

UNIT_TEST(PickedPlaces_BoostCapsAtFivePicks)
{
  PickedPlaces picked;
  auto const home = MakePlace("home", 3);
  TEST_EQUAL(picked.GetBoost(home, kNow), 1.0, ());
  for (size_t i = 1; i <= 8; ++i)
  {
    picked.Add(home, kNow);
    TEST_EQUAL(picked.GetBoost(home, kNow), 1.0 + std::min<size_t>(i, kMaxPicks) * kPickBoost, ());
  }
  TEST_EQUAL(picked.GetBoost(home, kNow), 3.5, ());
}

UNIT_TEST(PickedPlaces_OldPickDoesNotCount)
{
  PickedPlaces picked;
  auto const home = MakePlace("home", 3);
  for (int i = 0; i < 3; ++i)
    picked.Add(home, kNow);
  TEST_EQUAL(picked.GetBoost(home, kNow + 90 * kDay), 2.5, ());
  TEST_EQUAL(picked.GetBoost(home, kNow + 91 * kDay), 1.0, ());
  // A pick after a long pause starts the count again.
  picked.Add(home, kNow + 100 * kDay);
  TEST_EQUAL(picked.GetBoost(home, kNow + 100 * kDay), 1.5, ());
}

UNIT_TEST(PickedPlaces_KeepsMostRecent)
{
  PickedPlaces picked;
  for (size_t i = 0; i < kMaxPickedPlaces + 5; ++i)
    picked.Add(MakePlace("p", 1.0 + i), kNow + i);
  for (size_t i = 0; i < 5; ++i)
    TEST_EQUAL(picked.GetBoost(MakePlace("p", 1.0 + i), kNow + 300), 1.0, (i));
  for (size_t i = 5; i < kMaxPickedPlaces + 5; ++i)
    TEST_EQUAL(picked.GetBoost(MakePlace("p", 1.0 + i), kNow + 300), 1.5, (i));
}

UNIT_TEST(PickedPlaces_MovedFeatureIsIgnored)
{
  PickedPlaces picked;
  picked.Add(MakePlace("home", 3), kNow);
  // The same place a few metres off is the same one, a place 1 km off is another feature.
  TEST_EQUAL(picked.GetBoost(MakePlace("home", 3.02), kNow), 1.5, ());
  TEST_EQUAL(picked.GetBoost(MakePlace("home", 4), kNow), 1.0, ());
}

UNIT_TEST(PickedPlaces_ClearAndFile)
{
  std::string const path = base::JoinPath(GetPlatform().WritableDir(), "nogps_picked_places_test.txt");
  std::remove(path.c_str());
  {
    PickedPlaces picked(path);
    picked.Add(MakePlace("home", 3), kNow);
    picked.Add(MakePlace("home", 3), kNow);
  }
  PickedPlaces loaded(path);
  TEST_EQUAL(loaded.GetBoost(MakePlace("home", 3), kNow), 2.0, ());
  loaded.Clear();
  TEST_EQUAL(loaded.GetBoost(MakePlace("home", 3), kNow), 1.0, ());
  TEST_EQUAL(PickedPlaces(path).GetBoost(MakePlace("home", 3), kNow), 1.0, ());
  std::remove(path.c_str());
}
}  // namespace search_picked_places_tests
