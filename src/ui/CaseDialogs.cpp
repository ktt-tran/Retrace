#include "ui/CaseDialogs.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QStandardPaths>

namespace veritas {

static QDialogButtonBox* okCancel(QDialog* d) {
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, d);
    QObject::connect(bb, &QDialogButtonBox::accepted, d, &QDialog::accept);
    QObject::connect(bb, &QDialogButtonBox::rejected, d, &QDialog::reject);
    return bb;
}

NewCaseDialog::NewCaseDialog(QWidget* parent) : QDialog(parent) {
    setWindowTitle("New Case");
    auto* form = new QFormLayout;
    m_title = new QLineEdit;
    m_title->setPlaceholderText("e.g. 2026-0412 Elm Street Residence");
    m_mode = new QComboBox;
    m_mode->addItem("Forensic Investigation (locked chain of custody)", "FORENSIC");
    m_mode->addItem("Educational Training", "TRAINING");
    m_dir = new QLineEdit(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + "/Veritas3D Cases");
    auto* browse = new QPushButton("Browse…");
    connect(browse, &QPushButton::clicked, this, [this] {
        const QString d = QFileDialog::getExistingDirectory(this, "Case location", m_dir->text());
        if (!d.isEmpty()) m_dir->setText(d);
    });
    auto* dirRow = new QHBoxLayout;
    dirRow->addWidget(m_dir);
    dirRow->addWidget(browse);
    m_operator = new QLineEdit(qEnvironmentVariable("USERNAME", qEnvironmentVariable("USER")));
    m_pass = new QLineEdit;
    m_pass->setEchoMode(QLineEdit::Password);
    m_pass2 = new QLineEdit;
    m_pass2->setEchoMode(QLineEdit::Password);
    m_error = new QLabel;
    m_error->setStyleSheet("color:#ef4444");
    form->addRow("Case title", m_title);
    form->addRow("Mode", m_mode);
    form->addRow("Location", dirRow);
    form->addRow("Investigator / operator", m_operator);
    form->addRow("Database passphrase", m_pass);
    form->addRow("Confirm passphrase", m_pass2);
    auto* note = new QLabel("The passphrase encrypts case.vdb (AES-256). It cannot be recovered if lost.");
    note->setWordWrap(true);
    note->setStyleSheet("color:#9ca3af");
    auto* v = new QVBoxLayout(this);
    v->addLayout(form);
    v->addWidget(note);
    v->addWidget(m_error);
    auto* bb = okCancel(this);
    disconnect(bb, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(bb, &QDialogButtonBox::accepted, this, &NewCaseDialog::validate);
    v->addWidget(bb);
    resize(560, 0);
}

void NewCaseDialog::validate() {
    if (title().isEmpty()) return m_error->setText("Enter a case title.");
    if (operatorName().isEmpty()) return m_error->setText("Enter the operator name for the audit log.");
    if (m_pass->text().size() < 8) return m_error->setText("Passphrase must be at least 8 characters.");
    if (m_pass->text() != m_pass2->text()) return m_error->setText("Passphrases do not match.");
    QDir().mkpath(parentDir());
    accept();
}

QString NewCaseDialog::title() const { return m_title->text().trimmed(); }
CaseMode NewCaseDialog::mode() const { return caseModeFromString(m_mode->currentData().toString()); }
QString NewCaseDialog::parentDir() const { return m_dir->text().trimmed(); }
QString NewCaseDialog::operatorName() const { return m_operator->text().trimmed(); }
QString NewCaseDialog::passphrase() const { return m_pass->text(); }

OpenCaseDialog::OpenCaseDialog(const QString& folder, QWidget* parent) : QDialog(parent) {
    setWindowTitle("Open Case");
    auto* form = new QFormLayout(this);
    form->addRow("Case", new QLabel(QDir(folder).dirName()));
    m_operator = new QLineEdit(qEnvironmentVariable("USERNAME", qEnvironmentVariable("USER")));
    m_pass = new QLineEdit;
    m_pass->setEchoMode(QLineEdit::Password);
    form->addRow("Investigator / operator", m_operator);
    form->addRow("Passphrase", m_pass);
    form->addRow(okCancel(this));
    m_pass->setFocus();
}
QString OpenCaseDialog::operatorName() const { return m_operator->text().trimmed(); }
QString OpenCaseDialog::passphrase() const { return m_pass->text(); }

CalibrationDialog::CalibrationDialog(double currentDistance, QWidget* parent) : QDialog(parent) {
    setWindowTitle("Calibrate Scale");
    auto* form = new QFormLayout(this);
    form->addRow("Current distance (scene units)", new QLabel(QString::number(currentDistance, 'f', 4)));
    m_value = new QDoubleSpinBox;
    m_value->setDecimals(3);
    m_value->setRange(0.001, 1e6);
    m_value->setValue(203.2);
    m_unit = new QComboBox;
    m_unit->addItem("centimetres", int(LengthUnit::Centimeters));
    m_unit->addItem("metres", int(LengthUnit::Meters));
    m_unit->addItem("inches", int(LengthUnit::Inches));
    m_unit->addItem("feet", int(LengthUnit::Feet));
    auto* row = new QHBoxLayout;
    row->addWidget(m_value);
    row->addWidget(m_unit);
    form->addRow("Known real distance", row);
    auto* hint = new QLabel("Tip: a standard interior doorway is 203.2 cm (80 in) tall; forensic scale rulers are 15 or 30 cm.");
    hint->setWordWrap(true);
    hint->setStyleSheet("color:#9ca3af");
    form->addRow(hint);
    form->addRow(okCancel(this));
}
double CalibrationDialog::value() const { return m_value->value(); }
LengthUnit CalibrationDialog::unit() const { return LengthUnit(m_unit->currentData().toInt()); }

ActorDialog::ActorDialog(const QString& suggested, QWidget* parent) : QDialog(parent) {
    setWindowTitle("Spawn Actor");
    auto* form = new QFormLayout(this);
    m_name = new QLineEdit(suggested);
    m_role = new QComboBox;
    for (const char* r : {"SUSPECT", "VICTIM", "WITNESS", "OFFICER"}) m_role->addItem(QString(r).toLower(), r);
    if (suggested.startsWith("Victim")) m_role->setCurrentIndex(1);
    if (suggested.startsWith("Witness")) m_role->setCurrentIndex(2);
    m_height = new QDoubleSpinBox;
    m_height->setRange(50, 250);
    m_height->setSuffix(" cm");
    m_height->setValue(175);
    form->addRow("Label", m_name);
    form->addRow("Role", m_role);
    form->addRow("Height", m_height);
    form->addRow(okCancel(this));
}
QString ActorDialog::name() const { return m_name->text().trimmed(); }
ActorRole ActorDialog::role() const { return actorRoleFromString(m_role->currentData().toString()); }
double ActorDialog::heightCm() const { return m_height->value(); }

} // namespace veritas
