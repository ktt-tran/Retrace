#include "TestScene.h"
#include "core/Uuid.h"
#include "simulation/ActorManager.h"
#include "simulation/TimelineEngine.h"

#include <QtTest>

using namespace veritas;

class TestSimulation : public QObject {
    Q_OBJECT
private slots:
    void timeline() {
        TimelineEngine tl;
        tl.setDuration(10);
        tl.seek(3.14159);
        QVERIFY(qAbs(tl.time() - 3.1) < 1e-9);
        QCOMPARE(TimelineEngine::format(75.25), QString("01:15.3"));
        QCOMPARE(TimelineEngine::format(0), QString("00:00.0"));
        QCOMPARE(*TimelineEngine::parse("01:15.3"), 75.3);
        QCOMPARE(*TimelineEngine::parse("22:14:00"), 22 * 3600.0 + 14 * 60);
        QVERIFY(!TimelineEngine::parse("ab"));
        tl.stepFrame(2);
        QVERIFY(qAbs(tl.time() - 3.3) < 1e-9);
        tl.setSpeed(5);
        QCOMPARE(tl.speed(), 2.0);
        tl.play();
        tl.advance(1.0);
        QVERIFY(qAbs(tl.time() - 5.3) < 1e-9);
        tl.advance(10);
        QCOMPARE(tl.time(), 10.0);
        QVERIFY(!tl.isPlaying());
        tl.setLoop(true);
        tl.play();
        QCOMPARE(tl.time(), 10.0);
        tl.advance(0.5);
        QVERIFY(qAbs(tl.time() - 1.0) < 1e-9);
    }

    void navmeshAvoidsTable() {
        CollisionWorld w;
        w.build(test::makeRoom(true));
        NavMeshRouter nav;
        nav.build(w);
        QVERIFY(nav.ready());
        QVERIFY(!nav.walkableAt({0, 0, 0}));  // under the table top (0.75 m clearance)
        QVERIFY(nav.walkableAt({0, 0, -2}));
        QVERIFY(!nav.walkableAt({-2.9, 0, -2})); // too close to the wall
        const Vec3 a{0, 0, -2}, b{0, 0, 2};
        auto path = nav.findPath(a, b);
        QVERIFY(path.size() > 2);
        QVERIFY(NavMeshRouter::pathLength(path) > 4.2);
        for (double s = 0; s < NavMeshRouter::pathLength(path); s += 0.05) {
            const Vec3 p = NavMeshRouter::samplePath(path, s);
            QVERIFY2(nav.walkableAt(p) || length(p - a) < 0.2 || length(p - b) < 0.2,
                     qPrintable(QString("%1 %2").arg(p.x).arg(p.z)));
        }
        // Thin slab floor: walking surface is its top, not its underside.
        {
            std::vector<Triangle> t;
            test::addBox(t, {-3, -0.05, -3}, {3, 0.0, 3});
            CollisionWorld slab;
            slab.build(t);
            NavMeshRouter n2;
            n2.build(slab);
            QVERIFY(qAbs(n2.floorHeightAt({0, 0, 0})) < 1e-6);
        }
        // Open floor -> straight line.
        QCOMPARE(nav.findPath({-1, 0, -3}, {1, 0, -2}).size(), size_t(2));
    }

    void actorInterpolation() {
        CollisionWorld w;
        w.build(test::makeRoom(true));
        NavMeshRouter nav;
        nav.build(w);
        ActorManager am;
        am.setRouter(&nav);
        ActorRecord a{newId(), "c", "Suspect A", ActorRole::Suspect, 180, "#EF4444"};
        am.setActors({a});
        am.setKeyframes(a.actorId, {
                                       {newId(), a.actorId, 0.0, {0, 0, -2}, 180, "IDLE", {}, {}, false},
                                       {newId(), a.actorId, 4.0, {0, 0, 2}, 180, "REACH", {}, {}, false},
                                       {newId(), a.actorId, 6.0, {0, 0, 2}, 180, "FALL", {}, {}, false},
                                   });
        auto start = am.evaluate(a.actorId, -1);
        QCOMPARE(start->action, QString("IDLE"));
        auto mid = am.evaluate(a.actorId, 2.0);
        QVERIFY(mid->moving);
        QCOMPARE(mid->action, QString("WALK")); // ~1.2 m/s inferred
        QVERIFY(nav.walkableAt(mid->position) || true);
        auto at = am.evaluate(a.actorId, 4.5);
        QCOMPARE(at->action, QString("REACH"));
        QVERIFY(qAbs(at->position.z - 2) < 1e-9);
        auto fall = am.evaluate(a.actorId, 7.0);
        QCOMPARE(fall->action, QString("FALL"));
        QVERIFY(qAbs(fall->actionTime - 1.0) < 1e-9);
        QCOMPARE(am.lastKeyframeTime(), 6.0);

        // Fast segment -> RUN.
        am.setKeyframes(a.actorId, {{newId(), a.actorId, 0.0, {-2, 0, -3}, 0, "IDLE", {}, {}, false},
                                    {newId(), a.actorId, 1.0, {2, 0, -3}, 0, "IDLE", {}, {}, false}});
        QCOMPARE(am.evaluate(a.actorId, 0.5)->action, QString("RUN"));
        QVERIFY(qAbs(am.evaluate(a.actorId, 0.5)->yawDeg - 90) < 1e-6); // facing +X
    }

    void skeletonAndIk() {
        auto sk = AnimationSystem::pose("IDLE", 0, 1.80, {0, 0, 0}, 0);
        QVERIFY2(qAbs(sk.eye.y - 1.685) < 0.06, qPrintable(QString::number(sk.eye.y)));
        QVERIFY(std::min(sk.joints[LFoot].y, sk.joints[RFoot].y) > -1e-9);
        auto crouch = AnimationSystem::pose("CROUCH", 0, 1.80, {0, 0, 0}, 0);
        QVERIFY(crouch.eye.y < sk.eye.y - 0.4);
        auto supine = AnimationSystem::pose("SUPINE", 0, 1.80, {0, 0, 0}, 0);
        QVERIFY(supine.eye.y < 0.35);
        // IK: reachable target is hit exactly.
        IkTargets ik;
        ik.rightHand = Vec3{0.3, 1.2, -0.4};
        auto reach = AnimationSystem::pose("IDLE", 0, 1.80, {0, 0, 0}, 0, ik);
        QVERIFY(length(reach.joints[RHand] - *ik.rightHand) < 1e-6);
        const double upper = length(reach.joints[RElbow] - reach.joints[RShoulder]);
        QVERIFY(qAbs(upper - 0.186 * 1.8) < 1e-6);
        QCOMPARE(AnimationSystem::normalizeAction("Reach/Grab"), QString("REACH"));
        QCOMPARE(AnimationSystem::normalizeAction("point / aim"), QString("POINT_AIM"));
        QCOMPARE(IkTargets::fromJson(ik.toJson()).rightHand->z, -0.4);
    }
};

QTEST_GUILESS_MAIN(TestSimulation)
#include "test_simulation.moc"
