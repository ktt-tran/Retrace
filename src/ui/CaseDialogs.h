#pragma once
#include "core/Records.h"
#include "forensics/ScaleCalibrator.h"

#include <QDialog>

class QLineEdit;
class QComboBox;
class QDoubleSpinBox;
class QLabel;

namespace veritas {

class NewCaseDialog : public QDialog {
    Q_OBJECT
public:
    explicit NewCaseDialog(QWidget* parent = nullptr);
    QString title() const;
    CaseMode mode() const;
    QString parentDir() const;
    QString operatorName() const;
    QString passphrase() const;

private:
    void validate();
    QLineEdit *m_title, *m_dir, *m_operator, *m_pass, *m_pass2;
    QComboBox* m_mode;
    QLabel* m_error;
};

class OpenCaseDialog : public QDialog {
    Q_OBJECT
public:
    explicit OpenCaseDialog(const QString& folder, QWidget* parent = nullptr);
    QString operatorName() const;
    QString passphrase() const;

private:
    QLineEdit *m_operator, *m_pass;
};

class CalibrationDialog : public QDialog {
    Q_OBJECT
public:
    CalibrationDialog(double currentDistance, QWidget* parent = nullptr);
    double value() const;
    LengthUnit unit() const;

private:
    QDoubleSpinBox* m_value;
    QComboBox* m_unit;
};

class ActorDialog : public QDialog {
    Q_OBJECT
public:
    explicit ActorDialog(const QString& suggestedName, QWidget* parent = nullptr);
    QString name() const;
    ActorRole role() const;
    double heightCm() const;

private:
    QLineEdit* m_name;
    QComboBox* m_role;
    QDoubleSpinBox* m_height;
};

} // namespace veritas
