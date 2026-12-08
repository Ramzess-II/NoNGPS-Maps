#include "app/organicmaps/sdk/Framework.hpp"

#include "app/organicmaps/sdk/core/jni_helper.hpp"

#include "map/nogps/delegate.hpp"
#include "map/nogps/engine.hpp"

#include "geometry/mercator.hpp"

#include <array>
#include <memory>
#include <string>
#include <vector>

namespace
{
/// The navigation without GPS asks LocationHelper for the platform part.
class NoGpsJniDelegate : public nogps::Delegate
{
public:
  explicit NoGpsJniDelegate(jobject delegate) : m_delegate(jni::make_global_ref(delegate)) {}

  void StartMotionSensors(bool gyroscope) override
  {
    JNIEnv * env = jni::GetEnv();
    env->CallVoidMethod(*m_delegate, Method(env, "startMotionSensors", "(Z)V"), static_cast<jboolean>(gyroscope));
    jni::HandleJavaException(env);
  }

  void StopMotionSensors() override { CallVoid("stopMotionSensors"); }

  void Elm327Connect(std::string const & address) override
  {
    JNIEnv * env = jni::GetEnv();
    jni::TScopedLocalRef jAddress(env, jni::ToJavaString(env, address));
    env->CallVoidMethod(*m_delegate, Method(env, "elm327Connect", "(Ljava/lang/String;)V"), jAddress.get());
    jni::HandleJavaException(env);
  }

  void Elm327Write(std::string const & data) override { CallWithBytes("elm327Write", data); }

  void Elm327Close() override { CallVoid("elm327Close"); }

  void Esp32BleOpen() override { CallVoid("esp32BleOpen"); }

  void Esp32BleSend(std::string const & line) override { CallWithBytes("esp32BleSend", line); }

  void Esp32BleSendFirmware(std::string const & piece) override { CallWithBytes("esp32BleSendFirmware", piece); }

  void Esp32BleClose() override { CallVoid("esp32BleClose"); }

  std::string GetPhoneName() override
  {
    JNIEnv * env = jni::GetEnv();
    jni::TScopedLocalRef name(env,
                              env->CallObjectMethod(*m_delegate, Method(env, "getPhoneName", "()Ljava/lang/String;")));
    jni::HandleJavaException(env);
    return name.get() ? jni::ToNativeString(env, static_cast<jstring>(name.get())) : std::string();
  }

  void OnPeerRoute(nogps::PeerRouteState const & state, std::string const & senderName) override
  {
    JNIEnv * env = jni::GetEnv();
    auto const count = static_cast<jsize>(state.m_points.size());
    std::vector<double> lats, lons;
    std::vector<std::string> names;
    for (auto const & point : state.m_points)
    {
      lats.push_back(point.m_position.m_lat);
      lons.push_back(point.m_position.m_lon);
      names.push_back(point.m_name);
    }
    jni::TScopedLocalRef jLats(env, env->NewDoubleArray(count));
    jni::TScopedLocalRef jLons(env, env->NewDoubleArray(count));
    env->SetDoubleArrayRegion(static_cast<jdoubleArray>(jLats.get()), 0, count, lats.data());
    env->SetDoubleArrayRegion(static_cast<jdoubleArray>(jLons.get()), 0, count, lons.data());
    jni::TScopedLocalObjectArrayRef jNames(env, jni::ToJavaStringArray(env, names));
    jni::TScopedLocalRef jSender(env, jni::ToJavaString(env, senderName));
    env->CallVoidMethod(*m_delegate, Method(env, "onPeerRoute", "(IIZ[D[D[Ljava/lang/String;Ljava/lang/String;)V"),
                        static_cast<jint>(state.m_mode), static_cast<jint>(state.m_router),
                        static_cast<jboolean>(state.m_startPoint), jLats.get(), jLons.get(), jNames.get(),
                        jSender.get());
    jni::HandleJavaException(env);
  }

