#include "core/DatabaseManager.h"
#include "core/Uuid.h"

#include <QCryptographicHash>
#include <QJsonDocument>

#if __has_include(<sqlcipher/sqlite3.h>)
#include <sqlcipher/sqlite3.h>
#else
#include <sqlite3.h>
#endif

namespace veritas {

namespace {
constexpr int kSchemaVersion = 2;

const char* kSchema = R"SQL(
CREATE TABLE IF NOT EXISTS SchemaInfo (version INTEGER NOT NULL);

CREATE TABLE IF NOT EXISTS CaseMetadata (
    case_id TEXT PRIMARY KEY,
    title TEXT NOT NULL,
    description TEXT,
    mode TEXT CHECK(mode IN ('FORENSIC', 'TRAINING')) NOT NULL,
    incident_datetime TEXT,
    gps_lat REAL,
    gps_lon REAL,
    world_scale_factor REAL DEFAULT 1.0,
    created_at TEXT NOT NULL,
    lead_investigator TEXT
);

CREATE TABLE IF NOT EXISTS EvidenceFiles (
    file_id TEXT PRIMARY KEY,
    case_id TEXT NOT NULL,
    original_filename TEXT NOT NULL,
    vault_rel_path TEXT NOT NULL,
    media_type TEXT CHECK(media_type IN ('PHOTO', 'VIDEO', 'DOCUMENT')) NOT NULL,
    sha256_hash TEXT NOT NULL,
    user_description TEXT,
    ingested_by TEXT NOT NULL,
    ingested_at TEXT NOT NULL,
    collected_at TEXT,
    collected_by TEXT,
    tags TEXT,
    FOREIGN KEY(case_id) REFERENCES CaseMetadata(case_id)
);

CREATE TABLE IF NOT EXISTS SpatialMarkers (
    marker_id TEXT PRIMARY KEY,
    case_id TEXT NOT NULL,
    marker_number INTEGER NOT NULL,
    label TEXT NOT NULL,
    notes TEXT,
    pos_x REAL NOT NULL, pos_y REAL NOT NULL, pos_z REAL NOT NULL,
    normal_x REAL, normal_y REAL, normal_z REAL,
    linked_file_id TEXT,
    FOREIGN KEY(case_id) REFERENCES CaseMetadata(case_id),
    FOREIGN KEY(linked_file_id) REFERENCES EvidenceFiles(file_id)
);

CREATE TABLE IF NOT EXISTS Measurements (
    measurement_id TEXT PRIMARY KEY,
    case_id TEXT NOT NULL,
    type TEXT CHECK(type IN ('RULER', 'TRAJECTORY')) NOT NULL,
    label TEXT,
    start_x REAL, start_y REAL, start_z REAL,
    end_x REAL, end_y REAL, end_z REAL,
    cone_angle_deg REAL DEFAULT 0.0,
    distance_cm REAL NOT NULL,
    FOREIGN KEY(case_id) REFERENCES CaseMetadata(case_id)
);

CREATE TABLE IF NOT EXISTS SimulationActors (
    actor_id TEXT PRIMARY KEY,
    case_id TEXT NOT NULL,
    name TEXT NOT NULL,
    role TEXT CHECK(role IN ('SUSPECT', 'VICTIM', 'WITNESS', 'OFFICER')) NOT NULL,
    height_cm REAL DEFAULT 175.0,
    color_hex TEXT DEFAULT '#3B82F6',
    FOREIGN KEY(case_id) REFERENCES CaseMetadata(case_id)
);

CREATE TABLE IF NOT EXISTS ActorKeyframes (
    keyframe_id TEXT PRIMARY KEY,
    actor_id TEXT NOT NULL,
    timestamp_sec REAL NOT NULL,
    pos_x REAL NOT NULL, pos_y REAL NOT NULL, pos_z REAL NOT NULL,
    yaw_deg REAL NOT NULL,
    action_state TEXT NOT NULL,
    ik_targets_json TEXT,
    notes TEXT,
    is_draft INTEGER DEFAULT 0,
    FOREIGN KEY(actor_id) REFERENCES SimulationActors(actor_id)
);

CREATE TABLE IF NOT EXISTS SceneAssets (
    asset_id TEXT PRIMARY KEY,
    case_id TEXT NOT NULL,
    visual_mesh_path TEXT NOT NULL,
    collision_mesh_path TEXT,
    polygon_count INTEGER,
    created_at TEXT NOT NULL,
    FOREIGN KEY(case_id) REFERENCES CaseMetadata(case_id)
);

CREATE TABLE IF NOT EXISTS AuditLog (
    log_id INTEGER PRIMARY KEY AUTOINCREMENT,
    case_id TEXT NOT NULL,
    timestamp TEXT NOT NULL,
    operator_name TEXT NOT NULL,
    action_type TEXT NOT NULL,
    details_json TEXT NOT NULL
);

CREATE TRIGGER IF NOT EXISTS audit_no_update BEFORE UPDATE ON AuditLog
BEGIN SELECT RAISE(ABORT, 'AuditLog is append-only'); END;
CREATE TRIGGER IF NOT EXISTS audit_no_delete BEFORE DELETE ON AuditLog
BEGIN SELECT RAISE(ABORT, 'AuditLog is append-only'); END;

CREATE TRIGGER IF NOT EXISTS evidence_identity_immutable
BEFORE UPDATE OF file_id, case_id, original_filename, vault_rel_path, media_type, sha256_hash,
                 ingested_by, ingested_at ON EvidenceFiles
BEGIN SELECT RAISE(ABORT, 'Evidence identity fields are immutable'); END;

CREATE TRIGGER IF NOT EXISTS evidence_no_delete_forensic BEFORE DELETE ON EvidenceFiles
WHEN (SELECT mode FROM CaseMetadata WHERE case_id = OLD.case_id) = 'FORENSIC'
BEGIN SELECT RAISE(ABORT, 'Evidence cannot be deleted in FORENSIC mode'); END;

CREATE TRIGGER IF NOT EXISTS case_mode_immutable BEFORE UPDATE OF mode ON CaseMetadata
WHEN OLD.mode = 'FORENSIC'
BEGIN SELECT RAISE(ABORT, 'A FORENSIC case cannot be switched to another mode'); END;

CREATE INDEX IF NOT EXISTS idx_kf_actor ON ActorKeyframes(actor_id, timestamp_sec);
CREATE INDEX IF NOT EXISTS idx_audit_case ON AuditLog(case_id, log_id);
)SQL";

// v1 -> v2: Educational Training Mode (hidden clues, student layers, hypotheses, rubrics).
const char* kMigrationV2 = R"SQL(
ALTER TABLE SpatialMarkers ADD COLUMN layer_id TEXT;
ALTER TABLE Measurements ADD COLUMN layer_id TEXT;
ALTER TABLE ActorKeyframes ADD COLUMN hypothesis_id TEXT;
CREATE TABLE IF NOT EXISTS AnnotationLayers (
    layer_id TEXT PRIMARY KEY,
    case_id TEXT NOT NULL,
    owner_name TEXT NOT NULL,
    role TEXT CHECK(role IN ('INSTRUCTOR','STUDENT')) NOT NULL,
    created_at TEXT NOT NULL
);
CREATE TABLE IF NOT EXISTS Hypotheses (
    hypothesis_id TEXT PRIMARY KEY,
    case_id TEXT NOT NULL,
    name TEXT NOT NULL,
    description TEXT,
    is_reference INTEGER DEFAULT 0,
    created_at TEXT NOT NULL
);
CREATE TABLE IF NOT EXISTS TrainingClues (
    clue_id TEXT PRIMARY KEY,
    case_id TEXT NOT NULL,
    marker_id TEXT NOT NULL UNIQUE,
    hint TEXT,
    points REAL DEFAULT 1.0
);
CREATE TABLE IF NOT EXISTS RubricItems (
    item_id TEXT PRIMARY KEY,
    case_id TEXT NOT NULL,
    kind TEXT CHECK(kind IN ('CLUE_FOUND','MEASUREMENT','MANUAL')) NOT NULL,
    target_id TEXT,
    tolerance REAL DEFAULT 0.3,
    points REAL NOT NULL DEFAULT 1.0,
    description TEXT NOT NULL
);
CREATE TABLE IF NOT EXISTS RubricScores (
    layer_id TEXT NOT NULL,
    item_id TEXT NOT NULL,
    awarded REAL NOT NULL,
    comment TEXT,
    PRIMARY KEY(layer_id, item_id)
);
CREATE TABLE IF NOT EXISTS TrainingMeta (key TEXT PRIMARY KEY, value TEXT);
)SQL";

