#pragma once
// FR-09/FR-10: actors and their keyframe tracks, evaluated at any time.
// Between two keyframes an actor travels from the first position to the
// second along a NavMeshRouter path (when one is available), at constant
// speed; the action shown while travelling is the first keyframe's action if
// it is a locomotion state, otherwise WALK or RUN inferred from speed.
#include "core/Records.h"
#include "simulation/AnimationSystem.h"
#include "simulation/NavMeshRouter.h"

#include <map>
#include <vector>

namespace veritas {

struct ActorPose {
    Vec3 position;
    double yawDeg = 0;
    QString action = "IDLE";
    double actionTime = 0; // seconds into the current action
    double speedMps = 0;
    bool moving = false;
    IkTargets ik;
};

class ActorManager {
public:
    static constexpr double kRunThresholdMps = 2.5;

    void setRouter(const NavMeshRouter* r) { m_router = r; invalidatePaths(); }
    void setActors(std::vector<ActorRecord> actors);
    void setKeyframes(const QString& actorId, std::vector<KeyframeRecord> kfs);
    const std::vector<ActorRecord>& actors() const { return m_actors; }
    const std::vector<KeyframeRecord>& keyframes(const QString& actorId) const;
    const ActorRecord* actor(const QString& actorId) const;
    void invalidatePaths() { m_pathCache.clear(); }

    std::optional<ActorPose> evaluate(const QString& actorId, double t) const;
    std::optional<Skeleton> skeletonAt(const QString& actorId, double t) const;
    double lastKeyframeTime() const;

    // Path the actor follows between keyframes i and i+1 (cached).
    const std::vector<Vec3>& segmentPath(const QString& actorId, size_t i) const;

    static QString defaultColorForRole(ActorRole r);

private:
    std::vector<ActorRecord> m_actors;
    std::map<QString, std::vector<KeyframeRecord>> m_kfs;
    const NavMeshRouter* m_router = nullptr;
    mutable std::map<QString, std::vector<Vec3>> m_pathCache;
};

} // namespace veritas
