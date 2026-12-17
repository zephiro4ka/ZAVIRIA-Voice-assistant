#include "WallVideo.h"

#include "Log.h"

#include <QQuickWindow>
#include <QSGSimpleTextureNode>
#include <QSGTexture>

#ifdef _WIN32
#include <windows.h>
#include <d3d11.h>
#include <d3d10.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>
#else
#include "Platform.h"
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libswscale/swscale.h>
}
#endif

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

#ifdef _WIN32
#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfreadwrite.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "d3d11.lib")

using Microsoft::WRL::ComPtr;

namespace {
    // Устройство видеокарты для декодера: с ним MF декодирует и масштабирует на видеокарте
    ComPtr<IMFDXGIDeviceManager> MakeDeviceManager() {
        ComPtr<ID3D11Device> device;
        const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1 };
        if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_VIDEO_SUPPORT | D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                     levels, ARRAYSIZE(levels), D3D11_SDK_VERSION, &device, nullptr, nullptr))) return nullptr;
        ComPtr<ID3D10Multithread> mt;
        if (SUCCEEDED(device.As(&mt))) mt->SetMultithreadProtected(TRUE);
        UINT token = 0;
        ComPtr<IMFDXGIDeviceManager> manager;
        if (FAILED(MFCreateDXGIDeviceManager(&token, &manager)) || FAILED(manager->ResetDevice(device.Get(), token))) return nullptr;
        return manager;
    }

    ComPtr<IMFSourceReader> OpenReader(const std::wstring& file, IMFDXGIDeviceManager* manager) {
        ComPtr<IMFAttributes> attr;
        if (FAILED(MFCreateAttributes(&attr, 4))) return nullptr;
        if (manager) {
            attr->SetUnknown(MF_SOURCE_READER_D3D_MANAGER, manager);
            attr->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
            attr->SetUINT32(MF_SOURCE_READER_ENABLE_ADVANCED_VIDEO_PROCESSING, TRUE);
        } else {
            attr->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
        }
        ComPtr<IMFSourceReader> reader;
        if (FAILED(MFCreateSourceReaderFromURL(file.c_str(), attr.Get(), &reader))) return nullptr;
        reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS), FALSE);
        reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), TRUE); // звук не нужен
        return reader;
    }

    // кадр «накрывает» окно: уменьшаем, сохраняя пропорции, до размера окна (не больше исходного)
    void OutputSize(UINT32 srcW, UINT32 srcH, int maxW, int maxH, UINT32& w, UINT32& h) {
        const double k = std::min(1.0, std::max(static_cast<double>(maxW) / srcW, static_cast<double>(maxH) / srcH));
        w = std::max<UINT32>(2, static_cast<UINT32>(std::lround(srcW * k)) & ~1u);
        h = std::max<UINT32>(2, static_cast<UINT32>(std::lround(srcH * k)) & ~1u);
    }

    bool SetOutput(IMFSourceReader* reader, UINT32 w, UINT32 h, bool scale) {
        ComPtr<IMFMediaType> type;
        if (FAILED(MFCreateMediaType(&type))) return false;
        type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
        if (scale) MFSetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, w, h);
        return SUCCEEDED(reader->SetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), nullptr, type.Get()));
    }

    // MF отдаёт X-байт RGB32 нулём — без 0xFF окно с прозрачностью становится «дырявым» и всё поверх блекнет
    QImage Opaque(QImage img) {
        for (int y = 0; y < img.height(); ++y) {
            auto* px = reinterpret_cast<quint32*>(img.scanLine(y));
            for (int x = 0; x < img.width(); ++x) px[x] |= 0xFF000000u;
        }
        return img;
    }

    QImage CopyFrame(IMFSample* sample, UINT32 w, UINT32 h, LONG defaultStride) {
        ComPtr<IMFMediaBuffer> buffer;
        if (FAILED(sample->ConvertToContiguousBuffer(&buffer))) return {};
        QImage img(static_cast<int>(w), static_cast<int>(h), QImage::Format_RGB32);
        if (img.isNull()) return {};
        const qsizetype row = static_cast<qsizetype>(w) * 4;
        ComPtr<IMF2DBuffer> buf2d;
        BYTE* data = nullptr;
        LONG pitch = 0;
        if (SUCCEEDED(buffer.As(&buf2d)) && SUCCEEDED(buf2d->Lock2D(&data, &pitch))) {
            for (UINT32 y = 0; y < h; ++y) std::memcpy(img.scanLine(static_cast<int>(y)), data + static_cast<qsizetype>(pitch) * y, row);
            buf2d->Unlock2D();
            return Opaque(std::move(img));
        }
        DWORD length = 0;
        if (FAILED(buffer->Lock(&data, nullptr, &length))) return {};
        const LONG stride = defaultStride ? defaultStride : static_cast<LONG>(row);
        const BYTE* first = stride < 0 ? data + static_cast<qsizetype>(-stride) * (h - 1) : data;
        if (static_cast<qsizetype>(std::abs(stride)) * h <= length)
            for (UINT32 y = 0; y < h; ++y) std::memcpy(img.scanLine(static_cast<int>(y)), first + static_cast<qsizetype>(stride) * y, row);
        buffer->Unlock();
        return Opaque(std::move(img));
    }
}

