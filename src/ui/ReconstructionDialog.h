#pragma once
// FR-04: choose vault photos, pick a quality preset and run the local
// photogrammetry worker with live progress. Also offers the demo room.
#include "core/CaseManager.h"
#include "core/IPCWorkerClient.h"

#include <QDialog>

class QListWidget;
class QComboBox;
class QProgressBar;
class QPlainTextEdit;
class QPushButton;
class QLabel;

namespace veritas {

class ReconstructionDialog : public QDialog {
    Q_OBJECT
public:
    ReconstructionDialog(CaseManager& cm, IPCWorkerClient& worker, QWidget* parent = nullptr);

signals:
    void sceneReady();

private:
    void start(bool demo);
    void finished(const QJsonValue& result, const QJsonObject& error, bool demo, const QString& outDir);
    void setBusy(bool busy);

    CaseManager& m_cm;
    IPCWorkerClient& m_worker;
    QListWidget* m_photos;
    QComboBox* m_quality;
    QProgressBar* m_progress;
    QLabel* m_stage;
    QPlainTextEdit* m_log;
    QPushButton *m_go, *m_demo, *m_close;
    int m_requestId = -1;
};

} // namespace veritas
