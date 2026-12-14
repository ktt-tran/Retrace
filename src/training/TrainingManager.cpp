#include "training/TrainingManager.h"
#include "core/Uuid.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <set>

namespace veritas {

namespace {
QVariant nullIfEmpty(const QString& s) { return s.isEmpty() ? QVariant() : QVariant(s); }

bool copyTree(const QString& from, const QString& to) {
    QDir().mkpath(to);
    QDirIterator it(from, QDir::Files | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString src = it.next();
        const QString dst = to + "/" + QDir(from).relativeFilePath(src);
        QDir().mkpath(QFileInfo(dst).absolutePath());
        if (!QFile::copy(src, dst)) return false;
    }
    return true;
}
} // namespace

TrainingManager::TrainingManager(CaseManager& cm, QObject* parent) : QObject(parent), m_cm(cm) {
    connect(&cm, &CaseManager::caseOpened, this, [this] {
        m_inspectLayer.clear();
        m_layerId.clear();
        m_hypothesisId.clear();
        m_role = isStudentPackage() ? TrainingRole::Student : TrainingRole::Instructor;
        if (m_role == TrainingRole::Student) startSession(TrainingRole::Student, m_cm.operatorName());
        emit changed();
    });
    connect(&cm, &CaseManager::caseClosed, this, [this] {
        m_inspectLayer.clear();
        m_layerId.clear();
        m_hypothesisId.clear();
        m_role = TrainingRole::Instructor;
    });
}

QString TrainingManager::toString(RubricKind k) {
    switch (k) {
    case RubricKind::ClueFound: return "CLUE_FOUND";
    case RubricKind::Measurement: return "MEASUREMENT";
    default: return "MANUAL";
    }
}
RubricKind TrainingManager::rubricKindFromString(const QString& s) {
    if (s == "CLUE_FOUND") return RubricKind::ClueFound;
    if (s == "MEASUREMENT") return RubricKind::Measurement;
    return RubricKind::Manual;
}

bool TrainingManager::isStudentPackage() const {
    if (!m_cm.isOpen()) return false;
    auto r = db().query("SELECT value FROM TrainingMeta WHERE key='package_role'");
    return !r.empty() && r[0][0].toString() == "STUDENT";
}

// ---------------------------------------------------------------- session & layers

bool TrainingManager::startSession(TrainingRole role, const QString& name) {
    if (!m_cm.isOpen()) return false;
    if (isStudentPackage() && role == TrainingRole::Instructor) return false; // answers are not in the package
    m_role = role;
    m_layerId.clear();
    if (role == TrainingRole::Student) {
        auto r = db().query("SELECT layer_id FROM AnnotationLayers WHERE case_id=? AND owner_name=? AND role='STUDENT'",
                            {caseId(), name});
        if (!r.empty()) {
            m_layerId = r[0][0].toString();
        } else {
            m_layerId = newId();
            db().exec("INSERT INTO AnnotationLayers(layer_id,case_id,owner_name,role,created_at) VALUES (?,?,?,?,?)",
                      {m_layerId, caseId(), name, "STUDENT", nowIso()});
            m_cm.audit("STUDENT_LAYER_CREATED", {{"layer_id", m_layerId}, {"owner", name}});
        }
    }
    m_cm.audit("TRAINING_SESSION", {{"role", role == TrainingRole::Student ? "STUDENT" : "INSTRUCTOR"},
                                    {"name", name}, {"layer_id", m_layerId}});
    emit changed();
    return true;
}

void TrainingManager::setInspectedLayer(const QString& id) {
    if (m_inspectLayer == id) return;
    m_inspectLayer = id;
    emit changed();
}

bool TrainingManager::layerVisible(const QString& layerId) const {
    if (layerId.isEmpty() || layerId == m_layerId) return true;
    return m_role == TrainingRole::Instructor && layerId == m_inspectLayer;
}

void TrainingManager::setActiveHypothesis(const QString& id) {
    m_hypothesisId = id;
    emit changed();
}

static AnnotationLayer layerFromRow(const QVariantList& r) {
    return {r[0].toString(), r[1].toString(), r[2].toString(),
            r[3].toString() == "INSTRUCTOR" ? TrainingRole::Instructor : TrainingRole::Student, r[4].toString()};
}

std::vector<AnnotationLayer> TrainingManager::layers() const {
    std::vector<AnnotationLayer> out;
    for (auto& r : db().query("SELECT layer_id,case_id,owner_name,role,created_at FROM AnnotationLayers WHERE case_id=? "
                              "ORDER BY created_at",
                              {caseId()}))
        out.push_back(layerFromRow(r));
    return out;
}

std::optional<AnnotationLayer> TrainingManager::layer(const QString& id) const {
    auto r = db().query("SELECT layer_id,case_id,owner_name,role,created_at FROM AnnotationLayers WHERE layer_id=?", {id});
    if (r.empty()) return std::nullopt;
    return layerFromRow(r[0]);
}

// ---------------------------------------------------------------- hypotheses

std::vector<Hypothesis> TrainingManager::hypotheses() const {
    std::vector<Hypothesis> out;
    for (auto& r : db().query("SELECT hypothesis_id,case_id,name,description,is_reference,created_at FROM Hypotheses "
                              "WHERE case_id=? ORDER BY created_at",
                              {caseId()}))
        out.push_back({r[0].toString(), r[1].toString(), r[2].toString(), r[3].toString(), r[4].toInt() != 0,
                       r[5].toString()});
    return out;
}

QString TrainingManager::createHypothesis(const QString& name, const QString& description, bool isReference,
                                          const QString& copyFrom, bool copyFromBase) {
    const QString id = newId();
    if (!db().exec("INSERT INTO Hypotheses(hypothesis_id,case_id,name,description,is_reference,created_at) "
                   "VALUES (?,?,?,?,?,?)",
                   {id, caseId(), name, description, isReference ? 1 : 0, nowIso()}))
        return {};
    int copied = 0;
    if (!copyFrom.isEmpty() || copyFromBase) {
        for (const auto& a : db().actors(caseId()))
            for (auto k : db().keyframes(a.actorId)) {
                const bool match = copyFromBase ? k.hypothesisId.isEmpty() : k.hypothesisId == copyFrom;
                if (!match) continue;
                k.keyframeId = newId();
                k.hypothesisId = id;
                db().upsertKeyframe(k);
                ++copied;
            }
    }
    m_cm.audit("HYPOTHESIS_CREATED", {{"hypothesis_id", id}, {"name", name}, {"reference", isReference},
                                      {"copied_keyframes", copied}});
    emit changed();
    return id;
}

bool TrainingManager::deleteHypothesis(const QString& id) {
    const bool ok = db().transaction([&] {
        return db().exec("DELETE FROM ActorKeyframes WHERE hypothesis_id=?", {id}) &&
               db().exec("DELETE FROM Hypotheses WHERE hypothesis_id=?", {id});
    });
    if (ok) {
        if (m_hypothesisId == id) m_hypothesisId.clear();
        m_cm.audit("HYPOTHESIS_DELETED", {{"hypothesis_id", id}});
        emit changed();
    }
    return ok;
}

std::vector<KeyframeRecord> TrainingManager::visibleKeyframes(const QString& actorId) const {
    std::vector<KeyframeRecord> out;
    for (auto& k : db().keyframes(actorId))
        if (k.hypothesisId.isEmpty() || k.hypothesisId == m_hypothesisId) out.push_back(std::move(k));
    return out;
}

// ---------------------------------------------------------------- clues

std::vector<TrainingClue> TrainingManager::clues() const {
    std::vector<TrainingClue> out;
    for (auto& r : db().query("SELECT clue_id,case_id,marker_id,hint,points FROM TrainingClues WHERE case_id=?", {caseId()}))
        out.push_back({r[0].toString(), r[1].toString(), r[2].toString(), r[3].toString(), r[4].toDouble()});
    return out;
}

bool TrainingManager::isClue(const QString& markerId) const {
    return !db().query("SELECT 1 FROM TrainingClues WHERE marker_id=?", {markerId}).empty();
}

bool TrainingManager::setClue(const QString& markerId, bool hidden, const QString& hint, double points) {
    bool ok;
    if (hidden)
        ok = db().exec("INSERT INTO TrainingClues(clue_id,case_id,marker_id,hint,points) VALUES (?,?,?,?,?) "
                       "ON CONFLICT(marker_id) DO UPDATE SET hint=excluded.hint, points=excluded.points",
                       {newId(), caseId(), markerId, hint, points});
    else
        ok = db().exec("DELETE FROM TrainingClues WHERE marker_id=?", {markerId});
    if (ok) {
        m_cm.audit(hidden ? "CLUE_HIDDEN" : "CLUE_REVEALED", {{"marker_id", markerId}, {"points", points}});
        syncClueRubric();
        emit changed();
    }
    return ok;
}

std::vector<MarkerRecord> TrainingManager::visibleMarkers() const {
    std::set<QString> clueIds;
    for (const auto& c : clues()) clueIds.insert(c.markerId);
    std::vector<MarkerRecord> out;
    for (auto& m : db().markers(caseId())) {
        const bool base = m.layerId.isEmpty();
        if (base && m_role == TrainingRole::Student && clueIds.count(m.markerId)) continue;
        if (!base && !layerVisible(m.layerId)) continue;
        out.push_back(std::move(m));
    }
    return out;
}

std::vector<MeasurementRecord> TrainingManager::visibleMeasurements() const {
    std::vector<MeasurementRecord> out;
    for (auto& m : db().measurements(caseId()))
        if (layerVisible(m.layerId)) out.push_back(std::move(m));
    return out;
}

// ---------------------------------------------------------------- rubric

std::vector<RubricItem> TrainingManager::rubric() const {
    std::vector<RubricItem> out;
    for (auto& r : db().query("SELECT item_id,case_id,kind,target_id,tolerance,points,description FROM RubricItems "
                              "WHERE case_id=? ORDER BY rowid",
                              {caseId()}))
        out.push_back({r[0].toString(), r[1].toString(), rubricKindFromString(r[2].toString()), r[3].toString(),
                       r[4].toDouble(), r[5].toDouble(), r[6].toString()});
    return out;
}

QString TrainingManager::addRubricItem(const RubricItem& in) {
    RubricItem it = in;
    if (it.itemId.isEmpty()) it.itemId = newId();
    if (!db().exec("INSERT INTO RubricItems(item_id,case_id,kind,target_id,tolerance,points,description) "
                   "VALUES (?,?,?,?,?,?,?)",
                   {it.itemId, caseId(), toString(it.kind), nullIfEmpty(it.targetId), it.tolerance, it.points,
                    it.description}))
        return {};
    m_cm.audit("RUBRIC_ITEM_ADDED", {{"item_id", it.itemId}, {"kind", toString(it.kind)}, {"points", it.points}});
    emit changed();
    return it.itemId;
}

bool TrainingManager::removeRubricItem(const QString& itemId) {
    const bool ok = db().exec("DELETE FROM RubricItems WHERE item_id=?", {itemId}) &&
                    db().exec("DELETE FROM RubricScores WHERE item_id=?", {itemId});
    if (ok) {
        m_cm.audit("RUBRIC_ITEM_REMOVED", {{"item_id", itemId}});
        emit changed();
    }
    return ok;
}

bool TrainingManager::setManualScore(const QString& layerId, const QString& itemId, double awarded,
                                     const QString& comment) {
    const bool ok = db().exec("INSERT INTO RubricScores(layer_id,item_id,awarded,comment) VALUES (?,?,?,?) "
                              "ON CONFLICT(layer_id,item_id) DO UPDATE SET awarded=excluded.awarded,comment=excluded.comment",
                              {layerId, itemId, awarded, comment});
    if (ok) m_cm.audit("RUBRIC_SCORED", {{"layer_id", layerId}, {"item_id", itemId}, {"awarded", awarded}});
    return ok;
}

void TrainingManager::syncClueRubric() {
    const auto cs = clues();
    std::set<QString> clueMarkers;
    for (const auto& c : cs) clueMarkers.insert(c.markerId);
    std::set<QString> covered;
    for (const auto& it : rubric()) {
        if (it.kind != RubricKind::ClueFound) continue;
        if (!clueMarkers.count(it.targetId)) db().exec("DELETE FROM RubricItems WHERE item_id=?", {it.itemId});
        else covered.insert(it.targetId);
    }
    std::map<QString, QString> labels;
    for (const auto& m : db().markers(caseId())) labels[m.markerId] = m.notes.isEmpty() ? m.label : m.notes.section('\n', 0, 0);
    for (const auto& c : cs) {
        if (covered.count(c.markerId)) {
            db().exec("UPDATE RubricItems SET points=? WHERE kind='CLUE_FOUND' AND target_id=?", {c.points, c.markerId});
            continue;
        }
        db().exec("INSERT INTO RubricItems(item_id,case_id,kind,target_id,tolerance,points,description) VALUES (?,?,?,?,?,?,?)",
                  {newId(), caseId(), "CLUE_FOUND", c.markerId, 0.3, c.points, "Find: " + labels[c.markerId]});
    }
}

GradeResult TrainingManager::grade(const QString& layerId) const {
    GradeResult g;
    if (auto l = layer(layerId)) g.layer = *l;
    std::vector<MarkerRecord> base, mine;
    for (auto& m : db().markers(caseId())) (m.layerId.isEmpty() ? base : m.layerId == layerId ? mine : base).push_back(m);
    std::vector<MeasurementRecord> refMeas, myMeas;
    for (auto& m : db().measurements(caseId())) {
        if (m.layerId.isEmpty()) refMeas.push_back(m);
        else if (m.layerId == layerId) myMeas.push_back(m);
    }
    std::map<QString, std::pair<double, QString>> manual;
    for (auto& r : db().query("SELECT item_id,awarded,comment FROM RubricScores WHERE layer_id=?", {layerId}))
        manual[r[0].toString()] = {r[1].toDouble(), r[2].toString()};

    for (const auto& item : rubric()) {
        GradeLine line{item, 0, {}};
        g.maximum += item.points;
        if (item.kind == RubricKind::ClueFound) {
            const MarkerRecord* clue = nullptr;
            for (const auto& m : base)
                if (m.markerId == item.targetId) clue = &m;
            if (!clue) {
                line.detail = "Clue marker missing from case";
            } else {
                double best = 1e9;
                QString bestLabel;
                for (const auto& m : mine) {
                    const double d = length(m.pos - clue->pos);
                    if (d < best) {
                        best = d;
                        bestLabel = m.label;
                    }
                }
                if (best <= item.tolerance) {
                    line.awarded = item.points;
                    line.detail = QString("Found by %1 (%2 cm from clue)").arg(bestLabel).arg(best * 100, 0, 'f', 1);
                } else {
                    line.detail = mine.empty() ? "No student markers"
                                               : QString("Not found (closest marker %1 cm away)").arg(best * 100, 0, 'f', 0);
                }
            }
        } else if (item.kind == RubricKind::Measurement) {
            const MeasurementRecord* ref = nullptr;
            for (const auto& m : refMeas)
                if (m.measurementId == item.targetId) ref = &m;
            if (!ref) {
                line.detail = "Reference measurement missing";
            } else {
                double bestErr = 1e9;
                const MeasurementRecord* bestM = nullptr;
                for (const auto& m : myMeas) {
                    if (m.type != ref->type) continue;
                    const double e1 = std::max(length(m.start - ref->start), length(m.end - ref->end));
                    const double e2 = std::max(length(m.start - ref->end), length(m.end - ref->start));
                    const double e = std::min(e1, e2);
                    if (e < bestErr) {
                        bestErr = e;
                        bestM = &m;
                    }
                }
                if (bestM && bestErr <= item.tolerance) {
                    line.awarded = item.points;
                    line.detail = QString("%1: %2 cm vs reference %3 cm (endpoints within %4 cm)")
                                      .arg(bestM->label)
                                      .arg(bestM->distanceCm, 0, 'f', 1)
                                      .arg(ref->distanceCm, 0, 'f', 1)
                                      .arg(bestErr * 100, 0, 'f', 1);
                } else {
                    line.detail = bestM ? QString("Closest attempt off by %1 cm").arg(bestErr * 100, 0, 'f', 0)
                                        : "No matching measurement";
                }
            }
        } else {
            auto it = manual.find(item.itemId);
            if (it != manual.end()) {
                line.awarded = std::clamp(it->second.first, 0.0, item.points);
                line.detail = it->second.second.isEmpty() ? "Scored by instructor" : it->second.second;
            } else {
                line.detail = "Awaiting instructor score";
            }
        }
        g.total += line.awarded;
        g.lines.push_back(std::move(line));
    }
    return g;
}

// ---------------------------------------------------------------- packaging

bool TrainingManager::exportStudentPackage(const QString& destParent, const QString& studentPass, QString* outFolder,
                                           QString* error) {
    auto fail = [&](const QString& e) {
        if (error) *error = e;
        return false;
    };
    if (!m_cm.isOpen()) return fail("No case open");
    if (m_cm.isForensic()) return fail("Only TRAINING cases can be packaged for students");
    if (studentPass.size() < 8) return fail("Student passphrase must be at least 8 characters");
    const CaseRecord src = m_cm.currentCase();
    const QString folder =
        QDir(destParent).absoluteFilePath(CaseManager::sanitizeFolderName(src.title + " (Student)") + ".vcase");
    if (QFileInfo::exists(folder)) return fail("Destination already exists: " + folder);
    QDir().mkpath(folder + "/vault");
    QDir().mkpath(folder + "/models");
    if (!copyTree(m_cm.caseRoot() + "/vault", folder + "/vault") ||
        !copyTree(m_cm.caseRoot() + "/models", folder + "/models"))
        return fail("Copying vault/models failed");
    QDirIterator vf(folder + "/vault", QDir::Files, QDirIterator::Subdirectories);
    while (vf.hasNext()) QFile::setPermissions(vf.next(), QFile::ReadOwner | QFile::ReadGroup | QFile::ReadOther);

    DatabaseManager out;
    if (!out.open(folder + "/case.vdb", studentPass) || !out.initSchema()) return fail(out.lastError());
    std::set<QString> clueIds;
    QStringList hints;
    for (const auto& c : clues()) {
        clueIds.insert(c.markerId);
        if (!c.hint.isEmpty()) hints << "• " + c.hint;
    }
    std::set<QString> referenceHyp;
    for (const auto& h : hypotheses())
        if (h.isReference) referenceHyp.insert(h.hypothesisId);

    CaseRecord c = src;
    c.description += QString("\n\n— Training briefing —\nHidden clues to find: %1").arg(clueIds.size());
    if (!hints.isEmpty()) c.description += "\nHints:\n" + hints.join('\n');
    int nMarkers = 0, nKf = 0;
    const bool ok = out.transaction([&] {
        if (!out.insertCase(c)) return false;
        out.exec("INSERT INTO TrainingMeta(key,value) VALUES ('package_role','STUDENT')");
        out.exec("INSERT INTO TrainingMeta(key,value) VALUES ('created_at',?)", {nowIso()});
        for (const auto& e : db().evidence(src.caseId))
            if (!out.insertEvidence(e)) return false;
        for (auto& r : db().query("SELECT asset_id,case_id,visual_mesh_path,collision_mesh_path,polygon_count,created_at "
                                  "FROM SceneAssets WHERE case_id=? ORDER BY rowid",
                                  {src.caseId}))
            out.insertSceneAsset({r[0].toString(), r[1].toString(), r[2].toString(), r[3].toString(), r[4].toLongLong(),
                                  r[5].toString()});
        for (const auto& m : db().markers(src.caseId))
            if (m.layerId.isEmpty() && !clueIds.count(m.markerId)) {
                out.upsertMarker(m);
                ++nMarkers;
            }
        for (const auto& m : db().measurements(src.caseId))
            if (m.layerId.isEmpty()) out.insertMeasurement(m);
        for (const auto& h : hypotheses())
            if (!h.isReference)
                out.exec("INSERT INTO Hypotheses(hypothesis_id,case_id,name,description,is_reference,created_at) "
                         "VALUES (?,?,?,?,0,?)",
                         {h.hypothesisId, h.caseId, h.name, h.description, h.createdAt});
        for (const auto& a : db().actors(src.caseId)) {
            out.upsertActor(a);
            for (const auto& k : db().keyframes(a.actorId))
                if (!referenceHyp.count(k.hypothesisId)) {
                    out.upsertKeyframe(k);
                    ++nKf;
                }
        }
        return true;
    });
    if (!ok) return fail("Writing student package failed: " + out.lastError());
    // A fresh audit chain: the instructor's log (which records clue positions) is not shipped.
    out.appendAudit(src.caseId, m_cm.operatorName(), "TRAINING_PACKAGE_CREATED",
                    {{"source_case_id", src.caseId}, {"markers", nMarkers}, {"keyframes", nKf},
                     {"hidden_clues", int(clueIds.size())}});
    out.close();
    m_cm.audit("TRAINING_PACKAGE_EXPORTED", {{"folder", folder}, {"hidden_clues", int(clueIds.size())}});
    if (outFolder) *outFolder = folder;
    return true;
}

std::vector<QString> TrainingManager::importSubmission(const QString& studentFolder, const QString& pass,
                                                       QString* error) {
    std::vector<QString> imported;
    DatabaseManager sdb;
    if (!sdb.open(QDir(studentFolder).absoluteFilePath("case.vdb"), pass) || !sdb.initSchema()) {
        if (error) *error = sdb.lastError();
        return imported;
    }
    auto sc = sdb.loadCase();
    if (!sc || sc->caseId != caseId()) {
        if (error) *error = "This submission belongs to a different case";
        return imported;
    }
    for (auto& r : sdb.query("SELECT layer_id,case_id,owner_name,role,created_at FROM AnnotationLayers WHERE role='STUDENT'")) {
        const QString lid = r[0].toString();
        db().exec("INSERT OR IGNORE INTO AnnotationLayers(layer_id,case_id,owner_name,role,created_at) VALUES (?,?,?,?,?)",
                  {lid, r[1], r[2], r[3], r[4]});
        int nm = 0, nme = 0;
        for (const auto& m : sdb.markers(caseId()))
            if (m.layerId == lid) {
                db().upsertMarker(m);
                ++nm;
            }
        for (const auto& m : sdb.measurements(caseId()))
            if (m.layerId == lid) {
                db().exec("DELETE FROM Measurements WHERE measurement_id=?", {m.measurementId});
                db().insertMeasurement(m);
                ++nme;
            }
        m_cm.audit("SUBMISSION_IMPORTED", {{"layer_id", lid}, {"owner", r[2].toString()}, {"markers", nm},
                                           {"measurements", nme},
                                           {"student_audit_chain_intact", sdb.verifyAuditChain(caseId()) < 0}});
        imported.push_back(lid);
    }
    if (!imported.empty()) emit changed();
    return imported;
}

} // namespace veritas
