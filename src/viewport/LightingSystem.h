#pragma once
// Solar and lunar position (Meeus low-precision algorithms; sun ~0.01 deg,
// moon ~0.3 deg) for orienting the scene's directional light from the
// incident date/time and GPS location.
#include "core/Math.h"
#include <QDateTime>

namespace veritas {

struct CelestialPosition {
    double azimuthDeg = 0;   // clockwise from true north
    double elevationDeg = 0; // above horizon (refraction-corrected)
};

struct LightingState {
    CelestialPosition sun;
    CelestialPosition moon;
    double moonIllumination = 0; // 0 = new, 1 = full
    Vec3 sunDirection;           // unit vector from scene toward the sun
    Vec3 moonDirection;
    QString period;              // DAY, CIVIL_TWILIGHT, NAUTICAL_TWILIGHT, ASTRONOMICAL_TWILIGHT, NIGHT
    double ambientLevel = 1.0;   // 0..1, crude sky brightness for the renderer
};

class LightingSystem {
public:
    static double julianDay(const QDateTime& utc);
    static CelestialPosition sunPosition(const QDateTime& when, double latDeg, double lonDeg);
    static CelestialPosition moonPosition(const QDateTime& when, double latDeg, double lonDeg,
                                          double* illuminatedFraction = nullptr);
    // sceneNorthYawDeg: yaw (see CameraController) of true north in the scene.
    static LightingState compute(const QDateTime& when, double latDeg, double lonDeg, double sceneNorthYawDeg = 0.0);
    static Vec3 directionFromAzEl(double azDeg, double elDeg, double sceneNorthYawDeg);
};

} // namespace veritas
