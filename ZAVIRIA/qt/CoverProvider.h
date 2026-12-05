#pragma once
// Обложка трека для QML: image://cover/<поколение>. Поколение меняется — QML сам перезапрашивает картинку.

#include <QImage>
#include <QMutex>
#include <QQuickImageProvider>

class CoverProvider : public QQuickImageProvider {
public:
    CoverProvider() : QQuickImageProvider(QQuickImageProvider::Image) {}
    QImage requestImage(const QString& id, QSize* size, const QSize& requestedSize) override;
    bool Refresh(unsigned& generation); // из потока интерфейса: забрать новую обложку; true — есть картинка

private:
    QMutex m_mutex;
    QImage m_image;
};
