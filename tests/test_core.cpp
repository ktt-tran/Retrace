#include "core/CaseManager.h"
#include "core/IPCWorkerClient.h"
#include "core/Uuid.h"

#include <QFile>
#include <QJsonArray>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

using namespace veritas;

class TestCore : public QObject {
    Q_OBJECT
private:
    QTemporaryDir tmp;
    QString writeFile(const QString& name, const QByteArray& data) {
        const QString p = tmp.filePath(name);
        QFile f(p);
        f.open(QIODevice::WriteOnly);
        f.write(data);
        return p;
    }

private slots:
    void sha256KnownVector() {
        const QString p = writeFile("hello.txt", "hello");
        QCOMPARE(*CryptoVault::sha256File(p),
                 QString("2cf24dba5fb0a30e26e83b2ac5b9e29e1b161e5c1fa7425e73043362938b9824"));
    }

    void createImportVerify() {
        CaseManager cm;
        QString err;
        QVERIFY2(cm.createCase(tmp.path(), "Case 01: Elm St", CaseMode::Forensic, "s3cret", "Det. Rivera", &err),
                 qPrintable(err));
        const QString root = cm.caseRoot();
        QVERIFY(root.endsWith("Case 01_ Elm St.vcase"));
        QVERIFY(QFileInfo(root + "/vault").isDir());
        QVERIFY(QFileInfo(root + "/models").isDir());

        const QString photo = writeFile("scene1.jpg", QByteArray(200000, 'x'));
        auto ev = cm.importEvidence(photo, &err);
        QVERIFY2(ev.has_value(), qPrintable(err));
        QVERIFY(ev->mediaType == MediaType::Photo);
        QCOMPARE(ev->sha256Hash, *CryptoVault::sha256File(photo));
        const QString vaultFile = root + "/" + ev->vaultRelPath;
        QVERIFY(QFileInfo::exists(vaultFile));
        QVERIFY(!(QFileInfo(vaultFile).permissions() & (QFile::WriteOwner | QFile::WriteGroup | QFile::WriteOther)));

        QVERIFY(!cm.importEvidence(writeFile("x.exe", "MZ"), &err));

        auto res = cm.verifyAllEvidence();
        QCOMPARE(res.size(), size_t(1));
        QVERIFY(res[0].status == VerifyStatus::Ok);

        // Forensic immutability.
        auto& db = cm.db();
        QVERIFY(!db.exec("UPDATE EvidenceFiles SET sha256_hash='0' WHERE file_id=?", {ev->fileId}));
        QVERIFY(!db.exec("DELETE FROM EvidenceFiles WHERE file_id=?", {ev->fileId}));
        QVERIFY(!db.exec("UPDATE CaseMetadata SET mode='TRAINING'"));
        QVERIFY(!db.exec("UPDATE AuditLog SET operator_name='x'"));
        QVERIFY(!db.exec("DELETE FROM AuditLog"));
        QVERIFY(cm.annotateEvidence(ev->fileId, "Blood smear near door", "2026-12-01T22:40", "Ofc. Lee", "door,blood"));
        QCOMPARE(db.evidenceById(ev->fileId)->collectedBy, QString("Ofc. Lee"));
        QCOMPARE(db.verifyAuditChain(cm.currentCase().caseId), qint64(-1));

        // Tamper with the vault copy -> mismatch.
        QFile::setPermissions(vaultFile, QFile::ReadOwner | QFile::WriteOwner);
        QFile f(vaultFile);
        QVERIFY(f.open(QIODevice::Append));
        f.write("tampered");
        f.close();
        QVERIFY(cm.verifyAllEvidence()[0].status == VerifyStatus::Mismatch);

        // A forged audit row (inserted with a fake hash) breaks the chain.
        const QString caseId = cm.currentCase().caseId;
        QVERIFY(db.exec("INSERT INTO AuditLog(case_id,timestamp,operator_name,action_type,details_json) "
                        "VALUES (?,?,?,?,?)",
                        {caseId, "2026-01-01T00:00:00Z", "mallory", "FORGED", R"({"entry_hash":"abc"})"}));
        QVERIFY(db.verifyAuditChain(caseId) > 0);
        cm.closeCase();

        // Reopen: wrong key fails, right key works, file is not plaintext SQLite.
        QFile raw(root + "/case.vdb");
        QVERIFY(raw.open(QIODevice::ReadOnly));
        QVERIFY(!raw.read(16).startsWith("SQLite format 3"));
        raw.close();
        QVERIFY(!cm.openCase(root, "wrong", "Det. Rivera", &err));
        QVERIFY2(cm.openCase(root, "s3cret", "Det. Rivera", &err), qPrintable(err));
        QCOMPARE(cm.currentCase().title, QString("Case 01: Elm St"));
        QCOMPARE(cm.db().evidence(cm.currentCase().caseId).size(), size_t(1));
    }

