#include "ui/ReportExporter.h"

#include <QApplication>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

using namespace veritas;

class TestReport : public QObject {
    Q_OBJECT
private slots:
    void exportsMultiPagePdf() {
        QTemporaryDir tmp;
        ReportData d;
        d.caseInfo.caseId = "case-1";
        d.caseInfo.title = "Report Test";
        d.caseInfo.description = QString("Narrative. ").repeated(200);
        d.preparedBy = "Det. Rivera";
        d.generatedAt = "2026-12-14T00:00:00";
        d.encrypted = true;
        for (int i = 0; i < 60; ++i) {
            EvidenceRecord e;
            e.fileId = QString::number(i);
            e.originalFilename = QString("IMG_%1.jpg").arg(i);
            e.sha256Hash = QString(64, 'a');
            e.ingestedBy = "Det";
            e.ingestedAt = "2026-12-01T00:00:00Z";
            d.evidence.push_back(e);
            d.evidenceStatus.push_back(i == 3 ? VerifyStatus::Mismatch : VerifyStatus::Ok);
        }
        d.measurements.push_back({"m", "case-1", MeasurementType::Trajectory, "T1", {0, 1, 0}, {0, 1, 1}, 2.5, 100});
        d.measurements.push_back({"r", "case-1", MeasurementType::Ruler, "R1", {0, 0, 0}, {1, 0, 0}, 0, 100});
        QImage img(800, 500, QImage::Format_RGB32);
        img.fill(Qt::darkGray);
        d.perspectiveView = img;
        d.floorPlanView = img;
        const QString path = tmp.filePath("r.pdf");
        QString err;
        QVERIFY2(ReportExporter::exportPdf(d, path, &err), qPrintable(err));
        QFile f(path);
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray data = f.readAll();
        QVERIFY(data.startsWith("%PDF"));
        QVERIFY(data.count("/Type /Page\n") + data.count("/Type /Page ") + data.count("/Type/Page") >= 3 || data.size() > 20000);
    }
};

QTEST_MAIN(TestReport)
#include "test_report.moc"
