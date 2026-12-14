#include "TestScene.h"
#include "forensics/EvidencePinTool.h"
#include "forensics/MeasurementTool.h"
#include "forensics/ScaleCalibrator.h"
#include "forensics/TrajectoryTool.h"
#include "viewport/CameraController.h"
#include "viewport/LightingSystem.h"

#include <QTimeZone>
#include <QtTest>

using namespace veritas;

class TestForensics : public QObject {
    Q_OBJECT
private slots:
    void ruler() {
        auto r = MeasurementTool::measure({0, 0, 0}, {3, 4, 0});
        QCOMPARE(qRound(r.distanceCm * 1000), 500000);
        QVERIFY(qAbs(r.horizontalCm - 300) < 1e-9);
        QVERIFY(qAbs(r.verticalCm - 400) < 1e-9);
        QVERIFY(qAbs(r.distanceIn - 196.8503937) < 1e-6);
        QVERIFY(qAbs(MeasurementTool::polygonAreaM2({{0, 0, 0}, {2, 0, 0}, {2, 0, 3}, {0, 0, 3}}) - 6.0) < 1e-12);
    }

    void calibration() {
        // Doorway measures 0.5 raw units at scale 1 -> real 203.2 cm.
        auto c = ScaleCalibrator::calibrate({0, 0, 0}, {0, 0.5, 0}, 1.0, 203.2, LengthUnit::Centimeters);
        QVERIFY(c);
        QVERIFY(qAbs(c->newScaleFactor - 4.064) < 1e-12);
        QVERIFY(qAbs(c->relativeRescale - 4.064) < 1e-12);
        // Re-calibrating an already scaled world: picks are in scaled units.
        auto c2 = ScaleCalibrator::calibrate({0, 0, 0}, {0, 2.032, 0}, 4.064, 80, LengthUnit::Inches);
        QVERIFY(qAbs(c2->newScaleFactor - 4.064) < 1e-9);
        QVERIFY(qAbs(c2->relativeRescale - 1.0) < 1e-9);
        QVERIFY(!ScaleCalibrator::calibrate({0, 0, 0}, {0, 0, 0}, 1, 10, LengthUnit::Meters));
    }

    void raycastAndRescale() {
        CollisionWorld w;
        w.build(test::makeRoom(true));
        auto hit = w.castRay({{0, 2, 0}, {0, -1, 0}});
        QVERIFY(hit);
        QVERIFY(qAbs(hit->point.y - 0.75) < 1e-9); // table top
        QVERIFY(hit->normal.y > 0.99);
        auto wall = w.castRay({{0, 1, 0}, {0, 0, -1}});
        QVERIFY(qAbs(wall->point.z + 4) < 1e-9);
        QVERIFY(wall->normal.z > 0.99);
        w.rescale(2.0);
        QVERIFY(qAbs(w.castRay({{0, 4, 0}, {0, -1, 0}})->point.y - 1.5) < 1e-9);
    }

    void pins() {
        CollisionWorld w;
        w.build(test::makeRoom(false));
        auto m = EvidencePinTool::pin(w, {{1, 2, 1}, {0, -1, 0}}, "case", 7);
        QVERIFY(m);
        QCOMPARE(m->label, QString("#07"));
        QVERIFY(qAbs(m->pos.y) < 1e-9);
        std::vector<MarkerRecord> ms{*m};
        QCOMPARE(EvidencePinTool::pickMarker(ms, {{1, 2, 1}, {0, -1, 0}}, 0.2), 0);
        QCOMPARE(EvidencePinTool::pickMarker(ms, {{2, 2, 1}, {0, -1, 0}}, 0.2), -1);
    }

    void trajectory() {
        CollisionWorld w;
        w.build(test::makeRoom(false));
        // Bullet travelling in +Z, level, through points at z=0 and z=1 (height 1.2 m).
        auto t = TrajectoryTool::analyze({0, 1.2, 0}, {0, 1.2, 1}, 2.5, &w, 32);
        QVERIFY(qAbs(t.elevationDeg) < 1e-9);
        QVERIFY(qAbs(t.azimuthDeg - 180) < 1e-9); // travelling south
        QVERIFY(t.forwardHit && qAbs(t.forwardHit->point.z - 4) < 1e-9);
        QVERIFY(t.backwardHit && qAbs(t.backwardHit->point.z + 4) < 1e-9);
        QVERIFY(qAbs(t.coneRadiusAtBackwardHitM - 4 * std::tan(degToRad(2.5))) < 1e-9);
        QCOMPARE(t.originZone.size(), size_t(32));
        const double r = 4 * std::tan(degToRad(2.5));
        QVERIFY(qAbs(t.originZoneAreaM2 - std::numbers::pi * r * r) / (std::numbers::pi * r * r) < 0.02);
    }

    void cameraRay() {
        CameraController cam;
        cam.setViewportSize(800, 600);
        cam.setMode(CameraMode::FreeFly);
        cam.setPose({0, 1.6, 0}, 0, 0);
        auto r = cam.screenRay(400, 300);
        QVERIFY(qAbs(r.dir.z + 1) < 1e-4);
        double sx, sy;
        QVERIFY(cam.project({0, 1.6, -5}, sx, sy));
        QVERIFY(qAbs(sx - 400) < 0.5 && qAbs(sy - 300) < 0.5);
        cam.setMode(CameraMode::TopDownOrtho);
        cam.setTarget({0, 0, 0});
        auto down = cam.screenRay(400, 300);
        QVERIFY(down.dir.y < -0.999);
    }

    void sunPosition() {
        // Solar noon at Greenwich on the June solstice: elevation = 90 - (51.4769 - 23.44) ≈ 61.96.
        const QDateTime noon(QDate(2025, 6, 21), QTime(12, 2), QTimeZone::utc());
        auto s = LightingSystem::sunPosition(noon, 51.4769, 0.0);
        QVERIFY2(qAbs(s.elevationDeg - 61.97) < 0.3, qPrintable(QString::number(s.elevationDeg)));
        QVERIFY(qAbs(s.azimuthDeg - 180) < 2.0);
        // Equinox sunrise in the east, Quito-ish latitude.
        const QDateTime morning(QDate(2025, 3, 20), QTime(12, 0), QTimeZone::utc()); // ~07:00 local at -75 deg
        auto m = LightingSystem::sunPosition(morning, 0.0, -78.5);
        QVERIFY(qAbs(m.azimuthDeg - 90) < 3.0);
        QVERIFY(m.elevationDeg > 0 && m.elevationDeg < 25);
        auto st = LightingSystem::compute(QDateTime(QDate(2025, 6, 21), QTime(0, 0), QTimeZone::utc()), 51.48, 0);
        QCOMPARE(st.period, QString("ASTRONOMICAL_TWILIGHT")); // sun ~ -15 deg at midnight
        QVERIFY(st.sun.elevationDeg < 0);
        QVERIFY(st.ambientLevel < 0.3);
    }

    void moonPhase() {
        double illum = 0;
        LightingSystem::moonPosition(QDateTime(QDate(2024, 10, 17), QTime(11, 26), QTimeZone::utc()), 40, -74, &illum);
        QVERIFY2(illum > 0.97, qPrintable(QString::number(illum))); // full moon
        LightingSystem::moonPosition(QDateTime(QDate(2024, 11, 1), QTime(12, 47), QTimeZone::utc()), 40, -74, &illum);
        QVERIFY2(illum < 0.03, qPrintable(QString::number(illum))); // new moon
    }
};

QTEST_GUILESS_MAIN(TestForensics)
#include "test_forensics.moc"
