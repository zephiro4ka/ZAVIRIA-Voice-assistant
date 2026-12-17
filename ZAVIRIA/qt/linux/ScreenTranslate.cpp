// Перевод с экрана, поиск по выделению и снимок области — Linux (KDE Plasma, Wayland).
// Сочетание (KGlobalAccel, ставит сама программа) → снимок экрана у KWin (без вопросов: в ярлыке программы есть разрешение
// X-KDE-DBUS-Restricted-Interfaces, иначе — портал) → поверх экрана «замерший» снимок, выделяешь мышкой →
//   перевод: текст распознаёт tesseract (нет — программа ставит сама через pkexec), перевод ложится на место строк;
//   поиск: окошко рядом — что это, результаты из интернета, вопрос нейросети;
//   снимок: область сразу в буфере обмена.
// Окна — layer-shell во весь основной экран: щелчок мимо и Esc закрывают. Другие мониторы пока не поддерживаются.
#include "../../app/ScreenTranslate.h"
#include "../../app/Json.h"
#include "../../app/Lang.h"
#include "../../app/LocalAi.h"
#include "../../app/Log.h"
#include "../../app/OfflineTranslate.h"
#include "../../app/Settings.h"
#include "../../app/State.h"
#include "../../app/TextUtils.h"
#include "../../app/ThemeCore.h"
#include "../../app/WebSearch.h"
#include "../../platform/Desktop.h"
#include "WinShim.h"

#include <QApplication>
#include <QBuffer>
#include <QClipboard>
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusReply>
#include <QDBusUnixFileDescriptor>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFontMetricsF>
#include <QFrame>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QProcess>
#include <QPushButton>
#include <QRandomGenerator>
#include <QScreen>
#include <QStandardPaths>
#include <QTemporaryFile>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QWidget>
#include <QWindow>

#include <LayerShellQt/Window>

#include <algorithm>
#include <vector>
#include <cerrno>
#include <atomic>
#include <cmath>
#include <map>
#include <mutex>
#include <thread>
#include <tuple>

#include <fcntl.h>
#include <unistd.h>

namespace {
    const ScreenTranslate::Language kLanguages[] = {
        { "ru", "Русский", "Russian" }, { "en", "English", "English" }, { "uk", "Українська", "Ukrainian" }, { "be", "Беларуская", "Belarusian" },
        { "kk", "Қазақша", "Kazakh" }, { "de", "Deutsch", "German" }, { "fr", "Français", "French" }, { "es", "Español", "Spanish" },
        { "it", "Italiano", "Italian" }, { "pt", "Português", "Portuguese" }, { "pl", "Polski", "Polish" }, { "cs", "Čeština", "Czech" },
        { "tr", "Türkçe", "Turkish" }, { "ja", "日本語", "Japanese" }, { "ko", "한국어", "Korean" }, { "zh", "中文", "Chinese (Simplified)" },
        { "ar", "العربية", "Arabic" }, { "hi", "हिन्दी", "Hindi" }, { "uz", "Oʻzbekcha", "Uzbek" }, { "ka", "ქართული", "Georgian" },
        { "hy", "Հայերեն", "Armenian" }, { "az", "Azərbaycanca", "Azerbaijani" }, { "nl", "Nederlands", "Dutch" }, { "sv", "Svenska", "Swedish" },
        { "fi", "Suomi", "Finnish" }, { "el", "Ελληνικά", "Greek" }, { "he", "עברית", "Hebrew" }, { "vi", "Tiếng Việt", "Vietnamese" },
        { "th", "ไทย", "Thai" }, { "id", "Bahasa Indonesia", "Indonesian" },
    };
    const ScreenTranslate::Language& Target() {
        const std::string code = Config::Value("translate", "lang", Lang::IsEnglish() ? "en" : "ru");
        for (const auto& l : kLanguages) if (code == l.code) return l;
        return kLanguages[0];
    }

    QString Tq(const char* ru) { return QString::fromStdString(Lang::Tr(ru)); }
    QString Q(const std::string& s) { return QString::fromStdString(s); }
    std::string S(const QString& s) { return s.toStdString(); }

    QColor Accent() {
        const Theme::Color c = Theme::Accent(); // каналы 0…255
        return QColor(std::clamp(static_cast<int>(c.r), 0, 255), std::clamp(static_cast<int>(c.g), 0, 255), std::clamp(static_cast<int>(c.b), 0, 255));
    }

    // в главный поток; окно могли закрыть, пока работали в фоне
    template <class W, class F> void OnGui(QPointer<W> w, F&& f) {
        QMetaObject::invokeMethod(qApp, [w, f = std::forward<F>(f)]() mutable { if (w) f(w.data()); }, Qt::QueuedConnection);
    }

    // ---------------------------------------------------------------- снимок экрана
    QScreen* MainScreen() { return QGuiApplication::primaryScreen(); }