std::optional<double> optDouble(const QVariant& v) {
    if (v.isNull() || !v.isValid()) return std::nullopt;
    return v.toDouble();
}
QVariant fromOpt(const std::optional<double>& d) { return d ? QVariant(*d) : QVariant(); }
QVariant nullIfEmpty(const QString& s) { return s.isEmpty() ? QVariant() : QVariant(s); }
} // namespace

DatabaseManager::~DatabaseManager() { close(); }

void DatabaseManager::setError(const QString& ctx) {
    m_lastError = ctx + (m_db ? QStringLiteral(": ") + QString::fromUtf8(sqlite3_errmsg(m_db)) : QString());
}

bool DatabaseManager::open(const QString& path, const QString& passphrase) {
    close();
    const QByteArray p = path.toUtf8();
    if (sqlite3_open_v2(p.constData(), &m_db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr) != SQLITE_OK) {
        setError("open");
        close();
        return false;
    }
#ifndef VERITAS_NO_SQLCIPHER
    if (!passphrase.isEmpty()) {
        const QByteArray k = passphrase.toUtf8();
        if (sqlite3_key(m_db, k.constData(), static_cast<int>(k.size())) != SQLITE_OK) {
            setError("key");
            close();
            return false;
        }
        m_encrypted = true;
    }
#else
    Q_UNUSED(passphrase);
#endif
    // Touch the schema: fails here if the key is wrong.
    if (sqlite3_exec(m_db, "SELECT count(*) FROM sqlite_master;", nullptr, nullptr, nullptr) != SQLITE_OK) {
        m_lastError = "Unable to read case database (wrong passphrase or corrupt file)";
        close();
        return false;
    }
    sqlite3_exec(m_db, "PRAGMA foreign_keys = ON; PRAGMA journal_mode = WAL;", nullptr, nullptr, nullptr);
    return true;
}

