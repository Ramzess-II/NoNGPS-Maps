#pragma once

#include "map/bookmark_helpers.hpp"
#include "map/everywhere_search_params.hpp"
#include "map/viewport_search_callback.hpp"
#include "map/viewport_search_params.hpp"

#include "search/downloader_search_callback.hpp"
#include "search/engine.hpp"
#include "search/mode.hpp"
#include "search/query_saver.hpp"
#include "search/result.hpp"
#include "search/search_params.hpp"

#include "geometry/any_rect2d.hpp"
#include "geometry/point2d.hpp"
#include "geometry/rect2d.hpp"

#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

class DataSource;

namespace search
{
struct BookmarksSearchParams;
}  // namespace search

namespace storage
{
class CountryInfoGetter;
class Storage;
struct DownloaderSearchParams;
}  // namespace storage

namespace search
{
// The places the user opened from the search list. The search counts such a place nearer: its distance is divided by
// 1 + min(picks, kMaxPicks) * kPickBoost, at most 3.5 times. A pick older than kPickMaxAgeDays doesn't count; at most
// kMaxPickedPlaces are kept, the oldest dropped first. The list is a file on the phone, it goes nowhere else.
// A place is its feature (mwm name and index) and its point: after a map update the index can belong to another
// feature, whose point differs by more than kSamePlaceM, so the old pick is ignored. A result with no feature is
// matched by the point alone. Thread safe: picks come from the UI thread, the order is made on a search thread.
double constexpr kPickBoost = 0.5;
size_t constexpr kMaxPicks = 5;
int constexpr kPickMaxAgeDays = 90;
size_t constexpr kMaxPickedPlaces = 200;
double constexpr kSamePlaceM = 50.0;

class PickedPlaces
{
public:
  // |path| is the file of the list, empty keeps it in memory only.
  explicit PickedPlaces(std::string path = {});

  // |result| is a place of a Feature type.
  void Add(Result const & result, int64_t nowSec);
  // The divisor of the distance of |result|, 1 for a place not picked.
  double GetBoost(Result const & result, int64_t nowSec) const;
  void Clear();

private:
  struct Entry
  {
    std::string m_key;
    m2::PointD m_center;
    size_t m_picks = 0;
    int64_t m_lastSec = 0;
  };
  void Save() const;

  mutable std::mutex m_mutex;
  std::string m_path;
  std::vector<Entry> m_entries;
};
}  // namespace search

