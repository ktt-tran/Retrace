#include "ui/PropertiesDock.h"
#include "simulation/ActorManager.h"
#include "simulation/AnimationSystem.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDateTimeEdit>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSplitter>
#include <QStackedWidget>
#include <QTextEdit>
#include <QTimeZone>
#include <QVBoxLayout>

namespace veritas {

static QLabel* hint(const QString& t) {
    auto* l = new QLabel(t);
    l->setWordWrap(true);
    l->setStyleSheet("color:#9ca3af");
    return l;
}

PropertiesDock::PropertiesDock(CaseManager& cm, QWidget* parent) : QDockWidget("Properties & Case Narrative", parent), m_cm(cm) {
    setObjectName("PropertiesDock");
    m_stack = new QStackedWidget;
    m_stack->addWidget(buildCasePage());
    m_stack->addWidget(buildMarkerPage());
    m_stack->addWidget(buildMeasurementPage());
    m_stack->addWidget(buildActorPage());

    auto* narrBox = new QGroupBox("Narrative → Timeline");
    auto* nv = new QVBoxLayout(narrBox);
    m_narrative = new QPlainTextEdit;
    m_narrative->setPlaceholderText(
        "Paste a witness statement, e.g.\n\"At 22:14, Suspect A entered through the north door, walked to the desk, "
        "and grabbed the briefcase.\"");
    m_generate = new QPushButton("Generate Timeline Events");
    m_narrativeStatus = hint("Parsed locally. Landmarks = evidence marker labels/notes + scene landmarks. "
                             "Results are inserted as DRAFT keyframes for review.");
    nv->addWidget(m_narrative);
    nv->addWidget(m_generate);
    nv->addWidget(m_narrativeStatus);
    connect(m_generate, &QPushButton::clicked, this, [this] { emit generateTimelineRequested(m_narrative->toPlainText()); });

    auto* split = new QSplitter(Qt::Vertical);
    split->addWidget(m_stack);
    split->addWidget(narrBox);
    split->setStretchFactor(0, 3);
    split->setStretchFactor(1, 1);
    setWidget(split);
}

// ---------------------------------------------------------------- case page

QWidget* PropertiesDock::buildCasePage() {
    auto* w = new QWidget;
    auto* f = new QFormLayout(w);
    m_caseTitle = new QLineEdit;
    m_caseLead = new QLineEdit;
    m_caseNarrative = new QPlainTextEdit;
    m_caseNarrative->setPlaceholderText("Overarching case narrative / summary");
    m_hasIncident = new QCheckBox("Known incident date/time");
    m_incident = new QDateTimeEdit(QDateTime::currentDateTime());
    m_incident->setDisplayFormat("yyyy-MM-dd HH:mm:ss");
    m_incident->setCalendarPopup(true);
    m_utcOffset = new QDoubleSpinBox;
    m_utcOffset->setRange(-12, 14);
    m_utcOffset->setSingleStep(0.5);
    m_utcOffset->setPrefix("UTC ");
    m_utcOffset->setValue(QDateTime::currentDateTime().offsetFromUtc() / 3600.0);
    m_lat = new QDoubleSpinBox;
    m_lat->setRange(-90, 90);
    m_lat->setDecimals(6);
    m_lon = new QDoubleSpinBox;
    m_lon->setRange(-180, 180);
    m_lon->setDecimals(6);
    auto* save = new QPushButton("Save Case Details");
    m_lightMode = new QComboBox;
    m_lightMode->addItem("Studio lighting (inspection)");
    m_lightMode->addItem("Incident lighting (sun/moon from date, time & GPS)");
    m_north = new QDoubleSpinBox;
    m_north->setRange(-180, 180);
    m_north->setSuffix("°");
    m_north->setToolTip("Direction of true north in the scene, as a yaw angle (0 = scene -Z)");
    m_lightReadout = hint("");

    f->addRow(new QLabel("<b>Case</b>"));
    f->addRow("Title", m_caseTitle);
    f->addRow("Lead investigator", m_caseLead);
    f->addRow("Narrative", m_caseNarrative);
    f->addRow(new QLabel("<b>Incident</b>"));
    f->addRow(m_hasIncident);
    f->addRow("Local date/time", m_incident);
    f->addRow("Time zone", m_utcOffset);
    f->addRow("Latitude", m_lat);
    f->addRow("Longitude", m_lon);
    f->addRow(save);
    f->addRow(new QLabel("<b>Environmental lighting</b>"));
    f->addRow(m_lightMode);
    f->addRow("Scene north", m_north);
    f->addRow(m_lightReadout);

    connect(save, &QPushButton::clicked, this, [this] {
        if (!m_cm.isOpen()) return;
        CaseRecord c = m_cm.currentCase();
        c.title = m_caseTitle->text().trimmed();
        c.leadInvestigator = m_caseLead->text().trimmed();
        c.description = m_caseNarrative->toPlainText();
        if (m_hasIncident->isChecked()) {
            QDateTime dt = m_incident->dateTime();
            dt.setTimeZone(QTimeZone(int(m_utcOffset->value() * 3600)));
            c.incidentDatetime = dt.toString(Qt::ISODate);
            c.gpsLat = m_lat->value();
            c.gpsLon = m_lon->value();
        } else {
            c.incidentDatetime.clear();
            c.gpsLat.reset();
            c.gpsLon.reset();
        }
        if (m_cm.updateCaseInfo(c)) emit statusMessage("Case details saved");
        emit lightingChanged();
    });
    connect(m_lightMode, &QComboBox::currentIndexChanged, this, [this] { emit lightingChanged(); });
    connect(m_north, &QDoubleSpinBox::valueChanged, this, [this] { emit lightingChanged(); });
    return w;
}

void PropertiesDock::showCase() {
    m_stack->setCurrentIndex(0);
    if (!m_cm.isOpen()) return;
    const auto& c = m_cm.currentCase();
    m_caseTitle->setText(c.title);
    m_caseLead->setText(c.leadInvestigator);
    m_caseNarrative->setPlainText(c.description);
    const QDateTime dt = QDateTime::fromString(c.incidentDatetime, Qt::ISODate);
    m_hasIncident->setChecked(dt.isValid());
    if (dt.isValid()) {
        m_utcOffset->setValue(dt.offsetFromUtc() / 3600.0);
        m_incident->setDateTime(QDateTime(dt.date(), dt.time()));
    }
    m_lat->setValue(c.gpsLat.value_or(0));
    m_lon->setValue(c.gpsLon.value_or(0));
}

bool PropertiesDock::incidentLighting() const { return m_lightMode->currentIndex() == 1; }
double PropertiesDock::sceneNorthYaw() const { return m_north->value(); }
void PropertiesDock::setLightingReadout(const QString& t) { m_lightReadout->setText(t); }

// ---------------------------------------------------------------- marker page

QWidget* PropertiesDock::buildMarkerPage() {
    auto* w = new QWidget;
    auto* f = new QFormLayout(w);
    m_markerLabel = new QLineEdit;
    m_markerNotes = new QTextEdit;
    m_markerFile = new QComboBox;
    m_markerPos = new QLabel;
    m_markerPos->setTextInteractionFlags(Qt::TextSelectableByMouse);
    auto* save = new QPushButton("Save Marker");
    auto* open = new QPushButton("Show Linked Evidence");
    auto* del = new QPushButton("Delete Marker");
    f->addRow(new QLabel("<b>Spatial Evidence Marker</b>"));
    f->addRow("Placard label", m_markerLabel);
    f->addRow("Position (m)", m_markerPos);
    f->addRow("Linked evidence", m_markerFile);
    f->addRow("Investigator notes", m_markerNotes);
    f->addRow(save);
    f->addRow(open);
    f->addRow(del);
    f->addRow(hint("Notes double as narrative landmarks: e.g. note \"briefcase\" lets statements refer to it."));
    connect(save, &QPushButton::clicked, this, [this] {
        for (auto m : m_cm.db().markers(m_cm.currentCase().caseId))
            if (m.markerId == m_markerId) {
                m.label = m_markerLabel->text();
                m.notes = m_markerNotes->toPlainText();
                m.linkedFileId = m_markerFile->currentData().toString();
                m_cm.saveMarker(m, false);
                emit statusMessage("Marker saved");
            }
    });
    connect(open, &QPushButton::clicked, this, [this] {
        if (const QString id = m_markerFile->currentData().toString(); !id.isEmpty()) emit openEvidence(id);
    });
    connect(del, &QPushButton::clicked, this, [this] {
        if (QMessageBox::question(this, "Delete marker", "Delete this marker? The deletion is recorded in the audit log.") ==
            QMessageBox::Yes) {
            m_cm.removeMarker(m_markerId);
            emit entityDeleted();
            showCase();
        }
    });
    return w;
}

void PropertiesDock::showMarker(const QString& id) {
    m_markerId = id;
    m_stack->setCurrentIndex(1);
    const QString cid = m_cm.currentCase().caseId;
    m_markerFile->clear();
    m_markerFile->addItem("— none —", QString());
    for (const auto& e : m_cm.db().evidence(cid)) m_markerFile->addItem(e.originalFilename, e.fileId);
    for (const auto& m : m_cm.db().markers(cid))
        if (m.markerId == id) {
            m_markerLabel->setText(m.label);
            m_markerNotes->setPlainText(m.notes);
            m_markerPos->setText(QString("x %1  y %2  z %3").arg(m.pos.x, 0, 'f', 3).arg(m.pos.y, 0, 'f', 3).arg(m.pos.z, 0, 'f', 3));
            m_markerFile->setCurrentIndex(std::max(0, m_markerFile->findData(m.linkedFileId)));
            if (!m.linkedFileId.isEmpty()) emit openEvidence(m.linkedFileId);
        }
}

// ---------------------------------------------------------------- measurement page

QWidget* PropertiesDock::buildMeasurementPage() {
    auto* w = new QWidget;
    auto* f = new QFormLayout(w);
    m_measLabel = new QLineEdit;
    m_cone = new QDoubleSpinBox;
    m_cone->setRange(0, 30);
    m_cone->setSingleStep(0.5);
    m_cone->setSuffix("°");
    m_measReadout = new QLabel;
    m_measReadout->setWordWrap(true);
    m_measReadout->setTextInteractionFlags(Qt::TextSelectableByMouse);
    auto* save = new QPushButton("Save");
    auto* del = new QPushButton("Delete Measurement");
    f->addRow(new QLabel("<b>Measurement</b>"));
    f->addRow("Label", m_measLabel);
    f->addRow("Error cone (±)", m_cone);
    f->addRow(m_measReadout);
    f->addRow(save);
    f->addRow(del);
    connect(save, &QPushButton::clicked, this, [this] {
        for (auto m : m_cm.db().measurements(m_cm.currentCase().caseId))
            if (m.measurementId == m_measId) {
                m.label = m_measLabel->text();
                m.coneAngleDeg = m_cone->value();
                m_cm.saveMeasurement(m, false);
                emit statusMessage("Measurement saved");
            }
    });
    connect(del, &QPushButton::clicked, this, [this] {
        m_cm.removeMeasurement(m_measId);
        emit entityDeleted();
        showCase();
    });
    return w;
}

void PropertiesDock::showMeasurement(const QString& id, const QString& analysis) {
    m_measId = id;
    m_stack->setCurrentIndex(2);
    for (const auto& m : m_cm.db().measurements(m_cm.currentCase().caseId))
        if (m.measurementId == id) {
            m_measLabel->setText(m.label);
            m_cone->setValue(m.coneAngleDeg);
            m_cone->setEnabled(m.type == MeasurementType::Trajectory);
        }
    m_measReadout->setText(analysis);
}

// ---------------------------------------------------------------- actor page

QWidget* PropertiesDock::buildActorPage() {
    auto* w = new QWidget;
    auto* f = new QFormLayout(w);
    m_actorName = new QLineEdit;
    m_actorRole = new QComboBox;
    for (const char* r : {"SUSPECT", "VICTIM", "WITNESS", "OFFICER"}) m_actorRole->addItem(QString(r).toLower(), r);
    m_actorHeight = new QDoubleSpinBox;
    m_actorHeight->setRange(50, 250);
    m_actorHeight->setSuffix(" cm");
    m_actorColor = new QPushButton;
    auto* save = new QPushButton("Save Actor");
    auto* del = new QPushButton("Delete Actor");
    auto* pov = new QPushButton("Switch to Actor POV");
    m_action = new QComboBox;
    for (const QString& a : AnimationSystem::actionStates()) m_action->addItem(a);
    auto* kfHere = new QPushButton("Key current position at playhead");
    auto* kfClick = new QPushButton("Place keyframe by clicking the floor…");
    auto* ikR = new QPushButton("Pose right hand…");
    auto* ikL = new QPushButton("Pose left hand…");
    auto* ikClear = new QPushButton("Clear hand targets");
    auto* ikRow = new QHBoxLayout;
    ikRow->addWidget(ikR);
    ikRow->addWidget(ikL);
    ikRow->addWidget(ikClear);
    m_kfList = new QListWidget;
    auto* approve = new QPushButton("Approve drafts");
    auto* delKf = new QPushButton("Delete keyframe");
    auto* kfBtns = new QHBoxLayout;
    kfBtns->addWidget(approve);
    kfBtns->addWidget(delKf);

    f->addRow(new QLabel("<b>Simulation Actor</b>"));
    f->addRow("Label", m_actorName);
    f->addRow("Role", m_actorRole);
    f->addRow("Height", m_actorHeight);
    f->addRow("ID color", m_actorColor);
    f->addRow(save);
    f->addRow(pov);
    f->addRow(new QLabel("<b>Keyframing</b>"));
    f->addRow("Action", m_action);
    f->addRow(kfHere);
    f->addRow(kfClick);
    f->addRow("IK", ikRow);
    f->addRow(m_kfList);
    f->addRow(kfBtns);
    f->addRow(del);

    connect(m_actorColor, &QPushButton::clicked, this, [this] {
        const QColor c = QColorDialog::getColor(QColor(m_actorColor->text()), this);
        if (c.isValid()) {
            m_actorColor->setText(c.name());
            m_actorColor->setStyleSheet("background:" + c.name());
        }
    });
    connect(save, &QPushButton::clicked, this, [this] {
        for (auto a : m_cm.db().actors(m_cm.currentCase().caseId))
            if (a.actorId == m_actorId) {
                a.name = m_actorName->text();
                a.role = actorRoleFromString(m_actorRole->currentData().toString());
                a.heightCm = m_actorHeight->value();
                a.colorHex = m_actorColor->text();
                m_cm.saveActor(a, false);
            }
    });
    connect(del, &QPushButton::clicked, this, [this] {
        if (QMessageBox::question(this, "Delete actor", "Delete this actor and all of its keyframes?") == QMessageBox::Yes) {
            m_cm.removeActor(m_actorId);
            emit entityDeleted();
            showCase();
        }
    });
    connect(pov, &QPushButton::clicked, this, [this] { emit povRequested(m_actorId); });
    connect(kfHere, &QPushButton::clicked, this, [this] { emit keyframeAtPlayheadRequested(m_actorId, currentAction()); });
    connect(kfClick, &QPushButton::clicked, this, [this] { emit placeKeyframeToolRequested(m_actorId); });
    connect(ikR, &QPushButton::clicked, this, [this] { emit ikToolRequested(m_actorId, "right_hand"); });
    connect(ikL, &QPushButton::clicked, this, [this] { emit ikToolRequested(m_actorId, "left_hand"); });
    connect(ikClear, &QPushButton::clicked, this, [this] { emit clearIkRequested(m_actorId); });
    connect(m_kfList, &QListWidget::currentItemChanged, this, [this](QListWidgetItem* it) {
        if (it) emit keyframeSelected(m_actorId, it->data(Qt::UserRole).toString());
    });
    connect(approve, &QPushButton::clicked, this, [this] {
        int n = 0;
        for (auto k : m_cm.db().keyframes(m_actorId))
            if (k.draft) {
                k.draft = false;
                m_cm.saveKeyframe(k, false);
                ++n;
            }
        emit statusMessage(QString("Approved %1 draft keyframe(s)").arg(n));
    });
    connect(delKf, &QPushButton::clicked, this, [this] {
        if (auto* it = m_kfList->currentItem()) m_cm.removeKeyframe(it->data(Qt::UserRole).toString());
    });
    return w;
}

void PropertiesDock::showActor(const QString& id) {
    m_actorId = id;
    m_stack->setCurrentIndex(3);
    for (const auto& a : m_cm.db().actors(m_cm.currentCase().caseId))
        if (a.actorId == id) {
            m_actorName->setText(a.name);
            m_actorRole->setCurrentIndex(m_actorRole->findData(toString(a.role)));
            m_actorHeight->setValue(a.heightCm);
            m_actorColor->setText(a.colorHex);
            m_actorColor->setStyleSheet("background:" + a.colorHex);
        }
    refreshActorKeyframes();
}

void PropertiesDock::refreshActorKeyframes() {
    if (m_stack->currentIndex() != 3 || !m_cm.isOpen()) return;
    m_kfList->blockSignals(true);
    m_kfList->clear();
    for (const auto& k : m_cm.db().keyframes(m_actorId)) {
        QString t = QString("%1 s  %2  (%3, %4)")
                        .arg(k.timestampSec, 0, 'f', 1)
                        .arg(k.actionState)
                        .arg(k.pos.x, 0, 'f', 2)
                        .arg(k.pos.z, 0, 'f', 2);
        if (!k.ikTargetsJson.isEmpty()) t += "  IK";
        if (k.draft) t += "  [DRAFT]";
        auto* it = new QListWidgetItem(t);
        it->setData(Qt::UserRole, k.keyframeId);
        if (k.draft) it->setForeground(QColor(250, 204, 21));
        m_kfList->addItem(it);
    }
    m_kfList->blockSignals(false);
}

QString PropertiesDock::currentAction() const { return m_action->currentText(); }

void PropertiesDock::setNarrativeStatus(const QString& text, bool busy) {
    m_narrativeStatus->setText(text);
    m_generate->setEnabled(!busy);
}

} // namespace veritas
