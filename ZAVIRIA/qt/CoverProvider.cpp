#include "CoverProvider.h"

#include "MediaNow.h"

#include <QMutexLocker>
#include <vector>

QImage CoverProvider::requestImage(const QString&, QSize* size, const QSize& requestedSize) {
    QMutexLocker lock(&m_mutex);
    QImage image = m_image;
    lock.unlock();
    if (image.isNull()) { image = QImage(1, 1, QImage::Format_ARGB32); image.fill(Qt::transparent); }
    if (size) *size = image.size();
    if (requestedSize.isValid() && !requestedSize.isEmpty() && requestedSize != image.size())
        image = image.scaled(requestedSize, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    return image;
}

bool CoverProvider::Refresh(unsigned& generation) {
    std::vector<unsigned char> bgra;
    int side = 0;
    unsigned gen = 0;
    const bool has = MediaNow::Cover(bgra, side, gen) && side > 0 && bgra.size() >= static_cast<size_t>(side) * side * 4;
    QImage image;
    if (has) {
        // BGRA в памяти = QImage::Format_RGB32 на little-endian
        image = QImage(bgra.data(), side, side, side * 4, QImage::Format_RGB32).copy(); // альфа у обложки бывает нулевой — игнорируем
    }
    QMutexLocker lock(&m_mutex);
    m_image = image;
    generation = gen;
    return has;
}