class SearchAPI
  : public search::DownloaderSearchCallback::Delegate
  , public search::ViewportSearchCallback::Delegate
{
public:
  struct Delegate
  {
    virtual ~Delegate() = default;

    virtual void RunUITask(std::function<void()> /* fn */) {}

    using ResultsIterT = search::Results::ConstIter;
    virtual void ShowViewportSearchResults(ResultsIterT begin, ResultsIterT end, bool clear) {}

    virtual void ClearViewportSearchResults() {}

    virtual std::optional<m2::PointD> GetCurrentPosition() const { return {}; }

    // The heading of the car in degrees clockwise from north, only while it drives.
    virtual std::optional<double> GetCarBearing() const { return {}; }

    // The point of a bookmark, none when it is gone.
    virtual std::optional<m2::PointD> GetBookmarkCenter(kml::MarkId /* id */) const { return {}; }

    virtual bool ParseSearchQueryCommand(search::SearchParams const & /* params */) { return false; }

    virtual m2::PointD GetMinDistanceBetweenResults() const { return {0, 0}; }
  };

  SearchAPI(DataSource & dataSource, storage::Storage const & storage, storage::CountryInfoGetter const & infoGetter,
            size_t numThreads, Delegate & delegate);
  virtual ~SearchAPI() = default;

  void OnViewportChanged(m2::RectD const & viewport);

  void InitAfterWorldLoaded() { m_engine.InitAfterWorldLoaded(); }

  // Search everywhere.
  bool SearchEverywhere(search::EverywhereSearchParams params);

  // Search in the viewport.
  bool SearchInViewport(search::ViewportSearchParams params);

  // Search for maps by countries or cities.
  bool SearchInDownloader(storage::DownloaderSearchParams params);

  // Search for bookmarks.
  bool SearchInBookmarks(search::BookmarksSearchParams params);

  // The bookmarks that match |query|, at most kTopBookmarks, nearest first from where the Everywhere list counts the
  // distance from. |onResults| gets them once the search ends, none when it found nothing. It is not called when a
  // newer bookmarks search or a cancel replaces this one.
  using OnTopBookmarks = std::function<void(std::vector<kml::MarkId> const &)>;
  bool SearchTopBookmarks(std::string query, OnTopBookmarks onResults);

  search::Engine & GetEngine() { return m_engine; }

  // When search in viewport is active or delayed, restarts search in
  // viewport. When |forceSearch| is false, request is skipped when it
  // is similar to the previous request in the current
  // search-in-viewport session.
  void PokeSearchInViewport(bool forceSearch = true);

  void CancelSearch(search::Mode mode);
  void CancelAllSearches();
  void ClearCaches() { return m_engine.ClearCaches(); }

  // *SearchCallback::Delegate overrides:
  void RunUITask(std::function<void()> fn) override;
  bool IsViewportSearchActive() const override;
  void ShowViewportSearchResults(search::Results::ConstIter begin, search::Results::ConstIter end, bool clear) override;

  std::list<search::QuerySaver::SearchRequest> const & GetLastSearchQueries() const { return m_searchQuerySaver.Get(); }
  void SaveSearchQuery(search::QuerySaver::SearchRequest const & query) { m_searchQuerySaver.Add(query); }
  void RemoveSearchQuery(std::string const & query) { m_searchQuerySaver.Remove(query); }
  void ClearSearchHistory()
  {
    m_searchQuerySaver.Clear();
    m_pickedPlaces.Clear();
  }

  void EnableIndexingOfBookmarksDescriptions(bool enable);

  void SetLocale(std::string const & locale);

  // By default all created bookmarks are saved in BookmarksProcessor
  // but we do not index them in an attempt to save time and memory.
  // This method must be used to enable or disable indexing all current and future
  // bookmarks belonging to |groupId|.
  void EnableIndexingOfBookmarkGroup(kml::MarkGroupId const & groupId, bool enable);

  // Returns the bookmarks search to its default, pre-launch state.
  // This includes dropping all bookmark data for created bookmarks (efficiently
  // calling OnBookmarksDeleted with all known bookmarks as an argument),
  // clearing the bookmark search index, and resetting all parameters to
  // their default values.
  void ResetBookmarksEngine();

  void OnBookmarksCreated(std::vector<BookmarkInfo> const & marks);
  void OnBookmarksUpdated(std::vector<BookmarkInfo> const & marks);
  void OnBookmarksDeleted(std::vector<kml::MarkId> const & marks);
  void OnBookmarksAttached(std::vector<BookmarkGroupInfo> const & groupInfos);
  void OnBookmarksDetached(std::vector<BookmarkGroupInfo> const & groupInfos);

  /// Writes the SEARCH tap line of the trip log for the result or suggestion the user has tapped in the Everywhere
  /// list, after the query line when the search has not ended yet. A list tap reaches it through
  /// Framework::SelectSearchResult, a suggestion tap from the bridge. The lines are not written when no Everywhere
  /// search has shown results.
  void LogSearchTap(search::Result const & result);

private:
  struct SearchIntent
  {
    search::SearchParams m_params;
    std::weak_ptr<search::ProcessorHandle> m_handle;
    bool m_isDelayed = false;
  };

  bool Search(search::SearchParams params, bool forceSearch);
  void Search(SearchIntent & intent);

  void SetViewportIfPossible(search::SearchParams & params);

  // Where the list counts the distance from: the position while it is on the screen, the middle of the screen
  // otherwise. |kind| is "mark", "center" or "none" for the trip log.
  std::optional<m2::PointD> GetPivot(std::optional<m2::PointD> const & position, char const *& kind) const;

  bool QueryMayBeSkipped(search::SearchParams const & prevParams, search::SearchParams const & currParams) const;

  DataSource & m_dataSource;
  storage::Storage const & m_storage;
  storage::CountryInfoGetter const & m_infoGetter;
  Delegate & m_delegate;

  // Declared before |m_engine|: its search threads read it until the engine joins them.
  search::PickedPlaces m_pickedPlaces;

  search::Engine m_engine;

  search::QuerySaver m_searchQuerySaver;

  // Descriptions of last search queries for different modes. May be
  // used for search requests skipping. This field is not guarded
  // because it must be used from the UI thread only.
  SearchIntent m_searchIntents[static_cast<size_t>(search::Mode::Count)];

  m2::RectD m_viewport;
  bool m_isViewportInitialized = false;

  // The last Everywhere search that ended with results, for the SEARCH tap line. UI thread only.
  struct EverywhereLog
  {
    std::optional<m2::PointD> m_pivot;
    size_t m_results = 0;
    size_t m_chars = 0;
    bool m_isCategory = false;
    char const * m_pivotKind = "none";
    bool m_queryLogged = false;
    std::string m_query;
  };
  void LogSearchQuery();
  std::optional<EverywhereLog> m_lastEverywhere;
  // The text of the query line written last, until the Everywhere search is cancelled (search closed or cleared):
  // iOS repeats a search after each map move, and a tap moves the map too, which is not a new query.
  std::string m_loggedQuery;
  // Bumped by each Everywhere search: a batch of a cancelled one arriving late is dropped.
  uint64_t m_everywhereId = 0;

  // Viewport search callback should be changed every time when SearchAPI::PokeSearchInViewport
  // is called and we need viewport search params to construct it.
  search::ViewportSearchParams m_viewportParams;

  // Same as the one in bookmarks::Processor. Duplicated here because
  // it is easier than obtaining the information about a group asynchronously
  // from |m_engine|.
  std::unordered_set<kml::MarkGroupId> m_indexableGroups;
};