#endif

WallVideo::WallVideo(QQuickItem* parent) : QQuickItem(parent) {
    setFlag(ItemHasContents, true);
}

WallVideo::~WallVideo() { Stop(); }

void WallVideo::setSource(const QString& file) {
    if (file == m_source) return;
    m_source = file;
    emit sourceChanged();
    Stop();
    Start();
}

void WallVideo::setPlaying(bool on) {
    if (on == m_playing) return;
    m_playing = on;
    {
        std::lock_guard lock(m_mutex);
        m_paused = !on;
    }
    m_wake.notify_all();
    emit playingChanged();
}

void WallVideo::SetFailed(bool on) {
    if (on == m_failed) return;
    m_failed = on;
    emit failedChanged();
}

void WallVideo::geometryChange(const QRectF& now, const QRectF& before) {
    QQuickItem::geometryChange(now, before);
    update();
}

void WallVideo::Start() {
    SetFailed(false);
    if (m_source.isEmpty()) return;
    const qreal dpr = window() ? window()->devicePixelRatio() : 1.0;
    const int maxW = std::clamp(static_cast<int>(width() * dpr), 1280, 1920); // больше 1080p за размытым интерфейсом не видно
    const int maxH = std::clamp(static_cast<int>(height() * dpr), 720, 1080);
    m_quit = false;
    {
        std::lock_guard lock(m_mutex);
        m_paused = !m_playing;
    }
    m_thread = std::thread(&WallVideo::Run, this, m_source.toStdWString(), maxW, maxH);
}

void WallVideo::Stop() {
    if (!m_thread.joinable()) return;
    m_quit = true;
    m_wake.notify_all();
    m_thread.join();
    std::lock_guard lock(m_mutex);
    m_frame = {};
    m_fresh = false;
}

