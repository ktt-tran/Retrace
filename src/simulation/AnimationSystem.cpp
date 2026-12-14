#include "simulation/AnimationSystem.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <algorithm>

namespace veritas {

const std::array<std::pair<Joint, Joint>, 15>& Skeleton::bones() {
    static const std::array<std::pair<Joint, Joint>, 15> b{{
        {Pelvis, Chest}, {Chest, Neck}, {Neck, Head},
        {Chest, LShoulder}, {LShoulder, LElbow}, {LElbow, LHand},
        {Chest, RShoulder}, {RShoulder, RElbow}, {RElbow, RHand},
        {Pelvis, LHip}, {LHip, LKnee}, {LKnee, LFoot},
        {Pelvis, RHip}, {RHip, RKnee}, {RKnee, RFoot},
    }};
    return b;
}

static std::optional<Vec3> vecFrom(const QJsonValue& v) {
    const QJsonArray a = v.toArray();
    if (a.size() != 3) return std::nullopt;
    return Vec3{a[0].toDouble(), a[1].toDouble(), a[2].toDouble()};
}
static QJsonArray vecTo(const Vec3& v) { return {v.x, v.y, v.z}; }

IkTargets IkTargets::fromJson(const QString& json) {
    IkTargets t;
    if (json.isEmpty()) return t;
    const QJsonObject o = QJsonDocument::fromJson(json.toUtf8()).object();
    t.leftHand = vecFrom(o.value("left_hand"));
    t.rightHand = vecFrom(o.value("right_hand"));
    t.lookAt = vecFrom(o.value("look_at"));
    return t;
}

QString IkTargets::toJson() const {
    QJsonObject o;
    if (leftHand) o["left_hand"] = vecTo(*leftHand);
    if (rightHand) o["right_hand"] = vecTo(*rightHand);
    if (lookAt) o["look_at"] = vecTo(*lookAt);
    return o.isEmpty() ? QString() : QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
}

const QStringList& AnimationSystem::actionStates() {
    static const QStringList s{"IDLE", "WALK", "RUN", "CROUCH", "REACH", "POINT_AIM",
                               "PUSH_STRIKE", "FALL", "SUPINE", "SEATED"};
    return s;
}

QString AnimationSystem::normalizeAction(const QString& in) {
    QString s = in.trimmed().toUpper();
    s.replace(QRegularExpression("[^A-Z]+"), "_");
    if (actionStates().contains(s)) return s;
    if (s == "REACH_GRAB" || s == "GRAB") return "REACH";
    if (s == "POINT" || s == "AIM") return "POINT_AIM";
    if (s == "PUSH" || s == "STRIKE" || s == "HIT") return "PUSH_STRIKE";
    if (s == "SIT" || s == "SITTING") return "SEATED";
    if (s == "LYING" || s == "PRONE") return "SUPINE";
    if (s == "STAND" || s == "STANDING") return "IDLE";
    return "IDLE";
}

double AnimationSystem::eyeHeightFactor(const QString& a, double t) {
    if (a == "CROUCH") return 0.60;
    if (a == "SEATED") return 0.68;
    if (a == "SUPINE") return 0.07;
    if (a == "REACH") return 0.80;
    if (a == "FALL") return 0.936 - std::clamp(t / 0.9, 0.0, 1.0) * (0.936 - 0.07);
    return 0.936; // standing eye height ≈ 93.6 % of stature
}

Vec3 AnimationSystem::solveTwoBoneIk(const Vec3& a, double l1, double l2, const Vec3& target, const Vec3& pole,
                                     Vec3& hand) {
    Vec3 toT = target - a;
    double d = length(toT);
    const Vec3 dir = d > 1e-9 ? toT / d : Vec3{0, -1, 0};
    d = std::clamp(d, std::abs(l1 - l2) + 1e-6, l1 + l2 - 1e-6);
    hand = a + dir * d;
    const double cosA = std::clamp((l1 * l1 + d * d - l2 * l2) / (2 * l1 * d), -1.0, 1.0);
    Vec3 perp = (pole - a) - dir * dot(pole - a, dir);
    if (length(perp) < 1e-9) perp = std::abs(dir.y) < 0.9 ? cross(dir, {0, 1, 0}) : cross(dir, {1, 0, 0});
    perp = normalize(perp);
    return a + dir * (l1 * cosA) + perp * (l1 * std::sqrt(1 - cosA * cosA));
}

namespace {
// Local frame: facing -Z, +X is the actor's right, origin at floor between feet.
Vec3 limbDir(double pitchDeg) { // 0 = straight down, 90 = straight forward, 180 = up
    const double p = degToRad(pitchDeg);
    return {0, -std::cos(p), -std::sin(p)};
}
Vec3 rotX(const Vec3& v, double deg) { // positive tips forward (-Z) the +Y axis
    const double r = degToRad(deg), c = std::cos(r), s = std::sin(r);
    return {v.x, v.y * c + v.z * s, -v.y * s + v.z * c};
}
} // namespace

Skeleton AnimationSystem::pose(const QString& actionIn, double phase, double H, const Vec3& root, double yawDeg,
                               const IkTargets& ik) {
    const QString action = normalizeAction(actionIn);
    // Segment lengths (fractions of stature, Drillis & Contini).
    const double thigh = 0.245 * H, shin = 0.246 * H + 0.039 * H, upper = 0.186 * H, fore = 0.146 * H + 0.05 * H;
    const double hipW = 0.095 * H, shW = 0.13 * H;
    double pelvisY = 0.53 * H, torsoLean = 0; // lean forward in degrees
    double lHip = 0, rHip = 0, lKnee = 0, rKnee = 0;          // hip pitch (fwd +), knee bend
    double lSh = 8, rSh = 8, lEl = 10, rEl = 10;              // arm pitch, elbow bend
    double bodyTip = 0;                                       // whole-body rotation backward (fall/supine)

    const double cycleHz = action == "RUN" ? 1.5 : 0.9;
    const double s = std::sin(2 * std::numbers::pi * cycleHz * phase);
    if (action == "WALK" || action == "RUN") {
        const double amp = action == "RUN" ? 35 : 22;
        lHip = amp * s;
        rHip = -amp * s;
        lKnee = std::max(0.0, -s) * (action == "RUN" ? 70 : 35);
        rKnee = std::max(0.0, s) * (action == "RUN" ? 70 : 35);
        lSh = -amp * 0.8 * s;
        rSh = amp * 0.8 * s;
        lEl = rEl = action == "RUN" ? 80 : 20;
        torsoLean = action == "RUN" ? 10 : 3;
    } else if (action == "CROUCH") {
        pelvisY = 0.32 * H;
        lHip = rHip = 95;
        lKnee = rKnee = 125;
        torsoLean = 30;
        lSh = rSh = 40;
        lEl = rEl = 40;
    } else if (action == "REACH") {
        torsoLean = 40;
        rSh = 75;
        rEl = 5;
        lSh = 15;
    } else if (action == "POINT_AIM") {
        rSh = 90;
        rEl = 0;
        lSh = 80;
        lEl = 25;
    } else if (action == "PUSH_STRIKE") {
        torsoLean = 10;
        lSh = rSh = 85;
        lEl = rEl = 5 + 40 * (0.5 + 0.5 * std::cos(2 * std::numbers::pi * 1.5 * phase));
    } else if (action == "SEATED") {
        pelvisY = 0.26 * H;
        lHip = rHip = 90;
        lKnee = rKnee = 90;
        lSh = rSh = 30;
        lEl = rEl = 60;
    } else if (action == "FALL") {
        bodyTip = 90 * std::clamp(phase / 0.9, 0.0, 1.0);
        lSh = rSh = 30 + 60 * std::clamp(phase / 0.9, 0.0, 1.0);
    } else if (action == "SUPINE") {
        bodyTip = 90;
        lSh = rSh = 20;
    }

    std::array<Vec3, JointCount> j{};
    const Vec3 pelvis{0, pelvisY, 0};
    const Vec3 up = rotX({0, 1, 0}, torsoLean);
    j[Pelvis] = pelvis;
    j[Chest] = pelvis + up * (0.19 * H);
    j[Neck] = pelvis + up * (0.34 * H);
    j[Head] = pelvis + up * (0.40 * H);
    j[LShoulder] = j[Chest] + up * (0.10 * H) + Vec3{-shW, 0, 0};
    j[RShoulder] = j[Chest] + up * (0.10 * H) + Vec3{shW, 0, 0};
    auto arm = [&](Joint sh, Joint el, Joint hd, double pitch, double bend) {
        const Vec3 u = rotX(limbDir(pitch), 0);
        j[el] = j[sh] + u * upper;
        j[hd] = j[el] + limbDir(pitch + bend) * fore;
    };
    arm(LShoulder, LElbow, LHand, lSh, lEl);
    arm(RShoulder, RElbow, RHand, rSh, rEl);
    auto leg = [&](Joint hip, Joint knee, Joint foot, double x, double pitch, double bend) {
        j[hip] = pelvis + Vec3{x, -0.02 * H, 0};
        j[knee] = j[hip] + limbDir(pitch) * thigh;
        j[foot] = j[knee] + limbDir(pitch - bend) * shin;
    };
    leg(LHip, LKnee, LFoot, -hipW, lHip, lKnee);
    leg(RHip, RKnee, RFoot, hipW, rHip, rKnee);

    // Keep the lowest foot on the floor for upright poses.
    if (bodyTip == 0 && action != "SEATED") {
        const double minY = std::min(j[LFoot].y, j[RFoot].y);
        for (auto& p : j) p.y -= minY;
    }
    if (bodyTip > 0) { // rotate backward about the feet, then rest on the floor
        for (auto& p : j) p = rotX(p, -bodyTip);
        double minY = 1e9;
        for (auto& p : j) minY = std::min(minY, p.y);
        for (auto& p : j) p.y -= minY - 0.05 * H * (bodyTip / 90.0);
    }

    // To world.
    const double yr = degToRad(yawDeg), c = std::cos(yr), sn = std::sin(yr);
    auto toWorld = [&](const Vec3& p) { return Vec3{root.x + p.x * c - p.z * sn, root.y + p.y, root.z + p.x * sn + p.z * c}; };
    Skeleton sk;
    for (int i = 0; i < JointCount; ++i) sk.joints[i] = toWorld(j[i]);

    // IK overrides in world space.
    const Vec3 fwd{sn, 0, -c};
    auto solveArm = [&](Joint sh, Joint el, Joint hd, const Vec3& target, double side) {
        const Vec3 right{c, 0, sn};
        const Vec3 pole = sk.joints[sh] + Vec3{0, -1, 0} * 0.3 + right * (0.3 * side) - fwd * 0.2;
        Vec3 hand;
        sk.joints[el] = solveTwoBoneIk(sk.joints[sh], upper, fore, target, pole, hand);
        sk.joints[hd] = hand;
    };
    if (ik.rightHand) solveArm(RShoulder, RElbow, RHand, *ik.rightHand, 1);
    if (ik.leftHand) solveArm(LShoulder, LElbow, LHand, *ik.leftHand, -1);

    const Vec3 headUp = normalize(sk.joints[Head] - sk.joints[Neck]);
    Vec3 look = bodyTip > 45 ? headUp : normalize(fwd - headUp * dot(fwd, headUp) + Vec3{0, -0.05, 0});
    sk.eye = sk.joints[Head] + look * (0.06 * H) + headUp * (0.005 * H);
    if (ik.lookAt) look = normalize(*ik.lookAt - sk.eye);
    sk.lookDir = look;
    return sk;
}

} // namespace veritas
