#pragma once
// Educational Training Mode (PRD §1.2): instructors hide clues among the
// scene's evidence markers, keep branching hypothesis timelines, define a
// grading rubric and hand students a stripped "student package". Students
// annotate in their own layer; their submission is imported back and graded.
#include "core/CaseManager.h"

#include <QObject>
#include <optional>
#include <vector>

namespace veritas {

enum class TrainingRole { Instructor, Student };

struct AnnotationLayer {
    QString layerId;
    QString caseId;
    QString ownerName;
    TrainingRole role = TrainingRole::Student;
    QString createdAt;
};

struct Hypothesis {
    QString hypothesisId;
    QString caseId;
    QString name;
    QString description;
    bool isReference = false; // instructor's "solution" branch: never shipped to students
    QString createdAt;
};

struct TrainingClue {
    QString clueId;
    QString caseId;
    QString markerId;
    QString hint;
    double points = 1.0;
};

enum class RubricKind { ClueFound, Measurement, Manual };

struct RubricItem {
    QString itemId;
    QString caseId;
    RubricKind kind = RubricKind::Manual;
    QString targetId;       // clue marker id / reference measurement id
    double tolerance = 0.3; // metres: clue search radius / endpoint tolerance
    double points = 1.0;
    QString description;
};

struct GradeLine {
    RubricItem item;
    double awarded = 0;
    QString detail;
};

struct GradeResult {
    AnnotationLayer layer;
    std::vector<GradeLine> lines;
    double total = 0;
    double maximum = 0;
    double percent() const { return maximum > 0 ? 100.0 * total / maximum : 0.0; }
};

class TrainingManager : public QObject {
    Q_OBJECT
public:
    explicit TrainingManager(CaseManager& cm, QObject* parent = nullptr);

    // Session
    TrainingRole role() const { return m_role; }
    QString activeLayerId() const { return m_layerId; }
    QString activeHypothesisId() const { return m_hypothesisId; }
    bool isStudentPackage() const;
    // Instructor session, or a student session (creates/reuses that student's layer).
    bool startSession(TrainingRole role, const QString& name);
    void setActiveHypothesis(const QString& hypothesisId);
    // Instructor only: overlay one student's layer in the scene while grading.
    void setInspectedLayer(const QString& layerId);
    QString inspectedLayerId() const { return m_inspectLayer; }

    // Layers
    std::vector<AnnotationLayer> layers() const;
    std::optional<AnnotationLayer> layer(const QString& id) const;

    // Hypotheses (branching timelines)
    std::vector<Hypothesis> hypotheses() const;
    QString createHypothesis(const QString& name, const QString& description, bool isReference,
                             const QString& copyFromHypothesisId = {}, bool copyFromBase = false);
    bool deleteHypothesis(const QString& id);
    // Keyframes visible on the timeline: shared base + active hypothesis.
    std::vector<KeyframeRecord> visibleKeyframes(const QString& actorId) const;

    // Clues
    std::vector<TrainingClue> clues() const;
    bool isClue(const QString& markerId) const;
    bool setClue(const QString& markerId, bool hidden, const QString& hint = {}, double points = 1.0);
    // Markers the current session may see (students never see hidden clues).
    std::vector<MarkerRecord> visibleMarkers() const;
    std::vector<MeasurementRecord> visibleMeasurements() const;

    // Rubric
    std::vector<RubricItem> rubric() const;
    QString addRubricItem(const RubricItem& item);
    bool removeRubricItem(const QString& itemId);
    bool setManualScore(const QString& layerId, const QString& itemId, double awarded, const QString& comment);
    // Keeps CLUE_FOUND items in sync with the clue list.
    void syncClueRubric();

    GradeResult grade(const QString& layerId) const;

    // Packaging
    bool exportStudentPackage(const QString& destParentDir, const QString& studentPassphrase, QString* outFolder,
                              QString* error = nullptr);
    // Copies every student layer (markers + measurements) from a returned package. Returns imported layer ids.
    std::vector<QString> importSubmission(const QString& studentFolder, const QString& passphrase,
                                          QString* error = nullptr);

    static QString toString(RubricKind k);
    static RubricKind rubricKindFromString(const QString& s);

signals:
    void changed();

private:
    bool layerVisible(const QString& layerId) const;
    DatabaseManager& db() const { return m_cm.db(); }
    QString caseId() const { return m_cm.currentCase().caseId; }

    CaseManager& m_cm;
    TrainingRole m_role = TrainingRole::Instructor;
    QString m_layerId;
    QString m_hypothesisId;
    QString m_inspectLayer;
};

} // namespace veritas
