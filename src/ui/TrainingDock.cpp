#include "ui/TrainingDock.h"
#include "core/Uuid.h"

#include <QComboBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QTableWidget>
#include <QVBoxLayout>

namespace veritas {

static QLabel* hintLabel(const QString& t) {
    auto* l = new QLabel(t);
    l->setWordWrap(true);
    l->setStyleSheet("color:#9ca3af");
    return l;
}

TrainingDock::TrainingDock(CaseManager& cm, TrainingManager& tm, QWidget* parent)
    : QDockWidget("Training", parent), m_cm(cm), m_tm(tm) {
    setObjectName("TrainingDock");
    auto* body = new QWidget;
    auto* v = new QVBoxLayout(body);

    // Session
    auto* sessionBox = new QGroupBox("Session");
    auto* sv = new QVBoxLayout(sessionBox);
    m_session = new QLabel;
    m_session->setWordWrap(true);
    m_sessionBtn = new QPushButton("Preview as student…");
    sv->addWidget(m_session);
    sv->addWidget(m_sessionBtn);
    connect(m_sessionBtn, &QPushButton::clicked, this, &TrainingDock::switchSession);
    v->addWidget(sessionBox);

    // Hypotheses
    auto* hypBox = new QGroupBox("Hypothesis branch (timeline)");
    auto* hv = new QVBoxLayout(hypBox);
    m_hypCombo = new QComboBox;
    auto* hb = new QHBoxLayout;
    auto* hypNew = new QPushButton("New branch…");
    m_hypDelete = new QPushButton("Delete branch");
    hb->addWidget(hypNew);
    hb->addWidget(m_hypDelete);
    hv->addWidget(m_hypCombo);
    hv->addLayout(hb);
    hv->addWidget(hintLabel("The base timeline is shared. New keyframes go into the selected branch."));
    connect(m_hypCombo, &QComboBox::currentIndexChanged, this, [this] {
        if (!m_updating) m_tm.setActiveHypothesis(m_hypCombo->currentData().toString());
    });
    connect(hypNew, &QPushButton::clicked, this, &TrainingDock::newHypothesis);
    connect(m_hypDelete, &QPushButton::clicked, this, [this] {
        const QString id = m_hypCombo->currentData().toString();
        if (id.isEmpty()) return;
        if (QMessageBox::question(this, "Delete branch", "Delete this branch and its keyframes?") == QMessageBox::Yes)
            m_tm.deleteHypothesis(id);
    });
    v->addWidget(hypBox);

    // Instructor tools
    m_instructorBox = new QGroupBox("Instructor");
    auto* iv = new QVBoxLayout(m_instructorBox);
    iv->addWidget(new QLabel("Hidden clues (not shipped to students)"));
    m_clues = new QListWidget;
    m_clues->setMaximumHeight(70);
    m_clueBtn = new QPushButton("Hide selected marker as clue");
    iv->addWidget(m_clues);
    iv->addWidget(m_clueBtn);
    connect(m_clueBtn, &QPushButton::clicked, this, &TrainingDock::toggleClue);
    connect(m_clues, &QListWidget::itemClicked, this,
            [this](QListWidgetItem* it) { emit markerSelected(it->data(Qt::UserRole).toString()); });

    iv->addWidget(new QLabel("Grading rubric"));
    m_rubric = new QTableWidget(0, 3);
    m_rubric->setHorizontalHeaderLabels({"Criterion", "Type", "Pts"});
    m_rubric->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_rubric->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_rubric->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    m_rubric->verticalHeader()->hide();
    m_rubric->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_rubric->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_rubric->setMaximumHeight(140);
    iv->addWidget(m_rubric);
    auto* rb = new QHBoxLayout;
    m_measItemBtn = new QPushButton("+ Selected measurement");
    auto* manualBtn = new QPushButton("+ Manual");
    auto* removeBtn = new QPushButton("Remove");
    rb->addWidget(m_measItemBtn);
    rb->addWidget(manualBtn);
    rb->addWidget(removeBtn);
    iv->addLayout(rb);
    connect(m_measItemBtn, &QPushButton::clicked, this, &TrainingDock::addMeasurementItem);
    connect(manualBtn, &QPushButton::clicked, this, &TrainingDock::addManualItem);
    connect(removeBtn, &QPushButton::clicked, this, &TrainingDock::removeRubricItem);

    auto* pb = new QHBoxLayout;
    auto* exportBtn = new QPushButton("Export student package…");
    auto* importBtn = new QPushButton("Import submission…");
    pb->addWidget(exportBtn);
    pb->addWidget(importBtn);
    iv->addLayout(pb);
    connect(exportBtn, &QPushButton::clicked, this, &TrainingDock::exportPackage);
    connect(importBtn, &QPushButton::clicked, this, &TrainingDock::importSubmission);

    iv->addWidget(new QLabel("Grade a student"));
    m_layerCombo = new QComboBox;
    iv->addWidget(m_layerCombo);
    connect(m_layerCombo, &QComboBox::activated, this,
            [this] { showGrade(m_layerCombo->currentData().toString()); });
    m_grade = new QTableWidget(0, 3);
    m_grade->setHorizontalHeaderLabels({"Criterion", "Score", "Detail"});
    m_grade->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_grade->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_grade->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    m_grade->setWordWrap(true);
    m_grade->verticalHeader()->hide();
    m_grade->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_grade->setMinimumHeight(140);
    connect(m_grade, &QTableWidget::cellDoubleClicked, this, [this](int row, int) { scoreManualLine(row); });
    m_gradeTotal = new QLabel;
    iv->addWidget(m_grade);
    iv->addWidget(m_gradeTotal);
    iv->addWidget(hintLabel("Double-click a manual criterion to score it."));
    v->addWidget(m_instructorBox);
    v->addStretch();

    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setWidget(body);
    setWidget(scroll);
    connect(&m_tm, &TrainingManager::changed, this, &TrainingDock::refresh);
}

void TrainingDock::setSelection(const QString& markerId, const QString& measurementId) {
    m_selMarker = markerId;
    m_selMeasurement = measurementId;
    const bool clue = !markerId.isEmpty() && m_cm.isOpen() && m_tm.isClue(markerId);
    m_clueBtn->setText(clue ? "Reveal selected clue" : "Hide selected marker as clue");
    m_clueBtn->setEnabled(!markerId.isEmpty());
    m_measItemBtn->setEnabled(!measurementId.isEmpty());
}

void TrainingDock::refresh() {
    if (!m_cm.isOpen()) return;
    m_updating = true;
    const bool student = m_tm.role() == TrainingRole::Student;
    const bool package = m_tm.isStudentPackage();
    if (student) {
        auto l = m_tm.layer(m_tm.activeLayerId());
        m_session->setText(QString("<b>Student:</b> %1<br>Your markers and measurements are saved in your own layer. "
                                   "Hidden clues are not shown — find them.")
                               .arg(l ? l->ownerName.toHtmlEscaped() : "?"));
    } else {
        m_session->setText(QString("<b>Instructor:</b> %1").arg(m_cm.operatorName().toHtmlEscaped()));
    }
    m_sessionBtn->setVisible(!package);
    m_sessionBtn->setText(student ? "Back to instructor" : "Preview as student…");

    const QString active = m_tm.activeHypothesisId();
    m_hypCombo->clear();
    m_hypCombo->addItem("Base timeline only", QString());
    for (const auto& h : m_tm.hypotheses()) {
        if (student && h.isReference) continue;
        m_hypCombo->addItem(h.isReference ? h.name + "  [reference solution]" : h.name, h.hypothesisId);
    }
    m_hypCombo->setCurrentIndex(std::max(0, m_hypCombo->findData(active)));
    m_hypDelete->setEnabled(!active.isEmpty());

    m_instructorBox->setVisible(!student);
    if (!student) {
        std::map<QString, QString> labels;
        for (const auto& m : m_cm.db().markers(m_cm.currentCase().caseId)) labels[m.markerId] = m.label + "  " + m.notes.section('\n', 0, 0);
        m_clues->clear();
        for (const auto& c : m_tm.clues()) {
            auto* it = new QListWidgetItem(QString("%1  (%2 pt)%3").arg(labels[c.markerId]).arg(c.points)
                                               .arg(c.hint.isEmpty() ? "" : "  hint: " + c.hint));
            it->setData(Qt::UserRole, c.markerId);
            m_clues->addItem(it);
        }
        const auto items = m_tm.rubric();
        m_rubric->setRowCount(int(items.size()));
        for (int i = 0; i < int(items.size()); ++i) {
            auto* d = new QTableWidgetItem(items[i].description);
            d->setData(Qt::UserRole, items[i].itemId);
            m_rubric->setItem(i, 0, d);
            m_rubric->setItem(i, 1, new QTableWidgetItem(TrainingManager::toString(items[i].kind)));
            m_rubric->setItem(i, 2, new QTableWidgetItem(QString::number(items[i].points)));
        }
        const QString prevLayer = m_layerCombo->currentData().toString();
        m_layerCombo->clear();
        for (const auto& l : m_tm.layers())
            if (l.role == TrainingRole::Student) m_layerCombo->addItem(l.ownerName, l.layerId);
        if (m_layerCombo->count() == 0) m_layerCombo->addItem("(no student submissions yet)", QString());
        m_layerCombo->setCurrentIndex(std::max(0, m_layerCombo->findData(prevLayer)));
        if (!m_gradedLayer.isEmpty()) showGrade(m_gradedLayer);
    }
    setSelection(m_selMarker, m_selMeasurement);
    m_updating = false;
}

void TrainingDock::showGrade(const QString& layerId) {
    m_gradedLayer = layerId;
    m_tm.setInspectedLayer(layerId); // overlay that student's markers in the viewport
    m_grade->setRowCount(0);
    if (layerId.isEmpty()) {
        m_gradeTotal->clear();
        return;
    }
    const auto g = m_tm.grade(layerId);
    m_grade->setRowCount(int(g.lines.size()));
    for (int i = 0; i < int(g.lines.size()); ++i) {
        const auto& l = g.lines[i];
        auto* c = new QTableWidgetItem(l.item.description);
        c->setData(Qt::UserRole, l.item.itemId);
        c->setData(Qt::UserRole + 1, int(l.item.kind));
        m_grade->setItem(i, 0, c);
        auto* s = new QTableWidgetItem(QString("%1 / %2").arg(l.awarded).arg(l.item.points));
        s->setForeground(l.awarded >= l.item.points ? QColor("#22c55e") : l.awarded > 0 ? QColor("#f59e0b") : QColor("#ef4444"));
        m_grade->setItem(i, 1, s);
        m_grade->setItem(i, 2, new QTableWidgetItem(l.detail));
    }
    m_gradeTotal->setText(QString("<b>%1: %2 / %3 (%4%)</b>")
                              .arg(g.layer.ownerName.toHtmlEscaped())
                              .arg(g.total).arg(g.maximum).arg(g.percent(), 0, 'f', 0));
}

void TrainingDock::switchSession() {
    if (m_tm.role() == TrainingRole::Student) {
        m_tm.startSession(TrainingRole::Instructor, m_cm.operatorName());
        emit statusMessage("Instructor session: all clues and layers visible");
        return;
    }
    bool ok = false;
    const QString name = QInputDialog::getText(this, "Preview as student", "Student name:", QLineEdit::Normal, "Student", &ok);
    if (!ok || name.trimmed().isEmpty()) return;
    m_tm.startSession(TrainingRole::Student, name.trimmed());
    emit statusMessage("Student session for " + name.trimmed() + ": hidden clues are not shown");
}

void TrainingDock::newHypothesis() {
    bool ok = false;
    const QString name = QInputDialog::getText(this, "New hypothesis branch", "Name:", QLineEdit::Normal,
                                               QString("Hypothesis %1").arg(m_hypCombo->count()), &ok);
    if (!ok || name.trimmed().isEmpty()) return;
    bool reference = false;
    if (m_tm.role() == TrainingRole::Instructor)
        reference = QMessageBox::question(this, "Reference solution?",
                                          "Is this the instructor's reference solution?\n"
                                          "Reference branches are never included in student packages.") == QMessageBox::Yes;
    const QString from = m_hypCombo->currentData().toString();
    const QString id = m_tm.createHypothesis(name.trimmed(), {}, reference, from, false);
    m_tm.setActiveHypothesis(id);
    emit statusMessage(from.isEmpty() ? "Created branch " + name : "Created branch " + name + " (copied from current branch)");
}

void TrainingDock::toggleClue() {
    if (m_selMarker.isEmpty()) return;
    if (m_tm.isClue(m_selMarker)) {
        m_tm.setClue(m_selMarker, false);
        emit statusMessage("Clue revealed: students will see this marker");
        return;
    }
    bool ok = false;
    const QString hint = QInputDialog::getText(this, "Hide clue", "Optional hint for students:", QLineEdit::Normal, {}, &ok);
    if (!ok) return;
    const double pts = QInputDialog::getDouble(this, "Hide clue", "Points for finding it:", 1.0, 0.0, 100.0, 1, &ok);
    if (!ok) return;
    m_tm.setClue(m_selMarker, true, hint, pts);
    emit statusMessage("Marker hidden as a clue; students must find it within 30 cm");
}

void TrainingDock::addMeasurementItem() {
    if (m_selMeasurement.isEmpty()) return;
    QString label;
    for (const auto& m : m_cm.db().measurements(m_cm.currentCase().caseId))
        if (m.measurementId == m_selMeasurement) label = m.label;
    bool ok = false;
    const double pts = QInputDialog::getDouble(this, "Rubric", "Points:", 1.0, 0.0, 100.0, 1, &ok);
    if (!ok) return;
    const double tolCm = QInputDialog::getDouble(this, "Rubric", "Endpoint tolerance (cm):", 10.0, 0.5, 200.0, 1, &ok);
    if (!ok) return;
    RubricItem it;
    it.kind = RubricKind::Measurement;
    it.targetId = m_selMeasurement;
    it.points = pts;
    it.tolerance = tolCm / 100.0;
    it.description = "Reproduce measurement " + label;
    m_tm.addRubricItem(it);
}

void TrainingDock::addManualItem() {
    bool ok = false;
    const QString d = QInputDialog::getText(this, "Rubric", "Criterion (scored by hand):", QLineEdit::Normal,
                                            "Written hypothesis is consistent with the evidence", &ok);
    if (!ok || d.trimmed().isEmpty()) return;
    const double pts = QInputDialog::getDouble(this, "Rubric", "Points:", 2.0, 0.0, 100.0, 1, &ok);
    if (!ok) return;
    RubricItem it;
    it.kind = RubricKind::Manual;
    it.points = pts;
    it.description = d.trimmed();
    m_tm.addRubricItem(it);
}

void TrainingDock::removeRubricItem() {
    const int row = m_rubric->currentRow();
    if (row < 0) return;
    const QString id = m_rubric->item(row, 0)->data(Qt::UserRole).toString();
    if (m_rubric->item(row, 1)->text() == "CLUE_FOUND") {
        emit statusMessage("Clue criteria follow the clue list: reveal the clue to remove it");
        return;
    }
    m_tm.removeRubricItem(id);
}

void TrainingDock::scoreManualLine(int row) {
    auto* c = m_grade->item(row, 0);
    if (!c || RubricKind(c->data(Qt::UserRole + 1).toInt()) != RubricKind::Manual) return;
    bool ok = false;
    const double pts = QInputDialog::getDouble(this, "Score", c->text(), 0.0, 0.0, 100.0, 1, &ok);
    if (!ok) return;
    const QString comment = QInputDialog::getText(this, "Score", "Comment (optional):", QLineEdit::Normal, {}, &ok);
    m_tm.setManualScore(m_gradedLayer, c->data(Qt::UserRole).toString(), pts, comment);
    showGrade(m_gradedLayer);
}

void TrainingDock::exportPackage() {
    const QString dir = QFileDialog::getExistingDirectory(this, "Folder for the student package");
    if (dir.isEmpty()) return;
    bool ok = false;
    const QString pass = QInputDialog::getText(this, "Student passphrase",
                                               "Passphrase students will use to open the package (min 8 chars):",
                                               QLineEdit::Password, {}, &ok);
    if (!ok) return;
    QString out, err;
    if (!m_tm.exportStudentPackage(dir, pass, &out, &err)) {
        QMessageBox::warning(this, "Export failed", err);
        return;
    }
    QMessageBox::information(this, "Student package ready",
                             QString("Created %1\n\nHidden clues, the rubric, reference branches and the instructor "
                                     "audit log were left out.")
                                 .arg(out));
}

void TrainingDock::importSubmission() {
    const QString dir = QFileDialog::getExistingDirectory(this, "Returned student package (.vcase folder)");
    if (dir.isEmpty()) return;
    bool ok = false;
    const QString pass = QInputDialog::getText(this, "Student passphrase", "Passphrase of the student package:",
                                               QLineEdit::Password, {}, &ok);
    if (!ok) return;
    QString err;
    const auto layers = m_tm.importSubmission(dir, pass, &err);
    if (layers.empty()) {
        QMessageBox::warning(this, "Import failed", err.isEmpty() ? "No student layers in that package" : err);
        return;
    }
    refresh();
    m_layerCombo->setCurrentIndex(std::max(0, m_layerCombo->findData(layers.front())));
    showGrade(layers.front());
    emit statusMessage(QString("Imported %1 student layer(s)").arg(layers.size()));
}

} // namespace veritas
