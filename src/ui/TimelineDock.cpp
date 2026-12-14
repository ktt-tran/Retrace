#include "ui/TimelineDock.h"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QStyle>
#include <QToolButton>
#include <QVBoxLayout>

namespace veritas {

static QColor actionColor(const QString& a) {
    static const QHash<QString, QColor> c{
        {"IDLE", QColor(107, 114, 128)},      {"WALK", QColor(59, 130, 246)},     {"RUN", QColor(37, 99, 235)},
        {"CROUCH", QColor(168, 85, 247)},     {"REACH", QColor(234, 179, 8)},     {"POINT_AIM", QColor(239, 68, 68)},
        {"PUSH_STRIKE", QColor(220, 38, 38)}, {"FALL", QColor(249, 115, 22)},     {"SUPINE", QColor(120, 53, 15)},
        {"SEATED", QColor(20, 184, 166)},
    };
    return c.value(a, QColor(107, 114, 128));
}

TimelineView::TimelineView(TimelineEngine& tl, const ActorManager& am, QWidget* parent)
    : QWidget(parent), m_tl(tl), m_am(am) {
    setMinimumHeight(110);
    setMouseTracking(false);
    connect(&tl, &TimelineEngine::timeChanged, this, qOverload<>(&QWidget::update));
    connect(&tl, &TimelineEngine::durationChanged, this, qOverload<>(&QWidget::update));
}

void TimelineView::setSelection(const QString& a, const QString& k) {
    m_selActor = a;
    m_selKf = k;
    update();
}

double TimelineView::timeToX(double t) const {
    return kLabelW + (width() - kLabelW - 10) * (t / std::max(0.1, m_tl.duration()));
}
double TimelineView::xToTime(double x) const {
    return std::clamp((x - kLabelW) / std::max(1.0, double(width() - kLabelW - 10)) * m_tl.duration(), 0.0, m_tl.duration());
}

void TimelineView::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), QColor(24, 26, 31));
    // Ruler
    p.fillRect(QRect(0, 0, width(), kRuler), QColor(33, 36, 43));
    const double dur = m_tl.duration();
    const double pxPerSec = (width() - kLabelW - 10) / std::max(0.1, dur);
    double step = 0.1;
    for (double s : {0.1, 0.5, 1.0, 2.0, 5.0, 10.0, 15.0, 30.0, 60.0, 120.0, 300.0})
        if (s * pxPerSec >= 60) { step = s; break; } else step = s;
    p.setPen(QColor(156, 163, 175));
    QFont f = font();
    f.setPointSizeF(8);
    p.setFont(f);
    for (double t = 0; t <= dur + 1e-9; t += step) {
        const double x = timeToX(t);
        p.drawLine(QPointF(x, kRuler - 6), QPointF(x, kRuler));
        p.drawText(QPointF(x + 2, kRuler - 8), TimelineEngine::format(t));
    }
    // Tracks
    int row = 0;
    for (const auto& a : m_am.actors()) {
        const int y = kRuler + 4 + row * kTrackH;
        const QRect labelR(4, y, kLabelW - 8, kTrackH - 4);
        p.setPen(Qt::NoPen);
        p.setBrush(a.actorId == m_selActor ? QColor(55, 65, 81) : QColor(38, 42, 50));
        p.drawRoundedRect(labelR, 3, 3);
        p.setBrush(QColor(a.colorHex));
        p.drawEllipse(QRectF(labelR.left() + 6, labelR.center().y() - 5, 10, 10));
        p.setPen(Qt::white);
        p.drawText(labelR.adjusted(22, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft, a.name);
        const auto& kfs = m_am.keyframes(a.actorId);
        // Action spans
        for (size_t i = 0; i < kfs.size(); ++i) {
            const double t0 = kfs[i].timestampSec;
            const double t1 = i + 1 < kfs.size() ? kfs[i + 1].timestampSec : dur;
            QString act = AnimationSystem::normalizeAction(kfs[i].actionState);
            if (i + 1 < kfs.size()) {
                if (auto pose = m_am.evaluate(a.actorId, (t0 + t1) / 2)) act = pose->action;
            }
            QColor c = actionColor(act);
            c.setAlpha(kfs[i].draft ? 90 : 170);
            const QRectF span(timeToX(t0), y + 5, std::max(1.0, timeToX(t1) - timeToX(t0)), kTrackH - 14);
            p.fillRect(span, c);
            if (span.width() > 40) {
                p.setPen(QColor(255, 255, 255, 220));
                p.drawText(span.adjusted(10, 0, 0, 0), Qt::AlignVCenter, act);
            }
        }
        // Keyframe diamonds
        for (const auto& k : kfs) {
            const double x = timeToX(k.timestampSec), cy = y + kTrackH / 2.0 - 2;
            QPainterPath d;
            d.moveTo(x, cy - 7);
            d.lineTo(x + 6, cy);
            d.lineTo(x, cy + 7);
            d.lineTo(x - 6, cy);
            d.closeSubpath();
            p.setPen(QPen(k.keyframeId == m_selKf ? QColor(255, 255, 255) : QColor(17, 24, 39), 1.5));
            p.setBrush(k.draft ? QColor(250, 204, 21) : QColor(a.colorHex));
            p.drawPath(d);
        }
        ++row;
    }
    if (m_am.actors().empty()) {
        p.setPen(QColor(156, 163, 175));
        p.drawText(rect().adjusted(kLabelW, kRuler, 0, 0), Qt::AlignCenter,
                   "No actors yet — use the Spawn Actor tool, or paste a narrative and Generate Timeline Events.");
    }
    // Playhead
    const double px = timeToX(m_tl.time());
    p.setPen(QPen(QColor(239, 68, 68), 2));
    p.drawLine(QPointF(px, 0), QPointF(px, height()));
}