    // KWin ScreenShot2: картинка приходит в трубу, описание — ответом
    QImage CaptureKWin(QScreen* screen) {
        int fds[2];
        if (::pipe2(fds, O_CLOEXEC) != 0) return {};
        QByteArray data;
        std::thread reader([fd = fds[0], &data] {
            char buf[1 << 16];
            for (;;) {
                const ssize_t n = ::read(fd, buf, sizeof buf);
                if (n > 0) data.append(buf, static_cast<qsizetype>(n));
                else if (n == 0 || errno != EINTR) break;
            }
            ::close(fd);
        });
        QDBusMessage call = QDBusMessage::createMethodCall(QStringLiteral("org.kde.KWin"), QStringLiteral("/org/kde/KWin/ScreenShot2"),
                                                           QStringLiteral("org.kde.KWin.ScreenShot2"), QStringLiteral("CaptureScreen"));
        QVariantMap options{ { QStringLiteral("native-resolution"), true }, { QStringLiteral("include-cursor"), false } };
        {
            QDBusUnixFileDescriptor pipe(fds[1]); // делает копию
            call << screen->name() << options << QVariant::fromValue(pipe);
        }
        ::close(fds[1]);
        const QDBusMessage reply = QDBusConnection::sessionBus().call(call, QDBus::Block, 8000);
        call = QDBusMessage(); // отпустить копию трубы — иначе чтение не дождётся конца
        reader.join();
        if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty()) {
            Log::Write("снимок экрана: KWin отказал — " + S(reply.errorMessage()));
            return {};
        }
        const QVariantMap meta = qdbus_cast<QVariantMap>(reply.arguments().first());
        const int w = meta.value(QStringLiteral("width")).toInt(), h = meta.value(QStringLiteral("height")).toInt();
        const int stride = meta.value(QStringLiteral("stride")).toInt();
        const auto format = static_cast<QImage::Format>(meta.value(QStringLiteral("format")).toInt());
        if (w <= 0 || h <= 0 || stride < w || data.size() < static_cast<qsizetype>(stride) * h) return {};
        return QImage(reinterpret_cast<const uchar*>(data.constData()), w, h, stride, format).convertToFormat(QImage::Format_RGB32);
    }

    // запасной путь — портал (может спросить разрешение один раз)
    class PortalWaiter : public QObject {
        Q_OBJECT
    public:
        QEventLoop loop;
        uint code = 2;
        QString uri;
    public slots:
        void Response(uint response, const QVariantMap& results) {
            code = response;
            uri = results.value(QStringLiteral("uri")).toString();
            loop.quit();
        }
    };
    QImage CapturePortalAll() {
        QDBusConnection bus = QDBusConnection::sessionBus();
        const QString token = QStringLiteral("zaviria%1").arg(QRandomGenerator::global()->generate());
        const QString sender = bus.baseService().mid(1).replace(QLatin1Char('.'), QLatin1Char('_'));
        const QString path = QStringLiteral("/org/freedesktop/portal/desktop/request/%1/%2").arg(sender, token);
        PortalWaiter waiter;
        bus.connect(QStringLiteral("org.freedesktop.portal.Desktop"), path, QStringLiteral("org.freedesktop.portal.Request"),
                    QStringLiteral("Response"), &waiter, SLOT(Response(uint, QVariantMap)));
        QDBusMessage call = QDBusMessage::createMethodCall(QStringLiteral("org.freedesktop.portal.Desktop"), QStringLiteral("/org/freedesktop/portal/desktop"),
                                                           QStringLiteral("org.freedesktop.portal.Screenshot"), QStringLiteral("Screenshot"));
        call << QString() << QVariantMap{ { QStringLiteral("handle_token"), token }, { QStringLiteral("interactive"), false } };
        const QDBusMessage reply = bus.call(call, QDBus::Block, 5000);
        if (reply.type() != QDBusMessage::ReplyMessage) return {};
        QTimer::singleShot(15000, &waiter.loop, &QEventLoop::quit);
        waiter.loop.exec();
        bus.disconnect(QStringLiteral("org.freedesktop.portal.Desktop"), path, QStringLiteral("org.freedesktop.portal.Request"),
                       QStringLiteral("Response"), &waiter, SLOT(Response(uint, QVariantMap)));
        if (waiter.code != 0 || waiter.uri.isEmpty()) return {};
        const QString file = QUrl(waiter.uri).toLocalFile();
        QImage all(file);
        if (file.startsWith(QDir::tempPath()) || file.contains(QLatin1String("/.cache/"))) QFile::remove(file); // свой временный — не мусорим
        return all;
    }
    // портал даёт все экраны вместе — вырезаем один
    QImage CropScreen(const QImage& all, QScreen* screen) {
        if (all.isNull()) return {};
        QRect virt;
        for (QScreen* s : QGuiApplication::screens()) virt |= s->geometry();
        const double k = virt.width() > 0 ? static_cast<double>(all.width()) / virt.width() : 1.0;
        const QRect g = screen->geometry();
        const QRect part(qRound((g.x() - virt.x()) * k), qRound((g.y() - virt.y()) * k), qRound(g.width() * k), qRound(g.height() * k));
        return all.copy(part.intersected(all.rect())).convertToFormat(QImage::Format_RGB32);
    }

    // снимки всех мониторов (по порядку screens); портал зовём не больше одного раза
    std::vector<QImage> CaptureAll(const QList<QScreen*>& screens) {
        std::vector<QImage> shots;
        QImage portal;
        bool portalTried = false;
        for (QScreen* screen : screens) {
            QImage shot = CaptureKWin(screen);
            if (shot.isNull()) {
                if (!portalTried) { portal = CapturePortalAll(); portalTried = true; }
                shot = CropScreen(portal, screen);
            }
            shots.push_back(std::move(shot));
        }
        return shots;
    }

    // ---------------------------------------------------------------- распознавание текста (tesseract)
    struct OcrLine { QRect r; std::string text; }; // r — в пикселях вырезанной области

    std::mutex g_ocrMutex;
    bool g_installTried = false;
    QString g_langs; // «rus+eng»

    bool HaveTesseract() { return !QStandardPaths::findExecutable(QStringLiteral("tesseract")).isEmpty(); }

    // нет tesseract — ставим сами (Arch: pacman через pkexec, KDE спросит пароль). Один раз за запуск
    bool EnsureTesseract(const std::function<void(const QString&)>& status) {
        std::lock_guard lock(g_ocrMutex);
        if (HaveTesseract()) return true;
        if (g_installTried) return false;
        g_installTried = true;
        if (QStandardPaths::findExecutable(QStringLiteral("pacman")).isEmpty() || QStandardPaths::findExecutable(QStringLiteral("pkexec")).isEmpty()) return false;
        status(Tq("Ставлю распознавание текста (tesseract) — KDE спросит пароль…"));
        Log::Write("распознавание текста: ставлю tesseract");
        QProcess p;
        p.start(QStringLiteral("pkexec"), { QStringLiteral("pacman"), QStringLiteral("-S"), QStringLiteral("--needed"), QStringLiteral("--noconfirm"),
                                            QStringLiteral("tesseract"), QStringLiteral("tesseract-data-eng"), QStringLiteral("tesseract-data-rus") });
        p.waitForFinished(10 * 60 * 1000);
        Log::Write("распознавание текста: установка завершилась, код " + std::to_string(p.exitCode()));
        g_langs.clear();
        return HaveTesseract();
    }

    QString Langs() {
        std::lock_guard lock(g_ocrMutex);
        if (!g_langs.isEmpty()) return g_langs;
        QProcess p;
        p.start(QStringLiteral("tesseract"), { QStringLiteral("--list-langs") });
        p.waitForFinished(10000);
        QStringList have;
        for (const QString& line : QString::fromUtf8(p.readAllStandardOutput()).split(QLatin1Char('\n'))) {
            const QString l = line.trimmed();
            if (!l.isEmpty() && !l.contains(QLatin1Char(' ')) && l != QLatin1String("osd")) have << l;
        }
        QStringList use;
        for (const char* want : { "rus", "eng", "ukr" }) if (have.contains(QLatin1String(want))) use << QLatin1String(want);
        if (use.isEmpty() && !have.isEmpty()) use << have.first();
        g_langs = use.join(QLatin1Char('+'));
        return g_langs;
    }

    // строки с рамками; пусто — текста нет или tesseract не справился
    std::vector<OcrLine> OcrLines(const QImage& crop) {
        std::vector<OcrLine> out;
        if (crop.isNull() || !HaveTesseract()) return out;
        const int scale = crop.height() < 400 ? 2 : 1; // мелкий текст tesseract читает плохо — увеличиваем
        QImage img = crop.convertToFormat(QImage::Format_RGB32);
        img.setDevicePixelRatio(1);
        if (scale > 1) img = img.scaled(img.width() * scale, img.height() * scale, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        QTemporaryFile file(QDir::tempPath() + QStringLiteral("/zaviria-ocr-XXXXXX.png"));
        if (!file.open() || !img.save(&file, "PNG")) return out;
        file.close();
        QStringList args{ file.fileName(), QStringLiteral("stdout") };
        if (const QString langs = Langs(); !langs.isEmpty()) args << QStringLiteral("-l") << langs;
        args << QStringLiteral("tsv");
        QProcess p;
        p.start(QStringLiteral("tesseract"), args);
        if (!p.waitForFinished(60000)) { p.kill(); p.waitForFinished(1000); return out; }
        // уровень 5 — слово; строку собираем по (блок, абзац, строка)
        std::map<std::tuple<int, int, int>, size_t> index;
        const QStringList rows = QString::fromUtf8(p.readAllStandardOutput()).split(QLatin1Char('\n'));
        for (const QString& row : rows) {
            const QStringList c = row.split(QLatin1Char('\t'));
            if (c.size() < 12 || c[0] != QLatin1String("5")) continue;
            const QString word = c[11].trimmed();
            if (word.isEmpty() || c[10].toDouble() < 0) continue;
            const QRect r(c[6].toInt() / scale, c[7].toInt() / scale, std::max(1, c[8].toInt() / scale), std::max(1, c[9].toInt() / scale));
            const auto key = std::make_tuple(c[2].toInt(), c[3].toInt(), c[4].toInt());
            auto it = index.find(key);
            if (it == index.end()) { index[key] = out.size(); out.push_back({ r, S(word) }); }
            else { out[it->second].r |= r; out[it->second].text += " " + S(word); }
        }
        std::erase_if(out, [](const OcrLine& l) { return Text::Trim(l.text).empty(); });
        return out;
    }

    std::string Joined(const std::vector<OcrLine>& lines) {
        std::string text;
        for (const auto& l : lines) text += (text.empty() ? "" : "\n") + l.text;
        return text;
    }

    std::string JpegBase64(const QImage& img) {
        QByteArray bytes;
        QBuffer buf(&bytes);
        buf.open(QIODevice::WriteOnly);
        QImage plain = img;
        plain.setDevicePixelRatio(1);
        plain.save(&buf, "JPG", 88);
        return bytes.toBase64().toStdString();
    }

    // ---------------------------------------------------------------- окно во весь экран (свой монитор) поверх всего
    // открытые окна: выделение — по одному на каждый монитор, результат — одно; новое открытие закрывает старые
    std::vector<QPointer<QWidget>> g_open;

    void CloseOverlays() {
        const auto open = std::move(g_open); // закрытие может снова позвать сюда — работаем с копией
        g_open.clear();
        for (const QPointer<QWidget>& w : open) if (w) w->close();
    }

    void MakeOverlay(QWidget* w, QScreen* screen) {
        if (!screen) screen = MainScreen();
        w->setAttribute(Qt::WA_DeleteOnClose);
        w->setAttribute(Qt::WA_TranslucentBackground);
        w->setWindowFlag(Qt::FramelessWindowHint);
        w->setGeometry(screen->geometry());
        w->winId(); // создать окно, чтобы сделать его слоем поверх экрана до показа
        if (QWindow* win = w->windowHandle()) {
            win->setScreen(screen);
            if (auto* layer = LayerShellQt::Window::get(win)) {
                layer->setLayer(LayerShellQt::Window::LayerOverlay);
                layer->setAnchors(LayerShellQt::Window::Anchors(LayerShellQt::Window::AnchorTop | LayerShellQt::Window::AnchorBottom |
                                                                LayerShellQt::Window::AnchorLeft | LayerShellQt::Window::AnchorRight));
                layer->setExclusiveZone(-1);
                layer->setKeyboardInteractivity(LayerShellQt::Window::KeyboardInteractivityExclusive);
                layer->setScope(QStringLiteral("zaviria-screen"));
                layer->setWantsToBeOnActiveScreen(false);
                layer->setScreen(screen);
            }
        }
        std::erase_if(g_open, [](const QPointer<QWidget>& o) { return o.isNull(); });
        g_open.push_back(w);
    }

    void Pill(QPainter& p, const QRectF& r, const QColor& fill, const QColor& edge) {
        QPainterPath path;
        path.addRoundedRect(r, r.height() / 2, r.height() / 2);
        p.fillPath(path, fill);
        if (edge.alpha()) { p.setPen(QPen(edge, 1)); p.drawPath(path); }
    }

    QFont UiFont(qreal px, QFont::Weight weight = QFont::Normal) {
        QFont f = QApplication::font();
        f.setPixelSize(std::max(1, qRound(px)));
        f.setWeight(weight);
        return f;
    }

    // ---------------------------------------------------------------- перевод на месте строк
    class TranslateView : public QWidget {
    public:
        TranslateView(const QRect& box, QImage crop, QScreen* screen) : box_(box), crop_(std::move(crop)) {
            MakeOverlay(this, screen);
            text_ = Tq("перевожу…");
        }
        void SetStatus(const QString& s) { text_ = s; update(); }
        void SetLines(std::vector<OcrLine> lines) { lines_ = std::move(lines); done_.assign(lines_.size(), QString()); update(); }
        void SetDone(std::vector<QString> done) { done_ = std::move(done); waiting_ = false; text_.clear(); update(); }
        void SetText(const QString& s) { lines_.clear(); done_.clear(); waiting_ = false; text_ = s; update(); }

    protected:
        void paintEvent(QPaintEvent*) override {
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing);
            const QColor accent = Accent();
            const QRectF box = QRectF(box_).adjusted(-0.5, -0.5, 0.5, 0.5);
            for (int i = 6; i >= 1; --i) { // мягкий ореол любимого цвета вокруг переведённой области
                QColor c = accent;
                c.setAlpha(static_cast<int>(70 * std::exp(-i / 2.5)));
                p.setPen(QPen(c, 1.5));
                p.drawRoundedRect(box.adjusted(-i - 1, -i - 1, i + 1, i + 1), 4 + i, 4 + i);
            }
            p.drawImage(QRectF(box_), crop_);
            p.setPen(QPen(accent, 2));
            p.drawRoundedRect(box.adjusted(-1, -1, 1, 1), 4, 4);

            const qreal dpr = crop_.devicePixelRatio();
            for (size_t i = 0; i < lines_.size() && i < done_.size(); ++i) {
                if (done_[i].isEmpty()) continue;
                QRectF r(box_.x() + lines_[i].r.x() / dpr, box_.y() + lines_[i].r.y() / dpr, lines_[i].r.width() / dpr, lines_[i].r.height() / dpr);
                r.adjust(-2, -1, 2, 1);
                const QColor bg = AverageAround(lines_[i].r);
                const QColor ink = qGray(bg.rgb()) > 140 ? QColor(22, 22, 26) : QColor(246, 246, 248);
                qreal size = std::clamp(r.height() * 1.05, 11.0, 40.0); // рамка tesseract — от верха заглавных до низа строчных: шрифт чуть больше её высоты
                QFont f = UiFont(size, QFont::Medium);
                while (size > 10 && QFontMetricsF(f).horizontalAdvance(done_[i]) > r.width()) { size -= 0.5; f = UiFont(size, QFont::Medium); }
                const qreal need = QFontMetricsF(f).horizontalAdvance(done_[i]) + 4;
                if (need > r.width()) r.setRight(std::min<qreal>(box_.right(), r.left() + need)); // длиннее оригинала — тянем вправо, до края области
                p.fillRect(r, bg);
                p.setFont(f);
                p.setPen(ink);
                p.drawText(r, Qt::AlignVCenter | Qt::AlignLeft | Qt::TextSingleLine, QFontMetricsF(f).elidedText(done_[i], Qt::ElideRight, r.width()));
            }

            // подписи: «перевожу…» / сообщение / кнопка «Копировать»
            p.setFont(UiFont(13, QFont::DemiBold));
            const QFontMetricsF fm(p.font());
            if (!text_.isEmpty() && lines_.empty() && !waiting_) { // перевод целиком (строк не нашлось — ответ нейросети) или ошибка
                const qreal w = std::clamp<qreal>(box_.width(), 280, 520);
                QRectF area(0, 0, w - 28, 10000);
                const QRectF need = fm.boundingRect(area, Qt::TextWordWrap, text_);
                QRectF card(box_.left(), box_.bottom() + 10, w, need.height() + 24);
                if (card.bottom() > height() - 8) card.moveBottom(box_.top() - 10);
                if (card.top() < 8) card.moveTop(box_.top() + 8);
                card.moveLeft(std::clamp<qreal>(card.left(), 8, std::max<qreal>(8, width() - card.width() - 8)));
                QPainterPath path;
                path.addRoundedRect(card, 12, 12);
                p.fillPath(path, QColor(20, 20, 24, 238));
                p.setPen(QPen(QColor(255, 255, 255, 30), 1));
                p.drawPath(path);
                p.setPen(QColor(244, 244, 246));
                p.drawText(card.adjusted(14, 12, -14, -12), Qt::TextWordWrap, text_);
                message_ = card;
            } else message_ = QRectF();
            if (waiting_) {
                const QString s = text_.isEmpty() ? Tq("перевожу…") : text_;
                const QRectF r(box_.left(), std::max<qreal>(6, box_.top() - 34), fm.horizontalAdvance(s) + 28, 26);
                Pill(p, r, QColor(18, 18, 22, 220), QColor(255, 255, 255, 30));
                p.setPen(QColor(244, 244, 246));
                p.drawText(r, Qt::AlignCenter, s);
            }
            copy_ = QRectF();
            if (!waiting_ && !CopyText().isEmpty()) {
                const QString s = copied_ ? Tq("Скопировано") : Tq("Копировать");
                const qreal w = fm.horizontalAdvance(s) + 28;
                QRectF r(box_.right() - w, box_.top() - 34, w, 26);
                if (r.top() < 6) { r.moveTop(box_.top() + 6); r.moveRight(box_.right() - 6); }
                copy_ = r;
                Pill(p, r, copied_ ? accent : QColor(18, 18, 22, 225), QColor(255, 255, 255, 40));
                p.setPen(copied_ ? QColor(20, 20, 24) : QColor(244, 244, 246));
                p.drawText(r, Qt::AlignCenter, s);
            }
        }
        void mousePressEvent(QMouseEvent* e) override {
            const QPointF at = e->position();
            if (copy_.contains(at)) { Copy(); return; }
            if (QRectF(box_).contains(at) || message_.contains(at)) return;
            close(); // щелчок мимо
        }
        void keyPressEvent(QKeyEvent* e) override {
            if (e->key() == Qt::Key_Escape) close();
            else if (e->matches(QKeySequence::Copy)) Copy();
        }

    private:
        QString CopyText() const {
            if (lines_.empty()) return text_ == Tq("перевожу…") ? QString() : text_;
            QStringList all;
            for (const auto& d : done_) if (!d.isEmpty()) all << d;
            return all.join(QLatin1Char('\n'));
        }
        void Copy() {
            const QString s = CopyText();
            if (s.isEmpty()) return;
            QGuiApplication::clipboard()->setText(s);
            copied_ = true;
            update();
        }
        QColor AverageAround(const QRect& r) const { // цвет фона вокруг строки — по краям её рамки
            qint64 sr = 0, sg = 0, sb = 0, n = 0;
            auto take = [&](int x, int y) {
                if (x < 0 || y < 0 || x >= crop_.width() || y >= crop_.height()) return;
                const QRgb c = crop_.pixel(x, y);
                sr += qRed(c); sg += qGreen(c); sb += qBlue(c); ++n;
            };
            for (int x = r.left() - 2; x <= r.right() + 2; ++x) { take(x, r.top() - 2); take(x, r.bottom() + 2); }
            for (int y = r.top(); y <= r.bottom(); ++y) { take(r.left() - 3, y); take(r.right() + 3, y); }
            return n ? QColor(static_cast<int>(sr / n), static_cast<int>(sg / n), static_cast<int>(sb / n)) : QColor(32, 32, 32);
        }

        QRect box_;
        QImage crop_;
        std::vector<OcrLine> lines_;
        std::vector<QString> done_;
        QString text_;
        bool waiting_ = true, copied_ = false;
        QRectF copy_, message_;
    };

    void RunTranslate(QPointer<TranslateView> view, QImage crop) {
        std::thread([view, crop = std::move(crop)] {
            const auto status = [view](const QString& s) { OnGui(view, [s](TranslateView* v) { v->SetStatus(s); }); };
            if (!EnsureTesseract(status)) Log::Write("перевод экрана: tesseract не установлен");
            const auto& to = Target();
            std::vector<OcrLine> lines = OcrLines(crop);
            if (!lines.empty()) {
                OnGui(view, [lines](TranslateView* v) { v->SetLines(lines); });
                std::vector<QString> done(lines.size());
                // быстрый перевод (Argos, русский ↔ английский) — по умолчанию; нейросеть — если выбрана или Argos язык не знает
                const bool fast = Config::Value("translate", "engine", "fast") != "ai" || !Ai::Enabled() || !g_app.aiReady;
                bool ok = false;
                if (fast && OfflineTranslate::Supports(to.code) && OfflineTranslate::Installed()) {
                    if (const auto out = OfflineTranslate::Translate(Joined(lines), to.code)) {
                        const QStringList rows = Q(*out).split(QLatin1Char('\n'));
                        for (size_t i = 0; i < done.size() && i < static_cast<size_t>(rows.size()); ++i) done[i] = rows[static_cast<qsizetype>(i)].trimmed();
                        ok = true;
                    }
                }
                if (!ok && Ai::Enabled() && g_app.aiReady) {
                    std::string ask = std::string("Translate each numbered line into ") + to.english +
                                      ". Reply with exactly the same numbers, one per line, format: N| translation. No comments. If a line is already in " + to.english + ", repeat it.\n";
                    for (size_t i = 0; i < lines.size(); ++i) ask += std::to_string(i + 1) + "| " + lines[i].text + "\n";
                    for (const QString& row : Q(Ai::Quiet(ask, "", false)).split(QLatin1Char('\n'))) {
                        const qsizetype bar = row.indexOf(QLatin1Char('|'));
                        if (bar < 0) continue;
                        const int n = row.left(bar).trimmed().toInt();
                        if (n >= 1 && n <= static_cast<int>(done.size())) done[static_cast<size_t>(n - 1)] = row.mid(bar + 1).trimmed();
                    }
                    ok = std::any_of(done.begin(), done.end(), [](const QString& d) { return !d.isEmpty(); });
                }
                if (!ok) {
                    OnGui(view, [](TranslateView* v) {
                        v->SetText(Tq("Перевести не получилось: быстрый перевод не установлен, а нейросеть не запущена. Включи одно из них в настройках."));
                    });
                    return;
                }
                for (size_t i = 0; i < done.size(); ++i) if (done[i].isEmpty()) done[i] = Q(lines[i].text);
                Log::Write("перевод экрана: " + std::to_string(lines.size()) + " строк");
                OnGui(view, [done](TranslateView* v) { v->SetDone(done); });
                return;
            }
            // текста не нашлось: смотрим «глазами» нейросети, если они есть
            std::string answer;
            if (Ai::Enabled() && g_app.aiReady && Ai::CanSee())
                answer = Text::Trim(Ai::Quiet(std::string("Read all text in this image and translate it into ") + to.english +
                                              ". Reply with the translation only, keep line breaks. If there is no text, reply: —", JpegBase64(crop), false));
            const QString msg = !answer.empty() && answer != "—" ? Q(answer)
                              : !HaveTesseract() ? Tq("Не получилось поставить распознавание текста (tesseract). Проверь интернет и попробуй ещё раз.")
                                                 : Tq("Текст не нашёлся. Выдели область поточнее.");
            OnGui(view, [msg](TranslateView* v) { v->SetText(msg); });
        }).detach();
    }

    // ---------------------------------------------------------------- поиск по выделению
    class SearchView : public QWidget {
    public:
        SearchView(const QRect& near, QImage crop, QScreen* screen) : crop_(std::move(crop)), near_(near) {
            MakeOverlay(this, screen);
            const bool light = Theme::Light() || Theme::Paper();
            const QColor bg = light ? QColor(243, 241, 237) : QColor(19, 19, 23), ink = light ? QColor(28, 28, 33) : QColor(242, 242, 244);
            const QColor muted = light ? QColor(110, 108, 112) : QColor(150, 150, 158), accent = Accent();
            card_ = new QFrame(this);
            card_->setObjectName(QStringLiteral("card"));
            card_->setStyleSheet(QStringLiteral(
                "#card { background: %1; border: 1px solid %2; border-radius: 14px; }"
                "QLabel { color: %3; background: transparent; }"
                "QLabel#muted { color: %4; }"
                "QLineEdit { background: %5; color: %3; border: 1px solid %2; border-radius: 9px; padding: 7px 10px; selection-background-color: %6; }"
                "QPushButton { background: %5; color: %3; border: 1px solid %2; border-radius: 9px; padding: 6px 12px; }"
                "QPushButton:hover { border-color: %6; }")
                .arg(bg.name(), light ? QStringLiteral("rgba(0,0,0,0.10)") : QStringLiteral("rgba(255,255,255,0.10)"), ink.name(), muted.name(),
                     light ? QStringLiteral("rgba(255,255,255,0.7)") : QStringLiteral("rgba(255,255,255,0.06)"), accent.name()));
            card_->setFixedWidth(400);
            auto* v = new QVBoxLayout(card_);
            v->setContentsMargins(16, 14, 16, 14);
            v->setSpacing(10);
            auto* head = new QHBoxLayout;
            auto* thumb = new QLabel;
            QImage t = crop_;
            t.setDevicePixelRatio(1);
            const qreal dpr = devicePixelRatioF();
            // миниатюра: выделение по центру, обрезанное до квадрата — широкая полоса текста не превращается в чёрточку
            const int side = std::min(t.width(), t.height());
            const QImage square = t.copy((t.width() - side) / 2, (t.height() - side) / 2, side, side);
            QPixmap pm = QPixmap::fromImage(square.scaled(QSize(44, 44) * dpr, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
            pm.setDevicePixelRatio(dpr);
            thumb->setPixmap(pm);
            thumb->setFixedSize(44, 44);
            thumb->setAlignment(Qt::AlignCenter);
            head->addWidget(thumb);
            title_ = new QLabel(Tq("Что это"));
            title_->setFont(UiFont(15, QFont::DemiBold));
            head->addWidget(title_, 1);
            auto* closeBtn = new QPushButton(QStringLiteral("✕"));
            closeBtn->setFixedWidth(36);
            connect(closeBtn, &QPushButton::clicked, this, &QWidget::close);
            head->addWidget(closeBtn);
            v->addLayout(head);
            answer_ = new QLabel;
            answer_->setWordWrap(true);
            answer_->setTextInteractionFlags(Qt::TextSelectableByMouse);
            answer_->setFont(UiFont(14));
            answer_->hide();
            v->addWidget(answer_);
            results_ = new QLabel;
            results_->setWordWrap(true);
            results_->setTextFormat(Qt::RichText);
            results_->setFont(UiFont(13));
            results_->hide();
            connect(results_, &QLabel::linkActivated, this, [this](const QString& url) { Desktop::Open(url.toStdWString()); close(); });
            v->addWidget(results_);
            status_ = new QLabel(Tq("читаю, что выделено…"));
            status_->setObjectName(QStringLiteral("muted"));
            status_->setWordWrap(true);
            status_->setFont(UiFont(13));
            v->addWidget(status_);
            auto* images = new QHBoxLayout;
            auto* hint = new QLabel(Tq("Картинкой:"));
            hint->setObjectName(QStringLiteral("muted"));
            images->addWidget(hint);
            auto imageSearch = [this](const char* url) { // картинка — в буфер обмена, на сайте её вставляют Ctrl+V
                QImage plain = crop_;
                plain.setDevicePixelRatio(1);
                QGuiApplication::clipboard()->setImage(plain);
                Desktop::Open(Text::ToWide(url));
                close();
            };
            auto* yandex = new QPushButton(Tq("Яндекс"));
            connect(yandex, &QPushButton::clicked, this, [imageSearch] { imageSearch("https://ya.ru/images/"); });
            auto* google = new QPushButton(QStringLiteral("Google"));
            connect(google, &QPushButton::clicked, this, [imageSearch] { imageSearch("https://images.google.com/"); });
            images->addWidget(yandex);
            images->addWidget(google);
            images->addStretch(1);
            v->addLayout(images);
            question_ = new QLineEdit;
            question_->setPlaceholderText(Tq("Спроси про выделенное… (Enter)"));
            question_->setFont(UiFont(14));
            connect(question_, &QLineEdit::returnPressed, this, [this] { Ask(); });
            v->addWidget(question_);
            Place();
        }

        void SetAnalysis(const QString& what, const QString& query, std::vector<WebSearch::Result> exact, std::vector<WebSearch::Result> similar, const QString& status) {
            query_ = query;
            if (!what.isEmpty()) { answer_->setText(what); answer_->show(); }
            ShowResults(exact, similar);
            status_->setText(status);
            status_->setVisible(!status.isEmpty());
            Place();
        }
        void SetOcr(const std::string& ocr) { ocr_ = ocr; status_->setText(Tq("ищу похожее…")); }
        void SetAnswer(const QString& answer, const std::vector<WebSearch::Result>& found) {
            busy_ = false;
            answer_->setText(answer);
            answer_->setVisible(!answer.isEmpty());
            if (!found.empty()) ShowResults({}, found);
            status_->setText(answer.isEmpty() && found.empty() ? Tq("Ответа не нашлось.") : QString());
            status_->setVisible(!status_->text().isEmpty());
            Place();
        }
        void Status(const QString& s) { status_->setText(s); status_->setVisible(!s.isEmpty()); Place(); }
        void ShowLater() { show(); question_->setFocus(); }

        QImage crop_;

    protected:
        void paintEvent(QPaintEvent*) override {
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing);
            QColor c = Accent();
            c.setAlpha(200);
            p.setPen(QPen(c, 2));
            p.drawRoundedRect(QRectF(near_).adjusted(-1, -1, 1, 1), 4, 4); // где было выделение
        }
        void mousePressEvent(QMouseEvent* e) override { if (!card_->geometry().contains(e->position().toPoint())) close(); }
        void keyPressEvent(QKeyEvent* e) override { if (e->key() == Qt::Key_Escape) close(); }

    private:
        void ShowResults(const std::vector<WebSearch::Result>& exact, const std::vector<WebSearch::Result>& similar) {
            auto esc = [](const std::string& s) { return Q(s).toHtmlEscaped(); };
            const QString accent = Accent().name();
            QString html;
            auto list = [&](const QString& head, const std::vector<WebSearch::Result>& items) {
                if (items.empty()) return;
                html += QStringLiteral("<p style='margin:6px 0 2px 0; font-weight:600;'>%1</p>").arg(head);
                for (const auto& r : items)
                    html += QStringLiteral("<p style='margin:4px 0;'><a href='%1' style='color:%2; text-decoration:none;'>%3</a> <span style='opacity:0.6;'>· %4</span>%5</p>")
                                .arg(Q(r.url).toHtmlEscaped(), accent, esc(r.title), esc(r.site),
                                     r.snippet.empty() ? QString() : QStringLiteral("<br><span style='opacity:0.75;'>%1</span>").arg(Q(r.snippet).left(160).toHtmlEscaped()));
            };
            list(Tq("Точно такое"), exact);
            list(Tq("Похожее"), similar);
            results_->setText(html);
            results_->setVisible(!html.isEmpty());
        }
        void Ask();
        void Place() { // карточка рядом с выделением: справа, иначе слева, иначе под ним
            card_->adjustSize();
            const QSize s = card_->size();
            const int gap = 14;
            QPoint at(near_.right() + gap, near_.top());
            if (at.x() + s.width() > width() - 8) at.setX(near_.left() - gap - s.width());
            if (at.x() < 8) at = QPoint(near_.left(), near_.bottom() + gap);
            at.setX(std::clamp(at.x(), 8, std::max(8, width() - s.width() - 8)));
            at.setY(std::clamp(at.y(), 8, std::max(8, height() - s.height() - 8)));
            card_->move(at);
        }

        QRect near_;
        QFrame* card_ = nullptr;
        QLabel *title_ = nullptr, *answer_ = nullptr, *results_ = nullptr, *status_ = nullptr;
        QLineEdit* question_ = nullptr;
        QString query_;
        std::string ocr_;
        bool busy_ = false;
    };

    bool AiReady() { return Ai::Enabled() && (g_app.aiReady || Ai::CloudOn()); }

    void Analyze(QPointer<SearchView> view, QImage crop) {
        std::thread([view, crop = std::move(crop)] {
            EnsureTesseract([view](const QString& s) { OnGui(view, [s](SearchView* v) { v->Status(s); }); });
            const std::string ocr = Joined(OcrLines(crop));
            OnGui(view, [ocr](SearchView* v) { v->SetOcr(ocr); });
            std::string query = WebSearch::QueryFromText(ocr, 10), what;
            if (AiReady() && Ai::CanSee()) { // «глаза» модели: что на картинке и как это искать
                const std::string lang = Lang::IsEnglish() ? "in English" : "по-русски";
                const std::string json = Ai::Quiet("Look at this fragment of the screen. Reply ONLY with JSON: {\"what\": \"what it is, 1-2 short sentences " + lang +
                                                   "\", \"query\": \"the best web search query to find exactly this, 2-7 words\"}" +
                                                   (ocr.empty() ? std::string() : "\nText on it (OCR): " + ocr.substr(0, 600)), JpegBase64(crop), false);
                const auto whats = Json::FindStrings(json, "what", 1), queries = Json::FindStrings(json, "query", 1);
                if (!whats.empty()) what = Text::Trim(whats[0]);
                if (!queries.empty() && !Text::Trim(queries[0]).empty()) query = Text::Trim(queries[0]);
                else if (what.empty() && !Text::Trim(json).empty() && json.find('{') == std::string::npos) what = Text::Trim(json);
            }
            std::vector<WebSearch::Result> exact, similar;
            const std::string phrase = WebSearch::QueryFromText(ocr, 8);
            if (!phrase.empty() && phrase.find(' ') != std::string::npos) exact = WebSearch::Find("\"" + phrase + "\"", 3);
            if (!query.empty()) similar = WebSearch::Find(query, 8);
            std::erase_if(similar, [&](const WebSearch::Result& r) { return std::any_of(exact.begin(), exact.end(), [&](const WebSearch::Result& e) { return e.url == r.url; }); });
            if (similar.size() > 5) similar.resize(5);
            const QString status = query.empty() ? Tq("Текста здесь нет, а нейросеть с «глазами» не подключена — поищи картинкой.")
                                 : exact.empty() && similar.empty() ? Tq("Интернет ничего не нашёл — попробуй картинкой или задай вопрос.") : QString();
            Log::Write("поиск по выделению: текст " + std::to_string(ocr.size()) + " байт, найдено " + std::to_string(exact.size() + similar.size()));
            OnGui(view, [what = Q(what), query = Q(query), exact, similar, status](SearchView* v) { v->SetAnalysis(what, query, exact, similar, status); });
        }).detach();
    }

    void SearchView::Ask() {
        const std::string question = Text::Trim(S(question_->text()));
        if (question.empty() || busy_) return;
        busy_ = true;
        status_->setText(Tq(AiReady() ? "думаю…" : "ищу ответ в интернете…"));
        status_->show();
        Place();
        QPointer<SearchView> self(this);
        std::thread([self, question, ocr = ocr_, query = S(query_), crop = crop_] {
            std::string answer;
            std::vector<WebSearch::Result> found;
            if (AiReady()) {
                const std::string lang = Lang::IsEnglish() ? "in English" : "по-русски";
                answer = Text::Trim(Ai::Quiet("The user selected a fragment of the screen and asks about it: " + question +
                                              (ocr.empty() ? std::string() : "\nText on the fragment (OCR): " + ocr.substr(0, 1500)) +
                                              "\nAnswer " + lang + ", briefly (1-4 sentences), no markdown.", Ai::CanSee() ? JpegBase64(crop) : std::string(), false));
            }
            if (answer.empty()) { // без нейросети (или она не ответила) — отвечает поиск
                found = WebSearch::Find(Text::Trim(question + " " + query), 6);
                if (!found.empty() && !found[0].snippet.empty()) answer = found[0].snippet + " — " + found[0].site;
            }
            OnGui(self, [answer = Q(answer), found](SearchView* v) { v->SetAnswer(answer, found); });
        }).detach();
    }

    // ---------------------------------------------------------------- выделение области
    enum class Mode { Translate, Search, Shot };

    class SelectView : public QWidget {
    public:
        SelectView(QImage shot, Mode mode, QScreen* screen) : shot_(std::move(shot)), mode_(mode), screen_(screen) {
            MakeOverlay(this, screen);
            setCursor(Qt::CrossCursor);
            dpr_ = width() > 0 ? static_cast<qreal>(shot_.width()) / width() : 1.0;
            shot_.setDevicePixelRatio(dpr_);
            dim_ = shot_.copy();
            for (int y = 0; y < dim_.height(); ++y) { // затемнить с лёгким оттенком — экран «замер»
                auto* row = reinterpret_cast<QRgb*>(dim_.scanLine(y));
                for (int x = 0; x < dim_.width(); ++x) {
                    const QRgb p = row[x];
                    row[x] = qRgb(std::min(255, qRed(p) * 45 / 100 + 12), std::min(255, qGreen(p) * 42 / 100 + 6), std::min(255, qBlue(p) * 45 / 100 + 14));
                }
            }
            dim_.setDevicePixelRatio(dpr_);
        }

    protected:
        void paintEvent(QPaintEvent*) override {
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing);
            const QRectF full(rect());
            p.drawImage(full, dim_);
            const QColor accent = Accent();
            const QRectF r = Selection();
            if (dragging_ && r.width() > 1 && r.height() > 1) {
                p.drawImage(r, shot_, QRectF(r.x() * dpr_, r.y() * dpr_, r.width() * dpr_, r.height() * dpr_));
                for (int i = 10; i >= 2; --i) { // ореол любимого цвета быстро тает наружу
                    QColor c = accent;
                    c.setAlpha(static_cast<int>(105 * std::exp(-(i - 1) / 3.0)));
                    p.setPen(QPen(c, 1.2));
                    p.drawRoundedRect(r.adjusted(-i, -i, i, i), i, i);
                }
                p.setPen(QPen(accent, 1.5));
                p.drawRect(r.adjusted(-0.75, -0.75, 0.75, 0.75));
                const qreal len = std::min({ 18.0, r.width() / 3 + 2, r.height() / 3 + 2 }); // белые уголки — за что «держится» выделение
                p.setPen(QPen(Qt::white, 3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                const qreal L = r.left() - 1, T = r.top() - 1, R = r.right() + 1, B = r.bottom() + 1;
                for (const auto& [x, y, dx, dy] : { std::tuple{ L, T, 1.0, 1.0 }, std::tuple{ R, T, -1.0, 1.0 }, std::tuple{ L, B, 1.0, -1.0 }, std::tuple{ R, B, -1.0, -1.0 } }) {
                    const QPointF pts[3] = { { x, y + dy * len }, { x, y }, { x + dx * len, y } };
                    p.drawPolyline(pts, 3);
                }
                // размер в пикселях — плашка под выделением (нет места — над ним)
                const QString label = QStringLiteral("%1 × %2").arg(qRound(r.width() * dpr_)).arg(qRound(r.height() * dpr_));
                p.setFont(UiFont(13, QFont::DemiBold));
                const qreal lw = QFontMetricsF(p.font()).horizontalAdvance(label) + 22, lh = 26;
                qreal ly = r.bottom() + 12;
                if (ly + lh > height() - 4) ly = r.top() - lh - 12;
                if (ly < 4) ly = r.bottom() - lh - 10;
                const QRectF box(std::clamp(r.center().x() - lw / 2, 4.0, std::max(4.0, width() - lw - 4)), ly, lw, lh);
                Pill(p, box, QColor(18, 18, 22, 200), QColor(255, 255, 255, 30));
                p.setPen(QColor(242, 242, 244));
                p.drawText(box, Qt::AlignCenter, label);
            } else if (!dragging_) {
                const QString hint = Tq(mode_ == Mode::Shot ? "Выдели область для снимка · Esc — отмена"
                                        : mode_ == Mode::Search ? "Выдели мышкой то, что найти · Esc — отмена"
                                                                : "Выдели мышкой текст, который перевести · Esc — отмена");
                p.setFont(UiFont(17, QFont::DemiBold));
                const qreal pw = QFontMetricsF(p.font()).horizontalAdvance(hint) + 64, ph = 46;
                const QRectF box((width() - pw) / 2, 40, pw, ph);
                for (int k = 3; k >= 1; --k) Pill(p, box.adjusted(-k * 3, -k * 2 + 6, k * 3, k * 2 + 6), QColor(0, 0, 0, 26), QColor(0, 0, 0, 0));
                Pill(p, box, QColor(18, 18, 22, 210), QColor(255, 255, 255, 36));
                Pill(p, QRectF(box.left() + 20, box.center().y() - 4, 8, 8), accent, QColor(255, 255, 255, 90)); // точка любимого цвета — «готова»
                p.setPen(QColor(242, 242, 244));
                p.drawText(box.adjusted(22, 0, 0, 0), Qt::AlignCenter, hint);
            }
        }
        void mousePressEvent(QMouseEvent* e) override {
            if (e->button() == Qt::RightButton) { CloseOverlays(); return; }
            if (e->button() != Qt::LeftButton) return;
            from_ = to_ = e->position();
            dragging_ = true;
            update();
        }
        void mouseMoveEvent(QMouseEvent* e) override { if (dragging_) { to_ = e->position(); update(); } }
        void mouseReleaseEvent(QMouseEvent* e) override {
            if (!dragging_ || e->button() != Qt::LeftButton) return;
            dragging_ = false;
            to_ = e->position();
            const QRectF r = Selection();
            const QRect px = QRect(QPoint(qRound(r.left() * dpr_), qRound(r.top() * dpr_)), QPoint(qRound(r.right() * dpr_) - 1, qRound(r.bottom() * dpr_) - 1))
                                 .intersected(QRect(QPoint(0, 0), shot_.size()));
            if (px.width() < 8 || px.height() < 8) { CloseOverlays(); return; } // просто щёлкнули — ничего
            QImage crop = shot_.copy(px);
            crop.setDevicePixelRatio(dpr_);
            const QRect box = r.toAlignedRect();
            if (mode_ == Mode::Shot) {
                QImage plain = crop;
                plain.setDevicePixelRatio(1);
                QGuiApplication::clipboard()->setImage(plain); // пока окно в фокусе — Wayland разрешает менять буфер обмена
                Log::Write("снимок области: " + std::to_string(px.width()) + "×" + std::to_string(px.height()) + " в буфере обмена");
                CloseOverlays();
                return;
            }
            QScreen* screen = screen_; // this закроется вместе с остальными выделениями
            CloseOverlays();
            if (mode_ == Mode::Search) {
                QPointer<SearchView> view = new SearchView(box, crop, screen);
                view->ShowLater();
                Analyze(view, crop);
            } else {
                QPointer<TranslateView> view = new TranslateView(box, crop, screen);
                view->show();
                RunTranslate(view, crop);
            }
        }
        void keyPressEvent(QKeyEvent* e) override { if (e->key() == Qt::Key_Escape) CloseOverlays(); }

    private:
        QRectF Selection() const { return QRectF(from_, to_).normalized(); }

        QImage shot_, dim_;
        Mode mode_;
        QPointer<QScreen> screen_;
        qreal dpr_ = 1;
        QPointF from_, to_;
        bool dragging_ = false;
    };

    void Begin(Mode mode) {
        QMetaObject::invokeMethod(qApp, [mode] {
            CloseOverlays();
            if (mode == Mode::Search && Ai::Enabled() && Ai::CanSee()) Ai::Prewarm();
            const bool aiEngine = Config::Value("translate", "engine", "fast") == "ai";
            // пока выделяют — модель уже грузится (и когда быстрого перевода нет: тогда переводит она)
            if (mode == Mode::Translate && (aiEngine || !OfflineTranslate::Installed()) && Ai::Enabled()) Ai::Prewarm();
            if (mode == Mode::Translate && (!aiEngine || !Ai::Enabled() || !g_app.aiReady)) OfflineTranslate::Prewarm();
            // выделение на каждом мониторе: Wayland не говорит, где мышь, — выделяй, где нужно
            const QList<QScreen*> screens = QGuiApplication::screens();
            std::vector<QImage> shots = CaptureAll(screens);
            bool any = false;
            for (qsizetype i = 0; i < screens.size(); ++i) {
                if (shots[static_cast<size_t>(i)].isNull()) continue;
                (new SelectView(std::move(shots[static_cast<size_t>(i)]), mode, screens[i]))->show();
                any = true;
            }
            if (!any) {
                Log::Write("снимок экрана: не получилось ни через KWin, ни через портал");
                Desktop::Notify(Lang::Tr("Не получилось снять экран"), Lang::Tr("KDE не дал снимок. Перезайди в систему и попробуй снова."));
                return;
            }
        }, Qt::QueuedConnection);
    }

    // ---------------------------------------------------------------- сочетания
    void PressedTranslate() { ScreenTranslate::Run(); }
    void PressedSearch() { ScreenTranslate::RunSearch(); }
    void PressedShot() { ScreenTranslate::RunShot(); }

    void Register() {
        const bool translate = Config::Value("translate", "enabled", "1") == "1", search = Config::Value("search", "enabled", "1") == "1";
        const bool shot = Config::Value("screenshot", "chord", "1") == "1";
        ShimGlobalShortcut("screen-translate", Text::ToWide(Lang::Tr("Перевести с экрана")), translate ? Config::Value("translate", "hotkey", "2|k|84") : "", PressedTranslate);
        ShimGlobalShortcut("screen-search", Text::ToWide(Lang::Tr("Поиск по выделению")), search ? Config::Value("search", "hotkey", ScreenTranslate::kSearchHotkeyDefault) : "", PressedSearch);
        ShimGlobalShortcut("screen-shot", Text::ToWide(Lang::Tr("Снимок области")), shot ? Config::Value("screenshot", "hotkey", ScreenTranslate::kShotHotkeyDefault) : "", PressedShot);
    }
}

void ScreenTranslate::Start() { Register(); }
void ScreenTranslate::Reload() { Register(); }
void ScreenTranslate::Run() { Begin(Mode::Translate); }
void ScreenTranslate::RunShot() { Begin(Mode::Shot); }
void ScreenTranslate::RunSearch() { Begin(Mode::Search); }

std::string ScreenTranslate::Recognize(const std::vector<uint32_t>& px, int w, int h) {
    if (w <= 0 || h <= 0 || px.size() < static_cast<size_t>(w) * h) return {};
    const QImage img(reinterpret_cast<const uchar*>(px.data()), w, h, w * 4, QImage::Format_RGB32);
    return Joined(OcrLines(img.copy()));
}

const ScreenTranslate::Language* ScreenTranslate::Languages(int& count) {
    count = static_cast<int>(std::size(kLanguages));
    return kLanguages;
}

#include "ScreenTranslate.moc"