namespace search
{
// Adjusts |viewport| to show the search results, keeping its rotation. Only the best matching results
// (with the minimum number of misprints) are taken into account:
// - one of them is already visible: nothing changes;
// - the nearest one is not far away: zooms out around the center (keeping the extents) to include it;
// - all of them are localized: shows all of them;
// - otherwise shows the top ranked one at its own scale.
// Returns true if |viewport| was changed.
bool AdjustViewportToSearchResults(Results const & results, m2::AnyRectD & viewport);

// Orders the found places by match quality, then nearest to |pivot| first, towns too. The tiers: the whole query
// matched the name with no misprint; every word matched with no misprint; the rest. A category request has no name
// to match: it is nearest first only. The suggestions and the coordinates and postcodes the user has typed stay
// first, in their order. The core weighs the distance little: a street of the same name in a bigger town far away is
// ranked above the near one.
// With the |bearingDeg| of a driving car (clockwise from north) a place behind it counts farther: its distance is
// multiplied by 1 + kBehindFactor * max(0, -cos(a)), a is the angle between the bearing and the way to the place.
// A place straight behind counts as twice as far, one to the side or ahead as far as it is.
// A place in |picked| (opened from search before) counts nearer, see kPickBoost; |nowSec| is the time for its ages.
double constexpr kBehindFactor = 1.0;
void OrderNearestFirst(m2::PointD const & pivot, bool isCategory, Results & results,
                       std::optional<double> bearingDeg = {}, PickedPlaces const * picked = nullptr,
                       int64_t nowSec = 0);

// Folds the branches of one brand of a category request into the nearest one. |results| are ordered nearest first
// (OrderNearestFirst). The first feature result of a brand stays shown and gets the count of the others; they are
// flagged folded and moved right after it, in their order, so the shown row and its branches go together. A result
// without a brand is never folded. The exact tag counts: "McDonald's" and "McDonalds" are two brands.
void FoldBranches(Results & results);

// The order of the Everywhere list: nearest first from the |pivot| when there is one, then the branches folded when
// the request is a category one. A name search is not folded.
void ArrangeEverywhere(std::optional<m2::PointD> const & pivot, bool isCategory, Results & results,
                       std::optional<double> bearingDeg = {}, PickedPlaces const * picked = nullptr,
                       int64_t nowSec = 0);

// At most this many bookmarks go on top of the Everywhere list.
size_t constexpr kTopBookmarks = 3;

// The nearest kTopBookmarks of |ids| to |pivot|, nearest first, the equally near ones in their order. Without a
// pivot, the first ones. |getCenter| gives the point of a bookmark, none when it is gone: such a bookmark is skipped.
std::vector<kml::MarkId> NearestBookmarks(std::optional<m2::PointD> const & pivot, std::vector<kml::MarkId> const & ids,
                                          std::function<std::optional<m2::PointD>(kml::MarkId)> const & getCenter);

// The fields of the SEARCH query line of the trip log after its head. The text of the query is not written, only its
// length |chars|. |pivot| is "mark" for the position, "center" for the middle of the screen, "none" for neither.
std::string FormatQueryLog(size_t chars, bool isCategory, size_t results, char const * pivot);

// The fields of the SEARCH tap line after its head: |result| is in |results| (as shown, after OrderNearestFirst)
// at place, |dist| is metres from |pivot|, -1 without one.
std::string FormatTapLog(Result const & result, size_t results, std::optional<m2::PointD> const & pivot);
}  // namespace search
