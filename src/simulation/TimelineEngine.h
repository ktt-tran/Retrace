#pragma once
// FR-10 master clock: 0.1 s precision seeking/stepping, play/pause, loop and
// playback speed 0.25x - 2.0x.
#include <QObject>
#include <QString>
#include <cmath>
#include <optional>

namespace veritas {

class TimelineEngine : public QObject {
    Q_OBJECT
public:
    static constexpr double kFrameStep = 0.1;
    explicit TimelineEngine(QObject* parent = nullptr) : QObject(parent) {}

    double time() const { return m_time; }
    double duration() const { return m_duration; }
    bool isPlaying() const { return m_playing; }
    bool loop() const { return m_loop; }
    double speed() const { return m_speed; }

    void setDuration(double d);
    void seek(double t);            // snaps to 0.1 s
    void play();
    void pause();
    void togglePlay() { m_playing ? pause() : play(); }
    void stepFrame(int frames = 1); // +/- 0.1 s per frame
    void setLoop(bool l) { m_loop = l; }
    void setSpeed(double s);        // clamped to [0.25, 2.0]
    void advance(double realSeconds);

    static double quantize(double t) { return std::round(t / kFrameStep) * kFrameStep; }
    static QString format(double t); // "MM:SS.s"
    static std::optional<double> parse(const QString& s); // accepts "MM:SS.s", "SS.s", "HH:MM:SS"

signals:
    void timeChanged(double t);
    void playStateChanged(bool playing);
    void durationChanged(double d);

private:
    void setTimeInternal(double t);
    double m_time = 0;
    double m_duration = 60.0;
    double m_speed = 1.0;
    bool m_playing = false;
    bool m_loop = false;
};

} // namespace veritas
