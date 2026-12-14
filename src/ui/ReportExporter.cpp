#include "ui/ReportExporter.h"
#include "forensics/MeasurementTool.h"
#include "simulation/TimelineEngine.h"

#include <QPageLayout>
#include <QPageSize>
#include <QPainter>
#include <QPdfWriter>

namespace veritas {

namespace {

class Doc {
public:
    Doc(QPdfWriter& w, const ReportData& d) : m_w(w), m_d(d), m_p(&w) {
        m_page = QRectF(0, 0, w.width(), w.height());
        m_body = m_page.adjusted(0, 70, 0, -60);
        m_y = m_body.top();
        decorate();
    }
    QPainter& painter() { return m_p; }
    double width() const { return m_body.width(); }
    bool ok() const { return m_p.isActive(); }

    void newPage() {
        m_w.newPage();
        ++m_pageNo;
        m_y = m_body.top();
        decorate();
    }
    void ensure(double h) {
        if (m_y + h > m_body.bottom()) newPage();
    }
    void heading(const QString& text) {
        ensure(110); // keep headings with at least the start of their content
        m_y += 10;
        QFont f("Helvetica", 14, QFont::Bold);
        m_p.setFont(f);
        m_p.setPen(QColor(17, 24, 39));
        m_p.drawText(QRectF(m_body.left(), m_y, width(), 30), Qt::AlignLeft | Qt::AlignVCenter, text);
        m_y += 32;
        m_p.setPen(QPen(QColor(59, 130, 246), 2));
        m_p.drawLine(QPointF(m_body.left(), m_y), QPointF(m_body.right(), m_y));
        m_y += 10;
    }
    void paragraph(const QString& text, int size = 9, bool bold = false) {
        QFont f("Helvetica", size, bold ? QFont::Bold : QFont::Normal);
        m_p.setFont(f);
        const QRectF bound = m_p.boundingRect(QRectF(m_body.left(), 0, width(), 1e6), Qt::TextWordWrap, text);
        ensure(bound.height() + 4);
        m_p.setPen(QColor(31, 41, 55));
        m_p.drawText(QRectF(m_body.left(), m_y, width(), bound.height()), Qt::TextWordWrap, text);
        m_y += bound.height() + 6;
    }
    void keyValues(const std::vector<std::pair<QString, QString>>& kv) {
        QFont kf("Helvetica", 9, QFont::Bold), vf("Helvetica", 9);
        for (const auto& [k, v] : kv) {
            m_p.setFont(vf);
            const QRectF vb = m_p.boundingRect(QRectF(0, 0, width() * 0.7, 1e6), Qt::TextWordWrap, v.isEmpty() ? "—" : v);
            const double h = std::max(18.0, vb.height() + 4);
            ensure(h);
            m_p.setFont(kf);
            m_p.setPen(QColor(75, 85, 99));
            m_p.drawText(QRectF(m_body.left(), m_y, width() * 0.28, h), Qt::AlignLeft | Qt::AlignTop, k);
            m_p.setFont(vf);
            m_p.setPen(QColor(17, 24, 39));
            m_p.drawText(QRectF(m_body.left() + width() * 0.3, m_y, width() * 0.7, h), Qt::TextWordWrap,
                         v.isEmpty() ? "—" : v);
            m_y += h;
        }
        m_y += 6;
    }
    void image(const QImage& img, const QString& caption) {
        if (img.isNull()) {
            paragraph(caption + ": (no capture available)");
            return;
        }
        const double w = width();
        const double h = std::min(w * img.height() / img.width(), m_body.height() * 0.6);
        const double drawW = h * img.width() / img.height();
        ensure(h + 24);
        const QRectF r(m_body.left() + (w - drawW) / 2, m_y, drawW, h);
        m_p.drawImage(r, img);
        m_p.setPen(QPen(QColor(156, 163, 175), 1));
        m_p.setBrush(Qt::NoBrush);
        m_p.drawRect(r);
        m_y += h + 4;
        m_p.setFont(QFont("Helvetica", 8, QFont::Normal, true));
        m_p.setPen(QColor(75, 85, 99));
        m_p.drawText(QRectF(m_body.left(), m_y, w, 16), Qt::AlignHCenter, caption);
        m_y += 22;
    }
    void table(const QStringList& headers, const std::vector<double>& fractions, const std::vector<QStringList>& rows,
               const std::vector<QColor>& rowColors = {}) {
        QFont hf("Helvetica", 8, QFont::Bold), cf("Helvetica", 8);
        auto colRect = [&](int c, double y, double h) {
            double x = m_body.left();
            for (int i = 0; i < c; ++i) x += fractions[i] * width();
            return QRectF(x + 3, y + 2, fractions[c] * width() - 6, h - 4);
        };
        auto drawHeader = [&] {
            const double h = 20;
            ensure(h + 18);
            m_p.fillRect(QRectF(m_body.left(), m_y, width(), h), QColor(229, 231, 235));
            m_p.setFont(hf);
            m_p.setPen(QColor(17, 24, 39));
            for (int c = 0; c < headers.size(); ++c)
                m_p.drawText(colRect(c, m_y, h), Qt::AlignLeft | Qt::AlignVCenter, headers[c]);
            m_y += h;
        };
        drawHeader();
        if (rows.empty()) {
            paragraph("None recorded.", 8);
            return;
        }
        for (size_t r = 0; r < rows.size(); ++r) {
            m_p.setFont(cf);
            double h = 16;
            for (int c = 0; c < rows[r].size() && c < int(fractions.size()); ++c)
                h = std::max(h, m_p.boundingRect(colRect(c, 0, 1e6), Qt::TextWrapAnywhere, rows[r][c]).height() + 6);
            if (m_y + h > m_body.bottom()) {
                newPage();
                drawHeader();
                m_p.setFont(cf);
            }
            if (r % 2) m_p.fillRect(QRectF(m_body.left(), m_y, width(), h), QColor(249, 250, 251));
            for (int c = 0; c < rows[r].size() && c < int(fractions.size()); ++c) {
                m_p.setPen(r < rowColors.size() && c == rows[r].size() - 1 ? rowColors[r] : QColor(31, 41, 55));
                m_p.drawText(colRect(c, m_y, h), Qt::TextWrapAnywhere, rows[r][c]);
            }
            m_y += h;
        }
        m_y += 10;
    }
    void finish() { m_p.end(); }

private:
    void decorate() {
        const QString title = m_d.caseInfo.title;
        m_p.setFont(QFont("Helvetica", 8));
        m_p.setPen(QColor(107, 114, 128));
        m_p.drawText(QRectF(0, 0, m_page.width(), 24), Qt::AlignLeft | Qt::AlignVCenter,
                     "VERITAS 3D · Forensic Scene Dossier · " + title);
        m_p.drawText(QRectF(0, 0, m_page.width(), 24), Qt::AlignRight | Qt::AlignVCenter,
                     m_d.caseInfo.mode == CaseMode::Forensic ? "FORENSIC — CHAIN OF CUSTODY ENFORCED"
                                                              : "TRAINING — NOT FOR EVIDENTIARY USE");
        m_p.setPen(QPen(QColor(209, 213, 219), 1));
        m_p.drawLine(QPointF(0, 30), QPointF(m_page.width(), 30));
        m_p.drawLine(QPointF(0, m_page.height() - 36), QPointF(m_page.width(), m_page.height() - 36));
        m_p.setPen(QColor(107, 114, 128));
        m_p.drawText(QRectF(0, m_page.height() - 30, m_page.width(), 24), Qt::AlignLeft | Qt::AlignVCenter,
                     "Case ID " + m_d.caseInfo.caseId + " · Generated " + m_d.generatedAt);
        m_p.drawText(QRectF(0, m_page.height() - 30, m_page.width(), 24), Qt::AlignRight | Qt::AlignVCenter,
                     QString("Page %1").arg(m_pageNo));
    }

