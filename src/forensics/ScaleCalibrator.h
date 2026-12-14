#pragma once
// FR-05: two-point metric calibration.
// World units are metres once calibrated. Points are picked in the currently
// scaled world, so the raw mesh distance is |a-b| / currentScale.
#include "core/Math.h"
#include <optional>

namespace veritas {

enum class LengthUnit { Centimeters, Meters, Inches, Feet };

struct CalibrationResult {
    double rawMeshDistance = 0;  // in unscaled mesh units
    double newScaleFactor = 1;   // known_distance / raw_mesh_distance
    double relativeRescale = 1;  // multiply current world geometry by this
};

class ScaleCalibrator {
public:
    static double toMeters(double value, LengthUnit unit);
    static std::optional<CalibrationResult> calibrate(const Vec3& aWorld, const Vec3& bWorld, double currentScale,
                                                      double knownValue, LengthUnit unit);
};

} // namespace veritas
