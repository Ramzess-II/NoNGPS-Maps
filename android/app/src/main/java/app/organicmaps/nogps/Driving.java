package app.organicmaps.nogps;

import androidx.annotation.NonNull;
import app.organicmaps.R;
import app.organicmaps.sdk.location.NoGps;
import java.text.DateFormat;
import java.util.ArrayList;
import java.util.Date;
import java.util.List;
import java.util.Locale;

/**
 * What the Profile screen shows of how the driver drives: the score by the speeding and the trips it comes from.
 */
public final class Driving
{
  // The rated driving the score is shown from, as SpeedingMeter::kScoreMinKm.
  public static final int MIN_KM = 20;

  private Driving() {}

  /**
   * The score 0..100 as stars: 0 to 5 in steps of a half, 85 is 4.5 and 43 is 2.
   */
  public static double stars(int score)
  {
    return Math.round(score / 10.0) / 2.0;
  }

  /**
   * The stars as text: a full star each, a half as "½", the rest empty, always five places.
   */
  @NonNull
  public static String starsText(int score)
  {
    final int halves = (int) Math.round(stars(score) * 2);
    final StringBuilder text = new StringBuilder(5);
    for (int i = 0; i < 5; ++i)
      text.append(halves >= 2 * i + 2 ? '★' : halves == 2 * i + 1 ? '½' : '☆');
    return text.toString();
  }

  /**
   * What a screen reader says for the stars.
   */
  @NonNull
  public static String starsLabel(@NonNull Sprints.Text text, int score)
  {
    return text.get(R.string.nogps_driving_stars, String.format(Locale.getDefault(), "%.1f", stars(score)));
  }

  /**
   * The rows of the Driving section. Before there is enough rated driving the score is not shown, only the note.
   *
   * @return the rows, empty for the note: see {@link #note}.
   */
  @NonNull
  public static List<Profile.Row> rows(@NonNull Sprints.Text text, @NonNull NoGps.DrivingRating rating)
  {
    final List<Profile.Row> rows = new ArrayList<>(5);
    if (!rating.enough)
      return rows;
    rows.add(new Profile.Row(text.get(R.string.nogps_driving_score), starsText(rating.score)));
    rows.add(new Profile.Row(text.get(R.string.nogps_driving_distance),
                             text.get(R.string.nogps_driving_km, Math.round(rating.ratedKm))));
    final int[] bands = {R.string.nogps_driving_band1, R.string.nogps_driving_band2, R.string.nogps_driving_band3};
    for (int i = 0; i < bands.length; ++i)
      rows.add(new Profile.Row(text.get(bands[i]), String.valueOf(rating.bandCounts[i])));
    return rows;
  }

  /**
   * The note under the section while the score is not shown.
   */
  @NonNull
  public static String note(@NonNull Sprints.Text text)
  {
    return text.get(R.string.nogps_driving_not_enough, MIN_KM);
  }

  /**
   * A trip of the list: the date and the rated driving with the episodes, then its stars.
   */
  @NonNull
  public static Profile.Row tripRow(@NonNull Sprints.Text text, @NonNull DateFormat dateFormat,
                                    @NonNull NoGps.SpeedingTrip trip)
  {
    final String title = dateFormat.format(new Date(trip.unixTimeMs)) + "\n"
                       + text.get(R.string.nogps_driving_trip_detail, Math.round(trip.ratedKm), trip.bandCounts[0],
                                  trip.bandCounts[1], trip.bandCounts[2]);
    return new Profile.Row(title, starsText(trip.score));
  }
}
