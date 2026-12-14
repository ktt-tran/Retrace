#include "ui/EvidenceDock.h"
#include "training/TrainingManager.h"

#include <QDragEnterEvent>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QMimeData>
#include <QPainter>
#include <QPushButton>
#include <QSplitter>
#include <QTabWidget>
#include <QTextEdit>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace veritas {

EvidenceDock::EvidenceDock(CaseManager& cm, QWidget* parent) : QDockWidget("Case & Evidence Vault", parent), m_cm(cm) {
    setObjectName("EvidenceDock");
    auto* tabs = new QTabWidget;

    // --- Evidence files tab
    auto* filesPage = new QWidget;
    auto* fv = new QVBoxLayout(filesPage);
    auto* buttons = new QHBoxLayout;
    auto* importBtn = new QPushButton("Upload Evidence…");
    auto* verifyBtn = new QPushButton("Verify All Hashes");
    buttons->addWidget(importBtn);
    buttons->addWidget(verifyBtn);
    fv->addLayout(buttons);
    m_files = new QListWidget;
    m_files->setViewMode(QListView::IconMode);
    m_files->setIconSize(QSize(96, 72));
    m_files->setGridSize(QSize(118, 108));
    m_files->setResizeMode(QListView::Adjust);
    m_files->setMovement(QListView::Static);
    m_files->setWordWrap(true);
    m_files->setAcceptDrops(true);
    m_files->viewport()->setAcceptDrops(true);
    m_files->viewport()->installEventFilter(this);
    auto* drop = new QLabel("Drag photos, videos or documents here");
    drop->setStyleSheet("color:#9ca3af");
    fv->addWidget(drop);

    auto* detail = new QWidget;
    auto* form = new QFormLayout(detail);
    m_name = new QLabel("—");
    m_name->setWordWrap(true);
    m_hash = new QLabel("—");
    m_hash->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_hash->setWordWrap(true);
    m_hash->setStyleSheet("font-family:monospace;font-size:10px");
    m_status = new QLabel("—");
    m_meta = new QLabel("—");
    m_meta->setWordWrap(true);
    m_desc = new QTextEdit;
    m_desc->setAcceptRichText(true);
    m_desc->setPlaceholderText("Investigator description…");
    m_collectedAt = new QLineEdit;
    m_collectedAt->setPlaceholderText("YYYY-MM-DD HH:MM");
    m_collectedBy = new QLineEdit;
    m_tags = new QLineEdit;
    m_tags->setPlaceholderText("comma,separated,tags");
    m_save = new QPushButton("Save Annotation");
    m_save->setEnabled(false);
    form->addRow("File", m_name);
    form->addRow("SHA-256", m_hash);
    form->addRow("Integrity", m_status);
    form->addRow("Ingested", m_meta);
    form->addRow("Description", m_desc);
    form->addRow("Collected at", m_collectedAt);
    form->addRow("Collected by", m_collectedBy);
    form->addRow("Tags", m_tags);
    form->addRow(m_save);

    auto* split = new QSplitter(Qt::Vertical);
    split->addWidget(m_files);
    split->addWidget(detail);
    split->setStretchFactor(0, 1);
    fv->addWidget(split, 1);
    tabs->addTab(filesPage, "Evidence Files");

    // --- Outliner tab
    m_tree = new QTreeWidget;
    m_tree->setHeaderLabels({"Item", "Details"});
    m_tree->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    tabs->addTab(m_tree, "Scene Outliner");
    setWidget(tabs);

    connect(importBtn, &QPushButton::clicked, this, [this] {
        const QStringList paths = QFileDialog::getOpenFileNames(
            this, "Upload evidence", {},
            "Evidence (*.jpg *.jpeg *.png *.tif *.tiff *.raw *.dng *.cr2 *.nef *.arw *.heic *.mp4 *.mov *.avi *.mkv "
            "*.pdf *.txt *.md *.rtf *.docx);;All files (*)");
        importFiles(paths);
    });
    connect(verifyBtn, &QPushButton::clicked, this, [this] {
        if (!m_cm.isOpen()) return;
        const auto res = m_cm.verifyAllEvidence();
        setVerification(res);
        int bad = 0;
        for (const auto& r : res) bad += r.status != VerifyStatus::Ok;
        if (bad)
            QMessageBox::warning(this, "Integrity check",
                                 QString("%1 of %2 evidence files FAILED SHA-256 verification.").arg(bad).arg(res.size()));
        emit statusMessage(QString("Verified %1 files, %2 failures").arg(res.size()).arg(bad));
    });
    connect(m_files, &QListWidget::currentItemChanged, this, &EvidenceDock::onFileSelected);
    connect(m_save, &QPushButton::clicked, this, &EvidenceDock::saveAnnotation);
    connect(m_tree, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* it) {
        if (!it) return;
        const QString kind = it->data(0, Qt::UserRole).toString();
        const QString id = it->data(0, Qt::UserRole + 1).toString();
        if (kind == "marker") emit markerSelected(id);
        else if (kind == "measurement") emit measurementSelected(id);
        else if (kind == "actor") emit actorSelected(id);
        else if (kind == "keyframe") emit keyframeSelected(it->data(0, Qt::UserRole + 2).toString(), id);
    });
}

