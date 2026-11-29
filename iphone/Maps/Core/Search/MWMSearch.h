#import "MWMSearchObserver.h"
#import "SearchItemType.h"

NS_ASSUME_NONNULL_BEGIN

typedef NS_ENUM(NSUInteger, SearchTextSource) {
  SearchTextSourceTypedText,
  SearchTextSourceCategory,
  SearchTextSourceHistory,
  SearchTextSourceSuggestion,
  SearchTextSourceDeeplink
};

typedef NS_ENUM(NSUInteger, SearchMode) {
  SearchModeEverywhere,
  SearchModeViewport,
  SearchModeEverywhereAndViewport
};

@class SearchResult;
@class SearchQuery;

@protocol SearchManager

+ (void)addObserver:(id<MWMSearchObserver>)observer;
+ (void)removeObserver:(id<MWMSearchObserver>)observer;

+ (void)saveQuery:(SearchQuery *)query;
// Returns NO if no search has started, e.g. for a debug command.
+ (BOOL)searchQuery:(SearchQuery *)query;

+ (void)showResultAtIndex:(NSUInteger)index;
// Writes the trip log tap line of a result that opens no place page: one picked as a route point, or a
// suggestion, logged before it starts a new search.
+ (void)logResultTapAtIndex:(NSUInteger)index;
// Applies the search results viewport policy, see Framework::UpdateViewport().
+ (void)updateViewportWithResults;
+ (SearchMode)searchMode;
+ (void)setSearchMode:(SearchMode)mode;

+ (NSArray<SearchResult *> *)getResults;
// The ids of the user's bookmarks that match the query, at most three, nearest first. They go above the results.
+ (NSArray<NSNumber *> *)getBookmarkMatchIds;

+ (void)clear;
@end

NS_SWIFT_NAME(Search)
@interface MWMSearch : NSObject <SearchManager>

+ (SearchItemType)resultTypeWithRow:(NSUInteger)row;
+ (NSUInteger)containerIndexWithRow:(NSUInteger)row;
+ (SearchResult *)resultWithContainerIndex:(NSUInteger)index;

+ (NSUInteger)suggestionsCount;
+ (NSUInteger)resultsCount;
+ (NSString *)query;

- (instancetype)init __attribute__((unavailable("call +manager instead")));
- (instancetype)copy __attribute__((unavailable("call +manager instead")));
- (instancetype)copyWithZone:(NSZone *)zone __attribute__((unavailable("call +manager instead")));
+ (instancetype)allocWithZone:(struct _NSZone *)zone __attribute__((unavailable("call +manager instead")));
+ (instancetype)new __attribute__((unavailable("call +manager instead")));

@end

NS_ASSUME_NONNULL_END
