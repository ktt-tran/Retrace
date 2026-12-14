// GUI smoke test: needs a display (run under xvfb-run on CI/Linux).
#include "ui/MainWindow.h"
#include "ui/TrainingDock.h"

#include <QAction>
#include <QSurfaceFormat>
#include <QTemporaryDir>
#include <QtTest>

using namespace veritas;

class TestUi : public QObject {
    Q_OBJECT
private:
    static void trigger(MainWindow& w, const QString& text) {
        for (auto* a : w.findChildren<QAction*>())
            if (a->text() == text) return a->trigger();
        QFAIL(qPrintable("no action " + text));
    }
    static void clickWorld(MainWindow& w, const Vec3& p) {
        double sx, sy;
        QVERIFY(w.viewport()->camera().project(p, sx, sy));
        QTest::mouseClick(w.viewport(), Qt::LeftButton, {}, QPoint(int(sx), int(sy)));
    }

private slots:
    void toolsCreateRecords() {
        QTemporaryDir tmp;
        MainWindow w;
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QVERIFY(w.createCaseAt(tmp.path(), "UI Test", CaseMode::Forensic, "passphrase1", "Tester"));
        w.setCameraMode(CameraMode::TopDownOrtho);
        QTest::qWait(100);
        auto& cm = w.caseManager();
        const QString cid = cm.currentCase().caseId;

        trigger(w, "Pin Evidence");
        clickWorld(w, {1, 0, 1});
        QTRY_COMPARE(cm.db().markers(cid).size(), size_t(1));
        QVERIFY(qAbs(cm.db().markers(cid)[0].pos.x - 1) < 0.05);

        trigger(w, "Laser Ruler");
        clickWorld(w, {0, 0, 0});
        clickWorld(w, {2, 0, 0});
        QTRY_COMPARE(cm.db().measurements(cid).size(), size_t(1));
        QVERIFY(qAbs(cm.db().measurements(cid)[0].distanceCm - 200) < 5);

        trigger(w, "Trajectory Ray");
        clickWorld(w, {-1, 0, -1});
        clickWorld(w, {-2, 0, -2});
        QTRY_COMPARE(cm.db().measurements(cid).size(), size_t(2));
        QCOMPARE(cm.db().measurements(cid)[1].coneAngleDeg, 2.5);

        trigger(w, "Select");
        clickWorld(w, {1, 0.12, 1});
        QTRY_VERIFY(w.exportReport(tmp.filePath("r.pdf")));
        QCOMPARE(cm.db().verifyAuditChain(cid), qint64(-1));
    }

    void trainingStudentLayer() {
        QTemporaryDir tmp;
        MainWindow w;
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QVERIFY(w.createCaseAt(tmp.path(), "UI Training", CaseMode::Training, "passphrase1", "Prof"));
        QVERIFY(w.trainingDock()->isVisibleTo(&w));
        w.setCameraMode(CameraMode::TopDownOrtho);
        QTest::qWait(100);
        auto& cm = w.caseManager();
        auto& tm = w.training();
        const QString cid = cm.currentCase().caseId;
        trigger(w, "Pin Evidence");
        clickWorld(w, {1, 0, 1});
        QTRY_COMPARE(cm.db().markers(cid).size(), size_t(1));
        const QString clue = cm.db().markers(cid)[0].markerId;
        QVERIFY(cm.db().markers(cid)[0].layerId.isEmpty());
        QVERIFY(tm.setClue(clue, true, "hint", 1));

        QVERIFY(tm.startSession(TrainingRole::Student, "Ana"));
        QVERIFY(tm.visibleMarkers().empty());
        trigger(w, "Pin Evidence");
        clickWorld(w, {1.1, 0, 1});
        QTRY_COMPARE(cm.db().markers(cid).size(), size_t(2));
        for (const auto& m : cm.db().markers(cid))
            if (m.markerId != clue) QCOMPARE(m.layerId, tm.activeLayerId());
        trigger(w, "Select");
        const QString layer = tm.activeLayerId();
        QVERIFY(tm.startSession(TrainingRole::Instructor, "Prof"));
        w.trainingDock()->showGrade(layer);
        QCOMPARE(tm.inspectedLayerId(), layer);
        QCOMPARE(tm.grade(layer).total, 1.0);
        QVERIFY(w.exportReport(tmp.filePath("t.pdf")));
        QCOMPARE(cm.db().verifyAuditChain(cid), qint64(-1));
    }
};

int main(int argc, char** argv) {
    QSurfaceFormat fmt;
    fmt.setVersion(3, 3);
    fmt.setProfile(QSurfaceFormat::CoreProfile);
    fmt.setDepthBufferSize(24);
    QSurfaceFormat::setDefaultFormat(fmt);
    QApplication app(argc, argv);
    TestUi t;
    return QTest::qExec(&t, argc, argv);
}
#include "test_ui.moc"
