#include "core/CaseManager.h"
#include "core/Uuid.h"
#include "training/TrainingManager.h"

#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

using namespace veritas;

class TestTraining : public QObject {
    Q_OBJECT
private:
    QTemporaryDir tmp;

    MarkerRecord marker(CaseManager& cm, const QString& label, Vec3 p, const QString& layer = {}) {
        const QString cid = cm.currentCase().caseId;
        MarkerRecord m{newId(), cid, cm.db().nextMarkerNumber(cid), label, label, p, std::nullopt, {}, layer};
        cm.saveMarker(m, true);
        return m;
    }

    // Instructor case: 3 markers (2 hidden clues), 1 reference ruler, 1 actor with base +
    // two hypothesis branches (one is the reference solution).
    struct Fixture {
        QString folder, clueA, clueB, visible, ruler, actor, hypStudent, hypRef;
    };
    Fixture buildInstructorCase(CaseManager& cm, TrainingManager& tm, const QString& title) {
        Fixture f;
        QString err;
        if (!cm.createCase(tmp.path(), title, CaseMode::Training, "instructor-pw", "Prof. Ames", &err)) return f;
        f.folder = cm.caseRoot();
        const QString cid = cm.currentCase().caseId;
        QFile ev(tmp.filePath(title + "-statement.txt"));
        ev.open(QIODevice::WriteOnly);
        ev.write("Witness saw a man near the door.");
        ev.close();
        cm.importEvidence(ev.fileName(), &err);
        f.clueA = marker(cm, "Shell casing", {1.0, 0.0, 2.0}).markerId;
        f.clueB = marker(cm, "Blood drop", {-2.0, 0.0, -1.0}).markerId;
        f.visible = marker(cm, "Door", {0.0, 1.0, -4.0}).markerId;
        tm.setClue(f.clueA, true, "Look near the sofa", 2.0);
        tm.setClue(f.clueB, true, "", 1.0);
        MeasurementRecord r{newId(), cid, MeasurementType::Ruler, "R1", {0, 0, 0}, {2, 0, 0}, 0, 200};
        cm.saveMeasurement(r, true);
        f.ruler = r.measurementId;
        RubricItem mi;
        mi.kind = RubricKind::Measurement;
        mi.targetId = r.measurementId;
        mi.points = 3;
        mi.tolerance = 0.1;
        mi.description = "Measure sofa to door";
        tm.addRubricItem(mi);
        RubricItem man;
        man.kind = RubricKind::Manual;
        man.points = 4;
        man.description = "Written hypothesis";
        tm.addRubricItem(man);

        ActorRecord a{newId(), cid, "Suspect A", ActorRole::Suspect, 180, "#EF4444"};
        cm.saveActor(a, true);
        f.actor = a.actorId;
        cm.saveKeyframe({newId(), a.actorId, 0, {0, 0, -3}, 0, "IDLE", {}, {}, false, {}}, true);
        f.hypStudent = tm.createHypothesis("Entered through door", "", false, {}, true);
        f.hypRef = tm.createHypothesis("Solution", "Entered via window", true);
        cm.saveKeyframe({newId(), a.actorId, 5, {1, 0, 1}, 90, "WALK", {}, {}, false, f.hypStudent}, true);
        cm.saveKeyframe({newId(), a.actorId, 5, {3, 0, 0}, 90, "CROUCH", {}, {}, false, f.hypRef}, true);
        return f;
    }

private slots:
    void cluesHiddenFromStudents() {
        CaseManager cm;
        TrainingManager tm(cm);
        auto f = buildInstructorCase(cm, tm, "Clues");
        QVERIFY(!f.folder.isEmpty());
        QCOMPARE(tm.clues().size(), size_t(2));
        QVERIFY(tm.isClue(f.clueA));
        QCOMPARE(tm.visibleMarkers().size(), size_t(3)); // instructor sees everything
        QVERIFY(tm.startSession(TrainingRole::Student, "Jo"));
        QVERIFY(!tm.activeLayerId().isEmpty());
        auto vis = tm.visibleMarkers();
        QCOMPARE(vis.size(), size_t(1));
        QCOMPARE(vis[0].markerId, f.visible);
        // Reusing the same student name reuses the layer.
        const QString layer = tm.activeLayerId();
        QVERIFY(tm.startSession(TrainingRole::Student, "Jo"));
        QCOMPARE(tm.activeLayerId(), layer);
        // CLUE_FOUND rubric rows follow the clue list.
        int clueItems = 0;
        for (auto& it : tm.rubric()) clueItems += it.kind == RubricKind::ClueFound;
        QCOMPARE(clueItems, 2);
        QVERIFY(tm.setClue(f.clueB, false));
        clueItems = 0;
        for (auto& it : tm.rubric()) clueItems += it.kind == RubricKind::ClueFound;
        QCOMPARE(clueItems, 1);
        QCOMPARE(cm.db().verifyAuditChain(cm.currentCase().caseId), qint64(-1));
    }

    void hypothesesBranchTimeline() {
        CaseManager cm;
        TrainingManager tm(cm);
        auto f = buildInstructorCase(cm, tm, "Hypotheses");
        QCOMPARE(tm.hypotheses().size(), size_t(2));
        QCOMPARE(tm.visibleKeyframes(f.actor).size(), size_t(1)); // base only
        tm.setActiveHypothesis(f.hypStudent);
        auto kf = tm.visibleKeyframes(f.actor);
        QCOMPARE(kf.size(), size_t(3)); // base + copied base + branch keyframe
        tm.setActiveHypothesis(f.hypRef);
        kf = tm.visibleKeyframes(f.actor);
        QCOMPARE(kf.size(), size_t(2));
        QCOMPARE(kf.back().actionState, QString("CROUCH"));
        QVERIFY(tm.deleteHypothesis(f.hypRef));
        QVERIFY(tm.activeHypothesisId().isEmpty());
        QCOMPARE(cm.db().keyframes(f.actor).size(), size_t(3));
    }