bool EvidenceDock::eventFilter(QObject* o, QEvent* e) {
    if (o == m_files->viewport()) {
        if (e->type() == QEvent::DragEnter || e->type() == QEvent::DragMove) {
            auto* de = static_cast<QDropEvent*>(e);
            if (de->mimeData()->hasUrls()) {
                de->acceptProposedAction();
                return true;
            }
        } else if (e->type() == QEvent::Drop) {
            auto* de = static_cast<QDropEvent*>(e);
            QStringList paths;
            for (const QUrl& u : de->mimeData()->urls())
                if (u.isLocalFile()) paths << u.toLocalFile();
            importFiles(paths);
            de->acceptProposedAction();
            return true;
        }
    }
    return QDockWidget::eventFilter(o, e);
}

void EvidenceDock::importFiles(const QStringList& paths) {
    if (!m_cm.isOpen() || paths.isEmpty()) return;
    QStringList errors;
    int ok = 0;
    for (const QString& p : paths) {
        QString err;
        if (m_cm.importEvidence(p, &err)) ++ok;
        else errors << QFileInfo(p).fileName() + ": " + err;
    }
    if (!errors.isEmpty()) QMessageBox::warning(this, "Some files were not imported", errors.join('\n'));
    emit statusMessage(QString("Imported %1 file(s) into the vault with SHA-256 hashes").arg(ok));
}

QIcon EvidenceDock::thumbnailFor(const EvidenceRecord& e) {
    if (auto it = m_thumbs.find(e.fileId); it != m_thumbs.end()) return *it;
    QPixmap pm(96, 72);
    if (e.mediaType == MediaType::Photo) {
        QImage img(m_cm.vault().absolutePath(e.vaultRelPath));
        if (!img.isNull()) pm = QPixmap::fromImage(img.scaled(96, 72, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation));
        else pm.fill(QColor(55, 65, 81));
    } else {
        pm.fill(e.mediaType == MediaType::Video ? QColor(30, 64, 175) : QColor(75, 85, 99));
        QPainter p(&pm);
        p.setPen(Qt::white);
        p.drawText(pm.rect(), Qt::AlignCenter, e.mediaType == MediaType::Video ? "VIDEO" : QFileInfo(e.originalFilename).suffix().toUpper());
    }
    QIcon icon(pm);
    m_thumbs.insert(e.fileId, icon);
    return icon;
}

void EvidenceDock::setVerification(const std::vector<EvidenceVerification>& v) {
    for (const auto& r : v) m_verify[r.fileId] = r.status;
    refresh();
}

void EvidenceDock::refresh() {
    const QString keep = m_currentFile;
    m_files->blockSignals(true);
    m_files->clear();
    if (m_cm.isOpen()) {
        for (const auto& e : m_cm.db().evidence(m_cm.currentCase().caseId)) {
            QString badge = "•";
            if (m_verify.contains(e.fileId)) badge = m_verify[e.fileId] == VerifyStatus::Ok ? "✔" : "✖";
            auto* it = new QListWidgetItem(thumbnailFor(e), badge + " " + e.originalFilename);
            it->setData(Qt::UserRole, e.fileId);
            it->setToolTip(e.sha256Hash);
            m_files->addItem(it);
            if (e.fileId == keep) m_files->setCurrentItem(it);
        }
    }
    m_files->blockSignals(false);
    onFileSelected();
    refreshOutliner();
}

void EvidenceDock::showFile(const QString& fileId) {
    for (int i = 0; i < m_files->count(); ++i)
        if (m_files->item(i)->data(Qt::UserRole).toString() == fileId) m_files->setCurrentRow(i);
    if (auto* tabs = qobject_cast<QTabWidget*>(widget())) tabs->setCurrentIndex(0);
}

