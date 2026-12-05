#pragma once
// Видео-обои за интерфейсом: Media Foundation декодирует на видеокарте и сразу уменьшает кадр до размера окна,
// без звука, по кругу. Стоит на паузе, пока playing = false (окно скрыто или свёрнуто).

#include <QImage>
#include <QQuickItem>
#include <QtQml/qqmlregistration.h>

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>

class WallVideo : public QQuickItem {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QString source READ source WRITE setSource NOTIFY sourceChanged)
    Q_PROPERTY(bool playing READ playing WRITE setPlaying NOTIFY playingChanged)
    Q_PROPERTY(bool failed READ failed NOTIFY failedChanged)
public:
    explicit WallVideo(QQuickItem* parent = nullptr);
    ~WallVideo() override;

    QString source() const { return m_source; }
    void setSource(const QString& file);
    bool playing() const { return m_playing; }
    void setPlaying(bool on);
    bool failed() const { return m_failed; }

signals:
    void sourceChanged();
    void playingChanged();
    void failedChanged();

protected:
    QSGNode* updatePaintNode(QSGNode* old, UpdatePaintNodeData*) override;
    void geometryChange(const QRectF& now, const QRectF& before) override;

private:
    void Start();
    void Stop();
    void Run(std::wstring file, int maxW, int maxH);
    void SetFailed(bool on);

    QString m_source;
    bool m_playing = true;
    bool m_failed = false;
    std::thread m_thread;
    std::atomic<bool> m_quit{ false };
    std::mutex m_mutex;
    std::condition_variable m_wake;
    bool m_paused = false;     // под m_mutex
    QImage m_frame;            // под m_mutex
    bool m_fresh = false;      // под m_mutex: новый кадр ещё не отдан видеокарте
};