#ifdef _WIN32
void WallVideo::Run(std::wstring file, int maxW, int maxH) {
    const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    const bool mf = SUCCEEDED(MFStartup(MF_VERSION, MFSTARTUP_LITE));
    bool ok = false;
    if (mf) {
        ComPtr<IMFDXGIDeviceManager> manager = MakeDeviceManager();
        ComPtr<IMFSourceReader> reader = OpenReader(file, manager.Get());
        if (!reader && manager) { manager.Reset(); reader = OpenReader(file, nullptr); }
        UINT32 srcW = 0, srcH = 0, w = 0, h = 0;
        ComPtr<IMFMediaType> native;
        if (reader && SUCCEEDED(reader->GetNativeMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), 0, &native)))
            MFGetAttributeSize(native.Get(), MF_MT_FRAME_SIZE, &srcW, &srcH);
        if (reader && srcW && srcH) {
            OutputSize(srcW, srcH, maxW, maxH, w, h);
            bool set = manager && SetOutput(reader.Get(), w, h, true);
            if (!set) { w = srcW; h = srcH; set = SetOutput(reader.Get(), w, h, false); } // без видеокарты — исходный размер
            ComPtr<IMFMediaType> current;
            LONG stride = 0;
            if (set && SUCCEEDED(reader->GetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), &current))) {
                MFGetAttributeSize(current.Get(), MF_MT_FRAME_SIZE, &w, &h);
                stride = static_cast<LONG>(MFGetAttributeUINT32(current.Get(), MF_MT_DEFAULT_STRIDE, 0));
                ok = true;
            }
            using Clock = std::chrono::steady_clock;
            Clock::time_point start = Clock::now();
            LONGLONG firstTs = -1;
            int errors = 0;
            while (ok && !m_quit) {
                {
                    std::unique_lock lock(m_mutex);
                    if (m_paused) {
                        const auto pausedAt = Clock::now();
                        m_wake.wait(lock, [&] { return !m_paused || m_quit; });
                        start += Clock::now() - pausedAt; // после паузы — с того же места
                        if (m_quit) break;
                    }
                }
                DWORD flags = 0;
                LONGLONG ts = 0;
                ComPtr<IMFSample> sample;
                if (FAILED(reader->ReadSample(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), 0, nullptr, &flags, &ts, &sample))) {
                    if (++errors > 5) { ok = false; break; }
                    continue;
                }
                if (flags & MF_SOURCE_READERF_ENDOFSTREAM) { // по кругу
                    PROPVARIANT pos;
                    PropVariantInit(&pos);
                    pos.vt = VT_I8;
                    pos.hVal.QuadPart = 0;
                    reader->SetCurrentPosition(GUID_NULL, pos);
                    PropVariantClear(&pos);
                    firstTs = -1;
                    continue;
                }
                if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) {
                    ComPtr<IMFMediaType> changed;
                    if (SUCCEEDED(reader->GetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), &changed))) {
                        MFGetAttributeSize(changed.Get(), MF_MT_FRAME_SIZE, &w, &h);
                        stride = static_cast<LONG>(MFGetAttributeUINT32(changed.Get(), MF_MT_DEFAULT_STRIDE, 0));
                    }
                }
                if (!sample) continue;
                errors = 0;
                if (firstTs < 0) { firstTs = ts; start = Clock::now(); }
                const auto due = start + std::chrono::microseconds((ts - firstTs) / 10);
                const auto now = Clock::now();
                if (due < now - std::chrono::milliseconds(100)) continue; // отстали — кадр пропускаем, не копируем
                if (due > now) {
                    std::unique_lock lock(m_mutex);
                    m_wake.wait_until(lock, due, [&] { return m_quit.load(); });
                    if (m_quit) break;
                }
                QImage img = CopyFrame(sample.Get(), w, h, stride);
                if (img.isNull()) continue;
                {
                    std::lock_guard lock(m_mutex);
                    m_frame = std::move(img);
                    m_fresh = true;
                }
                QMetaObject::invokeMethod(this, &QQuickItem::update, Qt::QueuedConnection);
            }
        }
        if (!ok) Log::Write("обои: не удалось открыть видео");
    }
    if (mf) MFShutdown();
    if (com) CoUninitialize();
    if (!ok && !m_quit) QMetaObject::invokeMethod(this, [this] { SetFailed(true); }, Qt::QueuedConnection);
}

