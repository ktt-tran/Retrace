#pragma once
// Right dock: context-sensitive inspector (case/incident & lighting, marker,
// measurement, actor + keyframes) and the narrative-to-timeline input box.
#include "core/CaseManager.h"

#include <QDockWidget>

class QStackedWidget;
class QLineEdit;
class QPlainTextEdit;
class QTextEdit;
class QDoubleSpinBox;
class QComboBox;
class QDateTimeEdit;
class QLabel;
class QPushButton;
class QListWidget;
class QCheckBox;

namespace veritas {

class PropertiesDock : public QDockWidget {
    Q_OBJECT
public:
    PropertiesDock(CaseManager& cm, QWidget* parent = nullptr);

    void showCase();
    void showMarker(const QString& id);
    void showMeasurement(const QString& id, const QString& analysisText);
    void showActor(const QString& id);
    void refreshActorKeyframes();
    void setLightingReadout(const QString& text);
    void setNarrativeStatus(const QString& text, bool busy);

    bool incidentLighting() const;
    double sceneNorthYaw() const;
    QString currentAction() const;
    QString currentActorId() const { return m_actorId; }

signals:
    void lightingChanged();
    void openEvidence(const QString& fileId);
    void povRequested(const QString& actorId);
    void keyframeAtPlayheadRequested(const QString& actorId, const QString& action);
    void placeKeyframeToolRequested(const QString& actorId);
    void ikToolRequested(const QString& actorId, const QString& hand);
    void clearIkRequested(const QString& actorId);
    void keyframeSelected(const QString& actorId, const QString& keyframeId);
    void generateTimelineRequested(const QString& text);
    void entityDeleted();
    void statusMessage(const QString& msg);

private:
    QWidget* buildCasePage();
    QWidget* buildMarkerPage();
    QWidget* buildMeasurementPage();
    QWidget* buildActorPage();

    CaseManager& m_cm;
    QStackedWidget* m_stack;
    // case
    QLineEdit *m_caseTitle, *m_caseLead;
    QPlainTextEdit* m_caseNarrative;
    QDateTimeEdit* m_incident;
    QDoubleSpinBox *m_utcOffset, *m_lat, *m_lon, *m_north;
    QCheckBox* m_hasIncident;
    QComboBox* m_lightMode;
    QLabel* m_lightReadout;
    // marker
    QString m_markerId;
    QLineEdit* m_markerLabel;
    QTextEdit* m_markerNotes;
    QComboBox* m_markerFile;
    QLabel* m_markerPos;
    // measurement
    QString m_measId;
    QLineEdit* m_measLabel;
    QDoubleSpinBox* m_cone;
    QLabel* m_measReadout;
    // actor
    QString m_actorId;
    QLineEdit* m_actorName;
    QComboBox *m_actorRole, *m_action;
    QDoubleSpinBox* m_actorHeight;
    QPushButton* m_actorColor;
    QListWidget* m_kfList;
    // narrative
    QPlainTextEdit* m_narrative;
    QPushButton* m_generate;
    QLabel* m_narrativeStatus;
};

} // namespace veritas
