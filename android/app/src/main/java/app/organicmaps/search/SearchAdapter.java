package app.organicmaps.search;

import android.content.Context;
import android.content.res.Resources;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;
import android.widget.ImageView;
import android.widget.TextView;
import androidx.annotation.AttrRes;
import androidx.annotation.NonNull;
import androidx.annotation.Nullable;
import androidx.core.content.ContextCompat;
import androidx.recyclerview.widget.RecyclerView;
import app.organicmaps.R;
import app.organicmaps.sdk.bookmarks.data.BookmarkCategory;
import app.organicmaps.sdk.bookmarks.data.BookmarkInfo;
import app.organicmaps.sdk.bookmarks.data.BookmarkManager;
import app.organicmaps.sdk.search.SearchEngine;
import app.organicmaps.sdk.search.SearchResult;
import app.organicmaps.util.Graphics;
import app.organicmaps.util.ThemeUtils;
import app.organicmaps.util.UiUtils;
import java.util.ArrayList;
import java.util.HashSet;
import java.util.List;
import java.util.Set;

class SearchAdapter extends RecyclerView.Adapter<SearchAdapter.SearchDataViewHolder>
{
  // View types besides SearchResult.TYPE_*.
  private static final int TYPE_BOOKMARK = 10;
  private static final int TYPE_SECTION = 11;
  private static final int TYPE_MORE = 12;

  // A row of the list. The list is the bookmarks section, then the results without the folded branches, a "+N more"
  // row after a result whose branches are folded.
  private static final class Row
  {
    final int type;
    @Nullable
    final SearchResult result;
    // The index of the result in the native results, the number of the folded branches for TYPE_MORE.
    final int index;
    final long bookmarkId;

    Row(int type, @Nullable SearchResult result, int index, long bookmarkId)
    {
      this.type = type;
      this.result = result;
      this.index = index;
      this.bookmarkId = bookmarkId;
    }
  }

  private final SearchFragment mSearchFragment;
  @Nullable
  private SearchResult[] mResults;
  @NonNull
  private long[] mBookmarkIds = new long[0];
  // The results whose folded branches the user has opened, by foldKey().
  @NonNull
  private final Set<String> mExpanded = new HashSet<>();
  @NonNull
  private List<Row> mRows = new ArrayList<>();

  static abstract class SearchDataViewHolder extends RecyclerView.ViewHolder
  {
    SearchDataViewHolder(@NonNull View itemView)
    {
      super(itemView);
    }

    abstract void bind(@NonNull Row row);
  }

  private static abstract class BaseResultViewHolder extends SearchDataViewHolder
  {
    SearchResult mResult;
    // Index within the native search results
    int mOrder;

    BaseResultViewHolder(@NonNull View view)
    {
      super(view);
      if (view instanceof TextView)
      {
        int tintAttr = getTintAttr();
        if (tintAttr != 0)
          Graphics.tint((TextView) view, tintAttr);
      }
      view.setOnClickListener(v -> processClick(mResult, mOrder));
    }

    @Override
    void bind(@NonNull Row row)
    {
      mResult = row.result;
      mOrder = row.index;
      final TextView titleView = getTitleView();

      if (titleView != null)
        titleView.setText(mResult.getFormattedTitle(titleView.getContext()));
    }

    @AttrRes
    int getTintAttr()
    {
      return androidx.appcompat.R.attr.colorAccent;
    }

    abstract TextView getTitleView();

    abstract void processClick(SearchResult result, int order);
  }

  private class SuggestViewHolder extends BaseResultViewHolder
  {
    SuggestViewHolder(@NonNull View view)
    {
      super(view);
    }

    @Override
    TextView getTitleView()
    {
      return (TextView) itemView;
    }

    @Override
    void processClick(SearchResult result, int order)
    {
      SearchEngine.INSTANCE.logResultTap(order);
      mSearchFragment.setQuery(result.suggestion, result.type == SearchResult.TYPE_PURE_SUGGEST);
    }
  }

  private class ResultViewHolder extends BaseResultViewHolder
  {
    @NonNull
    final View mFrame;
    @NonNull
    final TextView mName;
    @NonNull
    final TextView mOpen;
    @NonNull
    final TextView mDescription;
    @NonNull
    final TextView mRegion;
    @NonNull
    final TextView mDistance;

