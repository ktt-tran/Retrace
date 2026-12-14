#include "simulation/TimelineEngine.h"
#include <QStringList>
#include <algorithm>

namespace veritas {

void TimelineEngine::setDuration(double d) {
    m_duration = std::max(kFrameStep, quantize(d));
    if (m_time > m_duration) setTimeInternal(m_duration);
    emit durationChanged(m_duration);
}

void TimelineEngine::setTimeInternal(double t) {
    t = std::clamp(t, 0.0, m_duration);
    if (t == m_time) return;
    m_time = t;
    emit timeChanged(m_time);
}

void TimelineEngine::seek(double t) { setTimeInternal(quantize(t)); }

void TimelineEngine::play() {
    if (m_playing) return;
    if (m_time >= m_duration && !m_loop) setTimeInternal(0);
    m_playing = true;
    emit playStateChanged(true);
}

void TimelineEngine::pause() {
    if (!m_playing) return;
    m_playing = false;
    emit playStateChanged(false);
}

void TimelineEngine::stepFrame(int frames) {
    pause();
    setTimeInternal(quantize(m_time + frames * kFrameStep));
}

void TimelineEngine::setSpeed(double s) { m_speed = std::clamp(s, 0.25, 2.0); }

void TimelineEngine::advance(double dt) {
    if (!m_playing || dt <= 0) return;
    double t = m_time + dt * m_speed;
    if (t >= m_duration) {
        if (m_loop) {
            t = std::fmod(t, m_duration);
        } else {
            setTimeInternal(m_duration);
            pause();
            return;
        }
    }
    setTimeInternal(t);
}

QString TimelineEngine::format(double t) {
    const double q = std::max(0.0, quantize(t));
    const int tenths = static_cast<int>(std::llround(q * 10));
    const int mins = tenths / 600;
    const int secs = (tenths / 10) % 60;
    return QString("%1:%2.%3").arg(mins, 2, 10, QChar('0')).arg(secs, 2, 10, QChar('0')).arg(tenths % 10);
}

std::optional<double> TimelineEngine::parse(const QString& sIn) {
    const QStringList parts = sIn.trimmed().split(':');
    if (parts.isEmpty() || parts.size() > 3) return std::nullopt;
    double total = 0;
    for (const QString& p : parts) {
        bool ok = false;
        const double v = p.toDouble(&ok);
        if (!ok || v < 0) return std::nullopt;
        total = total * 60 + v;
    }
    return total;
}

} // namespace veritas
