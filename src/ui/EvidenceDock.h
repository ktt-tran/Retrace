#pragma once
// Left dock: Evidence Files (thumbnail grid, import, SHA-256 verification,
// description editor) and Scene Outliner (markers, measurements, actors).
#include "core/CaseManager.h"

#include <QDockWidget>
#include <QHash>
#include <QIcon>

class QListWidget;
class QTreeWidget;
class QTreeWidgetItem;
class QTextEdit;
class QLineEdit;
class QLabel;
class QPushButton;

namespace veritas {

class EvidenceDock : public QDockWidget {
    Q_OBJECT
public:
    EvidenceDock(CaseManager& cm, QWidget* parent = nullptr);
    void refresh();
    void refreshOutliner();
    // Outliner shows only what the training session may see (hidden clues, other students' layers).
    void setTraining(class TrainingManager* tm) { m_training = tm; }
    void showFile(const QString& fileId);
    void setVerification(const std::vector<EvidenceVerification>& v);
    void importFiles(const QStringList& paths);

signals:
    void markerSelected(const QString& id);
    void measurementSelected(const QString& id);
    void actorSelected(const QString& id);
    void keyframeSelected(const QString& actorId, const QString& keyframeId);
    void statusMessage(const QString& msg);

protected:
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    class TrainingManager* m_training = nullptr;
    void onFileSelected();
    void saveAnnotation();
    QIcon thumbnailFor(const EvidenceRecord& e);

    CaseManager& m_cm;
    QListWidget* m_files;
    QTreeWidget* m_tree;
    QLabel *m_name, *m_hash, *m_status, *m_meta;
    QTextEdit* m_desc;
    QLineEdit *m_collectedAt, *m_collectedBy, *m_tags;
    QPushButton* m_save;
    QString m_currentFile;
    QHash<QString, QIcon> m_thumbs;
    QHash<QString, VerifyStatus> m_verify;
};

} // namespace veritas