void DatabaseManager::close() {
    if (m_db) sqlite3_close_v2(m_db);
    m_db = nullptr;
    m_encrypted = false;
}

bool DatabaseManager::isEncrypted() const { return m_encrypted; }

bool DatabaseManager::initSchema() {
    char* err = nullptr;
    if (sqlite3_exec(m_db, kSchema, nullptr, nullptr, &err) != SQLITE_OK) {
        m_lastError = QString::fromUtf8(err ? err : "schema");
        sqlite3_free(err);
        return false;
    }
    if (schemaVersion() == 0) exec("INSERT INTO SchemaInfo(version) VALUES (1)");
    if (schemaVersion() < 2) {
        const bool ok = transaction([&] {
            if (sqlite3_exec(m_db, kMigrationV2, nullptr, nullptr, &err) != SQLITE_OK) {
                m_lastError = QString::fromUtf8(err ? err : "migration v2");
                sqlite3_free(err);
                return false;
            }
            return exec("UPDATE SchemaInfo SET version=2");
        });
        if (!ok) return false;
    }
    return schemaVersion() == kSchemaVersion;
}

int DatabaseManager::schemaVersion() const {
    auto* self = const_cast<DatabaseManager*>(this);
    auto rows = self->query("SELECT version FROM SchemaInfo LIMIT 1");
    return rows.empty() ? 0 : rows[0][0].toInt();
}

