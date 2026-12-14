#include "forensics/EvidencePinTool.h"
#include "core/Uuid.h"

namespace veritas {

QString EvidencePinTool::placardLabel(int n) { return QString("#%1").arg(n, 2, 10, QChar('0')); }

std::optional<MarkerRecord> EvidencePinTool::pin(const CollisionWorld& world, const Ray& ray, const QString& caseId,
                                                 int nextNumber) {
    const auto hit = world.castRay(ray);
    if (!hit) return std::nullopt;
    MarkerRecord m;
    m.markerId = newId();
    m.caseId = caseId;
    m.markerNumber = nextNumber;
    m.label = placardLabel(nextNumber);
    m.pos = hit->point;
    m.normal = hit->normal;
    return m;
}

int EvidencePinTool::pickMarker(const std::vector<MarkerRecord>& markers, const Ray& ray, double radius) {
    int best = -1;
    double bestT = 1e300;
    for (size_t i = 0; i < markers.size(); ++i) {
        const Vec3 p = markers[i].pos + markers[i].normal.value_or(Vec3{0, 1, 0}) * 0.1;
        const double t = dot(p - ray.origin, ray.dir);
        if (t <= 0) continue;
        const double dist = length(ray.origin + ray.dir * t - p);
        if (dist <= radius && t < bestT) {
            bestT = t;
            best = static_cast<int>(i);
        }
    }
    return best;
}

} // namespace veritas
