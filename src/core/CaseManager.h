#pragma once
// Case lifecycle: create/open <Title>.vcase folders, import evidence through
// the vault, and route every state-changing operation through the audit log.
#include "core/CryptoVault.h"
#include "core/DatabaseManager.h"

#include <QObject>
#include <memory>

namespace veritas {

struct EvidenceVerification {
    QString fileId;
    QString filename;
    QString sha256;
    VerifyStatus status = VerifyStatus::Ok;
};

class CaseManager : public QObject {
    Q_OBJECT
public:
    explicit CaseManager(QObject* parent = nullptr);
    ~CaseManager() override;

    // Creates <parentDir>/<sanitized title>.vcase/{case.vdb, vault/, models/}.
    bool createCase(const QString& parentDir, const QString& title, CaseMode mode, const QString& passphrase,
                    const QString& operatorName, QString* error = nullptr);
    bool openCase(const QString& caseFolder, const QString& passphrase, const QString& operatorName,
                  QString* error = nullptr);
    void closeCase();

    bool isOpen() const { return m_db && m_db->isOpen(); }
    const CaseRecord& currentCase() const { return m_case; }
    QString caseRoot() const { return m_root; }
    QString modelsDir() const;
    QString operatorName() const { return m_operator; }
    void setOperatorName(const QString& n) { m_operator = n; }
    bool isForensic() const { return m_case.mode == CaseMode::Forensic; }
    bool isScaleCalibrated() const { return m_scaleCalibrated; }
    DatabaseManager& db() { return *m_db; }
    CryptoVault& vault() { return *m_vault; }

    // Case narrative / incident metadata
    bool updateCaseInfo(const CaseRecord& updated);
    bool setWorldScale(double factor, const QJsonObject& calibrationDetails);

    // Evidence
    std::optional<EvidenceRecord> importEvidence(const QString& path, QString* error = nullptr);
    bool annotateEvidence(const QString& fileId, const QString& description, const QString& collectedAt,
                          const QString& collectedBy, const QString& tags);
    std::vector<EvidenceVerification> verifyAllEvidence();

    // Spatial / simulation entities (audited)
    bool saveMarker(const MarkerRecord& m, bool created);
    bool removeMarker(const QString& markerId);
    bool saveMeasurement(const MeasurementRecord& m, bool created);
    bool removeMeasurement(const QString& id);
    bool saveActor(const ActorRecord& a, bool created);
    bool removeActor(const QString& actorId);
    bool saveKeyframe(const KeyframeRecord& k, bool created);
    bool removeKeyframe(const QString& keyframeId);
    bool registerSceneAsset(const SceneAssetRecord& s);

    bool audit(const QString& action, const QJsonObject& details);

    static QString sanitizeFolderName(const QString& title);

signals:
    void caseOpened();
    void caseClosed();
    void evidenceChanged();
    void markersChanged();
    void measurementsChanged();
    void actorsChanged();
    void sceneChanged();
    void caseInfoChanged();

private:
    bool openInternal(const QString& folder, const QString& passphrase, QString* error);

    std::unique_ptr<DatabaseManager> m_db;
    std::unique_ptr<CryptoVault> m_vault;
    CaseRecord m_case;
    QString m_root;
    QString m_operator;
    bool m_scaleCalibrated = false;
};

} // namespace veritas