    QPdfWriter& m_w;
    const ReportData& m_d;
    QPainter m_p;
    QRectF m_page, m_body;
    double m_y = 0;
    int m_pageNo = 1;
};

QString vec(const Vec3& v) { return QString("(%1, %2, %3)").arg(v.x, 0, 'f', 3).arg(v.y, 0, 'f', 3).arg(v.z, 0, 'f', 3); }
QString statusText(VerifyStatus s) {
    switch (s) {
    case VerifyStatus::Ok: return "VERIFIED";
    case VerifyStatus::Mismatch: return "HASH MISMATCH";
    default: return "MISSING";
    }
}

} // namespace

bool ReportExporter::exportPdf(const ReportData& d, const QString& path, QString* error) {
    QPdfWriter writer(path);
    writer.setPageSize(QPageSize(QPageSize::A4));
    writer.setPageMargins(QMarginsF(15, 15, 15, 15), QPageLayout::Millimeter);
    writer.setResolution(150);
    writer.setTitle("Veritas 3D Forensic Dossier — " + d.caseInfo.title);
    writer.setCreator("Veritas 3D");
    Doc doc(writer, d);
    if (!doc.ok()) {
        if (error) *error = "Cannot write PDF to " + path;
        return false;
    }

    // 1. Case summary
    doc.paragraph(d.caseInfo.title, 20, true);
    doc.paragraph(d.caseInfo.mode == CaseMode::Forensic ? "Forensic Investigation Dossier" : "Training Scenario Dossier",
                  11);
    doc.heading("1. Case Summary");
    QString gps = "—";
    if (d.caseInfo.gpsLat && d.caseInfo.gpsLon)
        gps = QString("%1, %2").arg(*d.caseInfo.gpsLat, 0, 'f', 6).arg(*d.caseInfo.gpsLon, 0, 'f', 6);
    int verified = 0;
    for (auto s : d.evidenceStatus) verified += s == VerifyStatus::Ok;
    doc.keyValues({
        {"Case ID", d.caseInfo.caseId},
        {"Mode", toString(d.caseInfo.mode)},
        {"Lead investigator", d.caseInfo.leadInvestigator},
        {"Report prepared by", d.preparedBy},
        {"Incident date/time", d.caseInfo.incidentDatetime},
        {"Incident GPS", gps},
        {"Case created", d.caseInfo.createdAt},
        {"Report generated", d.generatedAt},
        {"World scale factor", QString::number(d.caseInfo.worldScaleFactor, 'g', 10) +
                                   (d.scaleCalibrated ? " (calibrated, metres)" : " (NOT calibrated — distances are in mesh units)")},
        {"Database encryption", d.encrypted ? "AES-256 (SQLCipher)" : "NOT ENCRYPTED"},
        {"Evidence integrity", QString("%1 of %2 files verified against SHA-256").arg(verified).arg(d.evidence.size())},
        {"Audit log", QString("%1 entries, hash chain %2").arg(d.auditEntries).arg(d.auditChainIntact ? "INTACT" : "BROKEN")},
        {"Lighting at incident", d.lightingSummary},
    });
    if (d.caseInfo.mode == CaseMode::Training) {
        std::vector<std::pair<QString, QString>> kv{
            {"Timeline branch", d.hypothesisName.isEmpty() ? "Base timeline" : d.hypothesisName}};
        if (!d.studentName.isEmpty()) kv.push_back({"Student", d.studentName});
        else kv.push_back({"Hidden clues", QString::number(d.hiddenClues)});
        doc.keyValues(kv);
    }
    if (!d.caseInfo.description.isEmpty()) {
        doc.paragraph("Case narrative", 10, true);
        doc.paragraph(d.caseInfo.description);
    }

    // 2. Scene captures
    doc.newPage();
    doc.heading("2. Scene Reconstruction");
    doc.image(d.perspectiveView, "Figure 1 — Perspective view of the reconstructed scene");
    doc.image(d.floorPlanView, "Figure 2 — Top-down orthographic floor plan with evidence placards and trajectories");

    // 3. Evidence markers
    doc.heading("3. Spatial Evidence Markers");
    {
        std::vector<QStringList> rows;
        for (const auto& m : d.markers) {
            QString linked = "—";
            for (const auto& e : d.evidence)
                if (e.fileId == m.linkedFileId) linked = e.originalFilename;
            rows.push_back({m.label, vec(m.pos), m.notes, linked});
        }
        doc.table({"Placard", "Position (m)", "Notes", "Linked evidence"}, {0.1, 0.25, 0.4, 0.25}, rows);
    }

    // 4. Measurements
    doc.heading("4. Measurements & Trajectories");
    {
        std::vector<QStringList> rows;
        for (const auto& m : d.measurements) {
            const auto r = MeasurementTool::measure(m.start, m.end);
            if (m.type == MeasurementType::Ruler) {
                rows.push_back({"Ruler", m.label, vec(m.start), vec(m.end),
                                QString("%1 cm (%2 in); ΔXZ %3 cm; ΔY %4 cm")
                                    .arg(r.distanceCm, 0, 'f', 1)
                                    .arg(r.distanceIn, 0, 'f', 2)
                                    .arg(r.horizontalCm, 0, 'f', 1)
                                    .arg(r.verticalCm, 0, 'f', 1)});
            } else {
                const Vec3 dir = normalize(m.end - m.start);
                double az = radToDeg(std::atan2(dir.x, -dir.z));
                if (az < 0) az += 360;
                rows.push_back({"Trajectory", m.label, vec(m.start), vec(m.end),
                                QString("Az %1°, El %2°, cone ±%3°, segment %4 cm")
                                    .arg(az, 0, 'f', 1)
                                    .arg(radToDeg(std::asin(std::clamp(dir.y, -1.0, 1.0))), 0, 'f', 1)
                                    .arg(m.coneAngleDeg, 0, 'f', 1)
                                    .arg(r.distanceCm, 0, 'f', 1)});
            }
        }
        doc.table({"Type", "Label", "Start (m)", "End (m)", "Result"}, {0.12, 0.13, 0.2, 0.2, 0.35}, rows);
    }

    // 5. Actors and timeline
    doc.heading("5. Simulation Actors");
    {
        std::vector<QStringList> rows;
        for (const auto& a : d.actors)
            rows.push_back({a.name, toString(a.role), QString::number(a.heightCm, 'f', 1) + " cm", a.colorHex});
        doc.table({"Name", "Role", "Height", "Color"}, {0.35, 0.25, 0.2, 0.2}, rows);
    }
    doc.heading("6. Timeline Event Log");
    {
        std::vector<QStringList> rows;
        for (const auto& e : d.timeline)
            rows.push_back({TimelineEngine::format(e.timeSec), e.actor, e.action + (e.draft ? " (DRAFT)" : ""),
                            vec(e.pos), e.notes});
        doc.table({"Time", "Actor", "Action", "Position (m)", "Notes"}, {0.1, 0.18, 0.2, 0.22, 0.3}, rows);
    }

    // 7. Chain of custody
    doc.heading("7. Chain-of-Custody Verification (SHA-256)");
    {
        std::vector<QStringList> rows;
        std::vector<QColor> colors;
        for (size_t i = 0; i < d.evidence.size(); ++i) {
            const auto& e = d.evidence[i];
            const VerifyStatus st = i < d.evidenceStatus.size() ? d.evidenceStatus[i] : VerifyStatus::Missing;
            rows.push_back({e.originalFilename, toString(e.mediaType), e.sha256Hash,
                            e.ingestedBy + "\n" + e.ingestedAt, statusText(st)});
            colors.push_back(st == VerifyStatus::Ok ? QColor(21, 128, 61) : QColor(185, 28, 28));
        }
        doc.table({"File", "Type", "SHA-256", "Ingested by / at", "Status"}, {0.2, 0.1, 0.38, 0.19, 0.13}, rows, colors);
    }
    doc.paragraph("Hashes were recomputed from the write-protected vault copies at the time this report was generated. "
                  "Every action on this case is recorded in an append-only, hash-chained audit log stored in the "
                  "encrypted case database.",
                  8);
    // 8. Training assessment (instructor export)
    if (d.caseInfo.mode == CaseMode::Training && !d.grades.empty()) {
        doc.newPage();
        doc.heading("8. Training Assessment");
        std::vector<QStringList> summary;
        for (const auto& g : d.grades)
            summary.push_back({g.layer.ownerName, QString("%1 / %2").arg(g.total).arg(g.maximum),
                               QString("%1%").arg(g.percent(), 0, 'f', 0)});
        doc.table({"Student", "Points", "Score"}, {0.5, 0.25, 0.25}, summary);
        for (const auto& g : d.grades) {
            doc.paragraph(QString("%1 — %2 / %3 (%4%)")
                              .arg(g.layer.ownerName).arg(g.total).arg(g.maximum).arg(g.percent(), 0, 'f', 0),
                          10, true);
            std::vector<QStringList> rows;
            std::vector<QColor> colors;
            for (const auto& l : g.lines) {
                QString kind = l.item.kind == RubricKind::ClueFound     ? "Clue"
                               : l.item.kind == RubricKind::Measurement ? "Measurement"
                                                                        : "Manual";
                rows.push_back({l.item.description, kind, l.detail, QString("%1 / %2").arg(l.awarded).arg(l.item.points)});
                colors.push_back(l.awarded >= l.item.points ? QColor(21, 128, 61)
                                 : l.awarded > 0            ? QColor(180, 83, 9)
                                                            : QColor(185, 28, 28));
            }
            doc.table({"Criterion", "Type", "Detail", "Score"}, {0.32, 0.13, 0.4, 0.15}, rows, colors);
        }
        doc.paragraph("Clue and measurement criteria are scored automatically from the student's own annotation "
                      "layer (distance to the hidden clue or to the reference endpoints within the stated tolerance). "
                      "Manual criteria are scored by the instructor.",
                      8);
    }
    doc.finish();
    return true;
}

} // namespace veritas
