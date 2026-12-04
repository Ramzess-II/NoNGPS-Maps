package app.organicmaps.sdk.location;

import androidx.annotation.NonNull;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.Objects;

/**
 * The route as the two phones on one box share it: the points, not the line. See nogps::PeerRouteState.
 */
public final class PeerRouteState
{
  /**
   * The order is that of nogps::RouteMode.
   */
  public enum Mode
  {
    ENDED,
    PLANNED,
    NAVIGATING
  }

  public static final class Point
  {
    public final double mLat;
    public final double mLon;
    @NonNull
    public final String mName;

    public Point(double lat, double lon, @NonNull String name)
    {
      mLat = lat;
      mLon = lon;
      mName = name;
    }

    @Override
    public boolean equals(Object o)
    {
      return o instanceof Point p && p.mLat == mLat && p.mLon == mLon && p.mName.equals(mName);
    }

    @Override
    public int hashCode()
    {
      return Objects.hash(mLat, mLon, mName);
    }
  }

  @NonNull
  public final Mode mMode;
  /**
   * routing::RouterType as a number.
   */
  public final int mRouter;
  /**
   * The first point is the start. Otherwise the start is the position of the phone that gets the state.
   */
  public final boolean mStartPoint;
  @NonNull
  public final List<Point> mPoints;

  public PeerRouteState(@NonNull Mode mode, int router, boolean startPoint, @NonNull List<Point> points)
  {
    mMode = mode;
    mRouter = router;
    mStartPoint = startPoint;
    mPoints = points;
  }

  /**
   * From what the core passes: the parallel arrays of the points.
   */
  @NonNull
  static PeerRouteState fromNative(int mode, int router, boolean startPoint, @NonNull double[] lats,
                                   @NonNull double[] lons, @NonNull String[] names)
  {
    final List<Point> points = new ArrayList<>(lats.length);
    for (int i = 0; i < lats.length; ++i)
      points.add(new Point(lats[i], lons[i], names[i]));
    return new PeerRouteState(Mode.values()[mode], router, startPoint, points);
  }

  public void share()
  {
    final int n = mPoints.size();
    final double[] lats = new double[n];
    final double[] lons = new double[n];
    final String[] names = new String[n];
    for (int i = 0; i < n; ++i)
    {
      lats[i] = mPoints.get(i).mLat;
      lons[i] = mPoints.get(i).mLon;
      names[i] = mPoints.get(i).mName;
    }
    NoGps.nativeShareRoute(mMode.ordinal(), mRouter, mStartPoint, lats, lons, names);
  }

  @Override
  public boolean equals(Object o)
  {
    return o instanceof PeerRouteState s && s.mMode == mMode && s.mRouter == mRouter && s.mStartPoint == mStartPoint
 && s.mPoints.equals(mPoints);
  }

  @Override
  public int hashCode()
  {
    return Objects.hash(mMode, mRouter, mStartPoint, mPoints);
  }

  @NonNull
  @Override
  public String toString()
  {
    return mMode + " router=" + mRouter + " start=" + mStartPoint + " " + Arrays.toString(mPoints.toArray());
  }
}
