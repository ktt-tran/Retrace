#include "simulation/ActorManager.h"
#include <algorithm>

namespace veritas {

QString ActorManager::defaultColorForRole(ActorRole r) {
    switch (r) {
    case ActorRole::Suspect: return "#EF4444";
    case ActorRole::Victim: return "#F59E0B";
    case ActorRole::Witness: return "#10B981";
    default: return "#3B82F6";
    }
}

void ActorManager::setActors(std::vector<ActorRecord> actors) {
    m_actors = std::move(actors);
    for (auto it = m_kfs.begin(); it != m_kfs.end();) {
        const bool exists = std::any_of(m_actors.begin(), m_actors.end(),
                                        [&](const ActorRecord& a) { return a.actorId == it->first; });
        it = exists ? std::next(it) : m_kfs.erase(it);
    }
    invalidatePaths();
}

void ActorManager::setKeyframes(const QString& actorId, std::vector<KeyframeRecord> kfs) {
    std::stable_sort(kfs.begin(), kfs.end(),
                     [](const KeyframeRecord& a, const KeyframeRecord& b) { return a.timestampSec < b.timestampSec; });
    m_kfs[actorId] = std::move(kfs);
    invalidatePaths();
}

const std::vector<KeyframeRecord>& ActorManager::keyframes(const QString& actorId) const {
    static const std::vector<KeyframeRecord> empty;
    auto it = m_kfs.find(actorId);
    return it == m_kfs.end() ? empty : it->second;
}

const ActorRecord* ActorManager::actor(const QString& actorId) const {
    for (const auto& a : m_actors)
        if (a.actorId == actorId) return &a;
    return nullptr;
}

double ActorManager::lastKeyframeTime() const {
    double t = 0;
    for (const auto& [id, k] : m_kfs)
        if (!k.empty()) t = std::max(t, k.back().timestampSec);
    return t;
}

const std::vector<Vec3>& ActorManager::segmentPath(const QString& actorId, size_t i) const {
    const QString key = actorId + "#" + QString::number(i);
    auto it = m_pathCache.find(key);
    if (it != m_pathCache.end()) return it->second;
    const auto& k = keyframes(actorId);
    std::vector<Vec3> path;
    if (i + 1 < k.size()) {
        const Vec3 a = k[i].pos, b = k[i + 1].pos;
        path = m_router ? m_router->findPath(a, b) : std::vector<Vec3>{a, b};
    }
    return m_pathCache.emplace(key, std::move(path)).first->second;
}

std::optional<ActorPose> ActorManager::evaluate(const QString& actorId, double t) const {
    const auto& k = keyframes(actorId);
    if (k.empty()) return std::nullopt;
    ActorPose p;
    // Find the action-start time for the state that is active at index i.
    auto actionStart = [&](size_t i) {
        size_t s = i;
        while (s > 0 && AnimationSystem::normalizeAction(k[s - 1].actionState) ==
                            AnimationSystem::normalizeAction(k[i].actionState))
            --s;
        return k[s].timestampSec;
    };
    if (t <= k.front().timestampSec || k.size() == 1) {
        const auto& f = t <= k.front().timestampSec ? k.front() : k.back();
        p.position = f.pos;
        p.yawDeg = f.yawDeg;
        p.action = AnimationSystem::normalizeAction(f.actionState);
        p.actionTime = std::max(0.0, t - f.timestampSec);
        p.ik = IkTargets::fromJson(f.ikTargetsJson);
        return p;
    }
    if (t >= k.back().timestampSec) {
        const auto& f = k.back();
        p.position = f.pos;
        p.yawDeg = f.yawDeg;
        p.action = AnimationSystem::normalizeAction(f.actionState);
        p.actionTime = t - actionStart(k.size() - 1);
        p.ik = IkTargets::fromJson(f.ikTargetsJson);
        return p;
    }
    size_t i = 0;
    while (i + 1 < k.size() && k[i + 1].timestampSec <= t) ++i;
    const auto& a = k[i];
    const auto& b = k[i + 1];
    const double span = std::max(1e-6, b.timestampSec - a.timestampSec);
    const double u = std::clamp((t - a.timestampSec) / span, 0.0, 1.0);
    const auto& path = segmentPath(actorId, i);
    const double L = NavMeshRouter::pathLength(path);
    const QString aAction = AnimationSystem::normalizeAction(a.actionState);
    if (L > 0.05) {
        Vec3 tangent{0, 0, -1};
        p.position = NavMeshRouter::samplePath(path, u * L, &tangent);
        p.speedMps = L / span;
        p.moving = true;
        p.yawDeg = radToDeg(std::atan2(tangent.x, -tangent.z));
        p.action = AnimationSystem::isLocomotion(aAction) ? aAction
                                                           : (p.speedMps > kRunThresholdMps ? "RUN" : "WALK");
        p.actionTime = t - a.timestampSec;
    } else {
        p.position = lerp(a.pos, b.pos, u);
        p.yawDeg = a.yawDeg + angleDeltaDeg(a.yawDeg, b.yawDeg) * u;
        p.action = aAction;
        p.actionTime = t - actionStart(i);
        p.ik = IkTargets::fromJson(a.ikTargetsJson);
    }
    return p;
}

std::optional<Skeleton> ActorManager::skeletonAt(const QString& actorId, double t) const {
    const ActorRecord* a = actor(actorId);
    auto p = evaluate(actorId, t);
    if (!a || !p) return std::nullopt;
    return AnimationSystem::pose(p->action, p->actionTime, a->heightCm / 100.0, p->position, p->yawDeg, p->ik);
}

} // namespace veritas
