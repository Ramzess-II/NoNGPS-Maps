#include "testing/testing.hpp"

#include "map/search_api.hpp"

#include "geometry/mercator.hpp"

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace search_fold_tests
{
using namespace search;

m2::PointD const kPivot = mercator::FromLatLon(0, 0);

Result MakeResult(std::string const & name, double eastKm, std::string const & brand = {})
{
  Result result(mercator::FromLatLon(0, eastKm / 111.2), name);
  result.SetType(Result::Type::Feature);
  result.m_details.m_brand = brand;
  return result;
}

std::vector<std::string> Names(Results const & results)
{
  std::vector<std::string> names;
  for (auto const & result : results)
    names.push_back(result.GetString());
  return names;
}

UNIT_TEST(FoldBranches_FoldsIntoNearest)
{
  Results results;
  results.AddResultNoChecks(MakeResult("shell 1", 1, "Shell"));
  results.AddResultNoChecks(MakeResult("bp 2", 2, "BP"));
  results.AddResultNoChecks(MakeResult("shell 3", 3, "Shell"));
  results.AddResultNoChecks(MakeResult("shell 4", 4, "Shell"));
  results.AddResultNoChecks(MakeResult("own 5", 5));

  FoldBranches(results);

  // The folded ones go right after the shown one.
  TEST_EQUAL(Names(results), (std::vector<std::string>{"shell 1", "shell 3", "shell 4", "bp 2", "own 5"}), ());
  TEST_EQUAL(results[0].GetFoldedCount(), 2, ());
  TEST(!results[0].IsFolded(), ());
  TEST(results[1].IsFolded(), ());
  TEST(results[2].IsFolded(), ());
  // A brand of one branch has nothing to fold.
  TEST_EQUAL(results[3].GetFoldedCount(), 0, ());
  TEST(!results[3].IsFolded(), ());
  for (size_t i = 0; i < results.GetCount(); ++i)
    TEST_EQUAL(results[i].GetPositionInResults(), static_cast<int32_t>(i), ());
}

UNIT_TEST(FoldBranches_NoBrandNeverFolds)
{
  Results results;
  results.AddResultNoChecks(MakeResult("a", 1));
  results.AddResultNoChecks(MakeResult("b", 2));
  results.AddResultNoChecks(MakeResult("c", 3));

  FoldBranches(results);

  TEST_EQUAL(Names(results), (std::vector<std::string>{"a", "b", "c"}), ());
  for (auto const & result : results)
  {
    TEST_EQUAL(result.GetFoldedCount(), 0, ());
    TEST(!result.IsFolded(), ());
  }
}

UNIT_TEST(FoldBranches_ExactTagOnly)
{
  Results results;
  results.AddResultNoChecks(MakeResult("a", 1, "McDonald's"));
  results.AddResultNoChecks(MakeResult("b", 2, "McDonalds"));

  FoldBranches(results);

  TEST_EQUAL(results[0].GetFoldedCount(), 0, ());
  TEST(!results[1].IsFolded(), ());
}

UNIT_TEST(FoldBranches_KeepsSuggestsFirst)
{
  Results results;
  results.AddResultNoChecks(Result("fuel", "fuel "));
  results.AddResultNoChecks(MakeResult("shell 1", 1, "Shell"));
  results.AddResultNoChecks(MakeResult("shell 2", 2, "Shell"));

  FoldBranches(results);

  TEST_EQUAL(Names(results), (std::vector<std::string>{"fuel", "shell 1", "shell 2"}), ());
  TEST(!results[0].IsFolded(), ());
  TEST_EQUAL(results[1].GetFoldedCount(), 1, ());
  TEST(results[2].IsFolded(), ());
}

UNIT_TEST(ArrangeEverywhere_FoldsOnlyCategory)
{
  auto const make = []
  {
    Results results;
    results.AddResultNoChecks(MakeResult("shell 1", 1, "Shell"));
    results.AddResultNoChecks(MakeResult("shell 2", 2, "Shell"));
    return results;
  };

  Results category = make();
  ArrangeEverywhere(kPivot, true /* isCategory */, category);
  TEST_EQUAL(category[0].GetFoldedCount(), 1, ());
  TEST(category[1].IsFolded(), ());

  Results name = make();
  ArrangeEverywhere(kPivot, false /* isCategory */, name);
  TEST_EQUAL(name[0].GetFoldedCount(), 0, ());
  TEST(!name[1].IsFolded(), ());
}

UNIT_TEST(NearestBookmarks_ThreeNearestFirst)
{
  std::map<kml::MarkId, double> const east = {{1, 5}, {2, 1}, {3, 3}, {4, 2}, {5, 4}};
  auto const center = [&](kml::MarkId id) -> std::optional<m2::PointD>
  {
    auto const it = east.find(id);
    if (it == east.end())
      return std::nullopt;
    return mercator::FromLatLon(0, it->second / 111.2);
  };

  TEST_EQUAL(NearestBookmarks(kPivot, {1, 2, 3, 4, 5}, center), (std::vector<kml::MarkId>{2, 4, 3}), ());
  // A gone bookmark is skipped.
  TEST_EQUAL(NearestBookmarks(kPivot, {9, 1, 2}, center), (std::vector<kml::MarkId>{2, 1}), ());
  // Without a pivot, the first ones in their order.
  TEST_EQUAL(NearestBookmarks(std::nullopt, {1, 2, 3, 4, 5}, center), (std::vector<kml::MarkId>{1, 2, 3}), ());
  TEST(NearestBookmarks(kPivot, {}, center).empty(), ());
}
}  // namespace search_fold_tests
