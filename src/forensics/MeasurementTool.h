#pragma once
// FR-08 laser ruler and surface area. World units are metres.
#include "core/Math.h"
#include <QString>
#include <vector>

namespace veritas {

struct RulerReading {
    double distanceCm = 0, horizontalCm = 0, verticalCm = 0;
    double distanceIn = 0, horizontalIn = 0, verticalIn = 0;
};

class MeasurementTool {
public:
    static RulerReading measure(const Vec3& a, const Vec3& b);
    // Area (m^2) of a planar or near-planar polygon via Newell's method.
    static double polygonAreaM2(const std::vector<Vec3>& pts);
    static QString formatReading(const RulerReading& r);
};

} // namespace veritas
