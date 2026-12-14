#pragma once
#include "core/Math.h"
#include <QString>
#include <optional>

namespace veritas {

enum class CaseMode { Forensic, Training };
inline QString toString(CaseMode m) { return m == CaseMode::Forensic ? "FORENSIC" : "TRAINING"; }
inline CaseMode caseModeFromString(const QString& s) {
    return s == "TRAINING" ? CaseMode::Training : CaseMode::Forensic;
}

struct CaseRecord {
    QString caseId;
    QString title;
    QString description;     // case narrative
    CaseMode mode = CaseMode::Forensic;
    QString incidentDatetime; // ISO-8601, local time with offset preferred
    std::optional<double> gpsLat;
    std::optional<double> gpsLon;
    double worldScaleFactor = 1.0;
    QString leadInvestigator;
    QString createdAt;
};

enum class MediaType { Photo, Video, Document };
inline QString toString(MediaType m) {
    switch (m) {
    case MediaType::Photo: return "PHOTO";
    case MediaType::Video: return "VIDEO";
    default: return "DOCUMENT";
    }
}
inline MediaType mediaTypeFromString(const QString& s) {
    if (s == "PHOTO") return MediaType::Photo;
    if (s == "VIDEO") return MediaType::Video;
    return MediaType::Document;
}

struct EvidenceRecord {
    QString fileId;
    QString caseId;
    QString originalFilename;
    QString vaultRelPath;
    MediaType mediaType = MediaType::Document;
    QString sha256Hash;
    QString userDescription;
    QString ingestedBy;
    QString ingestedAt;
    QString collectedAt;
    QString collectedBy;
    QString tags; // comma separated
};

struct MarkerRecord {
    QString markerId;
    QString caseId;
    int markerNumber = 0;
    QString label;
    QString notes;
    Vec3 pos;
    std::optional<Vec3> normal;
    QString linkedFileId; // empty = none
    QString layerId;      // empty = base (instructor/investigator) layer; else a student annotation layer
};

enum class MeasurementType { Ruler, Trajectory };
struct MeasurementRecord {
    QString measurementId;
    QString caseId;
    MeasurementType type = MeasurementType::Ruler;
    QString label;
    Vec3 start;
    Vec3 end;
    double coneAngleDeg = 0.0;
    double distanceCm = 0.0;
    QString layerId; // empty = base layer
};

enum class ActorRole { Suspect, Victim, Witness, Officer };
inline QString toString(ActorRole r) {
    switch (r) {
    case ActorRole::Suspect: return "SUSPECT";
    case ActorRole::Victim: return "VICTIM";
    case ActorRole::Witness: return "WITNESS";
    default: return "OFFICER";
    }
}
inline ActorRole actorRoleFromString(const QString& s) {
    if (s == "SUSPECT") return ActorRole::Suspect;
    if (s == "VICTIM") return ActorRole::Victim;
    if (s == "WITNESS") return ActorRole::Witness;
    return ActorRole::Officer;
}

struct ActorRecord {
    QString actorId;
    QString caseId;
    QString name;
    ActorRole role = ActorRole::Suspect;
    double heightCm = 175.0;
    QString colorHex = "#3B82F6";
};

struct KeyframeRecord {
    QString keyframeId;
    QString actorId;
    double timestampSec = 0.0;
    Vec3 pos;
    double yawDeg = 0.0;
    QString actionState = "IDLE";
    QString ikTargetsJson;
    QString notes;
    bool draft = false; // inserted by narrative parser, awaiting investigator review
    QString hypothesisId; // empty = shared base timeline; else belongs to one hypothesis branch
};

struct SceneAssetRecord {
    QString assetId;
    QString caseId;
    QString visualMeshPath;    // relative to case folder
    QString collisionMeshPath; // relative to case folder
    qint64 polygonCount = 0;
    QString createdAt;
};

struct AuditEntry {
    qint64 logId = 0;
    QString caseId;
    QString timestamp;
    QString operatorName;
    QString actionType;
    QString detailsJson;
};

} // namespace veritas