    void trainingModeAllowsDeletes() {
        CaseManager cm;
        QString err;
        QVERIFY(cm.createCase(tmp.path(), "Training 1", CaseMode::Training, "pw", "Instructor", &err));
        auto ev = cm.importEvidence(writeFile("notes.txt", "abc"), &err);
        QVERIFY(ev);
        QVERIFY(cm.db().exec("DELETE FROM EvidenceFiles WHERE file_id=?", {ev->fileId}));
    }

    void entitiesRoundTrip() {
        CaseManager cm;
        QString err;
        QVERIFY(cm.createCase(tmp.path(), "Entities", CaseMode::Forensic, "pw", "Det", &err));
        const QString cid = cm.currentCase().caseId;
        MarkerRecord m{newId(), cid, cm.db().nextMarkerNumber(cid), "#01", "casing", {1, 0, 2}, Vec3{0, 1, 0}, {}};
        QVERIFY(cm.saveMarker(m, true));
        QCOMPARE(cm.db().nextMarkerNumber(cid), 2);
        MeasurementRecord r{newId(), cid, MeasurementType::Trajectory, "T1", {0, 1, 0}, {1, 1, 0}, 2.5, 100};
        QVERIFY(cm.saveMeasurement(r, true));
        ActorRecord a{newId(), cid, "Suspect A", ActorRole::Suspect, 182, "#EF4444"};
        QVERIFY(cm.saveActor(a, true));
        KeyframeRecord k{newId(), a.actorId, 5.0, {1, 0, 1}, 90, "WALK", {}, "", true};
        QVERIFY(cm.saveKeyframe(k, true));
        QVERIFY(cm.setWorldScale(0.5, {{"known_cm", 203.2}}));
        auto c = cm.db().loadCase();
        QCOMPARE(c->worldScaleFactor, 0.5);
        QCOMPARE(cm.db().markers(cid)[0].pos.z, 1.0);            // positions follow the scene
        QCOMPARE(cm.db().measurements(cid)[0].distanceCm, 50.0);
        QCOMPARE(cm.db().markers(cid)[0].normal->y, 1.0);
        QCOMPARE(cm.db().measurements(cid)[0].coneAngleDeg, 2.5);
        QCOMPARE(cm.db().keyframes(a.actorId)[0].draft, true);
        QVERIFY(cm.removeActor(a.actorId));
        QVERIFY(cm.db().keyframes(a.actorId).empty());
        QCOMPARE(cm.db().verifyAuditChain(cid), qint64(-1));
    }

    void workerRoundTrip() {
        IPCWorkerClient client;
        QVERIFY(client.start());
        bool done = false;
        QJsonValue result;
        client.call("parse_narrative",
                    {{"narrative_text", "Suspect A walked from the entryway to the coffee table at 00:05 and reached down."},
                     {"actors", QJsonArray{"Suspect A"}},
                     {"landmarks", QJsonArray{QJsonObject{{"name", "entryway"}, {"pos", QJsonArray{1.2, 0.0, -3.4}}},
                                              QJsonObject{{"name", "coffee table"}, {"pos", QJsonArray{0.0, 0.0, 0.5}}}}}},
                    [&](const QJsonValue& r, const QJsonObject& e) {
                        QVERIFY2(e.isEmpty(), qPrintable(e.value("message").toString()));
                        result = r;
                        done = true;
                    });
        QTRY_VERIFY_WITH_TIMEOUT(done, 15000);
        const QJsonArray kfs = result.toObject().value("keyframes").toArray();
        QCOMPARE(kfs.size(), 2);
        QCOMPARE(kfs[0].toObject().value("action_state").toString(), QString("WALK"));
        QCOMPARE(kfs[1].toObject().value("action_state").toString(), QString("REACH"));
        QCOMPARE(kfs[1].toObject().value("timestamp_sec").toDouble(), 5.0);
    }
};

QTEST_GUILESS_MAIN(TestCore)
#include "test_core.moc"
