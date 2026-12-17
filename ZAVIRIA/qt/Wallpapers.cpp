#include "Wallpapers.h"

#include "TextUtils.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QBuffer>
#include <QFileInfo>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSettings>
#include <QUrl>

#ifdef _WIN32
#include <windows.h>
#include <shobjidl.h>
#else
#include <QFileDialog>
#endif

#include <algorithm>
#include <cstring>
#include <string>

namespace {
    constexpr const char* kWorkshopApp = "431960"; // Wallpaper Engine в Steam

    QStringList SteamLibraries() {
        QStringList out;
#ifdef _WIN32
        const QSettings reg("HKEY_CURRENT_USER\\Software\\Valve\\Steam", QSettings::NativeFormat);
        const QString steam = QDir::fromNativeSeparators(reg.value("SteamPath").toString());
#else // обычная установка и Flatpak
        QString steam;
        for (const QString& dir : { QDir::homePath() + "/.local/share/Steam", QDir::homePath() + "/.steam/steam",
                                    QDir::homePath() + "/.var/app/com.valvesoftware.Steam/.local/share/Steam" })
            if (QFileInfo::exists(dir + "/steamapps")) { steam = QFileInfo(dir).canonicalFilePath(); break; }
#endif
        if (steam.isEmpty()) return out;
        out << steam;
        QFile vdf(steam + "/steamapps/libraryfolders.vdf");
        if (vdf.size() < (1 << 20) && vdf.open(QIODevice::ReadOnly)) {
            static const QRegularExpression path(R"re("path"\s+"([^"]+)")re");
            for (auto m = path.globalMatch(QString::fromUtf8(vdf.readAll())); m.hasNext();) {
                QString p = m.next().captured(1);
                p.replace("\\\\", "\\");
                p = QDir::fromNativeSeparators(p);
                if (!out.contains(p, Qt::CaseInsensitive)) out << p;
            }
        }
        return out;
    }

    QStringList WallpaperFolders() {
        QStringList roots, out;
        for (const QString& lib : SteamLibraries()) {
            roots << lib + "/steamapps/workshop/content/" + kWorkshopApp;
            roots << lib + "/steamapps/common/wallpaper_engine/projects/myprojects";
        }
        for (const QString& root : roots)
            for (const QFileInfo& d : QDir(root).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
                if (QFileInfo::exists(d.filePath() + "/project.json")) out << d.filePath();
        return out;
    }

    QJsonObject Project(const QString& folder) {
        QFile f(folder + "/project.json");
        if (f.size() > (4 << 20) || !f.open(QIODevice::ReadOnly)) return {};
        return QJsonDocument::fromJson(f.readAll()).object();
    }

    QString KindOfFile(const QString& file) {
        const QString ext = QFileInfo(file).suffix().toLower();
        if (ext == "gif") return "gif";
        if (QStringList{ "png", "jpg", "jpeg", "bmp", "webp" }.contains(ext)) return "image";
        if (QStringList{ "mp4", "webm", "mkv", "mov", "avi", "wmv", "m4v" }.contains(ext)) return "video";
        return {};
    }

    // ---- scene.pkg: PKGV-архив; в нём .tex (TEXV/TEXI/TEXB), у больших картинок внутри лежит готовый PNG/JPG
    struct Reader {
        const QByteArray& b;
        qsizetype at = 0;
        bool ok = true;
        quint32 U32() {
            if (at < 0 || at + 4 > b.size()) { ok = false; return 0; }
            quint32 v;
            std::memcpy(&v, b.constData() + at, 4);
            at += 4;
            return v;
        }
        QByteArray Bytes(qsizetype n) {
            if (n < 0 || at + n > b.size()) { ok = false; return {}; }
            QByteArray v = b.mid(at, n);
            at += n;
            return v;
        }
        QByteArray CStr() {
            const qsizetype end = b.indexOf('\0', at);
            if (end < 0 || end - at > 64) { ok = false; return {}; }
            QByteArray v = b.mid(at, end - at);
            at = end + 1;
            return v;
        }
    };

    struct Picked { QByteArray data; qint64 area = 0; };

    // LZ4 (блок без рамки) — так Wallpaper Engine сжимает пиксели текстур
    QByteArray Lz4(const QByteArray& in, qsizetype outSize) {
        if (outSize <= 0 || outSize > (256 << 20)) return {};
        QByteArray out(outSize, Qt::Uninitialized);
        const auto* src = reinterpret_cast<const unsigned char*>(in.constData());
        auto* dst = reinterpret_cast<unsigned char*>(out.data());
        qsizetype ip = 0, op = 0;
        const qsizetype n = in.size();
        while (ip < n) {
            const unsigned token = src[ip++];
            qsizetype lit = token >> 4;
            if (lit == 15) for (unsigned char b = 255; b == 255 && ip < n;) { b = src[ip++]; lit += b; }
            if (ip + lit > n || op + lit > outSize) return {};
            std::memcpy(dst + op, src + ip, static_cast<size_t>(lit));
            ip += lit; op += lit;
            if (ip >= n) break; // последний кусок — только буквы
            if (ip + 2 > n) return {};
            const qsizetype offset = src[ip] | (src[ip + 1] << 8);
            ip += 2;
            qsizetype len = (token & 15) + 4;
            if ((token & 15) == 15) for (unsigned char b = 255; b == 255 && ip < n;) { b = src[ip++]; len += b; }
            if (offset == 0 || offset > op || op + len > outSize) return {};
            for (qsizetype k = 0; k < len; ++k, ++op) dst[op] = dst[op - offset]; // перекрытие допустимо — побайтно
        }
        return op == outSize ? out : QByteArray();
    }

    // DXT1/3/5 → RGBA. Блок 4×4: цвета 565 и индексы; у DXT3/5 перед ним альфа
    void Dxt(const unsigned char* src, qsizetype size, int w, int h, int kind, QImage& img) {
        const int bw = (w + 3) / 4, bh = (h + 3) / 4, blockBytes = kind == 1 ? 8 : 16;
        if (static_cast<qint64>(bw) * bh * blockBytes > size) return;
        const auto c565 = [](unsigned v, int ch) { const unsigned r = (v >> 11) & 31, g = (v >> 5) & 63, b = v & 31;
                                                   return ch == 0 ? (r << 3 | r >> 2) : ch == 1 ? (g << 2 | g >> 4) : (b << 3 | b >> 2); };
        for (int by = 0; by < bh; ++by)
            for (int bx = 0; bx < bw; ++bx) {
                const unsigned char* b = src + (static_cast<qsizetype>(by) * bw + bx) * blockBytes;
                unsigned alpha[16];
                if (kind == 3) for (int k = 0; k < 16; ++k) { const unsigned v = (b[k / 2] >> ((k & 1) * 4)) & 15; alpha[k] = v * 17; }
                else if (kind == 5) {
                    unsigned a[8] = { b[0], b[1] };
                    if (a[0] > a[1]) for (int k = 1; k < 7; ++k) a[k + 1] = ((7 - k) * a[0] + k * a[1]) / 7;
                    else { for (int k = 1; k < 5; ++k) a[k + 1] = ((5 - k) * a[0] + k * a[1]) / 5; a[6] = 0; a[7] = 255; }
                    quint64 bits = 0;
                    for (int k = 0; k < 6; ++k) bits |= static_cast<quint64>(b[2 + k]) << (8 * k);
                    for (int k = 0; k < 16; ++k) alpha[k] = a[(bits >> (3 * k)) & 7];
                } else for (unsigned& v : alpha) v = 255;
                const unsigned char* c = kind == 1 ? b : b + 8;
                const unsigned c0 = c[0] | c[1] << 8, c1 = c[2] | c[3] << 8;
                unsigned pal[4][4];
                for (int ch = 0; ch < 3; ++ch) {
                    pal[0][ch] = c565(c0, ch); pal[1][ch] = c565(c1, ch);
                    if (c0 > c1 || kind != 1) { pal[2][ch] = (2 * pal[0][ch] + pal[1][ch]) / 3; pal[3][ch] = (pal[0][ch] + 2 * pal[1][ch]) / 3; }
                    else { pal[2][ch] = (pal[0][ch] + pal[1][ch]) / 2; pal[3][ch] = 0; }
                }
                pal[0][3] = pal[1][3] = pal[2][3] = 255;
                pal[3][3] = kind == 1 && c0 <= c1 ? 0 : 255;
                const quint32 idx = c[4] | c[5] << 8 | c[6] << 16 | static_cast<quint32>(c[7]) << 24;
                for (int k = 0; k < 16; ++k) {
                    const int x = bx * 4 + (k & 3), y = by * 4 + (k >> 2);
                    if (x >= w || y >= h) continue;
                    const unsigned* p = pal[(idx >> (2 * k)) & 3];
                    const unsigned a = kind == 1 ? p[3] : alpha[k];
                    reinterpret_cast<QRgb*>(img.scanLine(y))[x] = qRgba(static_cast<int>(p[0]), static_cast<int>(p[1]), static_cast<int>(p[2]), static_cast<int>(a));
                }
            }
    }

    // картинка внутри .tex: готовый PNG/JPG/MP4 как есть, а «сырые» пиксели (RGBA, R8, RG88, DXT1/3/5, сжатые LZ4) — в PNG
    QByteArray TexImage(const QByteArray& tex, qint64& area) {
        Reader r{ tex };
        if (!r.CStr().startsWith("TEXV") || !r.CStr().startsWith("TEXI")) return {};
        const quint32 format = r.U32();
        r.U32(); r.U32(); r.U32();  // флаги, размер текстуры
        const qint64 w = static_cast<qint32>(r.U32()), h = static_cast<qint32>(r.U32());
        r.U32();
        const QByteArray ver = r.CStr();
        if (!r.ok || !ver.startsWith("TEXB")) return {};
        const qint32 images = static_cast<qint32>(r.U32());
        qint32 freeImage = -1;
        if (ver == "TEXB0003" || ver == "TEXB0004") freeImage = static_cast<qint32>(r.U32());
        if (ver == "TEXB0004") r.U32();
        if (!r.ok || images < 1) return {};
        r.U32();                   // мип-уровней
        const qint64 mw = static_cast<qint32>(r.U32()), mh = static_cast<qint32>(r.U32()); // первый (самый большой) уровень
        bool lz4 = false;
        qint64 unpacked = 0;
        if (ver != "TEXB0001") { lz4 = r.U32() != 0; unpacked = static_cast<qint32>(r.U32()); }
        const qint32 size = static_cast<qint32>(r.U32());
        QByteArray data = r.Bytes(size);
        if (!r.ok || data.size() < 16) return {};
        if (lz4) { data = Lz4(data, unpacked); if (data.isEmpty()) return {}; }
        const bool png = data.startsWith("\x89PNG"), jpg = data.startsWith("\xFF\xD8"), mp4 = data.mid(4, 4) == "ftyp"; // TEXB0004 бывает с видео внутри
        if (freeImage >= 0 || png || jpg || mp4) {
            if (!png && !jpg && !mp4) return {};
            area = w * h;
            return data;
        }
        // сырые пиксели: RGBA8888 = 0, DXT5 = 4, DXT3 = 6, DXT1 = 7, RG88 = 8, R8 = 9
        if (mw < 16 || mh < 16 || mw > 16384 || mh > 16384) return {};
        QImage img(static_cast<int>(mw), static_cast<int>(mh), QImage::Format_ARGB32);
        img.fill(Qt::transparent);
        const auto* px = reinterpret_cast<const unsigned char*>(data.constData());
        const qint64 count = mw * mh;
        if (format == 0 && data.size() >= count * 4)
            for (qint64 i = 0; i < count; ++i) reinterpret_cast<QRgb*>(img.bits())[i] = qRgba(px[i * 4], px[i * 4 + 1], px[i * 4 + 2], px[i * 4 + 3]);
        else if (format == 9 && data.size() >= count)
            for (qint64 i = 0; i < count; ++i) reinterpret_cast<QRgb*>(img.bits())[i] = qRgb(px[i], px[i], px[i]);
        else if (format == 8 && data.size() >= count * 2)
            for (qint64 i = 0; i < count; ++i) reinterpret_cast<QRgb*>(img.bits())[i] = qRgba(px[i * 2], px[i * 2], px[i * 2], px[i * 2 + 1]);
        else if (format == 4 || format == 6 || format == 7) Dxt(px, data.size(), static_cast<int>(mw), static_cast<int>(mh), format == 7 ? 1 : format == 6 ? 3 : 5, img);
        else return {};
        if (w > 0 && h > 0 && w <= mw && h <= mh) img = img.copy(0, 0, static_cast<int>(w), static_cast<int>(h)); // текстура бывает больше картинки (степень двойки)
        QByteArray out;
        QBuffer buf(&out);
        buf.open(QIODevice::WriteOnly);
        if (!img.save(&buf, "PNG")) return {};
        area = img.width() * static_cast<qint64>(img.height());
        return out;
    }

    QByteArray SceneImage(const QString& pkgPath) {
        QFile f(pkgPath);
        if (f.size() > (512ll << 20) || !f.open(QIODevice::ReadOnly)) return {};
        const QByteArray b = f.readAll();
        Reader r{ b };
        const quint32 verLen = r.U32();
        if (verLen > 32 || !r.Bytes(verLen).startsWith("PKGV")) return {};
        const quint32 count = r.U32();
        if (!r.ok || count > 100000) return {};
        struct Entry { QString name; quint32 off, size; };
        QList<Entry> entries;
        for (quint32 i = 0; i < count && r.ok; ++i) {
            const quint32 n = r.U32();
            if (n > 4096) return {};
            const QString name = QString::fromUtf8(r.Bytes(n));
            const quint32 off = r.U32(), size = r.U32();
            entries.push_back({ name, off, size });
        }
        if (!r.ok) return {};
        const qsizetype base = r.at;
        Picked best;
        for (const Entry& e : entries) {
            const QString low = e.name.toLower();
            if (!low.endsWith(".tex") || low.contains("mask") || low.contains("effects/") || low.contains("presets/") || low.contains("particle")) continue;
            if (base + static_cast<qint64>(e.off) + e.size > b.size()) continue;
            qint64 area = 0;
            QByteArray img = TexImage(b.mid(base + e.off, e.size), area);
            if (img.isEmpty()) continue;
            if (area > best.area || (area == best.area && img.size() > best.data.size())) best = { std::move(img), area };
        }
        return best.data;
    }

    QString CachedSceneImage(const QString& folder) {
        const QFileInfo pkg(folder + "/scene.pkg");
        if (!pkg.exists()) return {};
        const QByteArray key = QCryptographicHash::hash((pkg.absoluteFilePath() + QString::number(pkg.size()) + QString::number(pkg.lastModified().toMSecsSinceEpoch())).toUtf8(),
                                                        QCryptographicHash::Sha1).toHex().left(16);
        const QString dir = QString::fromStdWString(Text::DataDirectory()) + "/wallpapers";
        for (const char* ext : { ".png", ".jpg", ".mp4" })
            if (QFileInfo::exists(dir + "/" + key + ext)) return dir + "/" + key + ext;
        const QByteArray img = SceneImage(pkg.absoluteFilePath());
        if (img.isEmpty()) return {};
        QDir().mkpath(dir);
        const QString out = dir + "/" + key + (img.startsWith("\x89PNG") ? ".png" : img.mid(4, 4) == "ftyp" ? ".mp4" : ".jpg");
        QFile f(out + ".part");
        if (!f.open(QIODevice::WriteOnly) || f.write(img) != img.size()) { f.remove(); return {}; }
        f.close();
        if (!QFile::rename(out + ".part", out)) { QFile::remove(out + ".part"); return {}; }
        return out;
    }

    QVariantMap Shown(const QString& kind, const QString& file) {
        if (kind.isEmpty() || file.isEmpty()) return {};
        return { { "kind", kind }, { "url", QUrl::fromLocalFile(file).toString() }, { "file", file } };
    }
}

QVariantList Wallpapers::List() {
    QVariantList out;
    for (const QString& folder : WallpaperFolders()) {
        const QJsonObject p = Project(folder);
        const QString type = p.value("type").toString().toLower();
        QString kind;
        if (type == "video") kind = QCoreApplication::translate("Wallpapers", "видео");
        else if (type == "scene") kind = QCoreApplication::translate("Wallpapers", "сцена");
        else continue; // web и приложения повторить нельзя
        QString title = p.value("title").toString().trimmed();
        if (title.isEmpty()) title = QFileInfo(folder).fileName();
        if (title.size() > 60) title = title.left(58) + "…";
        out.push_back(QVariantMap{ { "text", title + " · " + kind }, { "value", QDir::toNativeSeparators(folder) } });
    }
    std::sort(out.begin(), out.end(), [](const QVariant& a, const QVariant& b) {
        return a.toMap().value("text").toString().localeAwareCompare(b.toMap().value("text").toString()) < 0;
    });
    return out;
}

QVariantMap Wallpapers::Resolve(const QString& path) {
    if (path.isEmpty()) return {};
    const QFileInfo info(path);
    if (info.isFile()) return Shown(KindOfFile(path), info.absoluteFilePath());
    if (!info.isDir()) return {};
    const QString folder = info.absoluteFilePath();
    const QJsonObject p = Project(folder);
    const QString type = p.value("type").toString().toLower();
    const QString file = p.value("file").toString();
    if (type == "video" && !file.isEmpty() && !file.contains("..")) {
        const QString full = folder + "/" + file;
        if (QFileInfo(full).isFile()) return Shown("video", full);
    }
    if (type == "scene") {
        const QString img = CachedSceneImage(folder);
        if (!img.isEmpty()) return Shown(img.endsWith(".mp4") ? "video" : "image", img);
    }
    const QString preview = p.value("preview").toString();
    if (!preview.isEmpty() && !preview.contains("..") && QFileInfo(folder + "/" + preview).isFile())
        return Shown(KindOfFile(preview), folder + "/" + preview); // запасной вариант — маленькая картинка-превью
    return {};
}

QString Wallpapers::PickFile() {
#ifndef _WIN32
    const QString media = QCoreApplication::translate("Wallpapers", "Картинки и видео");
    const QString we = QCoreApplication::translate("Wallpapers", "Обои Wallpaper Engine (project.json)");
    const QStringList libs = SteamLibraries();
    const QString start = libs.isEmpty() ? QString() : libs.first() + "/steamapps/workshop/content/" + kWorkshopApp;
    QString result = QFileDialog::getOpenFileName(nullptr, QString(), start,
        media + " (*.png *.jpg *.jpeg *.bmp *.webp *.gif *.mp4 *.webm *.mkv *.mov *.avi *.wmv *.m4v);;" + we + " (project.json)");
    if (QFileInfo(result).fileName().compare("project.json", Qt::CaseInsensitive) == 0) result = QFileInfo(result).absolutePath(); // обои целиком — папкой
    return result;
#else
    QString result;
    IFileOpenDialog* dialog = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) return result;
    const std::wstring media = QCoreApplication::translate("Wallpapers", "Картинки и видео").toStdWString();
    const std::wstring we = QCoreApplication::translate("Wallpapers", "Обои Wallpaper Engine (project.json)").toStdWString();
    const COMDLG_FILTERSPEC filter[] = {
        { media.c_str(), L"*.png;*.jpg;*.jpeg;*.bmp;*.webp;*.gif;*.mp4;*.webm;*.mkv;*.mov;*.avi;*.wmv;*.m4v" },
        { we.c_str(), L"project.json" },
    };
    dialog->SetFileTypes(2, filter);
    const QStringList libs = SteamLibraries();
    if (!libs.isEmpty()) {
        const std::wstring start = QDir::toNativeSeparators(libs.first() + "/steamapps/workshop/content/" + kWorkshopApp).toStdWString();
        IShellItem* folder = nullptr;
        if (SUCCEEDED(SHCreateItemFromParsingName(start.c_str(), nullptr, IID_PPV_ARGS(&folder)))) { dialog->SetFolder(folder); folder->Release(); }
    }
    IShellItem* item = nullptr;
    PWSTR path = nullptr;
    if (SUCCEEDED(dialog->Show(GetForegroundWindow())) && SUCCEEDED(dialog->GetResult(&item)) && SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
        result = QString::fromWCharArray(path);
        if (QFileInfo(result).fileName().compare("project.json", Qt::CaseInsensitive) == 0) result = QFileInfo(result).absolutePath(); // обои целиком — папкой
        CoTaskMemFree(path);
    }
    if (item) item->Release();
    dialog->Release();
    return QDir::toNativeSeparators(result);
#endif
}