    void gradingRules() {
        CaseManager cm;
        TrainingManager tm(cm);
        auto f = buildInstructorCase(cm, tm, "Grading");
        tm.startSession(TrainingRole::Student, "Sam");
        const QString layer = tm.activeLayerId();
        const QString cid = cm.currentCase().caseId;
        marker(cm, "found casing", {1.1, 0.0, 2.15}, layer); // 18 cm from clue A
        marker(cm, "wrong spot", {-2.0, 0.0, 1.0}, layer);   // 2 m from clue B
        MeasurementRecord m{newId(), cid, MeasurementType::Ruler, "S-R1", {2.05, 0, 0}, {0.02, 0, 0}, 0, 203, layer};
        cm.saveMeasurement(m, true);

        auto g = tm.grade(layer);
        QCOMPARE(g.layer.ownerName, QString("Sam"));
        QCOMPARE(g.maximum, 2.0 + 1.0 + 3.0 + 4.0);
        QCOMPARE(g.total, 2.0 + 3.0); // clue A + measurement (reversed endpoints)
        QString manualId;
        for (auto& l : g.lines)
            if (l.item.kind == RubricKind::Manual) manualId = l.item.itemId;
        QVERIFY(tm.setManualScore(layer, manualId, 9.0, "Good reasoning")); // clamped to 4
        g = tm.grade(layer);
        QCOMPARE(g.total, 9.0);
        QCOMPARE(g.percent(), 90.0);
    }

    void packageRoundTrip() {
        CaseManager cm;
        TrainingManager tm(cm);
        auto f = buildInstructorCase(cm, tm, "Package");
        const QString cid = cm.currentCase().caseId;
        QString out, err;
        QVERIFY(!tm.exportStudentPackage(tmp.path(), "short", &out, &err));
        QVERIFY2(tm.exportStudentPackage(tmp.path(), "student-pass", &out, &err), qPrintable(err));
        QVERIFY(QFileInfo::exists(out + "/case.vdb"));
        cm.closeCase();

        // Student opens the package: no clues, no rubric, no reference hypothesis.
        {
            CaseManager scm;
            TrainingManager stm(scm);
            QVERIFY(!scm.openCase(out, "instructor-pw", "Kim", &err));
            QVERIFY2(scm.openCase(out, "student-pass", "Kim", &err), qPrintable(err));
            QVERIFY(stm.isStudentPackage());
            QCOMPARE(stm.role(), TrainingRole::Student);
            QVERIFY(!stm.activeLayerId().isEmpty());
            QVERIFY(!stm.startSession(TrainingRole::Instructor, "Kim"));
            QCOMPARE(scm.currentCase().caseId, cid);
            QCOMPARE(scm.db().markers(cid).size(), size_t(1));
            QVERIFY(stm.clues().empty());
            QVERIFY(stm.rubric().empty());
            QCOMPARE(stm.hypotheses().size(), size_t(1));
            QCOMPARE(scm.db().keyframes(f.actor).size(), size_t(3));
            QVERIFY(scm.currentCase().description.contains("Hidden clues to find: 2"));
            QVERIFY(scm.currentCase().description.contains("Look near the sofa"));
            QCOMPARE(scm.db().evidence(cid).size(), size_t(1));
            for (const auto& v : scm.verifyAllEvidence()) QVERIFY(v.status == VerifyStatus::Ok);
            for (const auto& e : scm.db().auditLog(cid))
                QVERIFY(!e.detailsJson.contains(f.clueA)); // instructor log not shipped
            MarkerRecord m{newId(), cid, scm.db().nextMarkerNumber(cid), "casing?", "", {0.95, 0, 2.1}, std::nullopt,
                           {}, stm.activeLayerId()};
            QVERIFY(scm.saveMarker(m, true));
            scm.closeCase();
        }

        // Instructor imports the submission and grades it.
        QVERIFY(cm.openCase(f.folder, "instructor-pw", "Prof. Ames", &err));
        QCOMPARE(tm.role(), TrainingRole::Instructor);
        QVERIFY(tm.importSubmission(out, "wrong-pass", &err).empty());
        auto layers = tm.importSubmission(out, "student-pass", &err);
        QCOMPARE(layers.size(), size_t(1));
        QCOMPARE(tm.layer(layers[0])->ownerName, QString("Kim"));
        auto g = tm.grade(layers[0]);
        QCOMPARE(g.total, 2.0);
        // Re-import is idempotent.
        QCOMPARE(tm.importSubmission(out, "student-pass", &err).size(), size_t(1));
        QCOMPARE(cm.db().markers(cid).size(), size_t(4));
        QCOMPARE(cm.db().verifyAuditChain(cid), qint64(-1));
    }

    void forensicCasesCannotBePackaged() {
        CaseManager cm;
        TrainingManager tm(cm);
        QString err, out;
        QVERIFY(cm.createCase(tmp.path(), "Real", CaseMode::Forensic, "pw", "Det", &err));
        QVERIFY(!tm.exportStudentPackage(tmp.path(), "student-pass", &out, &err));
    }
};

QTEST_GUILESS_MAIN(TestTraining)
#include "test_training.moc"
