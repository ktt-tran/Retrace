#include "core/CaseManager.h"
#include "core/Uuid.h"

#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>

namespace veritas {

CaseManager::CaseManager(QObject* parent) : QObject(parent) {}
CaseManager::~CaseManager() { closeCase(); }

QString CaseManager::sanitizeFolderName(const QString& title) {
    QString s = title.trimmed();
    s.replace(QRegularExpression(R"([\\/:*?"<>|\x00-\x1F])"), "_");
    if (s.isEmpty()) s = "Case";
    return s;
}

QString CaseManager::modelsDir() const { return QDir(m_root).absoluteFilePath("models"); }

bool CaseManager::openInternal(const QString& folder, const QString& passphrase, QString* error) {
    m_db = std::make_unique<DatabaseManager>();
    if (!m_db->open(QDir(folder).absoluteFilePath("case.vdb"), passphrase) || !m_db->initSchema()) {
        if (error) *error = m_db->lastError();
        m_db.reset();
        return false;
    }
    m_root = QDir(folder).absolutePath();
    m_vault = std::make_unique<CryptoVault>(m_root);
    return true;
}

bool CaseManager::createCase(const QString& parentDir, const QString& title, CaseMode mode,
                             const QString& passphrase, const QString& operatorName, QString* error) {
    closeCase();
    const QString folder = QDir(parentDir).absoluteFilePath(sanitizeFolderName(title) + ".vcase");
    if (QFileInfo::exists(folder)) {
        if (error) *error = "A case folder already exists at " + folder;
        return false;
    }
    QDir d;
    if (!d.mkpath(folder + "/vault") || !d.mkpath(folder + "/models")) {
        if (error) *error = "Cannot create case folder " + folder;
        return false;
    }
    if (!openInternal(folder, passphrase, error)) return false;

    m_operator = operatorName;
    m_case = {};
    m_case.caseId = newId();
    m_case.title = title;
    m_case.mode = mode;
    m_case.leadInvestigator = operatorName;
    m_case.createdAt = nowIso();
    if (!m_db->insertCase(m_case)) {
        if (error) *error = m_db->lastError();
        closeCase();
        return false;
    }
    audit("CASE_CREATED", {{"title", title}, {"mode", toString(mode)}, {"encrypted", m_db->isEncrypted()}});
    emit caseOpened();
    return true;
}

bool CaseManager::openCase(const QString& caseFolder, const QString& passphrase, const QString& operatorName,
                           QString* error) {
    closeCase();
    if (!QFileInfo::exists(QDir(caseFolder).absoluteFilePath("case.vdb"))) {
        if (error) *error = "No case.vdb in " + caseFolder;
        return false;
    }
    if (!openInternal(caseFolder, passphrase, error)) return false;
    auto c = m_db->loadCase();
    if (!c) {
        if (error) *error = "Case metadata missing";
        closeCase();
        return false;
    }
    m_case = *c;
    m_operator = operatorName;
    m_scaleCalibrated = !m_db->query("SELECT 1 FROM AuditLog WHERE case_id=? AND action_type='SCALE_CALIBRATED' LIMIT 1",
                                     {m_case.caseId}).empty();
    const qint64 broken = m_db->verifyAuditChain(m_case.caseId);
    audit("CASE_OPENED", {{"audit_chain_intact", broken < 0}});
    emit caseOpened();
    return true;
}

void CaseManager::closeCase() {
    const bool wasOpen = isOpen();
    if (wasOpen) audit("CASE_CLOSED", {});
    m_vault.reset();
    m_db.reset();
    m_root.clear();
    m_case = {};
    m_scaleCalibrated = false;
    if (wasOpen) emit caseClosed();
}

bool CaseManager::audit(const QString& action, const QJsonObject& details) {
    if (!isOpen()) return false;
    return m_db->appendAudit(m_case.caseId, m_operator.isEmpty() ? "unknown" : m_operator, action, details);
}

bool CaseManager::updateCaseInfo(const CaseRecord& updated) {
    CaseRecord c = updated;
    c.caseId = m_case.caseId;
    if (!m_db->updateCaseFields(c)) return false;
    m_case.title = c.title;
    m_case.description = c.description;
    m_case.incidentDatetime = c.incidentDatetime;
    m_case.gpsLat = c.gpsLat;
    m_case.gpsLon = c.gpsLon;
    m_case.leadInvestigator = c.leadInvestigator;
    QJsonObject d{{"title", c.title}, {"incident_datetime", c.incidentDatetime}};
    if (c.gpsLat) d["gps_lat"] = *c.gpsLat;
    if (c.gpsLon) d["gps_lon"] = *c.gpsLon;
    audit("CASE_INFO_UPDATED", d);
    emit caseInfoChanged();
    return true;
}

bool CaseManager::setWorldScale(double factor, const QJsonObject& calibrationDetails) {
    if (!(factor > 0)) return false;
    // Entity positions are stored in world (scaled) units, so move them with the scene.
    const double ratio = factor / m_case.worldScaleFactor;
    const QString cid = m_case.caseId;
    const bool ok = m_db->transaction([&] {
        return m_db->setWorldScaleFactor(cid, factor) &&
               m_db->exec("UPDATE SpatialMarkers SET pos_x=pos_x*?1,pos_y=pos_y*?1,pos_z=pos_z*?1 WHERE case_id=?2",
                          {ratio, cid}) &&
               m_db->exec("UPDATE Measurements SET start_x=start_x*?1,start_y=start_y*?1,start_z=start_z*?1,"
                          "end_x=end_x*?1,end_y=end_y*?1,end_z=end_z*?1,distance_cm=distance_cm*?1 WHERE case_id=?2",
                          {ratio, cid}) &&
               m_db->exec("UPDATE ActorKeyframes SET pos_x=pos_x*?1,pos_y=pos_y*?1,pos_z=pos_z*?1 WHERE actor_id IN "
                          "(SELECT actor_id FROM SimulationActors WHERE case_id=?2)",
                          {ratio, cid});
    });
    if (!ok) return false;
    QJsonObject d = calibrationDetails;
    d["previous_scale_factor"] = m_case.worldScaleFactor;
    d["world_scale_factor"] = factor;
    d["entity_rescale_ratio"] = ratio;
    m_case.worldScaleFactor = factor;
    m_scaleCalibrated = true;
    audit("SCALE_CALIBRATED", d);
    emit sceneChanged();
    emit markersChanged();
    emit measurementsChanged();
    emit actorsChanged();
    return true;
}

std::optional<EvidenceRecord> CaseManager::importEvidence(const QString& path, QString* error) {
    auto res = m_vault->importFile(path, error);
    if (!res) {
        audit("EVIDENCE_IMPORT_FAILED", {{"source", QFileInfo(path).fileName()}, {"error", error ? *error : ""}});
        return std::nullopt;
    }
    EvidenceRecord e;
    e.fileId = res->fileId;
    e.caseId = m_case.caseId;
    e.originalFilename = QFileInfo(path).fileName();
    e.vaultRelPath = res->vaultRelPath;
    e.mediaType = res->mediaType;
    e.sha256Hash = res->sha256;
    e.ingestedBy = m_operator;
    e.ingestedAt = nowIso();
    if (!m_db->insertEvidence(e)) {
        if (error) *error = m_db->lastError();
        return std::nullopt;
    }
    audit("EVIDENCE_IMPORTED", {{"file_id", e.fileId},
                                {"original_filename", e.originalFilename},
                                {"sha256", e.sha256Hash},
                                {"size_bytes", res->sizeBytes},
                                {"source_path", QFileInfo(path).absoluteFilePath()}});
    emit evidenceChanged();
    return e;
}

bool CaseManager::annotateEvidence(const QString& fileId, const QString& description, const QString& collectedAt,
                                   const QString& collectedBy, const QString& tags) {
    if (!m_db->updateEvidenceAnnotations(fileId, description, collectedAt, collectedBy, tags)) return false;
    audit("EVIDENCE_ANNOTATED", {{"file_id", fileId},
                                 {"description", description},
                                 {"collected_at", collectedAt},
                                 {"collected_by", collectedBy},
                                 {"tags", tags}});
    emit evidenceChanged();
    return true;
}

std::vector<EvidenceVerification> CaseManager::verifyAllEvidence() {
    std::vector<EvidenceVerification> out;
    int bad = 0;
    for (const auto& e : m_db->evidence(m_case.caseId)) {
        const auto st = m_vault->verify(e.vaultRelPath, e.sha256Hash);
        if (st != VerifyStatus::Ok) ++bad;
        out.push_back({e.fileId, e.originalFilename, e.sha256Hash, st});
    }
    audit("EVIDENCE_VERIFIED", {{"files", static_cast<int>(out.size())}, {"failures", bad}});
    return out;
}

static QJsonObject vecJson(const Vec3& v) { return {{"x", v.x}, {"y", v.y}, {"z", v.z}}; }

bool CaseManager::saveMarker(const MarkerRecord& m, bool created) {
    if (!m_db->upsertMarker(m)) return false;
    audit(created ? "MARKER_PLACED" : "MARKER_UPDATED",
          {{"marker_id", m.markerId}, {"number", m.markerNumber}, {"label", m.label}, {"pos", vecJson(m.pos)},
           {"linked_file_id", m.linkedFileId}});
    emit markersChanged();
    return true;
}

bool CaseManager::removeMarker(const QString& markerId) {
    if (!m_db->deleteMarker(markerId)) return false;
    audit("MARKER_REMOVED", {{"marker_id", markerId}});
    emit markersChanged();
    return true;
}

bool CaseManager::saveMeasurement(const MeasurementRecord& m, bool created) {
    if (!(created ? m_db->insertMeasurement(m) : m_db->updateMeasurement(m))) return false;
    audit(created ? "MEASUREMENT_CREATED" : "MEASUREMENT_UPDATED",
          {{"measurement_id", m.measurementId},
           {"type", m.type == MeasurementType::Ruler ? "RULER" : "TRAJECTORY"},
           {"start", vecJson(m.start)},
           {"end", vecJson(m.end)},
           {"distance_cm", m.distanceCm},
           {"cone_angle_deg", m.coneAngleDeg}});
    emit measurementsChanged();
    return true;
}

bool CaseManager::removeMeasurement(const QString& id) {
    if (!m_db->deleteMeasurement(id)) return false;
    audit("MEASUREMENT_REMOVED", {{"measurement_id", id}});
    emit measurementsChanged();
    return true;
}

bool CaseManager::saveActor(const ActorRecord& a, bool created) {
    if (!m_db->upsertActor(a)) return false;
    audit(created ? "ACTOR_CREATED" : "ACTOR_UPDATED",
          {{"actor_id", a.actorId}, {"name", a.name}, {"role", toString(a.role)}, {"height_cm", a.heightCm}});
    emit actorsChanged();
    return true;
}

bool CaseManager::removeActor(const QString& actorId) {
    if (!m_db->deleteActor(actorId)) return false;
    audit("ACTOR_REMOVED", {{"actor_id", actorId}});
    emit actorsChanged();
    return true;
}

bool CaseManager::saveKeyframe(const KeyframeRecord& k, bool created) {
    if (!m_db->upsertKeyframe(k)) return false;
    audit(created ? "KEYFRAME_CREATED" : "KEYFRAME_UPDATED",
          {{"keyframe_id", k.keyframeId}, {"actor_id", k.actorId}, {"t", k.timestampSec}, {"pos", vecJson(k.pos)},
           {"action", k.actionState}, {"draft", k.draft}});
    emit actorsChanged();
    return true;
}

bool CaseManager::removeKeyframe(const QString& keyframeId) {
    if (!m_db->deleteKeyframe(keyframeId)) return false;
    audit("KEYFRAME_REMOVED", {{"keyframe_id", keyframeId}});
    emit actorsChanged();
    return true;
}

bool CaseManager::registerSceneAsset(const SceneAssetRecord& s) {
    if (!m_db->insertSceneAsset(s)) return false;
    const auto visHash = CryptoVault::sha256File(QDir(m_root).absoluteFilePath(s.visualMeshPath));
    audit("SCENE_MODEL_REGISTERED", {{"asset_id", s.assetId},
                                     {"visual_mesh", s.visualMeshPath},
                                     {"collision_mesh", s.collisionMeshPath},
                                     {"polygon_count", s.polygonCount},
                                     {"visual_mesh_sha256", visHash.value_or("")}});
    emit sceneChanged();
    return true;
}

} // namespace veritas
