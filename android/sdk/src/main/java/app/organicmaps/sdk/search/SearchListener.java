package app.organicmaps.sdk.search;

import androidx.annotation.Keep;
import androidx.annotation.NonNull;

/**
 * Native search will return results via this interface.
 */
public interface SearchListener
{
  /**
   * @param results   Search results.
   * @param timestamp Timestamp of search request.
   */
  // Called by JNI.
  @Keep
  @SuppressWarnings("unused")
  default void onResultsUpdate(@NonNull SearchResult[] results, long timestamp)
  {}

  /**
   * @param timestamp Timestamp of search request.
   */
  // Called by JNI.
  @Keep
  @SuppressWarnings("unused")
  default void onResultsEnd(long timestamp)
  {}

  /**
   * The user's bookmarks that match the query of an interactive search with a list: at most three, nearest first.
   * An empty array when none matches. Called once the bookmarks search ends, before or after the results.
   * @param bookmarkIds Bookmark ids.
   * @param timestamp   Timestamp of search request.
   */
  // Called by JNI.
  @Keep
  @SuppressWarnings("unused")
  default void onBookmarkMatches(@NonNull long[] bookmarkIds, long timestamp)
  {}
}
