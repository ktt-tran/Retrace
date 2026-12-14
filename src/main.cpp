// Veritas 3D — application entry point.
//
// Usage:
//   Veritas3D                         interactive desktop application
//   Veritas3D --demo-case <dir>       create a populated TRAINING demo case in <dir>
//            [--training-demo] [--student <name>]
//            [--time <sec>] [--camera orbit|top|pov] [--screenshot <png>] [--report <pdf>] [--quit]
#include "core/Uuid.h"
#include "forensics/MeasurementTool.h"
#include "forensics/ScaleCalibrator.h"
#include "ui/MainWindow.h"
#include "ui/TrainingDock.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QFile>
#include <QEventLoop>
#include <QPalette>
#include <QStyleFactory>
#include <QSurfaceFormat>
#include <QTimer>

using namespace veritas;

static void applyDarkTheme(QApplication& app) {
    app.setStyle(QStyleFactory::create("Fusion"));
    QPalette p;
    p.setColor(QPalette::Window, QColor(30, 33, 39));
    p.setColor(QPalette::WindowText, QColor(229, 231, 235));
    p.setColor(QPalette::Base, QColor(22, 24, 29));
    p.setColor(QPalette::AlternateBase, QColor(36, 40, 47));
    p.setColor(QPalette::Text, QColor(229, 231, 235));
    p.setColor(QPalette::Button, QColor(42, 46, 54));
    p.setColor(QPalette::ButtonText, QColor(229, 231, 235));
    p.setColor(QPalette::Highlight, QColor(59, 130, 246));
    p.setColor(QPalette::HighlightedText, Qt::white);
    p.setColor(QPalette::ToolTipBase, QColor(17, 24, 39));
    p.setColor(QPalette::ToolTipText, Qt::white);
    p.setColor(QPalette::PlaceholderText, QColor(107, 114, 128));
    p.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(107, 114, 128));
    p.setColor(QPalette::Disabled, QPalette::Text, QColor(107, 114, 128));
    app.setPalette(p);
}

static void waitFor(const std::function<bool()>& done, int ms) {
    QEventLoop loop;
    QTimer poll;
    QObject::connect(&poll, &QTimer::timeout, &loop, [&] { if (done()) loop.quit(); });
    poll.start(50);
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
}

static bool buildDemoCase(MainWindow& w, const QString& dir) {
    QDir(dir).removeRecursively();
    QDir().mkpath(dir);
    if (!w.createCaseAt(dir, "Demo - 14 Elm Street", CaseMode::Training, "demo-passphrase", "Instructor")) return false;
    auto& cm = w.caseManager();
    w.loadDemoSceneBlocking();
    CaseRecord c = cm.currentCase();
    c.description = "Training scenario: reported burglary and assault at a residence. Suspect A entered through the "
                    "north door, took a briefcase from the desk and struck the occupant near the sofa.";
    c.incidentDatetime = "2026-11-03T22:14:00-05:00";
    c.gpsLat = 40.7128;
    c.gpsLon = -74.0060;
    cm.updateCaseInfo(c);
    const QString cid = c.caseId;
    {
        QFile f(dir + "/witness_statement_W1.txt");
        f.open(QIODevice::WriteOnly);
        f.write("Statement of Witness B, taken 2026-11-04 by Ofc. Lee.\nAt about 22:14 I saw a man enter through the "
                "north door of number 14. He went to the desk and picked up a briefcase, then hit the occupant near the sofa.\n");
        f.close();
        if (auto e = cm.importEvidence(f.fileName()))
            cm.annotateEvidence(e->fileId, "Witness B written statement", "2026-11-04 09:30", "Ofc. Lee", "statement,witness");
    }
    auto marker = [&](Vec3 p, const QString& notes) {
        MarkerRecord m{newId(), cid, cm.db().nextMarkerNumber(cid), {}, notes, p, Vec3{0, 1, 0}, {}};
        m.label = QString("#%1").arg(m.markerNumber, 2, 10, QChar('0'));
        cm.saveMarker(m, true);
    };
    marker({1.5, 0.0, -3.7}, "Pry marks on door frame");
    marker({2.1, 0.75, 0.9}, "Dust outline where briefcase sat");
    marker({-1.2, 0.0, 1.9}, "Blood droplets on rug");
    marker({-0.4, 0.0, 0.6}, "Shell casing");
    // Calibrate on the 203.2 cm doorway (the demo room is already metric, so the factor stays 1.0).
    if (auto cal = ScaleCalibrator::calibrate({1.5, 0.0, -4.0}, {1.5, 2.032, -4.0}, 1.0, 203.2, LengthUnit::Centimeters))
        cm.setWorldScale(cal->newScaleFactor, {{"reference", "north doorway height"}, {"known_cm", 203.2}});
    MeasurementRecord r{newId(), cid, MeasurementType::Ruler, "R1", {1.5, 0.0, -3.7}, {-1.2, 0.0, 1.9}, 0, 0};
    r.distanceCm = MeasurementTool::measure(r.start, r.end).distanceCm;
    cm.saveMeasurement(r, true);
    MeasurementRecord t{newId(), cid, MeasurementType::Trajectory, "T1", {0.9, 1.35, -1.4}, {0.1, 1.22, -0.2}, 2.5, 0};
    t.distanceCm = MeasurementTool::measure(t.start, t.end).distanceCm;
    cm.saveMeasurement(t, true);
    return true;
}