    @Override
    int getTintAttr()
    {
      return 0;
    }

    ResultViewHolder(@NonNull View view)
    {
      super(view);
      mFrame = view;
      mName = view.findViewById(R.id.title);
      mOpen = view.findViewById(R.id.open);
      mDescription = view.findViewById(R.id.description);
      mRegion = view.findViewById(R.id.region);
      mDistance = view.findViewById(R.id.distance);
    }

    @Override
    TextView getTitleView()
    {
      return mName;
    }

    @Override
    void bind(@NonNull Row row)
    {
      super.bind(row);
      setBackground();

      formatOpeningHours(mResult);
      UiUtils.setTextAndHideIfEmpty(mDescription, mResult.description.description);
      mRegion.setText(mResult.getFormattedAddress(mRegion.getContext()));
      UiUtils.setTextAndHideIfEmpty(mDistance, mResult.description.distance.toString(mFrame.getContext()));
    }

    private void formatOpeningHours(SearchResult result)
    {
      final Resources resources = mSearchFragment.getResources();

      switch (result.description.openNow)
      {
      case SearchResult.OPEN_NOW_YES ->
      {
        if (result.description.minutesUntilClosed < 60) // less than 1 hour
        {
          final String time = result.description.minutesUntilClosed + " " + resources.getString(R.string.minute);
          final String string = resources.getString(R.string.closes_in, time);

          UiUtils.setTextAndShow(mOpen, string);
          mOpen.setTextColor(ContextCompat.getColor(mSearchFragment.getContext(), R.color.base_yellow));
        }
        else
        {
          UiUtils.setTextAndShow(mOpen, resources.getString(R.string.editor_time_open));
          mOpen.setTextColor(ContextCompat.getColor(mSearchFragment.getContext(), R.color.base_green));
        }
      }
      case SearchResult.OPEN_NOW_NO ->
      {
        if (result.description.minutesUntilOpen < 60) // less than 1 hour
        {
          final String time = result.description.minutesUntilOpen + " " + resources.getString(R.string.minute);
          final String string = resources.getString(R.string.opens_in, time);

          UiUtils.setTextAndShow(mOpen, string);
          mOpen.setTextColor(ContextCompat.getColor(mSearchFragment.getContext(), R.color.base_red));
        }
        else
        {
          UiUtils.setTextAndShow(mOpen, resources.getString(R.string.closed));
          mOpen.setTextColor(ContextCompat.getColor(mSearchFragment.getContext(), R.color.base_red));
        }
      }
      default -> UiUtils.hide(mOpen);
      }
    }

    private void setBackground()
    {
      final Context context = mSearchFragment.requireActivity();
      final int itemBg = ThemeUtils.getResource(context, R.attr.clickableBackground);
      mFrame.setBackgroundResource(itemBg);
    }

    @Override
    void processClick(SearchResult result, int order)
    {
      mSearchFragment.showSingleResultOnMap(result, order);
    }
  }

  private class BookmarkViewHolder extends SearchDataViewHolder
  {
    private final ImageView mIcon;
    private final TextView mName;
    private final TextView mSubtitle;
    private long mBookmarkId;

    BookmarkViewHolder(@NonNull View view)
    {
      super(view);
      UiUtils.hide(view.findViewById(R.id.more));
      mIcon = view.findViewById(R.id.iv__bookmark_color);
      mName = view.findViewById(R.id.tv__bookmark_name);
      mSubtitle = view.findViewById(R.id.tv__bookmark_distance);
      // The row is the touch target, the icon only shows the color.
      mIcon.setClickable(false);
      mIcon.setBackground(null);
      mIcon.setContentDescription(null);
      mIcon.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
      view.setOnClickListener(v -> mSearchFragment.onBookmarkClick(mBookmarkId));
    }

    @Override
    void bind(@NonNull Row row)
    {
      mBookmarkId = row.bookmarkId;
      final BookmarkInfo info = BookmarkManager.INSTANCE.getBookmarkInfo(mBookmarkId);
      if (info == null)
        return;
      mName.setText(info.getName());
      final BookmarkCategory category = BookmarkManager.INSTANCE.getCategoryById(info.getCategoryId());
      UiUtils.setTextAndHideIfEmpty(mSubtitle, category == null ? "" : category.getName());
      mIcon.setImageDrawable(SearchBookmarksAdapter.icon(info, itemView.getContext()));
    }
  }

