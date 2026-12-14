#pragma once
// Procedural forensic mannequin: a 15-joint skeleton posed per action state
// (Idle, Walk, Run, Crouch, Reach, Point/Aim, Push/Strike, Fall, Supine,
// Seated) with analytic two-bone IK for hand targets. Stands in for
// ozz-animation clips in the MVP; the joint set maps 1:1 onto a rigged mesh.
#include "core/Math.h"
#include <QJsonObject>
#include <QStringList>
#include <array>
#include <optional>

namespace veritas {

enum Joint {
    Pelvis, Chest, Neck, Head,
    LShoulder, LElbow, LHand, RShoulder, RElbow, RHand,
    LHip, LKnee, LFoot, RHip, RKnee, RFoot,
    JointCount
};

struct Skeleton {
    std::array<Vec3, JointCount> joints{};
    Vec3 eye;        // world-space eye point
    Vec3 lookDir;    // world-space gaze direction
    static const std::array<std::pair<Joint, Joint>, 15>& bones();
};

struct IkTargets {
    std::optional<Vec3> leftHand, rightHand, lookAt;
    static IkTargets fromJson(const QString& json);
    QString toJson() const;
};

class AnimationSystem {
public:
    static const QStringList& actionStates(); // canonical upper-case names
    static QString normalizeAction(const QString& s);
    static bool isLocomotion(const QString& action) { return action == "WALK" || action == "RUN"; }
    static double eyeHeightFactor(const QString& action, double actionTime);

    // phase: seconds since the action started (drives gait cycles and falls).
    static Skeleton pose(const QString& action, double phase, double heightM, const Vec3& root, double yawDeg,
                         const IkTargets& ik = {});

    // Returns the elbow position; `hand` is clamped to reach.
    static Vec3 solveTwoBoneIk(const Vec3& shoulder, double upperLen, double lowerLen, const Vec3& target,
                               const Vec3& poleHint, Vec3& hand);
};

} // namespace veritas