// Instructor setup on top of the demo case: one hidden clue, a rubric, a hypothesis branch,
// and a graded submission from a student layer.
static void buildTrainingDemo(MainWindow& w) {
    auto& cm = w.caseManager();
    auto& tm = w.training();
    const QString cid = cm.currentCase().caseId;
    QString casing, ruler;
    for (const auto& m : cm.db().markers(cid))
        if (m.notes == "Shell casing") casing = m.markerId;
    for (const auto& m : cm.db().measurements(cid))
        if (m.label == "R1") ruler = m.measurementId;
    tm.setClue(casing, true, "Something small and metallic near the coffee table", 2.0);
    RubricItem meas;
    meas.kind = RubricKind::Measurement;
    meas.targetId = ruler;
    meas.points = 2;
    meas.tolerance = 0.15;
    meas.description = "Reproduce measurement R1 (door to blood droplets)";
    tm.addRubricItem(meas);
    RubricItem manual;
    manual.kind = RubricKind::Manual;
    manual.points = 3;
    manual.description = "Written hypothesis consistent with the evidence";
    const QString manualId = tm.addRubricItem(manual);
    tm.createHypothesis("Alt: entry via window", "Student-facing alternative to test", false, {}, true);

    // A student's work (as it would come back from an exported package).
    tm.startSession(TrainingRole::Student, "Jordan Lee");
    const QString layer = tm.activeLayerId();
    MarkerRecord m{newId(), cid, cm.db().nextMarkerNumber(cid), {}, "Casing under table edge", {-0.32, 0.0, 0.71},
                   Vec3{0, 1, 0}, {}, layer};
    m.label = QString("#%1").arg(m.markerNumber, 2, 10, QChar('0'));
    cm.saveMarker(m, true);
    MeasurementRecord r{newId(), cid, MeasurementType::Ruler, "J-R1", {1.45, 0.0, -3.65}, {-1.1, 0.0, 1.85}, 0, 0, layer};
    r.distanceCm = MeasurementTool::measure(r.start, r.end).distanceCm;
    cm.saveMeasurement(r, true);
    tm.startSession(TrainingRole::Instructor, cm.operatorName());
    tm.setManualScore(layer, manualId, 2, "Sequence plausible; missed the second entry point");
    w.trainingDock()->refresh();
    w.trainingDock()->showGrade(layer);
    w.trainingDock()->show();
    w.trainingDock()->raise();
}

int main(int argc, char** argv) {
    QSurfaceFormat fmt;
    fmt.setVersion(3, 3);
    fmt.setProfile(QSurfaceFormat::CoreProfile);
    fmt.setDepthBufferSize(24);
    fmt.setSamples(4);
    QSurfaceFormat::setDefaultFormat(fmt);

    QApplication app(argc, argv);
    QApplication::setApplicationName("Veritas3D");
    QApplication::setOrganizationName("Veritas3D");
    applyDarkTheme(app);

    QCommandLineParser cli;
    cli.addHelpOption();
    QCommandLineOption demo("demo-case", "Create a populated demo case in <dir>.", "dir");
    QCommandLineOption shot("screenshot", "Save a window screenshot to <png>.", "png");
    QCommandLineOption report("report", "Export the PDF dossier to <pdf>.", "pdf");
    QCommandLineOption time("time", "Timeline position in seconds.", "sec");
    QCommandLineOption camera("camera", "orbit | top | pov", "mode");
    QCommandLineOption quit("quit", "Quit after automation steps.");
    QCommandLineOption trainingDemo("training-demo", "With --demo-case: add clues, a rubric and a graded student.");
    QCommandLineOption student("student", "Preview the open case as student <name> (hidden clues not shown).", "name");
    cli.addOptions({demo, trainingDemo, student, shot, report, time, camera, quit});
    cli.process(app);

    MainWindow w;
    w.show();

    if (cli.isSet(demo)) {
        if (!buildDemoCase(w, cli.value(demo))) return 2;
        // Same code path as the "Generate Timeline Events" button.
        w.generateTimeline("At 22:14, Suspect A entered through the north door, walked to the desk, and grabbed the "
                           "briefcase. Victim 1 was seated on the sofa. At 22:14:12 Suspect A walked to the coffee "
                           "table and struck Victim 1. Victim 1 fell.");
        waitFor([&] { return w.actors().actors().size() >= 2 && w.actors().lastKeyframeTime() > 0; }, 15000);
        if (!w.actors().actors().empty()) w.selectActor(w.actors().actors().front().actorId);
        if (cli.isSet(trainingDemo)) buildTrainingDemo(w);
    }
    if (cli.isSet(student) && w.caseManager().isOpen()) {
        w.training().startSession(TrainingRole::Student, cli.value(student));
        w.trainingDock()->raise();
    }
    if (cli.isSet(time)) w.timeline().seek(cli.value(time).toDouble());
    if (cli.isSet(camera)) {
        const QString m = cli.value(camera);
        if (m == "top") w.setCameraMode(CameraMode::TopDownOrtho);
        else if (m == "pov" && !w.actors().actors().empty()) {
            w.viewport()->setPovActor(w.actors().actors().front().actorId);
            w.setCameraMode(CameraMode::ActorPOV);
        }
    }
    if (cli.isSet(shot) || cli.isSet(report)) {
        waitFor([] { return false; }, 800); // let the viewport render
        if (cli.isSet(report)) w.exportReport(cli.value(report));
        if (cli.isSet(shot)) w.grab().save(cli.value(shot));
    }
    if (cli.isSet(quit)) return 0;
    return app.exec();
}