void EvidenceDock::onFileSelected() {
    auto* it = m_files->currentItem();
    m_currentFile = it ? it->data(Qt::UserRole).toString() : QString();
    auto e = m_currentFile.isEmpty() || !m_cm.isOpen() ? std::nullopt : m_cm.db().evidenceById(m_currentFile);
    m_save->setEnabled(e.has_value());
    if (!e) {
        m_name->setText("—");
        m_hash->setText("—");
        m_status->setText("—");
        m_meta->setText("—");
        m_desc->clear();
        m_collectedAt->clear();
        m_collectedBy->clear();
        m_tags->clear();
        return;
    }
    m_name->setText(e->originalFilename + "  (" + toString(e->mediaType) + ")");
    m_hash->setText(e->sha256Hash);
    if (m_verify.contains(e->fileId)) {
        const bool ok = m_verify[e->fileId] == VerifyStatus::Ok;
        m_status->setText(ok ? "✔ Verified — vault copy matches" : "✖ FAILED — vault copy altered or missing");
        m_status->setStyleSheet(ok ? "color:#22c55e;font-weight:bold" : "color:#ef4444;font-weight:bold");
    } else {
        m_status->setText("Not yet verified this session");
        m_status->setStyleSheet("color:#9ca3af");
    }
    m_meta->setText(e->ingestedBy + " · " + e->ingestedAt);
    m_desc->setHtml(e->userDescription);
    m_collectedAt->setText(e->collectedAt);
    m_collectedBy->setText(e->collectedBy);
    m_tags->setText(e->tags);
}

void EvidenceDock::saveAnnotation() {
    if (m_currentFile.isEmpty()) return;
    const QString html = m_desc->toPlainText().trimmed().isEmpty() ? QString() : m_desc->toHtml();
    if (m_cm.annotateEvidence(m_currentFile, html, m_collectedAt->text(), m_collectedBy->text(), m_tags->text()))
        emit statusMessage("Annotation saved and logged");
}

void EvidenceDock::refreshOutliner() {
    m_tree->blockSignals(true);
    m_tree->clear();
    if (m_cm.isOpen()) {
        const QString cid = m_cm.currentCase().caseId;
        auto* markers = new QTreeWidgetItem(m_tree, {"Spatial Markers"});
        for (const auto& m : m_training ? m_training->visibleMarkers() : m_cm.db().markers(cid)) {
            auto* it = new QTreeWidgetItem(markers, {m.label, m.notes.left(40)});
            it->setData(0, Qt::UserRole, "marker");
            it->setData(0, Qt::UserRole + 1, m.markerId);
        }
        auto* meas = new QTreeWidgetItem(m_tree, {"Measurements"});
        for (const auto& m : m_training ? m_training->visibleMeasurements() : m_cm.db().measurements(cid)) {
            auto* it = new QTreeWidgetItem(
                meas, {m.label.isEmpty() ? (m.type == MeasurementType::Ruler ? "Ruler" : "Trajectory") : m.label,
                       QString("%1 cm").arg(m.distanceCm, 0, 'f', 1) +
                           (m.type == MeasurementType::Trajectory ? QString(" ±%1°").arg(m.coneAngleDeg) : "")});
            it->setData(0, Qt::UserRole, "measurement");
            it->setData(0, Qt::UserRole + 1, m.measurementId);
        }
        auto* actors = new QTreeWidgetItem(m_tree, {"Simulation Actors"});
        for (const auto& a : m_cm.db().actors(cid)) {
            auto* it = new QTreeWidgetItem(actors, {a.name, toString(a.role) + QString(" · %1 cm").arg(a.heightCm)});
            it->setData(0, Qt::UserRole, "actor");
            it->setData(0, Qt::UserRole + 1, a.actorId);
            QPixmap sw(10, 10);
            sw.fill(QColor(a.colorHex));
            it->setIcon(0, QIcon(sw));
            for (const auto& k : m_training ? m_training->visibleKeyframes(a.actorId) : m_cm.db().keyframes(a.actorId)) {
                auto* kf = new QTreeWidgetItem(it, {QString("%1s %2").arg(k.timestampSec, 0, 'f', 1).arg(k.actionState),
                                                    k.draft ? "DRAFT" : ""});
                kf->setData(0, Qt::UserRole, "keyframe");
                kf->setData(0, Qt::UserRole + 1, k.keyframeId);
                kf->setData(0, Qt::UserRole + 2, a.actorId);
            }
        }
        m_tree->expandToDepth(0);
    }
    m_tree->blockSignals(false);
}

} // namespace veritas
