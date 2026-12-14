#include "forensics/MeasurementTool.h"

namespace veritas {

RulerReading MeasurementTool::measure(const Vec3& a, const Vec3& b) {
    const Vec3 d = b - a;
    RulerReading r;
    r.distanceCm = length(d) * 100.0;
    r.horizontalCm = std::sqrt(d.x * d.x + d.z * d.z) * 100.0;
    r.verticalCm = std::abs(d.y) * 100.0;
    r.distanceIn = r.distanceCm / 2.54;
    r.horizontalIn = r.horizontalCm / 2.54;
    r.verticalIn = r.verticalCm / 2.54;
    return r;
}

double MeasurementTool::polygonAreaM2(const std::vector<Vec3>& p) {
    if (p.size() < 3) return 0.0;
    Vec3 n;
    for (size_t i = 0; i < p.size(); ++i) {
        const Vec3& c = p[i];
        const Vec3& nx = p[(i + 1) % p.size()];
        n += cross(c, nx);
    }
    return 0.5 * length(n);
}

QString MeasurementTool::formatReading(const RulerReading& r) {
    return QString("%1 cm (%2 in) | ΔXZ %3 cm | ΔY %4 cm")
        .arg(r.distanceCm, 0, 'f', 1)
        .arg(r.distanceIn, 0, 'f', 2)
        .arg(r.horizontalCm, 0, 'f', 1)
        .arg(r.verticalCm, 0, 'f', 1);
}

} // namespace veritas