  void OnPosition(nogps::Fix const & fix) override
  {
    JNIEnv * env = jni::GetEnv();
    static jclass const noGpsClass = jni::GetGlobalClassRef(env, "app/organicmaps/sdk/location/NoGps");
    static jmethodID const createLocation =
        jni::GetStaticMethodID(env, noGpsClass, "createLocation", "(IDDFZFZFZDFJJ)Landroid/location/Location;");
    jni::TScopedLocalRef location(
        env,
        env->CallStaticObjectMethod(
            noGpsClass, createLocation, static_cast<jint>(fix.m_provider), fix.m_position.m_lat, fix.m_position.m_lon,
            static_cast<jfloat>(fix.m_accuracyM), static_cast<jboolean>(fix.m_bearingDeg.has_value()),
            static_cast<jfloat>(fix.m_bearingDeg.value_or(0)), static_cast<jboolean>(fix.m_speedMps.has_value()),
            static_cast<jfloat>(fix.m_speedMps.value_or(0)), static_cast<jboolean>(fix.m_altitudeM.has_value()),
            fix.m_altitudeM.value_or(0), static_cast<jfloat>(fix.m_altitudeAccuracyM.value_or(-1)),
            static_cast<jlong>(fix.m_timeMs), static_cast<jlong>(fix.m_unixTimeMs)));
    env->CallVoidMethod(*m_delegate, Method(env, "onPosition", "(Landroid/location/Location;)V"), location.get());
    jni::HandleJavaException(env);
  }

  void OnEvent(nogps::Event event) override
  {
    JNIEnv * env = jni::GetEnv();
    env->CallVoidMethod(*m_delegate, Method(env, "onEvent", "(I)V"), static_cast<jint>(event));
    jni::HandleJavaException(env);
  }

private:
  jmethodID Method(JNIEnv * env, char const * name, char const * signature) const
  {
    return jni::GetMethodID(env, *m_delegate, name, signature);
  }

  void CallVoid(char const * name)
  {
    JNIEnv * env = jni::GetEnv();
    env->CallVoidMethod(*m_delegate, Method(env, name, "()V"));
    jni::HandleJavaException(env);
  }

  void CallWithBytes(char const * name, std::string const & data)
  {
    JNIEnv * env = jni::GetEnv();
    jni::TScopedLocalByteArrayRef bytes(env, env->NewByteArray(static_cast<jsize>(data.size())));
    env->SetByteArrayRegion(bytes.get(), 0, static_cast<jsize>(data.size()),
                            reinterpret_cast<jbyte const *>(data.data()));
    env->CallVoidMethod(*m_delegate, Method(env, name, "([B)V"), bytes.get());
    jni::HandleJavaException(env);
  }