sqlite3_stmt* DatabaseManager::prepare(const QString& sql, const QVariantList& params) {
    if (!m_db) { m_lastError = "database not open"; return nullptr; }
    sqlite3_stmt* st = nullptr;
    const QByteArray s = sql.toUtf8();
    if (sqlite3_prepare_v2(m_db, s.constData(), -1, &st, nullptr) != SQLITE_OK) {
        setError("prepare");
        return nullptr;
    }
    for (int i = 0; i < params.size(); ++i) {
        const QVariant& v = params[i];
        const int idx = i + 1;
        if (v.isNull() || !v.isValid()) {
            sqlite3_bind_null(st, idx);
            continue;
        }
        switch (v.typeId()) {
        case QMetaType::Int:
        case QMetaType::LongLong:
        case QMetaType::Bool:
        case QMetaType::UInt:
            sqlite3_bind_int64(st, idx, v.toLongLong());
            break;
        case QMetaType::Double:
        case QMetaType::Float:
            sqlite3_bind_double(st, idx, v.toDouble());
            break;
        default: {
            const QByteArray b = v.toString().toUtf8();
            sqlite3_bind_text(st, idx, b.constData(), static_cast<int>(b.size()), SQLITE_TRANSIENT);
        }
        }
    }
    return st;
}

bool DatabaseManager::exec(const QString& sql, const QVariantList& params) {
    sqlite3_stmt* st = prepare(sql, params);
    if (!st) return false;
    const int rc = sqlite3_step(st);
    if (rc != SQLITE_DONE && rc != SQLITE_ROW) setError("exec");
    sqlite3_finalize(st);
    return rc == SQLITE_DONE || rc == SQLITE_ROW;
}

std::vector<QVariantList> DatabaseManager::query(const QString& sql, const QVariantList& params) {
    std::vector<QVariantList> rows;
    sqlite3_stmt* st = prepare(sql, params);
    if (!st) return rows;
    while (sqlite3_step(st) == SQLITE_ROW) {
        QVariantList row;
        const int n = sqlite3_column_count(st);
        for (int c = 0; c < n; ++c) {
            switch (sqlite3_column_type(st, c)) {
            case SQLITE_INTEGER: row << QVariant(static_cast<qlonglong>(sqlite3_column_int64(st, c))); break;
            case SQLITE_FLOAT: row << QVariant(sqlite3_column_double(st, c)); break;
            case SQLITE_NULL: row << QVariant(); break;
            default:
                row << QVariant(QString::fromUtf8(reinterpret_cast<const char*>(sqlite3_column_text(st, c)),
                                                  sqlite3_column_bytes(st, c)));
            }
        }
        rows.push_back(std::move(row));
    }
    sqlite3_finalize(st);
    return rows;
}

bool DatabaseManager::transaction(const std::function<bool()>& body) {
    if (!exec("BEGIN IMMEDIATE")) return false;
    if (body()) return exec("COMMIT");
    exec("ROLLBACK");
    return false;
}

// ---------------- Case ----------------
bool DatabaseManager::insertCase(const CaseRecord& c) {
    return exec("INSERT INTO CaseMetadata(case_id,title,description,mode,incident_datetime,gps_lat,gps_lon,"
                "world_scale_factor,created_at,lead_investigator) VALUES (?,?,?,?,?,?,?,?,?,?)",
                {c.caseId, c.title, c.description, toString(c.mode), nullIfEmpty(c.incidentDatetime),
                 fromOpt(c.gpsLat), fromOpt(c.gpsLon), c.worldScaleFactor, c.createdAt, c.leadInvestigator});
}

std::optional<CaseRecord> DatabaseManager::loadCase() {
    auto rows = query("SELECT case_id,title,description,mode,incident_datetime,gps_lat,gps_lon,world_scale_factor,"
                      "created_at,lead_investigator FROM CaseMetadata LIMIT 1");
    if (rows.empty()) return std::nullopt;
    const auto& r = rows[0];
    CaseRecord c;
    c.caseId = r[0].toString();
    c.title = r[1].toString();
    c.description = r[2].toString();
    c.mode = caseModeFromString(r[3].toString());
    c.incidentDatetime = r[4].toString();
    c.gpsLat = optDouble(r[5]);
    c.gpsLon = optDouble(r[6]);
    c.worldScaleFactor = r[7].isNull() ? 1.0 : r[7].toDouble();
    c.createdAt = r[8].toString();
    c.leadInvestigator = r[9].toString();
    return c;
}

