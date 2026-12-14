#pragma once
// Bottom dock: transport controls and a multi-track scrubber showing one
// track per actor with diamond keyframes and coloured action-state spans.
#include "simulation/ActorManager.h"
#include "simulation/TimelineEngine.h"

#include <QDockWidget>
#include <QWidget>

class QLabel;
class QComboBox;
class QToolButton;
class QDoubleSpinBox;

namespace veritas {

class TimelineView : public QWidget {
    Q_OBJECT
public:
    TimelineView(TimelineEngine& tl, const ActorManager& am, QWidget* parent = nullptr);
    void setSelection(const QString& actorId, const QString& keyframeId);
    QSize sizeHint() const override { return {800, 160}; }

signals:
    void keyframeClicked(const QString& actorId, const QString& keyframeId);
    void actorClicked(const QString& actorId);

protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;

private:
    double xToTime(double x) const;
    double timeToX(double t) const;
    static constexpr int kLabelW = 130, kRuler = 22, kTrackH = 26;
    TimelineEngine& m_tl;
    const ActorManager& m_am;
    QString m_selActor, m_selKf;
};

class TimelineDock : public QDockWidget {
    Q_OBJECT
public:
    TimelineDock(TimelineEngine& tl, const ActorManager& am, QWidget* parent = nullptr);
    TimelineView* view() const { return m_view; }
    void refresh();

private:
    TimelineEngine& m_tl;
    TimelineView* m_view;
    QLabel* m_clock;
    QToolButton* m_play;
    QDoubleSpinBox* m_duration;
};

} // namespace veritas
