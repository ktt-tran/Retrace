#pragma once
// FR-07: turn a ray hit into a numbered spatial evidence marker.
#include "core/Records.h"
#include "viewport/CollisionWorld.h"
#include <optional>

namespace veritas {

class EvidencePinTool {
public:
    static QString placardLabel(int number); // "#01"
    static std::optional<MarkerRecord> pin(const CollisionWorld& world, const Ray& ray, const QString& caseId,
                                           int nextNumber);
    // Index of the marker nearest to the ray within pickRadius (metres), or -1.
    static int pickMarker(const std::vector<MarkerRecord>& markers, const Ray& ray, double pickRadius);
};

} // namespace veritas