bool DatabaseManager::updateCaseFields(const CaseRecord& c) {
    return exec("UPDATE CaseMetadata SET title=?,description=?,incident_datetime=?,gps_lat=?,gps_lon=?,"
                "lead_investigator=? WHERE case_id=?",
                {c.title, c.description, nullIfEmpty(c.incidentDatetime), fromOpt(c.gpsLat), fromOpt(c.gpsLon),
                 c.leadInvestigator, c.caseId});
}

bool DatabaseManager::setWorldScaleFactor(const QString& caseId, double factor) {
    return exec("UPDATE CaseMetadata SET world_scale_factor=? WHERE case_id=?", {factor, caseId});
}

// ---------------- Evidence ----------------
bool DatabaseManager::insertEvidence(const EvidenceRecord& e) {
    return exec("INSERT INTO EvidenceFiles(file_id,case_id,original_filename,vault_rel_path,media_type,sha256_hash,"
                "user_description,ingested_by,ingested_at,collected_at,collected_by,tags) "
                "VALUES (?,?,?,?,?,?,?,?,?,?,?,?)",
                {e.fileId, e.caseId, e.originalFilename, e.vaultRelPath, toString(e.mediaType), e.sha256Hash,
                 e.userDescription, e.ingestedBy, e.ingestedAt, nullIfEmpty(e.collectedAt),
                 nullIfEmpty(e.collectedBy), nullIfEmpty(e.tags)});
}

bool DatabaseManager::updateEvidenceAnnotations(const QString& fileId, const QString& description,
                                                const QString& collectedAt, const QString& collectedBy,
                                                const QString& tags) {
    return exec("UPDATE EvidenceFiles SET user_description=?,collected_at=?,collected_by=?,tags=? WHERE file_id=?",
                {description, nullIfEmpty(collectedAt), nullIfEmpty(collectedBy), nullIfEmpty(tags), fileId});
}

static EvidenceRecord evidenceFromRow(const QVariantList& r) {
    EvidenceRecord e;
    e.fileId = r[0].toString();
    e.caseId = r[1].toString();
    e.originalFilename = r[2].toString();
    e.vaultRelPath = r[3].toString();
    e.mediaType = mediaTypeFromString(r[4].toString());
    e.sha256Hash = r[5].toString();
    e.userDescription = r[6].toString();
    e.ingestedBy = r[7].toString();
    e.ingestedAt = r[8].toString();
    e.collectedAt = r[9].toString();
    e.collectedBy = r[10].toString();
    e.tags = r[11].toString();
    return e;
}

static const char* kEvidenceCols =
    "file_id,case_id,original_filename,vault_rel_path,media_type,sha256_hash,user_description,ingested_by,"
    "ingested_at,collected_at,collected_by,tags";

std::vector<EvidenceRecord> DatabaseManager::evidence(const QString& caseId) {
    std::vector<EvidenceRecord> out;
    for (auto& r : query(QString("SELECT %1 FROM EvidenceFiles WHERE case_id=? ORDER BY ingested_at").arg(kEvidenceCols),
                         {caseId}))
        out.push_back(evidenceFromRow(r));
    return out;
}

std::optional<EvidenceRecord> DatabaseManager::evidenceById(const QString& fileId) {
    auto rows = query(QString("SELECT %1 FROM EvidenceFiles WHERE file_id=?").arg(kEvidenceCols), {fileId});
    if (rows.empty()) return std::nullopt;
    return evidenceFromRow(rows[0]);
}

