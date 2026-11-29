// NOTE: the purpose of this test is to test interaction between
// SearchAPI and search engine. If you would like to test search
// engine behaviour, please, consider implementing another search
// integration test.

#include "testing/testing.hpp"

#include "generator/generator_tests_support/test_feature.hpp"

#include "search/search_tests_support/test_results_matching.hpp"
#include "search/search_tests_support/test_with_custom_mwms.hpp"

#include "map/bookmarks_search_params.hpp"
#include "map/search_api.hpp"
#include "map/viewport_search_params.hpp"

#include "platform/platform.hpp"
#include "platform/settings.hpp"

#include "storage/country_info_getter.hpp"
#include "storage/storage.hpp"

#include "indexer/classificator.hpp"

#include "geometry/mercator.hpp"

#include "base/file_name_utils.hpp"
#include "base/logging.hpp"
#include "base/timer.hpp"

#include <atomic>
#include <cstdio>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace search_api_tests
{
using namespace search::tests_support;
using namespace generator::tests_support;
using namespace search;
using namespace std;
using namespace storage;

namespace
{
using Rules = vector<shared_ptr<MatchingRule>>;

struct TestCafe : public TestPOI
{
public:
  TestCafe(m2::PointD const & center, string const & name, string const & lang) : TestPOI(center, name, lang)
  {
    SetTypes({{"amenity", "cafe"}});
  }

  ~TestCafe() override = default;
};

class Delegate : public SearchAPI::Delegate
{
public:
  ~Delegate() override = default;

  // SearchAPI::Delegate overrides:
  void RunUITask(function<void()> fn) override { fn(); }
  optional<m2::PointD> GetCurrentPosition() const override { return m_position; }
  optional<double> GetCarBearing() const override { return m_bearing; }

  optional<m2::PointD> m_position;
  optional<double> m_bearing;
};

class SearchAPITest : public generator::tests_support::TestWithCustomMwms
{
public:
  SearchAPITest()
    : m_infoGetter(CountryInfoReader::CreateCountryInfoGetter(GetPlatform()))
    , m_api(m_dataSource, m_storage, *m_infoGetter, 1 /* numThreads */, m_delegate)
  {}

protected:
  Storage m_storage;
  unique_ptr<CountryInfoGetter> m_infoGetter;
  Delegate m_delegate;
  SearchAPI m_api;
};

UNIT_CLASS_TEST(SearchAPITest, MultipleViewportsRequests)
{
  TestCafe cafe1(m2::PointD(0, 0), "cafe 1", "en");
  TestCafe cafe2(m2::PointD(0.5, 0.5), "cafe 2", "en");
  TestCafe cafe3(m2::PointD(10, 10), "cafe 3", "en");
  TestCafe cafe4(m2::PointD(10.5, 10.5), "cafe 4", "en");

  auto const id = BuildCountry("Wonderland", [&](TestMwmBuilder & builder)
  {
    builder.Add(cafe1);
    builder.Add(cafe2);
    builder.Add(cafe3);
    builder.Add(cafe4);
  });

  atomic<int> stage{0};

  promise<void> promise0;
  auto future0 = promise0.get_future();

  promise<void> promise1;
  auto future1 = promise1.get_future();

  ViewportSearchParams params;
  params.m_query = "cafe ";
  params.m_inputLocale = "en";

  params.m_onCompleted = [&](Results const & results)
  {
    TEST(!results.IsEndedCancelled(), ());

    if (!results.IsEndMarker())
      return;

    if (stage == 0)
    {
      Rules const rules = {ExactMatch(id, cafe1), ExactMatch(id, cafe2)};
      TEST(MatchResults(m_dataSource, rules, results), ());

      promise0.set_value();
    }
    else
    {
      TEST_EQUAL(stage, 1, ());
      Rules const rules = {ExactMatch(id, cafe3), ExactMatch(id, cafe4)};
      TEST(MatchResults(m_dataSource, rules, results), ());

      promise1.set_value();
    }
  };

  m_api.OnViewportChanged(m2::RectD(-1, -1, 1, 1));
  m_api.SearchInViewport(params);
  future0.wait();

  ++stage;
  m_api.OnViewportChanged(m2::RectD(9, 9, 11, 11));
  future1.wait();
}

UNIT_CLASS_TEST(SearchAPITest, ViewportPastAntimeridian)
{
  TestCafe cafe1(m2::PointD(0, 0), "cafe 1", "en");
  TestCafe cafe2(m2::PointD(0.5, 0.5), "cafe 2", "en");
  TestCafe cafe3(m2::PointD(10, 10), "cafe 3", "en");

  auto const id = BuildCountry("Wonderland", [&](TestMwmBuilder & builder)
  {
    builder.Add(cafe1);
    builder.Add(cafe2);
    builder.Add(cafe3);
  });

  promise<void> promise;
  auto future = promise.get_future();

  ViewportSearchParams params;
  params.m_query = "cafe ";
  params.m_inputLocale = "en";
  params.m_onCompleted = [&](Results const & results)
  {
    TEST(!results.IsEndedCancelled(), ());
    if (!results.IsEndMarker())
      return;

    Rules const rules = {ExactMatch(id, cafe1), ExactMatch(id, cafe2)};
    TEST(MatchResults(m_dataSource, rules, results), ());
    promise.set_value();
  };

  // The map scrolled past the antimeridian reports the viewport shifted by the whole world.
  m_api.OnViewportChanged(m2::RectD(359, -1, 361, 1));
  m_api.SearchInViewport(params);
  future.wait();
}

UNIT_CLASS_TEST(SearchAPITest, Cancellation)
{
  TestCafe cafe(m2::PointD(0, 0), "cafe", "en");

  auto const id = BuildCountry("Wonderland", [&](TestMwmBuilder & builder) { builder.Add(cafe); });

  EverywhereSearchParams commonParams;
  commonParams.m_query = "cafe ";
  commonParams.m_inputLocale = "en";

  {
    auto params = commonParams;

    promise<void> promise;
    auto future = promise.get_future();

    params.m_onResults = [&](Results const & results)
    {
      TEST(!results.IsEndedCancelled(), ());

      if (!results.IsEndMarker())
        return;

      Rules const rules = {ExactMatch(id, cafe)};
      TEST(MatchResults(m_dataSource, rules, results), ());

      promise.set_value();
    };

    m_api.OnViewportChanged(m2::RectD(0.0, 0.0, 1.0, 1.0));
    m_api.SearchEverywhere(params);
    future.wait();
  }

  {
    auto params = commonParams;

    promise<void> promise;
    auto future = promise.get_future();

    params.m_timeout = chrono::seconds(-1);

    params.m_onResults = [&](Results const & results)
    {
      // The deadline has fired but Search API does not expose it.
      TEST(!results.IsEndedCancelled(), ());

      if (!results.IsEndMarker())
        return;

      Rules const rules = {ExactMatch(id, cafe)};
      TEST(MatchResults(m_dataSource, rules, results), ());

      promise.set_value();
    };

    // Force the search by changing the viewport.
    m_api.OnViewportChanged(m2::RectD(0.0, 0.0, 2.0, 2.0));
    m_api.SearchEverywhere(params);
    future.wait();
  }
}

// The heading of the car moves the places behind it farther only when the distance is counted from the mark; the
// middle of the screen has no heading.
UNIT_CLASS_TEST(SearchAPITest, CarBearingOnlyForMarkPivot)
{
  TestCafe ahead(mercator::FromLatLon(0, 0.0135), "cafe", "en");   // ~1.5 km east
  TestCafe behind(mercator::FromLatLon(0, -0.009), "cafe", "en");  // ~1 km west
  BuildCountry("Wonderland", [&](TestMwmBuilder & builder)
  {
    builder.Add(ahead);
    builder.Add(behind);
  });

  auto const firstResult = [&](optional<m2::PointD> position)
  {
    m_delegate.m_position = position;
    EverywhereSearchParams params;
    params.m_query = "cafe ";
    params.m_inputLocale = "en";
    promise<Results> promise;
    auto future = promise.get_future();
    params.m_onResults = [&](Results const & results)
    {
      if (results.IsEndMarker())
        promise.set_value(results);
    };
    m_api.OnViewportChanged(m2::RectD(-0.5, -0.5, 0.5, 0.5));
    m_api.SearchEverywhere(params);
    auto const results = future.get();
    TEST_EQUAL(results.GetCount(), 2, ());
    return results[0].GetFeatureCenter();
  };

  m_delegate.m_bearing = 90.0;
  // The mark is on the screen: the car drives east, the place behind counts twice as far.
  TEST(firstResult(mercator::FromLatLon(0, 0)).EqualDxDy(mercator::FromLatLon(0, 0.0135), 1e-5), ());
  // The mark is off the screen: the middle of it is the pivot, the heading doesn't count.
  TEST(firstResult(mercator::FromLatLon(5, 5)).EqualDxDy(mercator::FromLatLon(0, -0.009), 1e-5), ());
  // No heading (the car stands): the nearest is first.
  m_delegate.m_bearing = nullopt;
  TEST(firstResult(mercator::FromLatLon(0, 0)).EqualDxDy(mercator::FromLatLon(0, -0.009), 1e-5), ());
}

namespace
{
mutex g_logMutex;
vector<string> g_logLines;

void CaptureLog(base::LogLevel, base::SrcPoint const &, string const & msg)
{
  lock_guard<mutex> const lock(g_logMutex);
  g_logLines.push_back(msg);
}

size_t CountLogLines(string const & what)
{
  lock_guard<mutex> const lock(g_logMutex);
  size_t n = 0;
  for (auto const & line : g_logLines)
    if (line.find(what) != string::npos)
      ++n;
  return n;
}
}  // namespace

// A picked place is matched by its feature id and point, also after it is saved to a file and loaded.
UNIT_CLASS_TEST(SearchAPITest, PickedPlaceKey)
{
  TestCafe cafe(m2::PointD(0, 0), "cafe", "en");
  auto const mwmId = BuildCountry("Wonderland", [&](TestMwmBuilder & builder) { builder.Add(cafe); });

  Result const place(m2::PointD(0, 0), "cafe");
  Result picked = place;
  picked.FromFeature(FeatureID(mwmId, 1), 0, 0, {});
  Result sameIndex = place;
  sameIndex.FromFeature(FeatureID(mwmId, 1), 0, 0, {});
  Result otherIndex = place;
  otherIndex.FromFeature(FeatureID(mwmId, 2), 0, 0, {});

  std::string const path = base::JoinPath(GetPlatform().WritableDir(), "nogps_picked_key_test.txt");
  std::remove(path.c_str());
  {
    PickedPlaces store(path);
    store.Add(picked, 1'800'000'000);
  }
  PickedPlaces loaded(path);
  TEST_EQUAL(loaded.GetBoost(sameIndex, 1'800'000'000), 1.5, ());
  // The index belongs to another feature, e.g. after a map update.
  TEST_EQUAL(loaded.GetBoost(otherIndex, 1'800'000'000), 1.0, ());
  std::remove(path.c_str());
}

// With Search History off, an opened place is not saved.
UNIT_CLASS_TEST(SearchAPITest, TapNotSavedWithHistoryOff)
{
  TestCafe cafe(m2::PointD(0, 0), "cafe", "en");
  auto const mwmId = BuildCountry("Wonderland", [&](TestMwmBuilder & builder) { builder.Add(cafe); });

  Result place(m2::PointD(0, 0), "cafe");
  place.FromFeature(FeatureID(mwmId, 1), 0, 0, {});

  m_api.ClearSearchHistory();
  settings::Set("SearchHistoryEnabled", false);
  m_api.LogSearchTap(place);
  PickedPlaces const saved(GetPlatform().WritablePathForFile("nogps_picked_places.txt"));
  settings::Delete("SearchHistoryEnabled");
  TEST_EQUAL(saved.GetBoost(place, base::SecondsSinceEpoch()), 1.0, ());
}

// iOS repeats an Everywhere search with the same text after a map move: one query line, also after a tap, until the
// search is cancelled.
UNIT_CLASS_TEST(SearchAPITest, QueryLogRepeatedSearch)
{
  TestCafe cafe(m2::PointD(0, 0), "cafe", "en");
  BuildCountry("Wonderland", [&](TestMwmBuilder & builder) { builder.Add(cafe); });

  auto const searchOnce = [&](string const & query, m2::RectD const & viewport)
  {
    EverywhereSearchParams params;
    params.m_query = query;
    params.m_inputLocale = "en";
    promise<Results> promise;
    auto future = promise.get_future();
    params.m_onResults = [&](Results const & results)
    {
      if (results.IsEndMarker())
        promise.set_value(results);
    };
    m_api.OnViewportChanged(viewport);
    m_api.SearchEverywhere(params);
    return future.get();
  };

  auto const prev = base::SetLogMessageFn(&CaptureLog);
  auto const first = searchOnce("cafe ", m2::RectD(0.0, 0.0, 1.0, 1.0));
  TEST_GREATER(first.GetCount(), 0, ());
  searchOnce("cafe ", m2::RectD(0.0, 0.0, 2.0, 2.0));
  searchOnce("cafe ", m2::RectD(0.0, 0.0, 3.0, 3.0));
  size_t const afterRepeats = CountLogLines("SEARCH query");

  m_api.LogSearchTap(first[0]);
  // The tap is saved in the writable dir: keep it from boosting the results of later runs.
  m_api.ClearSearchHistory();
  searchOnce("cafe ", m2::RectD(0.0, 0.0, 4.0, 4.0));
  size_t const afterTap = CountLogLines("SEARCH query");

  m_api.CancelAllSearches();
  searchOnce("cafe ", m2::RectD(0.0, 0.0, 5.0, 5.0));
  size_t const afterCancel = CountLogLines("SEARCH query");
  base::SetLogMessageFn(prev);

  TEST_EQUAL(afterRepeats, 1, ());
  TEST_EQUAL(afterTap, 1, ());
  TEST_EQUAL(afterCancel, 2, ());
}

UNIT_CLASS_TEST(SearchAPITest, BookmarksSearch)
{
  // BookmarkInfo stores a non-owning pointer, so each entry needs its own BookmarkData.
  vector<kml::BookmarkData> data(3);
  kml::SetDefaultStr(data[0].m_name, "R&R dinner");
  kml::SetDefaultStr(data[0].m_description, "They've got a cherry pie there that'll kill ya!");
  kml::SetDefaultStr(data[1].m_name, "Silver Mustang Casino");
  kml::SetDefaultStr(data[1].m_description, "Joyful place, owners Bradley and Rodney are very friendly!");
  kml::SetDefaultStr(data[2].m_name, "Great Northern Hotel");
  kml::SetDefaultStr(data[2].m_description, "Clean place with a reasonable price");

  vector<BookmarkInfo> marks;
  for (kml::MarkId i = 0; i < data.size(); ++i)
    marks.emplace_back(i, &data[i]);
  m_api.EnableIndexingOfBookmarksDescriptions(true);
  m_api.EnableIndexingOfBookmarkGroup(10, true /* enable */);
  m_api.OnBookmarksCreated(marks);
  m_api.OnViewportChanged(m2::RectD(-1, -1, 1, 1));

  auto runTest = [&](string const & query, kml::MarkGroupId const & groupId, vector<kml::MarkId> const & expected)
  {
    promise<vector<kml::MarkId>> idsPromise;
    auto idsFuture = idsPromise.get_future();

    BookmarksSearchParams params;
    params.m_query = query;
    params.m_onResults = [&](vector<kml::MarkId> const & results, BookmarksSearchParams::Status status)
    {
      if (status != BookmarksSearchParams::Status::Completed)
        return;
      idsPromise.set_value(results);
    };
    params.m_groupId = groupId;

    m_api.SearchInBookmarks(params);

    auto const ids = idsFuture.get();
    TEST_EQUAL(ids, expected, ());
  };

  string const query = "gread silver hotel";
  runTest(query, kml::kInvalidMarkGroupId, vector<kml::MarkId>());

  {
    vector<BookmarkGroupInfo> groupInfos;
    groupInfos.emplace_back(kml::MarkGroupId(10), vector<kml::MarkId>({0, 1}));
    groupInfos.emplace_back(kml::MarkGroupId(11), vector<kml::MarkId>({2}));
    m_api.OnBookmarksAttached(groupInfos);
  }

  runTest(query, kml::kInvalidMarkGroupId, vector<kml::MarkId>({1}));
  runTest(query, kml::MarkGroupId(11), {});
  m_api.EnableIndexingOfBookmarkGroup(11, true /* enable */);
  runTest(query, kml::kInvalidMarkGroupId, vector<kml::MarkId>({2, 1}));
  runTest(query, kml::MarkGroupId(11), vector<kml::MarkId>({2}));
  m_api.EnableIndexingOfBookmarkGroup(11, false /* enable */);
  runTest(query, kml::kInvalidMarkGroupId, vector<kml::MarkId>({1}));
  runTest(query, kml::MarkGroupId(11), {});
  m_api.EnableIndexingOfBookmarkGroup(11, true /* enable */);

  {
    vector<BookmarkGroupInfo> groupInfos;
    groupInfos.emplace_back(kml::MarkGroupId(10), vector<kml::MarkId>({1}));
    m_api.OnBookmarksDetached(groupInfos);
  }
  {
    vector<BookmarkGroupInfo> groupInfos;
    groupInfos.emplace_back(kml::MarkGroupId(11), vector<kml::MarkId>({1}));
    m_api.OnBookmarksAttached(groupInfos);
  }
  runTest(query, kml::MarkGroupId(11), vector<kml::MarkId>({2, 1}));

  m_api.ResetBookmarksEngine();
  runTest(query, kml::MarkGroupId(11), {});
}
}  // namespace
}  // namespace search_api_tests