  std::shared_ptr<jobject> m_delegate;
};

std::unique_ptr<NoGpsJniDelegate> g_noGpsDelegate;

nogps::Engine & NoGpsEngine()
{
  auto * engine = g_framework->NativeFramework()->GetNoGps();
  CHECK(engine, ("NoGps.create() must be called first"));
  return *engine;
}

std::string NoGpsBytes(JNIEnv * env, jbyteArray data)
{
  std::string result(static_cast<size_t>(env->GetArrayLength(data)), '\0');
  env->GetByteArrayRegion(data, 0, static_cast<jsize>(result.size()), reinterpret_cast<jbyte *>(result.data()));
  return result;
}

nogps::PeerRouteState ToPeerRouteState(JNIEnv * env, jint mode, jint router, jboolean startPoint, jdoubleArray lats,
                                       jdoubleArray lons, jobjectArray names)
{
  nogps::PeerRouteState state;
  state.m_mode = static_cast<nogps::RouteMode>(mode);
  state.m_router = router;
  state.m_startPoint = startPoint;
  auto const count = env->GetArrayLength(lats);
  std::vector<double> latValues(static_cast<size_t>(count)), lonValues(static_cast<size_t>(count));
  env->GetDoubleArrayRegion(lats, 0, count, latValues.data());
  env->GetDoubleArrayRegion(lons, 0, count, lonValues.data());
  for (jsize i = 0; i < count; ++i)
  {
    jni::TScopedLocalRef name(env, env->GetObjectArrayElement(names, i));
    state.m_points.push_back({ms::LatLon(latValues[i], lonValues[i]),
                              name.get() ? jni::ToNativeString(env, static_cast<jstring>(name.get())) : std::string()});
  }
  return state;
}

void SetNoGpsField(JNIEnv * env, jobject obj, char const * name, int value)
{
  env->SetIntField(obj, env->GetFieldID(env->GetObjectClass(obj), name, "I"), static_cast<jint>(value));
}

void SetNoGpsField(JNIEnv * env, jobject obj, char const * name, bool value)
{
  env->SetBooleanField(obj, env->GetFieldID(env->GetObjectClass(obj), name, "Z"), static_cast<jboolean>(value));
}

void SetNoGpsFloat(JNIEnv * env, jobject obj, char const * name, double value)
{
  env->SetFloatField(obj, env->GetFieldID(env->GetObjectClass(obj), name, "F"), static_cast<jfloat>(value));
}

void SetNoGpsDouble(JNIEnv * env, jobject obj, char const * name, double value)
{
  env->SetDoubleField(obj, env->GetFieldID(env->GetObjectClass(obj), name, "D"), static_cast<jdouble>(value));
}

void SetNoGpsLong(JNIEnv * env, jobject obj, char const * name, int64_t value)
{
  env->SetLongField(obj, env->GetFieldID(env->GetObjectClass(obj), name, "J"), static_cast<jlong>(value));
}

template <size_t N>
void SetNoGpsFloats(JNIEnv * env, jobject obj, char const * name, std::array<jfloat, N> const & values)
{
  jni::ScopedLocalRef<jfloatArray> array(env, env->NewFloatArray(N));
  env->SetFloatArrayRegion(array.get(), 0, N, values.data());
  env->SetObjectField(obj, env->GetFieldID(env->GetObjectClass(obj), name, "[F"), array.get());
}

void SetNoGpsString(JNIEnv * env, jobject obj, char const * name, std::string const & value)
{
  jni::TScopedLocalRef str(env, jni::ToJavaString(env, value));
  env->SetObjectField(obj, env->GetFieldID(env->GetObjectClass(obj), name, "Ljava/lang/String;"), str.get());
}

jobjectArray SprintsToJava(JNIEnv * env, std::vector<nogps::Sprint> const & sprints)
{
  static jclass const sprintClass = jni::GetGlobalClassRef(env, "app/organicmaps/sdk/location/NoGps$Sprint");
  static jmethodID const ctor = jni::GetConstructorID(env, sprintClass, "(IJDI)V");
  return jni::ToJavaArray(env, sprintClass, sprints, [](JNIEnv * env, nogps::Sprint const & sprint)
  {
    return env->NewObject(sprintClass, ctor, static_cast<jint>(sprint.m_kind), static_cast<jlong>(sprint.m_unixTimeMs),
                          static_cast<jdouble>(sprint.m_sec), static_cast<jint>(sprint.m_trapKmh));
  });
}

jintArray BandsToJava(JNIEnv * env, std::array<int, 3> const & counts)
{
  jintArray result = env->NewIntArray(static_cast<jsize>(counts.size()));
  env->SetIntArrayRegion(result, 0, static_cast<jsize>(counts.size()), counts.data());
  return result;
}

jobject DrivingRatingToJava(JNIEnv * env, nogps::DrivingRating const & rating)
{
  static jclass const tripClass = jni::GetGlobalClassRef(env, "app/organicmaps/sdk/location/NoGps$SpeedingTrip");
  static jmethodID const tripCtor = jni::GetConstructorID(env, tripClass, "(JDDI[I)V");
  static jclass const ratingClass = jni::GetGlobalClassRef(env, "app/organicmaps/sdk/location/NoGps$DrivingRating");
  static jmethodID const ratingCtor =
      jni::GetConstructorID(env, ratingClass, "(ZID[I[Lapp/organicmaps/sdk/location/NoGps$SpeedingTrip;)V");
  jni::TScopedLocalObjectArrayRef trips(
      env, jni::ToJavaArray(env, tripClass, rating.m_trips, [](JNIEnv * env, nogps::SpeedingTrip const & trip)
  {
    jni::TScopedLocalRef bands(env, BandsToJava(env, trip.GetBandCounts()));
    return env->NewObject(tripClass, tripCtor, static_cast<jlong>(trip.m_unixTimeMs),
                          static_cast<jdouble>(trip.m_ratedM / 1000), static_cast<jdouble>(trip.m_ratedS / 60),
                          static_cast<jint>(trip.GetScore()), bands.get());
  }));
  jni::TScopedLocalRef bands(env, BandsToJava(env, rating.m_bandCounts));
  return env->NewObject(ratingClass, ratingCtor, static_cast<jboolean>(rating.m_enough),
                        static_cast<jint>(rating.m_score), static_cast<jdouble>(rating.m_ratedKm), bands.get(),
                        trips.get());
}
}  // namespace