// ---------------- Markers ----------------
bool DatabaseManager::upsertMarker(const MarkerRecord& m) {
    return exec("INSERT INTO SpatialMarkers(marker_id,case_id,marker_number,label,notes,pos_x,pos_y,pos_z,"
                "normal_x,normal_y,normal_z,linked_file_id,layer_id) VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?) "
                "ON CONFLICT(marker_id) DO UPDATE SET label=excluded.label,notes=excluded.notes,"
                "pos_x=excluded.pos_x,pos_y=excluded.pos_y,pos_z=excluded.pos_z,normal_x=excluded.normal_x,"
                "normal_y=excluded.normal_y,normal_z=excluded.normal_z,linked_file_id=excluded.linked_file_id",
                {m.markerId, m.caseId, m.markerNumber, m.label, m.notes, m.pos.x, m.pos.y, m.pos.z,
                 m.normal ? QVariant(m.normal->x) : QVariant(), m.normal ? QVariant(m.normal->y) : QVariant(),
                 m.normal ? QVariant(m.normal->z) : QVariant(), nullIfEmpty(m.linkedFileId), nullIfEmpty(m.layerId)});
}

bool DatabaseManager::deleteMarker(const QString& markerId) {
    return exec("DELETE FROM SpatialMarkers WHERE marker_id=?", {markerId});
}

std::vector<MarkerRecord> DatabaseManager::markers(const QString& caseId) {
    std::vector<MarkerRecord> out;
    for (auto& r : query("SELECT marker_id,case_id,marker_number,label,notes,pos_x,pos_y,pos_z,normal_x,normal_y,"
                         "normal_z,linked_file_id,layer_id FROM SpatialMarkers WHERE case_id=? ORDER BY marker_number",
                         {caseId})) {
        MarkerRecord m;
        m.markerId = r[0].toString();
        m.caseId = r[1].toString();
        m.markerNumber = r[2].toInt();
        m.label = r[3].toString();
        m.notes = r[4].toString();
        m.pos = {r[5].toDouble(), r[6].toDouble(), r[7].toDouble()};
        if (!r[8].isNull()) m.normal = Vec3{r[8].toDouble(), r[9].toDouble(), r[10].toDouble()};
        m.linkedFileId = r[11].toString();
        m.layerId = r[12].toString();
        out.push_back(m);
    }
    return out;
}

int DatabaseManager::nextMarkerNumber(const QString& caseId) {
    auto rows = query("SELECT COALESCE(MAX(marker_number),0)+1 FROM SpatialMarkers WHERE case_id=?", {caseId});
    return rows.empty() ? 1 : rows[0][0].toInt();
}

// ---------------- Measurements ----------------
static QVariantList measurementParams(const MeasurementRecord& m) {
    return {m.measurementId, m.caseId, m.type == MeasurementType::Ruler ? "RULER" : "TRAJECTORY", m.label,
            m.start.x, m.start.y, m.start.z, m.end.x, m.end.y, m.end.z, m.coneAngleDeg, m.distanceCm,
            nullIfEmpty(m.layerId)};
}

bool DatabaseManager::insertMeasurement(const MeasurementRecord& m) {
    return exec("INSERT INTO Measurements(measurement_id,case_id,type,label,start_x,start_y,start_z,end_x,end_y,end_z,"
                "cone_angle_deg,distance_cm,layer_id) VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?)",
                measurementParams(m));
}

bool DatabaseManager::updateMeasurement(const MeasurementRecord& m) {
    return exec("UPDATE Measurements SET label=?,cone_angle_deg=? WHERE measurement_id=?",
                {m.label, m.coneAngleDeg, m.measurementId});
}

bool DatabaseManager::deleteMeasurement(const QString& id) {
    return exec("DELETE FROM Measurements WHERE measurement_id=?", {id});
}

std::vector<MeasurementRecord> DatabaseManager::measurements(const QString& caseId) {
    std::vector<MeasurementRecord> out;
    for (auto& r : query("SELECT measurement_id,case_id,type,label,start_x,start_y,start_z,end_x,end_y,end_z,"
                         "cone_angle_deg,distance_cm,layer_id FROM Measurements WHERE case_id=? ORDER BY rowid",
                         {caseId})) {
        MeasurementRecord m;
        m.measurementId = r[0].toString();
        m.caseId = r[1].toString();
        m.type = r[2].toString() == "RULER" ? MeasurementType::Ruler : MeasurementType::Trajectory;
        m.label = r[3].toString();
        m.start = {r[4].toDouble(), r[5].toDouble(), r[6].toDouble()};
        m.end = {r[7].toDouble(), r[8].toDouble(), r[9].toDouble()};
        m.coneAngleDeg = r[10].toDouble();
        m.distanceCm = r[11].toDouble();
        m.layerId = r[12].toString();
        out.push_back(m);
    }
    return out;
}

