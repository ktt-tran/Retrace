#pragma once
// Training-mode dock (PRD §1.2). Instructor: session, hypothesis branches,
// hidden clues, rubric, student package export, submission import + grading.
// Student: their own annotation layer and the shared hypothesis branches.
#include "training/TrainingManager.h"

#include <QDockWidget>

class QComboBox;
class QLabel;
class QListWidget;
class QPushButton;
class QTableWidget;
class QGroupBox;

namespace veritas {

class TrainingDock : public QDockWidget {
    Q_OBJECT
public:
    TrainingDock(CaseManager& cm, TrainingManager& tm, QWidget* parent = nullptr);
    void refresh();
    void setSelection(const QString& markerId, const QString& measurementId);
    // Grades the layer and shows it in the grading table (also used by tests).
    void showGrade(const QString& layerId);

signals:
    void statusMessage(const QString& msg);
    void markerSelected(const QString& markerId);

private:
    void newHypothesis();
    void toggleClue();
    void addMeasurementItem();
    void addManualItem();
    void removeRubricItem();
    void exportPackage();
    void importSubmission();
    void scoreManualLine(int row);
    void switchSession();

    CaseManager& m_cm;
    TrainingManager& m_tm;
    QString m_selMarker, m_selMeasurement;
    bool m_updating = false;

    QLabel* m_session = nullptr;
    QPushButton* m_sessionBtn = nullptr;
    QComboBox* m_hypCombo = nullptr;
    QPushButton* m_hypDelete = nullptr;
    QGroupBox* m_instructorBox = nullptr;
    QListWidget* m_clues = nullptr;
    QPushButton* m_clueBtn = nullptr;
    QTableWidget* m_rubric = nullptr;
    QPushButton* m_measItemBtn = nullptr;
    QComboBox* m_layerCombo = nullptr;
    QTableWidget* m_grade = nullptr;
    QLabel* m_gradeTotal = nullptr;
    QString m_gradedLayer;
};

} // namespace veritas
