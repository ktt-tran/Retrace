#include "forensics/ScaleCalibrator.h"

namespace veritas {

double ScaleCalibrator::toMeters(double v, LengthUnit u) {
    switch (u) {
    case LengthUnit::Centimeters: return v / 100.0;
    case LengthUnit::Meters: return v;
    case LengthUnit::Inches: return v * 0.0254;
    case LengthUnit::Feet: return v * 0.3048;
    }
    return v;
}

std::optional<CalibrationResult> ScaleCalibrator::calibrate(const Vec3& a, const Vec3& b, double currentScale,
                                                            double knownValue, LengthUnit unit) {
    if (!(currentScale > 0) || !(knownValue > 0)) return std::nullopt;
    const double worldDist = length(b - a);
    if (worldDist < 1e-9) return std::nullopt;
    CalibrationResult r;
    r.rawMeshDistance = worldDist / currentScale;
    r.newScaleFactor = toMeters(knownValue, unit) / r.rawMeshDistance;
    r.relativeRescale = r.newScaleFactor / currentScale;
    return r;
}

} // namespace veritas