// ---------------- Actors ----------------
bool DatabaseManager::upsertActor(const ActorRecord& a) {
    return exec("INSERT INTO SimulationActors(actor_id,case_id,name,role,height_cm,color_hex) VALUES (?,?,?,?,?,?) "
                "ON CONFLICT(actor_id) DO UPDATE SET name=excluded.name,role=excluded.role,"
                "height_cm=excluded.height_cm,color_hex=excluded.color_hex",
                {a.actorId, a.caseId, a.name, toString(a.role), a.heightCm, a.colorHex});
}

bool DatabaseManager::deleteActor(const QString& actorId) {
    return transaction([&] {
        return exec("DELETE FROM ActorKeyframes WHERE actor_id=?", {actorId}) &&
               exec("DELETE FROM SimulationActors WHERE actor_id=?", {actorId});
    });
}

std::vector<ActorRecord> DatabaseManager::actors(const QString& caseId) {
    std::vector<ActorRecord> out;
    for (auto& r : query("SELECT actor_id,case_id,name,role,height_cm,color_hex FROM SimulationActors "
                         "WHERE case_id=? ORDER BY rowid",
                         {caseId})) {
        ActorRecord a;
        a.actorId = r[0].toString();
        a.caseId = r[1].toString();
        a.name = r[2].toString();
        a.role = actorRoleFromString(r[3].toString());
        a.heightCm = r[4].toDouble();
        a.colorHex = r[5].toString();
        out.push_back(a);
    }
    return out;
}

bool DatabaseManager::upsertKeyframe(const KeyframeRecord& k) {
    return exec("INSERT INTO ActorKeyframes(keyframe_id,actor_id,timestamp_sec,pos_x,pos_y,pos_z,yaw_deg,action_state,"
                "ik_targets_json,notes,is_draft,hypothesis_id) VALUES (?,?,?,?,?,?,?,?,?,?,?,?) "
                "ON CONFLICT(keyframe_id) DO UPDATE SET timestamp_sec=excluded.timestamp_sec,pos_x=excluded.pos_x,"
                "pos_y=excluded.pos_y,pos_z=excluded.pos_z,yaw_deg=excluded.yaw_deg,"
                "action_state=excluded.action_state,ik_targets_json=excluded.ik_targets_json,"
                "notes=excluded.notes,is_draft=excluded.is_draft,hypothesis_id=excluded.hypothesis_id",
                {k.keyframeId, k.actorId, k.timestampSec, k.pos.x, k.pos.y, k.pos.z, k.yawDeg, k.actionState,
                 nullIfEmpty(k.ikTargetsJson), k.notes, k.draft ? 1 : 0, nullIfEmpty(k.hypothesisId)});
}

bool DatabaseManager::deleteKeyframe(const QString& keyframeId) {
    return exec("DELETE FROM ActorKeyframes WHERE keyframe_id=?", {keyframeId});
}

std::vector<KeyframeRecord> DatabaseManager::keyframes(const QString& actorId) {
    std::vector<KeyframeRecord> out;
    for (auto& r : query("SELECT keyframe_id,actor_id,timestamp_sec,pos_x,pos_y,pos_z,yaw_deg,action_state,"
                         "ik_targets_json,notes,is_draft,hypothesis_id FROM ActorKeyframes WHERE actor_id=? ORDER BY timestamp_sec",
                         {actorId})) {
        KeyframeRecord k;
        k.keyframeId = r[0].toString();
        k.actorId = r[1].toString();
        k.timestampSec = r[2].toDouble();
        k.pos = {r[3].toDouble(), r[4].toDouble(), r[5].toDouble()};
        k.yawDeg = r[6].toDouble();
        k.actionState = r[7].toString();
        k.ikTargetsJson = r[8].toString();
        k.notes = r[9].toString();
        k.draft = r[10].toInt() != 0;
        k.hypothesisId = r[11].toString();
        out.push_back(k);
    }
    return out;
}

