#pragma once
// SQLCipher-backed persistence for a single case (case.vdb).
// - The database is encrypted with a passphrase (PRAGMA key) unless the build
//   was explicitly configured without SQLCipher.
// - AuditLog is append-only (UPDATE/DELETE are blocked by triggers) and each
//   entry is hash-chained to the previous one (prev_hash/entry_hash in details_json).
// - In FORENSIC mode, evidence rows cannot be deleted and their identity
//   columns (hash, vault path, filename) can never be changed.
#include "core/Records.h"

#include <QJsonObject>
#include <QString>
#include <QVariant>
#include <functional>
#include <optional>
#include <vector>

struct sqlite3;
struct sqlite3_stmt;

namespace veritas {

class DatabaseManager {
public:
    DatabaseManager() = default;
    ~DatabaseManager();
    DatabaseManager(const DatabaseManager&) = delete;
    DatabaseManager& operator=(const DatabaseManager&) = delete;

    // Opens (or creates) the database. Returns false on failure (wrong key, etc.).
    bool open(const QString& path, const QString& passphrase);
    void close();
    bool isOpen() const { return m_db != nullptr; }
    bool isEncrypted() const;
    QString lastError() const { return m_lastError; }

    bool initSchema();
    int schemaVersion() const;

    // Generic helpers
    bool exec(const QString& sql, const QVariantList& params = {});
    std::vector<QVariantList> query(const QString& sql, const QVariantList& params = {});
    bool transaction(const std::function<bool()>& body);

    // Case
    bool insertCase(const CaseRecord& c);
    std::optional<CaseRecord> loadCase();
    bool updateCaseFields(const CaseRecord& c); // title/description/incident/gps/investigator
    bool setWorldScaleFactor(const QString& caseId, double factor);

    // Evidence
    bool insertEvidence(const EvidenceRecord& e);
    bool updateEvidenceAnnotations(const QString& fileId, const QString& description,
                                   const QString& collectedAt, const QString& collectedBy,
                                   const QString& tags);
    std::vector<EvidenceRecord> evidence(const QString& caseId);
    std::optional<EvidenceRecord> evidenceById(const QString& fileId);

    // Markers
    bool upsertMarker(const MarkerRecord& m);
    bool deleteMarker(const QString& markerId);
    std::vector<MarkerRecord> markers(const QString& caseId);
    int nextMarkerNumber(const QString& caseId);

    // Measurements
    bool insertMeasurement(const MeasurementRecord& m);
    bool updateMeasurement(const MeasurementRecord& m);
    bool deleteMeasurement(const QString& id);
    std::vector<MeasurementRecord> measurements(const QString& caseId);

    // Actors & keyframes
    bool upsertActor(const ActorRecord& a);
    bool deleteActor(const QString& actorId);
    std::vector<ActorRecord> actors(const QString& caseId);
    bool upsertKeyframe(const KeyframeRecord& k);
    bool deleteKeyframe(const QString& keyframeId);
    std::vector<KeyframeRecord> keyframes(const QString& actorId);

    // Scene assets
    bool insertSceneAsset(const SceneAssetRecord& s);
    std::optional<SceneAssetRecord> latestSceneAsset(const QString& caseId);

    // Audit
    bool appendAudit(const QString& caseId, const QString& operatorName, const QString& actionType,
                     QJsonObject details);
    std::vector<AuditEntry> auditLog(const QString& caseId);
    // Returns log_id of the first broken entry, or -1 if the chain is intact.
    qint64 verifyAuditChain(const QString& caseId);

    static QString auditEntryHash(const QString& prevHash, const QString& timestamp,
                                  const QString& op, const QString& action,
                                  const QJsonObject& detailsWithoutEntryHash);

private:
    sqlite3_stmt* prepare(const QString& sql, const QVariantList& params);
    void setError(const QString& ctx);

    sqlite3* m_db = nullptr;
    QString m_lastError;
    bool m_encrypted = false;
};

} // namespace veritas