#else
// Linux: FFmpeg декодирует на процессоре в несколько потоков, swscale сразу уменьшает кадр до размера окна. Без звука, по кругу.
void WallVideo::Run(std::wstring file, int maxW, int maxH) {
    bool ok = false;
    AVFormatContext* format = nullptr;
    AVCodecContext* codec = nullptr;
    SwsContext* scale = nullptr;
    AVPacket* packet = av_packet_alloc();
    AVFrame* frame = av_frame_alloc();
    const std::string path = Os::ToUtf8(file);
    int stream = -1;
    if (packet && frame && avformat_open_input(&format, path.c_str(), nullptr, nullptr) == 0 && avformat_find_stream_info(format, nullptr) >= 0) {
        const AVCodec* decoder = nullptr;
        stream = av_find_best_stream(format, AVMEDIA_TYPE_VIDEO, -1, -1, &decoder, 0);
        if (stream >= 0 && decoder && (codec = avcodec_alloc_context3(decoder)) &&
            avcodec_parameters_to_context(codec, format->streams[stream]->codecpar) >= 0) {
            codec->thread_count = 0; // столько потоков, сколько ядер
            ok = avcodec_open2(codec, decoder, nullptr) == 0;
        }
    }
    if (ok) {
        const AVRational base = format->streams[stream]->time_base;
        using Clock = std::chrono::steady_clock;
        Clock::time_point start = Clock::now();
        int64_t firstTs = AV_NOPTS_VALUE;
        int errors = 0, outW = 0, outH = 0, srcW = 0, srcH = 0, srcFormat = -1;
        bool any = false;
        while (!m_quit) {
            {
                std::unique_lock lock(m_mutex);
                if (m_paused) {
                    const auto pausedAt = Clock::now();
                    m_wake.wait(lock, [&] { return !m_paused || m_quit; });
                    start += Clock::now() - pausedAt; // после паузы — с того же места
                    if (m_quit) break;
                }
            }
            const int read = av_read_frame(format, packet);
            if (read == AVERROR_EOF) { // по кругу
                if (!any) { ok = false; break; }
                av_seek_frame(format, stream, 0, AVSEEK_FLAG_BACKWARD);
                avcodec_flush_buffers(codec);
                firstTs = AV_NOPTS_VALUE;
                continue;
            }
            if (read < 0) { if (++errors > 5) { ok = false; break; } continue; }
            if (packet->stream_index != stream) { av_packet_unref(packet); continue; }
            const int sent = avcodec_send_packet(codec, packet);
            av_packet_unref(packet);
            if (sent < 0 && sent != AVERROR(EAGAIN)) { if (++errors > 5) { ok = false; break; } continue; }
            while (!m_quit && avcodec_receive_frame(codec, frame) == 0) {
                errors = 0;
                any = true;
                const int64_t ts = frame->best_effort_timestamp == AV_NOPTS_VALUE ? 0 : frame->best_effort_timestamp;
                if (firstTs == AV_NOPTS_VALUE) { firstTs = ts; start = Clock::now(); }
                const auto due = start + std::chrono::microseconds(av_rescale_q(ts - firstTs, base, AVRational{ 1, 1000000 }));
                const auto now = Clock::now();
                if (due < now - std::chrono::milliseconds(100)) { av_frame_unref(frame); continue; } // отстали — кадр пропускаем
                if (due > now) {
                    std::unique_lock lock(m_mutex);
                    m_wake.wait_until(lock, due, [&] { return m_quit.load(); });
                    if (m_quit) break;
                }
                if (frame->width != srcW || frame->height != srcH || frame->format != srcFormat) {
                    srcW = frame->width; srcH = frame->height; srcFormat = frame->format;
                    const double k = std::min({ 1.0, double(maxW) / srcW, double(maxH) / srcH });
                    outW = std::max(2, int(srcW * k) & ~1);
                    outH = std::max(2, int(srcH * k) & ~1);
                    sws_freeContext(scale);
                    scale = sws_getContext(srcW, srcH, static_cast<AVPixelFormat>(srcFormat), outW, outH, AV_PIX_FMT_BGRA, SWS_BILINEAR, nullptr, nullptr, nullptr);
                }
                if (scale) {
                    QImage img(outW, outH, QImage::Format_RGB32); // BGRA в памяти = RGB32
                    uint8_t* dst[4] = { img.bits(), nullptr, nullptr, nullptr };
                    const int dstStride[4] = { static_cast<int>(img.bytesPerLine()), 0, 0, 0 };
                    sws_scale(scale, frame->data, frame->linesize, 0, srcH, dst, dstStride);
                    {
                        std::lock_guard lock(m_mutex);
                        m_frame = std::move(img);
                        m_fresh = true;
                    }
                    QMetaObject::invokeMethod(this, &QQuickItem::update, Qt::QueuedConnection);
                }
                av_frame_unref(frame);
            }
        }
    }
    if (!ok) Log::Write("обои: не удалось открыть видео");
    sws_freeContext(scale);
    avcodec_free_context(&codec);
    avformat_close_input(&format);
    av_frame_free(&frame);
    av_packet_free(&packet);
    if (!ok && !m_quit) QMetaObject::invokeMethod(this, [this] { SetFailed(true); }, Qt::QueuedConnection);
}
#endif

QSGNode* WallVideo::updatePaintNode(QSGNode* old, UpdatePaintNodeData*) {
    auto* node = static_cast<QSGSimpleTextureNode*>(old);
    QImage frame;
    {
        std::lock_guard lock(m_mutex);
        if (m_fresh) { frame = m_frame; m_fresh = false; }
    }
    if (!frame.isNull() && window()) {
        if (!node) {
            node = new QSGSimpleTextureNode();
            node->setOwnsTexture(true);
            node->setFiltering(QSGTexture::Linear);
        }
        node->setTexture(window()->createTextureFromImage(frame)); // старую текстуру узел удаляет сам
    }
    if (!node || !node->texture()) return node;
    // заполнить без полос: обрезаем лишнее по краям
    const QSizeF tex = node->texture()->textureSize();
    const qreal k = std::max(width() / tex.width(), height() / tex.height());
    const QSizeF shown(width() / k, height() / k);
    node->setRect(boundingRect());
    node->setSourceRect(QRectF(QPointF((tex.width() - shown.width()) / 2, (tex.height() - shown.height()) / 2), shown));
    return node;
}