// ---------------- Scene assets ----------------
bool DatabaseManager::insertSceneAsset(const SceneAssetRecord& s) {
    return exec("INSERT INTO SceneAssets(asset_id,case_id,visual_mesh_path,collision_mesh_path,polygon_count,created_at)"
                " VALUES (?,?,?,?,?,?)",
                {s.assetId, s.caseId, s.visualMeshPath, nullIfEmpty(s.collisionMeshPath), s.polygonCount,
                 s.createdAt});
}

std::optional<SceneAssetRecord> DatabaseManager::latestSceneAsset(const QString& caseId) {
    auto rows = query("SELECT asset_id,case_id,visual_mesh_path,collision_mesh_path,polygon_count,created_at "
                      "FROM SceneAssets WHERE case_id=? ORDER BY rowid DESC LIMIT 1",
                      {caseId});
    if (rows.empty()) return std::nullopt;
    const auto& r = rows[0];
    return SceneAssetRecord{r[0].toString(), r[1].toString(), r[2].toString(), r[3].toString(),
                            r[4].toLongLong(), r[5].toString()};
}

// ---------------- Audit ----------------
QString DatabaseManager::auditEntryHash(const QString& prevHash, const QString& timestamp, const QString& op,
                                        const QString& action, const QJsonObject& details) {
    QCryptographicHash h(QCryptographicHash::Sha256);
    h.addData(prevHash.toUtf8());
    h.addData("|");
    h.addData(timestamp.toUtf8());
    h.addData("|");
    h.addData(op.toUtf8());
    h.addData("|");
    h.addData(action.toUtf8());
    h.addData("|");
    // QJsonDocument::Compact sorts keys, giving a canonical form.
    h.addData(QJsonDocument(details).toJson(QJsonDocument::Compact));
    return QString::fromLatin1(h.result().toHex());
}

bool DatabaseManager::appendAudit(const QString& caseId, const QString& operatorName, const QString& actionType,
                                  QJsonObject details) {
    auto last = query("SELECT details_json FROM AuditLog WHERE case_id=? ORDER BY log_id DESC LIMIT 1", {caseId});
    QString prev = "GENESIS";
    if (!last.empty())
        prev = QJsonDocument::fromJson(last[0][0].toString().toUtf8()).object().value("entry_hash").toString();
    const QString ts = nowIso();
    details.remove("entry_hash");
    details.insert("prev_hash", prev);
    const QString entryHash = auditEntryHash(prev, ts, operatorName, actionType, details);
    details.insert("entry_hash", entryHash);
    return exec("INSERT INTO AuditLog(case_id,timestamp,operator_name,action_type,details_json) VALUES (?,?,?,?,?)",
                {caseId, ts, operatorName, actionType,
                 QString::fromUtf8(QJsonDocument(details).toJson(QJsonDocument::Compact))});
}

std::vector<AuditEntry> DatabaseManager::auditLog(const QString& caseId) {
    std::vector<AuditEntry> out;
    for (auto& r : query("SELECT log_id,case_id,timestamp,operator_name,action_type,details_json FROM AuditLog "
                         "WHERE case_id=? ORDER BY log_id",
                         {caseId}))
        out.push_back({r[0].toLongLong(), r[1].toString(), r[2].toString(), r[3].toString(), r[4].toString(),
                       r[5].toString()});
    return out;
}

qint64 DatabaseManager::verifyAuditChain(const QString& caseId) {
    QString prev = "GENESIS";
    for (const auto& e : auditLog(caseId)) {
        QJsonObject d = QJsonDocument::fromJson(e.detailsJson.toUtf8()).object();
        const QString stored = d.value("entry_hash").toString();
        d.remove("entry_hash");
        if (d.value("prev_hash").toString() != prev) return e.logId;
        if (auditEntryHash(prev, e.timestamp, e.operatorName, e.actionType, d) != stored) return e.logId;
        prev = stored;
    }
    return -1;
}

} // namespace veritas