void TimelineView::mousePressEvent(QMouseEvent* e) {
    const QPointF pos = e->position();
    if (pos.x() < kLabelW) {
        const int row = int((pos.y() - kRuler - 4) / kTrackH);
        if (row >= 0 && row < int(m_am.actors().size())) emit actorClicked(m_am.actors()[row].actorId);
        return;
    }
    const int row = int((pos.y() - kRuler - 4) / kTrackH);
    if (pos.y() > kRuler && row >= 0 && row < int(m_am.actors().size())) {
        const auto& a = m_am.actors()[row];
        for (const auto& k : m_am.keyframes(a.actorId))
            if (std::abs(timeToX(k.timestampSec) - pos.x()) < 7) {
                m_tl.seek(k.timestampSec);
                emit keyframeClicked(a.actorId, k.keyframeId);
                return;
            }
    }
    m_tl.seek(xToTime(pos.x()));
}

void TimelineView::mouseMoveEvent(QMouseEvent* e) {
    if (e->buttons() & Qt::LeftButton) m_tl.seek(xToTime(e->position().x()));
}

TimelineDock::TimelineDock(TimelineEngine& tl, const ActorManager& am, QWidget* parent)
    : QDockWidget("Simulation Timeline", parent), m_tl(tl) {
    setObjectName("TimelineDock");
    auto* w = new QWidget;
    auto* v = new QVBoxLayout(w);
    v->setContentsMargins(4, 4, 4, 4);
    auto* bar = new QHBoxLayout;
    auto mk = [&](QStyle::StandardPixmap icon, const QString& tip) {
        auto* b = new QToolButton;
        b->setIcon(style()->standardIcon(icon));
        b->setToolTip(tip);
        bar->addWidget(b);
        return b;
    };
    auto* toStart = mk(QStyle::SP_MediaSkipBackward, "Go to start");
    auto* back = mk(QStyle::SP_MediaSeekBackward, "Step back 0.1 s");
    m_play = mk(QStyle::SP_MediaPlay, "Play / Pause (Space)");
    auto* fwd = mk(QStyle::SP_MediaSeekForward, "Step forward 0.1 s");
    auto* loop = new QToolButton;
    loop->setText("Loop");
    loop->setCheckable(true);
    bar->addWidget(loop);
    auto* speed = new QComboBox;
    for (double s : {0.25, 0.5, 1.0, 1.5, 2.0}) speed->addItem(QString("%1x").arg(s), s);
    speed->setCurrentIndex(2);
    bar->addWidget(new QLabel("Speed"));
    bar->addWidget(speed);
    m_clock = new QLabel("00:00.0");
    m_clock->setStyleSheet("font-family:monospace;font-size:16px;font-weight:bold;padding:0 12px");
    bar->addWidget(m_clock);
    bar->addStretch();
    bar->addWidget(new QLabel("Duration"));
    m_duration = new QDoubleSpinBox;
    m_duration->setRange(1, 7200);
    m_duration->setSuffix(" s");
    m_duration->setValue(tl.duration());
    bar->addWidget(m_duration);
    v->addLayout(bar);
    m_view = new TimelineView(tl, am);
    v->addWidget(m_view, 1);
    setWidget(w);

    connect(toStart, &QToolButton::clicked, this, [this] { m_tl.pause(); m_tl.seek(0); });
    connect(back, &QToolButton::clicked, this, [this] { m_tl.stepFrame(-1); });
    connect(fwd, &QToolButton::clicked, this, [this] { m_tl.stepFrame(1); });
    connect(m_play, &QToolButton::clicked, this, [this] { m_tl.togglePlay(); });
    connect(loop, &QToolButton::toggled, this, [this](bool on) { m_tl.setLoop(on); });
    connect(speed, &QComboBox::currentIndexChanged, this, [this, speed] { m_tl.setSpeed(speed->currentData().toDouble()); });
    connect(m_duration, &QDoubleSpinBox::valueChanged, this, [this](double d) { m_tl.setDuration(d); });
    connect(&tl, &TimelineEngine::timeChanged, this, [this](double t) { m_clock->setText(TimelineEngine::format(t)); });
    connect(&tl, &TimelineEngine::playStateChanged, this, [this](bool playing) {
        m_play->setIcon(style()->standardIcon(playing ? QStyle::SP_MediaPause : QStyle::SP_MediaPlay));
    });
    connect(&tl, &TimelineEngine::durationChanged, this, [this](double d) {
        m_duration->blockSignals(true);
        m_duration->setValue(d);
        m_duration->blockSignals(false);
    });
}

void TimelineDock::refresh() {
    m_clock->setText(TimelineEngine::format(m_tl.time()));
    m_view->update();
}

} // namespace veritas