  private static class SectionViewHolder extends SearchDataViewHolder
  {
    SectionViewHolder(@NonNull View view)
    {
      super(view);
    }

    @Override
    void bind(@NonNull Row row)
    {
      ((TextView) itemView).setText(R.string.bookmarks);
    }
  }

  private class MoreViewHolder extends SearchDataViewHolder
  {
    private Row mRow;

    MoreViewHolder(@NonNull View view)
    {
      super(view);
      view.setOnClickListener(v -> expand(mRow));
    }

    @Override
    void bind(@NonNull Row row)
    {
      mRow = row;
      ((TextView) itemView).setText(itemView.getContext().getString(R.string.nogps_search_more, row.index));
    }
  }

  SearchAdapter(SearchFragment fragment)
  {
    mSearchFragment = fragment;
  }

  // The same result of the next batch of the same search has the same key.
  @NonNull
  private static String foldKey(@NonNull SearchResult result)
  {
    return result.name + "|" + result.lat + "|" + result.lon;
  }

  private void expand(@NonNull Row more)
  {
    mExpanded.add(foldKey(more.result));
    rebuildRows();
    notifyDataSetChanged();
  }

  private void rebuildRows()
  {
    final List<Row> rows = new ArrayList<>();
    if (mBookmarkIds.length > 0)
    {
      rows.add(new Row(TYPE_SECTION, null, 0, 0));
      for (long id : mBookmarkIds)
        rows.add(new Row(TYPE_BOOKMARK, null, 0, id));
    }
    if (mResults != null)
    {
      boolean headExpanded = false;
      for (int i = 0; i < mResults.length; i++)
      {
        final SearchResult result = mResults[i];
        final boolean isResult = result.type == SearchResult.TYPE_RESULT;
        if (isResult && result.description.folded)
        {
          // A folded branch follows its shown result; it is hidden until the user opens them.
          if (headExpanded)
            rows.add(new Row(SearchResult.TYPE_RESULT, result, i, 0));
          continue;
        }
        rows.add(new Row(result.type, result, i, 0));
        headExpanded = isResult && mExpanded.contains(foldKey(result));
        if (isResult && result.description.foldedCount > 0 && !headExpanded)
          rows.add(new Row(TYPE_MORE, result, result.description.foldedCount, 0));
      }
    }
    mRows = rows;
  }

  @NonNull
  @Override
  public SearchDataViewHolder onCreateViewHolder(@NonNull ViewGroup parent, int viewType)
  {
    final LayoutInflater inflater = LayoutInflater.from(parent.getContext());

    return switch (viewType)
    {
      case SearchResult.TYPE_SUGGEST, SearchResult.TYPE_PURE_SUGGEST ->
        new SuggestViewHolder(inflater.inflate(R.layout.item_search_suggest, parent, false));
      case SearchResult.TYPE_RESULT ->
        new ResultViewHolder(inflater.inflate(R.layout.item_search_result, parent, false));
      case TYPE_BOOKMARK -> new BookmarkViewHolder(inflater.inflate(R.layout.item_bookmark, parent, false));
      case TYPE_SECTION -> new SectionViewHolder(inflater.inflate(R.layout.item_bookmark_section_title, parent, false));
      case TYPE_MORE -> new MoreViewHolder(inflater.inflate(R.layout.item_search_more, parent, false));
      default -> throw new IllegalArgumentException("Unhandled view type given");
    };
  }

  @Override
  public void onBindViewHolder(@NonNull SearchDataViewHolder holder, int position)
  {
    holder.bind(mRows.get(position));
  }

  @Override
  public int getItemViewType(int position)
  {
    return mRows.get(position).type;
  }

  @Override
  public long getItemId(int position)
  {
    return position;
  }

  @Override
  public int getItemCount()
  {
    return mRows.size();
  }

  public void clear()
  {
    mExpanded.clear();
    mBookmarkIds = new long[0];
    refreshData(null);
  }

  void refreshData(@Nullable SearchResult[] results)
  {
    mResults = results;
    rebuildRows();
    notifyDataSetChanged();
  }

  // The user's bookmarks that match the query, shown above the results.
  void setBookmarks(@NonNull long[] bookmarkIds)
  {
    mBookmarkIds = bookmarkIds;
    rebuildRows();
    notifyDataSetChanged();
  }
}
