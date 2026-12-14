#include "viewport/LightingSystem.h"
#include <algorithm>

namespace veritas {

namespace {
double norm360(double d) {
    d = std::fmod(d, 360.0);
    return d < 0 ? d + 360.0 : d;
}
double sind(double d) { return std::sin(degToRad(d)); }
double cosd(double d) { return std::cos(degToRad(d)); }

double obliquity(double T) {
    const double eps0 = 23.0 + (26.0 + (21.448 - T * (46.815 + T * (0.00059 - T * 0.001813))) / 60.0) / 60.0;
    const double omega = 125.04 - 1934.136 * T;
    return eps0 + 0.00256 * cosd(omega);
}

CelestialPosition toHorizontal(double raDeg, double decDeg, double jd, double lat, double lon) {
    const double T = (jd - 2451545.0) / 36525.0;
    const double gmst = norm360(280.46061837 + 360.98564736629 * (jd - 2451545.0) + 0.000387933 * T * T -
                                T * T * T / 38710000.0);
    const double H = norm360(gmst + lon - raDeg);
    const double el = radToDeg(std::asin(sind(lat) * sind(decDeg) + cosd(lat) * cosd(decDeg) * cosd(H)));
    const double azS = radToDeg(std::atan2(sind(H), cosd(H) * sind(lat) - std::tan(degToRad(decDeg)) * cosd(lat)));
    return {norm360(azS + 180.0), el};
}

double refraction(double el) {
    // Saemundsson; only meaningful above about -1 degree.
    if (el < -1.0) return 0.0;
    return 1.02 / std::tan(degToRad(el + 10.3 / (el + 5.11))) / 60.0;
}

void sunEcliptic(double T, double& lambda, double& epsilon) {
    const double L0 = norm360(280.46646 + 36000.76983 * T + 0.0003032 * T * T);
    const double M = 357.52911 + 35999.05029 * T - 0.0001537 * T * T;
    const double C = (1.914602 - 0.004817 * T - 0.000014 * T * T) * sind(M) + (0.019993 - 0.000101 * T) * sind(2 * M) +
                     0.000289 * sind(3 * M);
    const double omega = 125.04 - 1934.136 * T;
    lambda = L0 + C - 0.00569 - 0.00478 * sind(omega);
    epsilon = obliquity(T);
}
} // namespace

double LightingSystem::julianDay(const QDateTime& when) {
    const QDateTime utc = when.toUTC();
    return 2440587.5 + utc.toMSecsSinceEpoch() / 86400000.0;
}

CelestialPosition LightingSystem::sunPosition(const QDateTime& when, double lat, double lon) {
    const double jd = julianDay(when);
    const double T = (jd - 2451545.0) / 36525.0;
    double lambda, eps;
    sunEcliptic(T, lambda, eps);
    const double ra = radToDeg(std::atan2(cosd(eps) * sind(lambda), cosd(lambda)));
    const double dec = radToDeg(std::asin(sind(eps) * sind(lambda)));
    auto p = toHorizontal(ra, dec, jd, lat, lon);
    p.elevationDeg += refraction(p.elevationDeg);
    return p;
}

CelestialPosition LightingSystem::moonPosition(const QDateTime& when, double lat, double lon, double* illum) {
    const double jd = julianDay(when);
    const double T = (jd - 2451545.0) / 36525.0;
    const double Lp = 218.3164477 + 481267.88123421 * T;
    const double D = 297.8501921 + 445267.1114034 * T;
    const double M = 357.5291092 + 35999.0502909 * T;
    const double Mp = 134.9633964 + 477198.8675055 * T;
    const double F = 93.2720950 + 483202.0175233 * T;
    const double lambda = Lp + 6.288774 * sind(Mp) + 1.274027 * sind(2 * D - Mp) + 0.658314 * sind(2 * D) +
                          0.213618 * sind(2 * Mp) - 0.185116 * sind(M) - 0.114332 * sind(2 * F) +
                          0.058793 * sind(2 * D - 2 * Mp) + 0.057066 * sind(2 * D - M - Mp) +
                          0.053322 * sind(2 * D + Mp) + 0.045758 * sind(2 * D - M);
    const double beta = 5.128122 * sind(F) + 0.280602 * sind(Mp + F) + 0.277693 * sind(Mp - F) +
                        0.173237 * sind(2 * D - F) + 0.055413 * sind(2 * D - Mp + F) + 0.046271 * sind(2 * D - Mp - F);
    const double eps = obliquity(T);
    const double ra = radToDeg(std::atan2(sind(lambda) * cosd(eps) - std::tan(degToRad(beta)) * sind(eps), cosd(lambda)));
    const double dec = radToDeg(std::asin(sind(beta) * cosd(eps) + cosd(beta) * sind(eps) * sind(lambda)));
    auto p = toHorizontal(ra, dec, jd, lat, lon);
    p.elevationDeg -= 0.95 * cosd(p.elevationDeg); // topocentric parallax (approx.)
    p.elevationDeg += refraction(p.elevationDeg);
    if (illum) {
        double sunLambda, e2;
        sunEcliptic(T, sunLambda, e2);
        const double cosPsi = cosd(beta) * cosd(lambda - sunLambda);
        *illum = std::clamp((1.0 - cosPsi) / 2.0, 0.0, 1.0);
    }
    return p;
}

Vec3 LightingSystem::directionFromAzEl(double az, double el, double northYaw) {
    const double yaw = degToRad(northYaw + az), e = degToRad(el);
    return {std::sin(yaw) * std::cos(e), std::sin(e), -std::cos(yaw) * std::cos(e)};
}

LightingState LightingSystem::compute(const QDateTime& when, double lat, double lon, double northYaw) {
    LightingState s;
    s.sun = sunPosition(when, lat, lon);
    s.moon = moonPosition(when, lat, lon, &s.moonIllumination);
    s.sunDirection = directionFromAzEl(s.sun.azimuthDeg, s.sun.elevationDeg, northYaw);
    s.moonDirection = directionFromAzEl(s.moon.azimuthDeg, s.moon.elevationDeg, northYaw);
    const double el = s.sun.elevationDeg;
    if (el >= -0.833) s.period = "DAY";
    else if (el >= -6) s.period = "CIVIL_TWILIGHT";
    else if (el >= -12) s.period = "NAUTICAL_TWILIGHT";
    else if (el >= -18) s.period = "ASTRONOMICAL_TWILIGHT";
    else s.period = "NIGHT";
    // Smooth ramp: full daylight above 10 deg, ~0 below -12 deg.
    s.ambientLevel = std::clamp((el + 12.0) / 22.0, 0.0, 1.0);
    return s;
}

} // namespace veritas
