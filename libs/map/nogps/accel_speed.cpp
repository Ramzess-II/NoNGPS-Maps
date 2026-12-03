#include "map/nogps/accel_speed.hpp"

#include "base/string_utils.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

namespace nogps
{
namespace
{
// The longest lag of the car speed, see SpeedLag.
int64_t constexpr kMaxLagMs = 3000;
// A part of the time the sensor may be silent for.
double constexpr kMinCoverage = 0.8;
// A direction along the car that is more vertical than this has no horizontal across.
double constexpr kMinHorizontalDirection = 0.5;
// The sums of the comparisons in Serialize().
size_t constexpr kSerializedValues = 21;
// And the sums of the turns, written when there are some.
size_t constexpr kSerializedValuesWithSide = kSerializedValues + 2;

double Dot(AccelSpeed::Vec3 const & a, AccelSpeed::Vec3 const & b)
{
  return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}
}  // namespace

void AccelSpeed::Reset()
{
  int64_t const lagMs = m_lagMs;
  *this = AccelSpeed(m_params);
  m_lagMs = lagMs;
}

void AccelSpeed::OnAccel(int64_t timeMs, Vec3 const & acceleration)
{
  bool const gap = m_lastAccelMs == 0 || timeMs < m_lastAccelMs || timeMs - m_lastAccelMs > m_params.m_maxAccelGapMs;
  if (gap)
    m_sliceCount = 0;
  // A sample tells about the time since the previous one.
  if (m_sliceCount == 0)
    m_sliceStartMs = gap ? timeMs : m_lastAccelMs;
  m_lastAccelMs = timeMs;
  for (size_t i = 0; i < 3; ++i)
    m_sliceSum[i] = (m_sliceCount == 0 ? 0 : m_sliceSum[i]) + acceleration[i];
  ++m_sliceCount;
  if (timeMs - m_sliceStartMs < m_params.m_sliceMs)
    return;

  Slice slice{timeMs, timeMs - m_sliceStartMs, {}};
  for (size_t i = 0; i < 3; ++i)
    slice.m_acceleration[i] = m_sliceSum[i] / m_sliceCount;
  m_slices.push_back(slice);
  m_sliceCount = 0;
  int64_t const keepMs =
      std::max(m_params.m_biasMs + m_params.m_carStepMs + 2000, m_params.m_maxStartMs + 1000) + kMaxLagMs;
  while (!m_slices.empty() && timeMs - m_slices.front().m_endMs > keepMs)
    m_slices.pop_front();
}

void AccelSpeed::OnRotation(int64_t timeMs, double angleRad, double dtSec)
{
  if (!m_turns.empty() && timeMs < m_turns.back().m_endMs)
  {
    m_turns.clear();
    m_turnDurationSec = m_turnAngleRad = 0;
  }
  m_turnAngleRad += angleRad;
  m_turnDurationSec += dtSec;
  if (m_turnDurationSec * 1000 < m_params.m_sliceMs)
    return;
  m_turns.push_back({timeMs, m_turnDurationSec, m_turnAngleRad});
  m_turnDurationSec = m_turnAngleRad = 0;
  int64_t const keepMs =
      std::max(m_params.m_biasMs + m_params.m_carStepMs + 2000, m_params.m_maxStartMs + 1000) + kMaxLagMs;
  while (!m_turns.empty() && timeMs - m_turns.front().m_endMs > keepMs)
    m_turns.pop_front();
}

void AccelSpeed::OnCarSpeed(int64_t timeMs, double speedMps)
{
  if (!m_speeds.empty() && (timeMs < m_lastSpeedMs || timeMs - m_lastSpeedMs > m_params.m_maxSpeedGapMs))
    m_speeds.clear();
  m_lastSpeedMs = timeMs;
  // Only the changes are kept.
  if (m_speeds.empty() || m_speeds.back().m_speedMps != speedMps)
    m_speeds.push_back({timeMs, speedMps});
  int64_t const keepMs = m_params.m_biasMs + m_params.m_carStepMs + 2000;
  // The speed before the kept time is the one of the last sample before it.
  while (m_speeds.size() > 1 && timeMs - m_speeds[1].m_timeMs > keepMs)
    m_speeds.pop_front();

  if (m_learning && (timeMs < m_lastLearnMs || timeMs - m_lastLearnMs >= m_params.m_learnIntervalMs))
  {
    m_lastLearnMs = timeMs;
    Learn(timeMs);
    LearnSide(timeMs);
  }
}

std::string AccelSpeed::Serialize() const
{
  std::string result;
  auto const add = [&result](double value)
  {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%s%.9g", result.empty() ? "" : ";", value);
    result += buf;
  };
  add(m_n);
  add(m_sumY);
  add(m_sumYY);
  for (double v : m_sumX)
    add(v);
  for (double v : m_sumXY)
    add(v);
  for (double v : m_sumXX)
    add(v);
  for (double v : {m_checkN, m_checkA, m_checkY, m_checkAY, m_checkAA, m_checkYY})
    add(v);
  if (m_sideXX > 0)
  {
    add(m_sideXY);
    add(m_sideXX);
  }
  return result;
}

bool AccelSpeed::Deserialize(std::string const & data)
{
  std::vector<double> values;
  for (auto const item : strings::Tokenize(data, ";"))
  {
    double value;
    if (!strings::to_double(item, value) || !std::isfinite(value))
      return false;
    values.push_back(value);
  }
  if ((values.size() != kSerializedValues && values.size() != kSerializedValuesWithSide) || values[0] < 0)
    return false;
  size_t i = 0;
  m_n = values[i++];
  m_sumY = values[i++];
  m_sumYY = values[i++];
  for (double & v : m_sumX)
    v = values[i++];
  for (double & v : m_sumXY)
    v = values[i++];
  for (double & v : m_sumXX)
    v = values[i++];
  for (double * v : {&m_checkN, &m_checkA, &m_checkY, &m_checkAY, &m_checkAA, &m_checkYY})
    *v = values[i++];
  m_sideXY = m_sideXX = 0;
  if (values.size() == kSerializedValuesWithSide)
  {
    m_sideXY = values[i++];
    m_sideXX = values[i++];
  }
  UpdateDirection();
  return true;
}

std::optional<double> AccelSpeed::CarSpeedAt(int64_t timeMs) const
{
  if (m_speeds.empty() || timeMs < m_speeds.front().m_timeMs || timeMs > m_lastSpeedMs)
    return {};
  auto it = std::upper_bound(m_speeds.begin(), m_speeds.end(), timeMs,
                             [](int64_t t, Speed const & speed) { return t < speed.m_timeMs; });
  return std::prev(it)->m_speedMps;
}

std::optional<AccelSpeed::Vec3> AccelSpeed::MeanAccel(int64_t fromMs, int64_t toMs) const
{
  Vec3 sum{};
  int64_t coveredMs = 0;
  for (auto it = m_slices.rbegin(); it != m_slices.rend() && it->m_endMs > fromMs; ++it)
  {
    int64_t const overlapMs = std::min(it->m_endMs, toMs) - std::max(it->m_endMs - it->m_durationMs, fromMs);
    if (overlapMs <= 0)
      continue;
    coveredMs += overlapMs;
    for (size_t i = 0; i < 3; ++i)
      sum[i] += it->m_acceleration[i] * overlapMs;
  }
  if (toMs <= fromMs || coveredMs < kMinCoverage * (toMs - fromMs))
    return {};
  for (double & v : sum)
    v /= coveredMs;
  return sum;
}

std::optional<double> AccelSpeed::GetBias(int64_t carTimeMs) const
{
  if (!m_hasDirection)
    return {};
  auto const now = CarSpeedAt(carTimeMs);
  if (!now)
    return {};
  // The car speed of now is the real one of the lag ago: its change over the time is the real acceleration
  // of the same time that ended the lag ago.
  for (int64_t ms = m_params.m_biasMs; ms >= m_params.m_minBiasMs; ms /= 2)
  {
    auto const before = CarSpeedAt(carTimeMs - ms);
    auto const accel = MeanAccel(carTimeMs - m_lagMs - ms, carTimeMs - m_lagMs);
    if (before && accel)
      return Dot(m_direction, *accel) - (*now - *before) * 1000 / ms;
  }
  return {};
}

void AccelSpeed::Learn(int64_t timeMs)
{
  auto const now = CarSpeedAt(timeMs);
  auto const before = CarSpeedAt(timeMs - m_params.m_carStepMs);
  auto const x = MeanAccel(timeMs - m_params.m_carStepMs - m_lagMs, timeMs - m_lagMs);
  if (!now || !before || !x)
    return;
  double const y = (*now - *before) * 1000 / m_params.m_carStepMs;
  if (std::fabs(y) < m_params.m_minCarAccelerationMps2)
    return;

  if (m_hasDirection)
  {
    double const a = Dot(m_direction, *x);
    double const keep = 1 - 1 / m_params.m_checkMemory;
    m_checkN = m_checkN * keep + 1;
    m_checkA = m_checkA * keep + a;
    m_checkY = m_checkY * keep + y;
    m_checkAY = m_checkAY * keep + a * y;
    m_checkAA = m_checkAA * keep + a * a;
    m_checkYY = m_checkYY * keep + y * y;
    // m_checkN only approaches m_checkMemory, so it is compared with a smaller number.
    if (IsDirectionKnown() && m_checkN >= m_params.m_minCheckSamples &&
        (GetRecentCorrelation() < m_params.m_movedCorrelation || GetRecentScale() < m_params.m_movedScale))
    {
      Forget();
      return;
    }
  }

  double const keep = 1 - 1 / m_params.m_memory;
  m_n = m_n * keep + 1;
  m_sumY = m_sumY * keep + y;
  m_sumYY = m_sumYY * keep + y * y;
  size_t k = 0;
  for (size_t i = 0; i < 3; ++i)
  {
    m_sumX[i] = m_sumX[i] * keep + (*x)[i];
    m_sumXY[i] = m_sumXY[i] * keep + (*x)[i] * y;
    for (size_t j = i; j < 3; ++j, ++k)
      m_sumXX[k] = m_sumXX[k] * keep + (*x)[i] * (*x)[j];
  }
  UpdateDirection();
}

void AccelSpeed::Forget()
{
  m_n = m_sumY = m_sumYY = 0;
  m_sumX.fill(0);
  m_sumXY.fill(0);
  m_sumXX.fill(0);
  m_checkN = m_checkA = m_checkY = m_checkAY = m_checkAA = m_checkYY = 0;
  m_sideXY = m_sideXX = 0;
  m_hasDirection = false;
  m_correlation = 0;
}

void AccelSpeed::UpdateDirection()
{
  m_hasDirection = false;
  m_correlation = 0;
  if (m_n < 2)
    return;
  double const meanY = m_sumY / m_n;
  double const varY = m_sumYY / m_n - meanY * meanY;
  Vec3 meanX;
  Vec3 cov;
  double norm = 0;
  for (size_t i = 0; i < 3; ++i)
  {
    meanX[i] = m_sumX[i] / m_n;
    cov[i] = m_sumXY[i] / m_n - meanX[i] * meanY;
    norm += cov[i] * cov[i];
  }
  norm = std::sqrt(norm);
  if (norm < 1e-9 || varY < 1e-9)
    return;
  // The sensor follows the car along the direction its acceleration changes together with the car speed in.
  for (size_t i = 0; i < 3; ++i)
    m_direction[i] = cov[i] / norm;
  double varAlong = 0;
  size_t k = 0;
  for (size_t i = 0; i < 3; ++i)
  {
    for (size_t j = i; j < 3; ++j, ++k)
    {
      double const c = m_sumXX[k] / m_n - meanX[i] * meanX[j];
      varAlong += (i == j ? 1 : 2) * c * m_direction[i] * m_direction[j];
    }
  }
  if (varAlong < 1e-9)
    return;
  m_hasDirection = true;
  m_correlation = norm / std::sqrt(varAlong * varY);
}

double AccelSpeed::GetRecentCorrelation() const
{
  if (m_checkN < 2)
    return 0;
  double const meanA = m_checkA / m_checkN;
  double const meanY = m_checkY / m_checkN;
  double const varA = m_checkAA / m_checkN - meanA * meanA;
  double const varY = m_checkYY / m_checkN - meanY * meanY;
  if (varA < 1e-9 || varY < 1e-9)
    return 0;
  return (m_checkAY / m_checkN - meanA * meanY) / std::sqrt(varA * varY);
}

double AccelSpeed::GetRecentScale() const
{
  if (m_checkN < 2)
    return 0;
  double const meanA = m_checkA / m_checkN;
  double const meanY = m_checkY / m_checkN;
  double const varY = m_checkYY / m_checkN - meanY * meanY;
  if (varY < 1e-9)
    return 0;
  return (m_checkAY / m_checkN - meanA * meanY) / varY;
}

std::optional<double> AccelSpeed::GetAccelAlong(int64_t fromMs, int64_t toMs) const
{
  if (!IsDirectionKnown())
    return {};
  auto const accel = MeanAccel(fromMs, toMs);
  if (!accel)
    return {};
  return Dot(m_direction, *accel);
}

std::optional<AccelSpeed::Vec3> AccelSpeed::GetAcrossAxis() const
{
  if (!IsDirectionKnown())
    return {};
  // The horizontal axes are the first two: across is the horizontal part of the direction turned by 90 degrees.
  double const norm = std::hypot(m_direction[0], m_direction[1]);
  if (norm < kMinHorizontalDirection)
    return {};
  return Vec3{-m_direction[1] / norm, m_direction[0] / norm, 0};
}

std::optional<double> AccelSpeed::GetAccelAcross(int64_t fromMs, int64_t toMs) const
{
  auto const axis = GetAcrossAxis();
  if (!axis)
    return {};
  auto const accel = MeanAccel(fromMs, toMs);
  if (!accel)
    return {};
  return Dot(*axis, *accel);
}

std::optional<AccelSpeed::TurnSample> AccelSpeed::SampleTurn(Turn const & turn, Vec3 const & acrossAxis) const
{
  int64_t const durationMs = static_cast<int64_t>(turn.m_durationSec * 1000);
  auto const accel = MeanAccel(turn.m_endMs - durationMs, turn.m_endMs);
  // The car speed that is the real one of the turn is reported the lag after it.
  auto const speed = CarSpeedAt(turn.m_endMs - durationMs / 2 + m_lagMs);
  if (!accel || !speed)
    return {};
  return TurnSample{Dot(acrossAxis, *accel), turn.m_angleRad / turn.m_durationSec, *speed};
}

std::optional<AccelSpeed::SidePull> AccelSpeed::GetSidePull(int64_t fromMs, int64_t toMs) const
{
  auto const axis = GetAcrossAxis();
  if (!axis)
    return {};
  SidePull sum;
  for (auto it = m_turns.rbegin(); it != m_turns.rend() && it->m_endMs > fromMs; ++it)
  {
    if (it->m_endMs > toMs)
      continue;
    auto const sample = SampleTurn(*it, *axis);
    if (!sample)
      continue;
    sum.m_acrossAngle += sample->m_across * it->m_angleRad;
    sum.m_angle += it->m_angleRad;
    sum.m_expected += sample->m_speedMps * sample->m_rateRadPerSec * it->m_angleRad;
  }
  return sum;
}

void AccelSpeed::LearnSide(int64_t timeMs)
{
  int64_t const readyMs = GetSidePullReadyMs();
  int64_t const fromMs = std::max(m_sideLearnedMs, readyMs - kMaxLagMs);
  m_sideLearnedMs = std::max(m_sideLearnedMs, readyMs);
  auto const axis = GetAcrossAxis();
  // A maneuvering car drives backwards too, and its speed has no sign.
  if (!axis || !m_learning || readyMs <= fromMs)
    return;
  for (auto const & turn : m_turns)
  {
    if (turn.m_endMs <= fromMs || turn.m_endMs > readyMs)
      continue;
    auto const sample = SampleTurn(turn, *axis);
    if (!sample || sample->m_speedMps < m_params.m_sideMinSpeedMps ||
        std::fabs(sample->m_rateRadPerSec) < m_params.m_sideMinRateRadPerSec)
    {
      continue;
    }
    double const keep = 1 - turn.m_durationSec / m_params.m_sideMemorySec;
    double const x = sample->m_speedMps * sample->m_rateRadPerSec;
    m_sideXY = m_sideXY * keep + x * sample->m_across * turn.m_durationSec;
    m_sideXX = m_sideXX * keep + x * x * turn.m_durationSec;
  }
}

std::optional<double> AccelSpeed::GetSideScale() const
{
  if (m_sideXX < m_params.m_sideMinWeight)
    return {};
  double const scale = m_sideXY / m_sideXX;
  if (std::fabs(scale) < m_params.m_sideMinScale || std::fabs(scale) > m_params.m_sideMaxScale)
    return {};
  return scale;
}

std::optional<AccelSpeed::Vec3> AccelSpeed::GetDirection() const
{
  if (!m_hasDirection)
    return {};
  return m_direction;
}

bool AccelSpeed::IsDirectionKnown() const
{
  return m_hasDirection && m_n >= m_params.m_minSamples && m_correlation >= m_params.m_minCorrelation;
}

bool AccelSpeed::IsUsable() const
{
  if (!IsDirectionKnown() || m_checkN < m_params.m_minCheckSamples ||
      GetRecentCorrelation() < m_params.m_minRecentCorrelation)
  {
    return false;
  }
  double const scale = GetRecentScale();
  return scale >= m_params.m_minRecentScale && scale <= m_params.m_maxRecentScale;
}

std::optional<double> AccelSpeed::GetGain(int64_t nowMs) const
{
  if (!IsUsable() || nowMs < m_lastSpeedMs || nowMs - m_lastSpeedMs > m_params.m_maxSpeedGapMs)
    return {};
  auto const bias = GetBias(m_lastSpeedMs);
  auto const accel = MeanAccel(nowMs - m_lagMs, nowMs);
  if (!bias || !accel)
    return {};
  double const lagSec = m_lagMs / 1000.0;
  double const limit = m_params.m_maxAccelerationMps2 * lagSec;
  return std::clamp((Dot(m_direction, *accel) - *bias) * lagSec, -limit, limit);
}

std::optional<AccelSpeed::Start> AccelSpeed::FindStart(int64_t fromMs, int64_t toMs, double speedMps,
                                                       double standAccel) const
{
  if (!IsUsable() || speedMps < 2 * m_params.m_startSpeedMps)
    return {};
  fromMs = std::max(fromMs, toMs - m_params.m_maxStartMs);
  double speed = speedMps;
  double distanceM = 0;
  // The sensor is summed back to this time.
  int64_t summedFromMs = toMs;
  for (auto it = m_slices.rbegin(); it != m_slices.rend(); ++it)
  {
    int64_t const sliceFromMs = it->m_endMs - it->m_durationMs;
    if (sliceFromMs >= toMs)
      continue;
    int64_t const sliceToMs = std::min(it->m_endMs, toMs);
    if (summedFromMs - sliceToMs > m_params.m_maxAccelGapMs || sliceToMs <= fromMs)
      return {};
    double const dtSec = (sliceToMs - sliceFromMs) / 1000.0;
    double const accel = Dot(m_direction, it->m_acceleration) - standAccel;
    double const before = speed - accel * dtSec;
    if (before <= m_params.m_startSpeedMps)
    {
      // It has reached the slower speed within the slice, and that speed at the mean acceleration since 0.
      double const startSpeed = m_params.m_startSpeedMps;
      double const drivenSec = (speed - startSpeed) / accel;
      double const reachedSec = (toMs - sliceToMs) / 1000.0 + drivenSec;
      double const startSec = reachedSec * startSpeed / (speedMps - startSpeed);
      distanceM += (speed + startSpeed) / 2 * drivenSec + startSpeed * startSec / 2;
      return Start{toMs - static_cast<int64_t>((reachedSec + startSec) * 1000), distanceM};
    }
    distanceM += (speed + before) / 2 * dtSec;
    speed = before;
    summedFromMs = sliceFromMs;
  }
  return {};
}
}  // namespace nogps