extern "C"
{
JNIEXPORT void Java_app_organicmaps_sdk_location_NoGps_nativeCreate(JNIEnv *, jclass, jobject delegate)
{
  CHECK(!g_noGpsDelegate, ());
  g_noGpsDelegate = std::make_unique<NoGpsJniDelegate>(delegate);
  auto & engine = g_framework->NativeFramework()->CreateNoGps(*g_noGpsDelegate);
  // The box is the only source of the car movement: the ELM327 adapter of the phone is not offered any more.
  if (!engine.GetStatus().m_esp32Source)
    engine.SetEsp32Source(true);
}

JNIEXPORT void Java_app_organicmaps_sdk_location_NoGps_nativeStart(JNIEnv *, jclass)
{
  NoGpsEngine().Start();
}

JNIEXPORT void Java_app_organicmaps_sdk_location_NoGps_nativeStop(JNIEnv *, jclass)
{
  NoGpsEngine().Stop();
}

JNIEXPORT void Java_app_organicmaps_sdk_location_NoGps_nativeOnFix(
    JNIEnv *, jclass, jint provider, jdouble lat, jdouble lon, jfloat accuracy, jboolean hasBearing, jfloat bearing,
    jboolean hasBearingAccuracy, jfloat bearingAccuracy, jboolean hasSpeed, jfloat speed, jboolean hasAltitude,
    jdouble altitude, jfloat altitudeAccuracy, jlong elapsedMs, jlong unixMs, jboolean lastKnownNetwork)
{
  nogps::Fix fix;
  fix.m_provider = static_cast<nogps::Provider>(provider);
  fix.m_position = {lat, lon};
  fix.m_accuracyM = accuracy;
  if (hasBearing)
    fix.m_bearingDeg = bearing;
  if (hasBearingAccuracy)
    fix.m_bearingAccuracyDeg = bearingAccuracy;
  if (hasSpeed)
    fix.m_speedMps = speed;
  if (hasAltitude)
    fix.m_altitudeM = altitude;
  if (altitudeAccuracy >= 0)
    fix.m_altitudeAccuracyM = altitudeAccuracy;
  fix.m_timeMs = elapsedMs;
  fix.m_unixTimeMs = unixMs;
  if (lastKnownNetwork)
    NoGpsEngine().OnLastKnownNetworkFix(fix);
  else
    NoGpsEngine().OnFix(fix);
}

JNIEXPORT void Java_app_organicmaps_sdk_location_NoGps_nativeOnGyro(JNIEnv *, jclass, jlong timestampNs, jfloat x,
                                                                    jfloat y, jfloat z)
{
  NoGpsEngine().OnGyro(timestampNs, x, y, z);
}

JNIEXPORT void Java_app_organicmaps_sdk_location_NoGps_nativeOnAccel(JNIEnv *, jclass, jlong timestampNs, jfloat x,
                                                                     jfloat y, jfloat z)
{
  NoGpsEngine().OnAccel(timestampNs, x, y, z);
}

JNIEXPORT void Java_app_organicmaps_sdk_location_NoGps_nativeOnElm327Connected(JNIEnv *, jclass)
{
  NoGpsEngine().OnElm327Connected();
}

JNIEXPORT void Java_app_organicmaps_sdk_location_NoGps_nativeOnElm327Bytes(JNIEnv * env, jclass, jbyteArray data)
{
  NoGpsEngine().OnElm327Bytes(NoGpsBytes(env, data));
}

JNIEXPORT void Java_app_organicmaps_sdk_location_NoGps_nativeOnElm327Closed(JNIEnv * env, jclass, jstring reason)
{
  NoGpsEngine().OnElm327Closed(jni::ToNativeString(env, reason));
}

JNIEXPORT void Java_app_organicmaps_sdk_location_NoGps_nativeOnEsp32BleBytes(JNIEnv * env, jclass, jbyteArray data)
{
  NoGpsEngine().OnEsp32BleBytes(NoGpsBytes(env, data));
}

JNIEXPORT void Java_app_organicmaps_sdk_location_NoGps_nativeOnEsp32BleState(JNIEnv * env, jclass, jint state,
                                                                             jboolean bondLost, jstring boxId)
{
  NoGpsEngine().OnEsp32BleState(static_cast<nogps::BleState>(state), bondLost,
                                boxId ? jni::ToNativeString(env, boxId) : std::string());
}

JNIEXPORT void Java_app_organicmaps_sdk_location_NoGps_nativeSetMarkByTap(JNIEnv *, jclass, jboolean armed)
{
  NoGpsEngine().SetMarkByTap(armed);
}

JNIEXPORT jboolean Java_app_organicmaps_sdk_location_NoGps_nativePlaceMark(JNIEnv *, jclass, jdouble lat, jdouble lon)
{
  return g_framework->NativeFramework()->PlaceNoGpsMark(mercator::FromLatLon(lat, lon));
}

JNIEXPORT jboolean Java_app_organicmaps_sdk_location_NoGps_nativePlaceMarkByGps(JNIEnv *, jclass)
{
  return g_framework->NativeFramework()->PlaceNoGpsMarkByGps();
}

JNIEXPORT void Java_app_organicmaps_sdk_location_NoGps_nativeReverseDirection(JNIEnv *, jclass)
{
  NoGpsEngine().ReverseDirection();
}

JNIEXPORT void Java_app_organicmaps_sdk_location_NoGps_nativeSwitchMark(JNIEnv *, jclass)
{
  NoGpsEngine().SwitchMark();
}

JNIEXPORT void Java_app_organicmaps_sdk_location_NoGps_nativeSetGpsDisabled(JNIEnv *, jclass, jboolean disabled)
{
  NoGpsEngine().SetGpsDisabled(disabled);
}

JNIEXPORT void Java_app_organicmaps_sdk_location_NoGps_nativeSetInertialNavigationEnabled(JNIEnv *, jclass,
                                                                                          jboolean enabled)
{
  NoGpsEngine().SetInertialNavigationEnabled(enabled);
}

JNIEXPORT void Java_app_organicmaps_sdk_location_NoGps_nativeSetElm327Address(JNIEnv * env, jclass, jstring address)
{
  NoGpsEngine().SetElm327Address(jni::ToNativeString(env, address));
}

JNIEXPORT void Java_app_organicmaps_sdk_location_NoGps_nativeSetEsp32Source(JNIEnv *, jclass, jboolean esp32)
{
  NoGpsEngine().SetEsp32Source(esp32);
}

JNIEXPORT void Java_app_organicmaps_sdk_location_NoGps_nativeShareRoute(JNIEnv * env, jclass, jint mode, jint router,
                                                                        jboolean startPoint, jdoubleArray lats,
                                                                        jdoubleArray lons, jobjectArray names)
{
  NoGpsEngine().ShareRoute(ToPeerRouteState(env, mode, router, startPoint, lats, lons, names));
}

JNIEXPORT jboolean Java_app_organicmaps_sdk_location_NoGps_nativeIsRouteShared(JNIEnv *, jclass)
{
  return NoGpsEngine().IsRouteShared();
}

JNIEXPORT void Java_app_organicmaps_sdk_location_NoGps_nativeSetRouteShared(JNIEnv *, jclass, jboolean shared)
{
  NoGpsEngine().SetRouteShared(shared);
}

JNIEXPORT void Java_app_organicmaps_sdk_location_NoGps_nativeCalibrate(JNIEnv *, jclass)
{
  NoGpsEngine().Calibrate();
}

JNIEXPORT void Java_app_organicmaps_sdk_location_NoGps_nativeCalibrateWhenStill(JNIEnv *, jclass)
{
  NoGpsEngine().CalibrateWhenStill();
}

JNIEXPORT void Java_app_organicmaps_sdk_location_NoGps_nativeDeclineAutoCalibration(JNIEnv *, jclass)
{
  NoGpsEngine().DeclineAutoCalibration();
}

JNIEXPORT jintArray Java_app_organicmaps_sdk_location_NoGps_nativeGetBoxShake(JNIEnv * env, jclass)
{
  auto const shake = NoGpsEngine().GetBoxShake();
  jintArray result = env->NewIntArray(static_cast<jsize>(shake.size()));
  env->SetIntArrayRegion(result, 0, static_cast<jsize>(shake.size()), shake.data());
  return result;
}

JNIEXPORT void Java_app_organicmaps_sdk_location_NoGps_nativeStartFirmwareUpdate(JNIEnv *, jclass)
{
  NoGpsEngine().StartFirmwareUpdate();
}

JNIEXPORT void Java_app_organicmaps_sdk_location_NoGps_nativeFirmwareOfferShown(JNIEnv *, jclass)
{
  NoGpsEngine().FirmwareOfferShown();
}

JNIEXPORT void Java_app_organicmaps_sdk_location_NoGps_nativeCancelFirmwareUpdate(JNIEnv *, jclass)
{
  NoGpsEngine().CancelFirmwareUpdate();
}

JNIEXPORT void Java_app_organicmaps_sdk_location_NoGps_nativeClearSpeedCalibration(JNIEnv *, jclass)
{
  NoGpsEngine().ClearSpeedCalibration();
}

JNIEXPORT jobjectArray Java_app_organicmaps_sdk_location_NoGps_nativeGetCars(JNIEnv * env, jclass)
{
  static jclass const carClass = jni::GetGlobalClassRef(env, "app/organicmaps/sdk/location/NoGps$Car");
  static jmethodID const ctor =
      jni::GetConstructorID(env, carClass, "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;J)V");
  return jni::ToJavaArray(env, carClass, NoGpsEngine().GetCars(), [](JNIEnv * env, nogps::Car const & car)
  {
    jni::TScopedLocalRef id(env, jni::ToJavaString(env, car.m_id));
    jni::TScopedLocalRef name(env, jni::ToJavaString(env, car.m_name));
    jni::TScopedLocalRef firmware(env, jni::ToJavaString(env, car.m_firmware));
    return env->NewObject(carClass, ctor, id.get(), name.get(), firmware.get(),
                          static_cast<jlong>(car.m_lastSeenUnixMs));
  });
}

JNIEXPORT jobject Java_app_organicmaps_sdk_location_NoGps_nativeGetDrivingRating(JNIEnv * env, jclass)
{
  return DrivingRatingToJava(env, NoGpsEngine().GetDrivingRating());
}

JNIEXPORT jobjectArray Java_app_organicmaps_sdk_location_NoGps_nativeGetSprints__(JNIEnv * env, jclass)
{
  return SprintsToJava(env, NoGpsEngine().GetSprints());
}

JNIEXPORT jobjectArray Java_app_organicmaps_sdk_location_NoGps_nativeGetSprints__Ljava_lang_String_2(JNIEnv * env,
                                                                                                     jclass,
                                                                                                     jstring carId)
{
  return SprintsToJava(env, NoGpsEngine().GetSprints(jni::ToNativeString(env, carId)));
}

JNIEXPORT jint Java_app_organicmaps_sdk_location_NoGps_nativeGetMaxCars(JNIEnv *, jclass)
{
  return static_cast<jint>(nogps::CarStorage::kMaxCars);
}

JNIEXPORT void Java_app_organicmaps_sdk_location_NoGps_nativeSelectCar(JNIEnv * env, jclass, jstring id)
{
  NoGpsEngine().SelectCar(jni::ToNativeString(env, id));
}

JNIEXPORT void Java_app_organicmaps_sdk_location_NoGps_nativeRenameCar(JNIEnv * env, jclass, jstring id, jstring name)
{
  NoGpsEngine().RenameCar(jni::ToNativeString(env, id), jni::ToNativeString(env, name));
}

JNIEXPORT void Java_app_organicmaps_sdk_location_NoGps_nativeForgetCar(JNIEnv * env, jclass, jstring id)
{
  NoGpsEngine().ForgetCar(jni::ToNativeString(env, id));
}

JNIEXPORT void Java_app_organicmaps_sdk_location_NoGps_nativeListBoxPhones(JNIEnv *, jclass)
{
  NoGpsEngine().ListBoxPhones();
}

JNIEXPORT void Java_app_organicmaps_sdk_location_NoGps_nativeForgetBoxPhone(JNIEnv * env, jclass, jstring address)
{
  NoGpsEngine().ForgetBoxPhone(jni::ToNativeString(env, address));
}

JNIEXPORT void Java_app_organicmaps_sdk_location_NoGps_nativeFactoryResetBox(JNIEnv *, jclass)
{
  NoGpsEngine().FactoryResetBox();
}

JNIEXPORT jboolean Java_app_organicmaps_sdk_location_NoGps_nativeIsAssemblyMode(JNIEnv *, jclass)
{
  return NoGpsEngine().IsAssemblyMode();
}

JNIEXPORT void Java_app_organicmaps_sdk_location_NoGps_nativeFinishAssembly(JNIEnv *, jclass)
{
  NoGpsEngine().FinishAssembly();
}

JNIEXPORT void Java_app_organicmaps_sdk_location_NoGps_nativeStartAddPhone(JNIEnv *, jclass)
{
  NoGpsEngine().StartAddPhone();
}

JNIEXPORT void Java_app_organicmaps_sdk_location_NoGps_nativeEndAddPhone(JNIEnv *, jclass)
{
  NoGpsEngine().EndAddPhone();
}

JNIEXPORT void Java_app_organicmaps_sdk_location_NoGps_nativeGetStatus(JNIEnv * env, jclass, jobject out)
{
  auto const status = NoGpsEngine().GetStatus();
  SetNoGpsField(env, out, "source", static_cast<int>(status.m_source));
  SetNoGpsFloat(env, out, "accuracyM", status.m_accuracyM);
  SetNoGpsField(env, out, "manualMode", status.m_manualMode);
  SetNoGpsField(env, out, "markByTap", status.m_markByTap);
  SetNoGpsField(env, out, "gpsMarkWaiting", status.m_gpsMarkWaiting);
  SetNoGpsField(env, out, "gpsSpoofed", status.m_gpsSpoofed);
  SetNoGpsField(env, out, "gpsDisabled", status.m_gpsDisabled);
  SetNoGpsField(env, out, "gpsState", static_cast<int>(status.m_gpsState));
  SetNoGpsLong(env, out, "lastGoodGpsAgeMs", status.m_lastGoodGpsAgeMs);
  SetNoGpsFloat(env, out, "workingGpsAccuracyM", status.m_workingGpsAccuracyM.value_or(-1));
  SetNoGpsFloat(env, out, "workingNetworkAccuracyM", status.m_workingNetworkAccuracyM.value_or(-1));
  SetNoGpsField(env, out, "movedByHand", status.m_movedByHand);
  SetNoGpsField(env, out, "inertialEnabled", status.m_inertialEnabled);
  SetNoGpsField(env, out, "esp32Source", status.m_esp32Source);
  SetNoGpsString(env, out, "carId", status.m_carId);
  SetNoGpsString(env, out, "elm327Address", status.m_elm327Address);
  SetNoGpsField(env, out, "inertialStarted", status.m_inertialStarted);
  SetNoGpsField(env, out, "sourceState", static_cast<int>(status.m_sourceState));
  SetNoGpsField(env, out, "bleState", static_cast<int>(status.m_bleState));
  SetNoGpsString(env, out, "deviceName", status.m_deviceName);
  SetNoGpsField(env, out, "speedKmh", status.m_speedKmh);
  SetNoGpsField(env, out, "speedLimitKmh", status.m_speedLimitKmh);
  SetNoGpsField(env, out, "hasCarInfo", status.m_carInfo.has_value());
  if (auto const & car = status.m_carInfo)
  {
    SetNoGpsField(env, out, "engineRunning", car->m_engineRunning ? static_cast<int>(*car->m_engineRunning) : -1);
    SetNoGpsField(env, out, "rpm", car->m_rpm);
    SetNoGpsField(env, out, "boxMillivolts", car->m_boxMillivolts);
    SetNoGpsField(env, out, "elmMillivolts", car->m_elmMillivolts);
    SetNoGpsField(env, out, "ecuMillivolts", car->m_ecuMillivolts);
    SetNoGpsField(env, out, "voltageMismatch", car->m_voltageMismatch);
  }
  SetNoGpsDouble(env, out, "speedScale", status.m_speedScale);
  SetNoGpsField(env, out, "speedTableRanges", status.m_speedTableRanges);
  SetNoGpsField(env, out, "roughSpeedTableRanges", status.m_roughSpeedTableRanges);
  std::array<jfloat, nogps::SpeedTable::kRanges> carM, scale;
  for (size_t i = 0; i < carM.size(); ++i)
  {
    carM[i] = static_cast<jfloat>(status.m_speedTable[i].m_carM);
    scale[i] = static_cast<jfloat>(status.m_speedTable[i].m_scale);
  }
  SetNoGpsFloats(env, out, "speedTableCarM", carM);
  SetNoGpsFloats(env, out, "speedTableScale", scale);
  for (size_t i = 0; i < carM.size(); ++i)
  {
    carM[i] = static_cast<jfloat>(status.m_gpsSpeedTable[i].m_carM);
    scale[i] = static_cast<jfloat>(status.m_gpsSpeedTable[i].m_scale);
  }
  SetNoGpsFloats(env, out, "gpsSpeedTableCarM", carM);
  SetNoGpsFloats(env, out, "gpsSpeedTableScale", scale);
  SetNoGpsField(env, out, "speedHintShown", status.m_speedHintShown);
  SetNoGpsField(env, out, "speedHintRange", status.m_speedHintRange);
  SetNoGpsField(env, out, "speedHintGps", status.m_speedHintGps);
  SetNoGpsField(env, out, "speedMilestone", static_cast<int>(status.m_speedMilestone));
  SetNoGpsField(env, out, "sprintKind", static_cast<int>(status.m_sprintKind));
  SetNoGpsDouble(env, out, "sprintSec", status.m_sprintSec);
  SetNoGpsField(env, out, "sprintTrapKmh", status.m_sprintTrapKmh);
  SetNoGpsDouble(env, out, "sprintBestSec", status.m_sprintBestSec);
  SetNoGpsField(env, out, "sprintRecord", status.m_sprintRecord);
  SetNoGpsDouble(env, out, "speedLagSec", status.m_speedLagSec);
  SetNoGpsField(env, out, "speedLagMeasured", status.m_speedLagMeasured);
  SetNoGpsField(env, out, "calibration", static_cast<int>(status.m_calibration));
  SetNoGpsField(env, out, "calibrationProgress", status.m_calibrationProgress);
  SetNoGpsField(env, out, "calibrationArmed", status.m_calibrationArmed);
  SetNoGpsField(env, out, "calibrationTries", status.m_calibrationTries);
  SetNoGpsField(env, out, "boxStill", status.m_boxStill);
  SetNoGpsField(env, out, "hasInertialPosition", status.m_hasInertialPosition);
  SetNoGpsField(env, out, "roadLost", status.m_roadLost);
  SetNoGpsField(env, out, "otherMarks", status.m_otherMarks);
  SetNoGpsString(env, out, "boxFirmware", status.m_boxFirmware);
  SetNoGpsString(env, out, "bundledFirmware", status.m_bundledFirmware);
  SetNoGpsField(env, out, "firmwareUpdate", static_cast<int>(status.m_firmwareUpdate));
  SetNoGpsField(env, out, "firmwareUpdateProgress", status.m_firmwareUpdateProgress);
  SetNoGpsString(env, out, "firmwareUpdateError", status.m_firmwareUpdateError);
  SetNoGpsField(env, out, "firmwareOfferPending", status.m_firmwareOfferPending);
  SetNoGpsField(env, out, "boxCalibrationAdvised", status.m_boxCalibrationAdvised);
  SetNoGpsField(env, out, "boxHasPhones", status.m_boxHasPhones);
  SetNoGpsField(env, out, "boxPhonesListed", status.m_boxPhones.has_value());
  if (status.m_boxPhones)
  {
    static jclass const phoneClass = jni::GetGlobalClassRef(env, "app/organicmaps/sdk/location/NoGps$Phone");
    static jmethodID const ctor = jni::GetConstructorID(env, phoneClass, "(Ljava/lang/String;Ljava/lang/String;JZZ)V");
    jni::TScopedLocalObjectArrayRef phones(
        env, jni::ToJavaArray(env, phoneClass, *status.m_boxPhones, [](JNIEnv * env, nogps::esp32::Phone const & phone)
    {
      jni::TScopedLocalRef address(env, jni::ToJavaString(env, phone.m_address));
      jni::TScopedLocalRef name(env, jni::ToJavaString(env, phone.m_name));
      return env->NewObject(phoneClass, ctor, address.get(), name.get(), static_cast<jlong>(phone.m_seenUnixS),
                            static_cast<jboolean>(phone.m_thisPhone), static_cast<jboolean>(phone.m_changesBox));
    }));
    env->SetObjectField(
        out, env->GetFieldID(env->GetObjectClass(out), "boxPhones", "[Lapp/organicmaps/sdk/location/NoGps$Phone;"),
        phones.get());
  }
  SetNoGpsField(env, out, "boxReadOnly", status.m_boxReadOnly);
  SetNoGpsField(env, out, "boxNeedsCalibration", status.m_boxNeedsCalibration);
  SetNoGpsField(env, out, "peerRole", static_cast<int>(status.m_peerRole));
  SetNoGpsString(env, out, "peerName", status.m_peerName);
  SetNoGpsField(env, out, "addPhone", static_cast<int>(status.m_addPhone));
  SetNoGpsString(env, out, "addPhoneCode", status.m_addPhoneCode);
  SetNoGpsField(env, out, "boxTooOld", status.m_boxTooOld);
  SetNoGpsField(env, out, "boxRefused", status.m_boxRefused);
  SetNoGpsField(env, out, "boxPairAgain", status.m_boxPairAgain);
  SetNoGpsString(env, out, "boxPairAgainId", status.m_boxPairAgainId);
  SetNoGpsString(env, out, "boxResetError", status.m_boxResetError);
  SetNoGpsField(env, out, "assemblyMode", status.m_assemblyMode);
  SetNoGpsString(env, out, "assemblyBoxId", status.m_assemblyBoxId);
  SetNoGpsString(env, out, "assemblyError", status.m_assemblyError);
  SetNoGpsField(env, out, "addPhoneSecondsLeft", status.m_addPhoneSecondsLeft);
  std::vector<jint> boxValueIds;
  std::vector<std::string> boxValues;
  for (auto const & [id, value] : status.m_boxValues)
  {
    boxValueIds.push_back(static_cast<jint>(id));
    boxValues.push_back(value);
  }
  jni::ScopedLocalRef<jintArray> ids(env, env->NewIntArray(static_cast<jsize>(boxValueIds.size())));
  env->SetIntArrayRegion(ids.get(), 0, static_cast<jsize>(boxValueIds.size()), boxValueIds.data());
  env->SetObjectField(out, env->GetFieldID(env->GetObjectClass(out), "boxValueIds", "[I"), ids.get());
  jni::TScopedLocalObjectArrayRef values(env, jni::ToJavaStringArray(env, boxValues));
  env->SetObjectField(out, env->GetFieldID(env->GetObjectClass(out), "boxValues", "[Ljava/lang/String;"), values.get());
}
}  // extern "C"
