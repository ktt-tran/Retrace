#pragma once
// FR-13: multi-page forensic dossier PDF (QPdfWriter + QPainter).
#include "core/CryptoVault.h"
#include "core/Records.h"
#include "training/TrainingManager.h"

#include <QImage>
#include <QString>
#include <vector>

namespace veritas {

struct ReportTimelineEvent {
    double timeSec = 0;
    QString actor;
    QString action;
    Vec3 pos;
    bool draft = false;
    QString notes;
};

struct ReportData {
    CaseRecord caseInfo;
    QString preparedBy;
    QString generatedAt;
    bool encrypted = false;
    bool scaleCalibrated = false;
    bool auditChainIntact = true;
    int auditEntries = 0;
    std::vector<EvidenceRecord> evidence;
    std::vector<VerifyStatus> evidenceStatus; // parallel to evidence
    std::vector<MarkerRecord> markers;
    std::vector<MeasurementRecord> measurements;
    std::vector<ActorRecord> actors;
    std::vector<ReportTimelineEvent> timeline;
    QImage perspectiveView;
    QImage floorPlanView;
    QString lightingSummary;
    // Training mode
    QString hypothesisName;          // active hypothesis branch shown on the timeline ("" = base)
    QString studentName;             // set when exported from a student session
    int hiddenClues = 0;             // instructor export only
    std::vector<GradeResult> grades; // instructor export: one per student layer
};

class ReportExporter {
public:
    static bool exportPdf(const ReportData& data, const QString& path, QString* error = nullptr);
};

} // namespace veritas
