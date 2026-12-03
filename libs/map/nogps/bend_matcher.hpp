#pragma once

#include "map/nogps/roads.hpp"

#include "geometry/latlon.hpp"

#include <deque>
#include <optional>
#include <string>

namespace nogps
{
/// Finds how far the calculated position is ahead of the car or behind it along the road: the car turns where
/// the road bends, so the rotation measured by the gyroscope is compared with the shape of the road around the
/// position. Bends are much more frequent than turns at crossings, where the distance error is removed too.
/// Changing a lane rotates the car by a few degrees and back, it doesn't look like a bend.
class BendMatcher
{
public:
  struct Params
  {
    // The rotation of the car is compared with the road along this distance.
    double m_windowM = 150;
    double m_stepM = 5;
    // Both are averaged along this distance before they are compared: a lane change disappears, a long arc stays.
    // 0 compares them as they are.
    double m_smoothM = 0;
    // A straighter road tells nothing about the position along it.
    double m_minBendDeg = 20;
    // The shape of the road on the map is rough, a larger difference is another road, e.g. after a fork.
    double m_maxDiffDeg = 4;
    // The match is clear if the positions this far aside of the best one fit the road much worse, see kClearRatio.
    // On a roundabout or a long even bend they fit the same.
    double m_clearAsideM = 15;
    // The best fit is taken as no better than this when the places aside are compared with it: the map is not
    // exact. A gentle bend shifted by m_clearAsideM differs by a fraction of a degree.
    double m_minAsideDiffDeg = 1;
    // A larger rotation within the window is a turn at a crossing, not a bend of the road: the road walk can't take
    // the corner. A real bend of the road rotates the car by 20-45 degrees.
    double m_maxBendDeg = 60;
  };

  static double constexpr kClearRatio = 2;

  BendMatcher() = default;
  explicit BendMatcher(Params const & params) : m_params(params) {}

  double GetWindowM() const { return m_params.m_windowM; }

  /// Forgets the way driven: the car was moved to another road, or a turn at a crossing is not a bend.
  void Reset() { m_history.clear(); }

  /// \param yawDeltaDeg the clockwise rotation of the car measured by the gyroscope while it drove |distanceM|.
  void OnMotion(double yawDeltaDeg, double distanceM);

  /// \param position the calculated position on a road.
  /// \param bearingDeg where the car looks at.
  /// \param maxShiftM the largest error to look for.
  /// \param whyNot why the car has rotated by m_minBendDeg and the place is not known, for the log. Empty when
  /// the place is known, the car has rotated less or has driven less than the window.
  /// \returns how far the calculated position is ahead of the car along the road, negative if it is behind.
  /// Nothing if it is not known: the road is straight, or its shape doesn't tell the place clearly.
  std::optional<double> Match(Roads & roads, ms::LatLon const & position, double bearingDeg, double maxShiftM,
                              std::string * whyNot = nullptr) const;

  /// \returns how much the car has rotated clockwise while driving the last |distanceM|, nothing if it has driven
  /// less since the way was forgotten. |distanceM| is not longer than the window.
  std::optional<double> GetRotationDeg(double distanceM) const;

private:
  struct Sample
  {
    double m_odometerM;
    double m_yawDeg;
  };

  double YawAt(double odometerM) const;

  Params m_params;
  // The last window and a little more.
  std::deque<Sample> m_history;
  double m_odometerM = 0;
  double m_yawDeg = 0;
};
}  // namespace nogps
