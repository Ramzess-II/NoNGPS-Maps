#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace nogps
{
struct PeerPlace;
struct PeerRouteState;

/// What the sensor box knows about the car besides its speed. The box asks the car for the engine speed and
/// ELM327 for the voltage only while the car stands, not to delay the speed. -1 is unknown.
struct CarInfo
{
  /// \returns the voltage the box compares its own one with: of the control unit of the car, ELM327 clones
  /// show less. -1 if unknown.
  int GetReferenceMillivolts() const { return m_ecuMillivolts >= 0 ? m_ecuMillivolts : m_elmMillivolts; }

  std::optional<bool> m_engineRunning;
  int m_rpm = -1;
  // The voltage of the car in millivolts. The box measures it by itself all the time, ELM327 and the control unit
  // of the car are asked while the car stands.
  int m_boxMillivolts = -1;
  int m_elmMillivolts = -1;
  int m_ecuMillivolts = -1;
  // The voltage of the box differs too much from the car: the voltage divider of the box is wrong.
  bool m_voltageMismatch = false;
};

enum class SourceState
{
  Disconnected,
  Connecting,
  // The ELM327 adapter doesn't answer: it is not plugged in, switched off or broken.
  NoAdapter,
  // The sensor box is set up not to use ELM327.
  ObdDisabled,
  // The sensor box is connected, its ELM327 is being initialized or searches the protocol of the car.
  ObdConnecting,
  // ELM327 of the sensor box has a bus error or has stopped answering.
  ObdError,
  // Connected, but the car doesn't tell its speed (ignition off, protocol search).
  NoCarData,
  // The sensor box has gone after the engine was stopped: it switches its radio off to save the car battery.
  BoxSleeping,
  // The sensor box has switched itself off because the car battery was low: it comes back after it is unplugged.
  BoxBatteryLock,
  // The sensor box is connected and doesn't talk to the car with the engine stopped.
  ObdSleeping,
  Connected,
  // The sensor box takes a new firmware: it sends no data until it restarts with it.
  Updating,
};

enum class CalibrationState
{
  None,
  Calibrating,
  Done,
  // The phone or the car moved during the calibration.
  FailedMoving,
  // The sensor box has been moved in the car since its calibration.
  MountMoved,
  // The link to the sensor box was lost during the calibration, it is not connected again yet.
  LinkLost,
  // The sensor box couldn't measure or hasn't answered: the car may have stood still.
  Failed,
};

std::string DebugPrint(SourceState state);
std::string DebugPrint(CalibrationState state);

/// Where the inertial navigation takes the car movement from: the speed of the car and its rotation.
class MotionSource
{
public:
  class Listener
  {
  public:
    virtual ~Listener() = default;

    /// \param timeMs monotonic time the speed was measured at.
    virtual void OnSpeed(int speedKmh, int64_t timeMs) = 0;

    /// \param yawDeltaDeg the clockwise rotation of the car during |dtSec|, 0 while the source is not calibrated.
    /// \param timestampNs monotonic time of the end of the interval.
    virtual void OnMotion(double yawDeltaDeg, double dtSec, int64_t timestampNs) = 0;

    /// \param accel the acceleration of the source itself along its three fixed axes, m/s², if it has an
    /// accelerometer fixed in the car.
    virtual void OnSourceAccel(std::array<double, 3> const & /* accel */) {}

    /// A packet of the sensor box: how far the acceleration along `up` went from its mean during the packet, m/s².
    /// \param speedKmh the speed the car reports, -1 if it is not known.
    virtual void OnJolt(double /* joltMs2 */, int /* speedKmh */) {}

    /// The shake of the box (Data::m_shakePct) over the last kShakeLogMs, for the trip log.
    /// \param still the box tells that the car stands still.
    virtual void OnShake(std::vector<int> const & /* shakePct */, bool /* still */) {}

    /// The sensor box has told about itself: its identifier is the car, see CarStorage.
    virtual void OnBoxHeard(std::string const & /* id */, std::string const & /* firmware */) {}

    /// \returns the key the box of the car |id| was given to prove itself with, empty if it has none, see
    /// esp32::AuthProof(). |confirmed| tells that the box is known to have taken it: a key that was sent to the box
    /// without a reply, or the key of a car the user has forgotten, comes back unconfirmed.
    virtual std::string GetBoxAuthKey(std::string const & /* id */, bool & /* confirmed */) { return {}; }

    /// The box of the car |id| has taken a new key, or has proved itself with the one it had: it is kept with the car,
    /// |confirmed| as GetBoxAuthKey() returns it.
    virtual void OnBoxAuthKey(std::string const & /* id */, std::string const & /* key */, bool /* confirmed */) {}

    /// The values of the car read from the sensor box by their keys, empty if the box doesn't have one, see
    /// BoxCarValues.
    virtual void OnBoxCarValues(std::map<std::string, std::string> const & /* values */) {}

    /// The box has answered a write of a value of the car: |error| is empty if it keeps the value.
    virtual void OnBoxCarWritten(std::string const & /* key */, std::string const & /* value */,
                                 std::string const & /* error */)
    {}

    /// The box has answered FACTORY_RESET: |error| is empty if it has erased everything and restarts as new, else
    /// the error it gave.
    virtual void OnBoxFactoryReset(std::string const & /* error */) {}

    /// The box has removed this phone on its request: it doesn't connect to the box any more.
    virtual void OnThisPhoneRemoved() {}

    /// The box has answered ASSEMBLY_DONE: |error| is empty if it has erased everything and restarts as a new box, else
    /// the error it gave.
    virtual void OnBoxAssemblyDone(std::string const & /* error */) {}

    /// The assembly mode is on: a box is taken without a pairing or a proof and nothing of it is kept, see
    /// Engine::SetAssemblyMode().
    virtual bool IsAssemblyMode() const { return false; }

    /// The box has failed to prove itself and is refused until the link is made again, see Esp32Source::IsBoxRefused.
    /// Called once, and not again until a box has proved itself.
    virtual void OnBoxRefused() {}

    /// The journal of the box tells that the car drove without any phone: it lost the phones, and the car then
    /// stopped Esp32Source::kDroveWithoutPhoneMs or more after, see Esp32Source::OnEvent(). Told once for a journal.
    /// |distanceM| is the path of the car with no phone connected by the event DROVE of the box, 0 if the box
    /// (before the firmware that sends it) doesn't tell.
    virtual void OnBoxDroveWithoutPhone(double /* distanceM */) {}

    /// The other phone on the box has sent its place, carried to now, see PeerSync.
    virtual void OnPeerPlace(PeerPlace const & /* place */) {}

    /// The other phone on the box has changed the route, and all of its state has come, see PeerRoute. `senderName`
    /// is the name of the other phone, empty if the box doesn't tell it.
    virtual void OnPeerRoute(PeerRouteState const & /* state */, std::string const & /* senderName */) {}
    /// The switch "Share the route" is on: with it off this phone neither sends nor takes routes.
    virtual bool IsPeerRouteShared() const { return true; }
  };

  virtual ~MotionSource() = default;

  virtual void Start() = 0;
  virtual void Stop() = 0;

  virtual SourceState GetState() const = 0;

  /// \returns true if the rotation of the car is known: the gyroscope is zeroed and its position in the car is
  /// known.
  virtual bool IsCalibrated() const = 0;
  virtual CalibrationState GetCalibrationState() = 0;
  virtual int GetCalibrationProgressPercent() const = 0;

  /// Zeroes the gyroscope and finds where it looks in the car. The car must stand still for ~3 s.
  virtual void Calibrate() = 0;

  /// \returns the name of the device to show, empty for the phone.
  virtual std::string GetDeviceName() const = 0;

  /// \returns nothing if the source doesn't tell it: the phone, or the box that is not connected.
  virtual std::optional<CarInfo> GetCarInfo() const { return {}; }
};
}  // namespace nogps
