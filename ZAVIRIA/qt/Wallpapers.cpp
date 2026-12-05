#include "Wallpapers.h"

#include "TextUtils.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSettings>
#include <QUrl>

#include <windows.h>
#include <shobjidl.h>

#include <algorithm>
#include <cstring>
#include <string>

namespace {
    constexpr const char* kWorkshopApp = "431960"; // Wallpaper Engine в Steam

    QStringList SteamLibraries() {
        QStringList out;
        const QSettings reg("HKEY_CURRENT_USER\\Software\\Valve\\Steam", QSettings::NativeFormat);
        const QString steam = QDir::fromNativeSeparators(reg.value("SteamPath").toString());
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

    // картинка-файл внутри .tex или пусто (сжатые форматы видеокарты не трогаем)
    QByteArray TexImage(const QByteArray& tex, qint64& area) {
        Reader r{ tex };
        if (!r.CStr().startsWith("TEXV") || !r.CStr().startsWith("TEXI")) return {};
        r.U32(); r.U32(); r.U32(); r.U32(); // формат, флаги, размер текстуры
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
        r.U32(); r.U32();          // ширина, высота первого
        if (ver != "TEXB0001") {
            if (r.U32() != 0) return {}; // сжато LZ4 — это не готовый файл
            r.U32();
        }
        const qint32 size = static_cast<qint32>(r.U32());
        QByteArray data = r.Bytes(size);
        if (!r.ok || data.size() < 16) return {};
        const bool png = data.startsWith("\x89PNG"), jpg = data.startsWith("\xFF\xD8"), mp4 = data.mid(4, 4) == "ftyp"; // TEXB0004 бывает с видео внутри
        if (mp4 ? freeImage >= 0 : (!png && !jpg) || freeImage < 0) return {};
        area = w * h;
        return data;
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
}
