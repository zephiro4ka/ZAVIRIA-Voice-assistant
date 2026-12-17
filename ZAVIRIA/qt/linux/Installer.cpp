#include "Installer.h"

#include "../../platform/Os.h"

#include <QApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QIcon>
#include <QImage>
#include <QProcess>
#include <QQmlApplicationEngine>
#include <QSaveFile>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QTimer>

#include <sys/xattr.h>

#include <thread>

namespace {
    SetupEngine* g_engine = nullptr;

    // откуда распаковались файлы программы (.run кладёт путь в ZAVIRIA_SETUP_ROOT)
    QString SourceRoot() {
        const QString env = qEnvironmentVariable("ZAVIRIA_SETUP_ROOT");
        if (!env.isEmpty() && QFileInfo(env).isDir()) return QFileInfo(env).canonicalFilePath();
        QDir dir(QCoreApplication::applicationDirPath());
        if (dir.dirName() == QLatin1String("bin") && dir.cdUp() && dir.dirName() == QLatin1String("usr") && dir.cdUp()) return dir.absolutePath(); // AppDir
        return QCoreApplication::applicationDirPath();
    }
    QString ExeIn(const QString& root) {
        return QFileInfo::exists(root + QStringLiteral("/usr/bin/ZAVIRIA")) ? root + QStringLiteral("/usr/bin/ZAVIRIA") : root + QStringLiteral("/ZAVIRIA");
    }
    QString BinIn(const QString& root) { return QFileInfo(ExeIn(root)).absolutePath(); }

    qint64 TreeSize(const QString& root) {
        qint64 total = 0;
        QDirIterator it(root, QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
        while (it.hasNext()) { it.next(); if (!it.fileInfo().isSymLink()) total += it.fileInfo().size(); }
        return total;
    }

    // адрес, откуда скачан установщик (браузеры пишут его в атрибут файла) — показывается в «О приложении»
    QString DownloadedFrom() {
        const QByteArray file = qEnvironmentVariable("ZAVIRIA_SETUP_FILE").toLocal8Bit();
        if (file.isEmpty()) return {};
        char buf[2048] = {};
        const ssize_t n = getxattr(file.constData(), "user.xdg.origin.url", buf, sizeof buf - 1);
        return n > 0 ? QString::fromUtf8(buf, static_cast<int>(n)) : QString();
    }

    void WriteText(const QString& path, const QString& text) {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QSaveFile out(path);
        if (out.open(QIODevice::WriteOnly)) { out.write(text.toUtf8()); out.commit(); }
    }
}

SetupEngine::SetupEngine(QObject* parent) : QObject(parent) {
    target_ = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/zaviria/app");
}

SetupEngine* SetupEngine::create(QQmlEngine*, QJSEngine*) {
    if (!g_engine) g_engine = new SetupEngine;
    return g_engine;
}

void SetupEngine::setTarget(const QString& t) {
    QString clean = QDir::cleanPath(t.trimmed());
    if (clean.startsWith(QLatin1String("~/"))) clean = QDir::homePath() + clean.mid(1);
    if (clean == target_ || state_ == 1) return;
    target_ = clean;
    emit changed();
}

bool SetupEngine::update() const { return QFileInfo::exists(ExeIn(target_)); }
double SetupEngine::needMb() const { static const double mb = TreeSize(SourceRoot()) / 1048576.0; return mb; }
double SetupEngine::freeMb() const {
    QString probe = target_;
    while (!probe.isEmpty() && !QFileInfo::exists(probe)) probe = QFileInfo(probe).absolutePath();
    const QStorageInfo info(probe.isEmpty() ? QDir::homePath() : probe);
    return info.isValid() ? info.bytesAvailable() / 1048576.0 : -1;
}

void SetupEngine::Set(double progress, const QString& stage, int state) {
    QMetaObject::invokeMethod(this, [this, progress, stage, state] {
        progress_ = progress;
        if (!stage.isEmpty()) stage_ = stage;
        state_ = state;
        emit changed();
    }, Qt::QueuedConnection);
}

void SetupEngine::start(const QVariantMap& modules, bool menu, bool autostart) {
    if (state_ == 1) return;
    if (!target_.startsWith(QDir::homePath() + QLatin1Char('/')) || target_ == QDir::homePath()) { // без root — только в домашней папке
        stage_ = tr("Выбери папку внутри домашней — так ставится без пароля");
        state_ = 3;
        emit changed();
        return;
    }
    cancel_ = false;
    state_ = 1;
    progress_ = 0;
    stage_ = tr("Готовлюсь…");
    emit changed();
    std::thread([this, modules, menu, autostart] { Work(modules, menu, autostart); }).detach();
}

void SetupEngine::cancel() { cancel_ = true; }

// Копия — во временную папку рядом; старая версия заменяется только в самом конце одним переименованием.
// Поэтому «Отмена» в любой момент оставляет всё как было: временная папка просто стирается
void SetupEngine::Work(QVariantMap modules, bool menu, bool autostart) {
    const QString source = SourceRoot(), target = target_, staging = target + QStringLiteral(".new"), old = target + QStringLiteral(".old");
    const bool isUpdate = QFileInfo::exists(ExeIn(target));
    const auto fail = [&](const QString& why, int state) {
        QDir(staging).removeRecursively();
        Set(0, why, state);
    };
    QDir(staging).removeRecursively();
    QDir(old).removeRecursively();
    if (!QDir().mkpath(staging)) return fail(tr("Не получилось создать папку %1").arg(staging), 3);

    const double total = std::max<double>(1.0, static_cast<double>(TreeSize(source)));
    double done = 0;
    QDirIterator it(source, QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot | QDir::System, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        if (cancel_) return fail(tr("Установка отменена — ничего не осталось"), 4);
        it.next();
        const QFileInfo fi = it.fileInfo();
        const QString rel = QDir(source).relativeFilePath(fi.absoluteFilePath()), to = staging + QLatin1Char('/') + rel;
        if (fi.isSymLink()) { QFile::link(fi.symLinkTarget(), to); continue; }
        if (fi.isDir()) { QDir().mkpath(to); continue; }
        QDir().mkpath(QFileInfo(to).absolutePath());
        QFile in(fi.absoluteFilePath()), out(to);
        if (!in.open(QIODevice::ReadOnly) || !out.open(QIODevice::WriteOnly)) return fail(tr("Не получилось скопировать %1").arg(rel), 3);
        while (!in.atEnd()) {
            if (cancel_) { out.close(); return fail(tr("Установка отменена — ничего не осталось"), 4); }
            const QByteArray chunk = in.read(1 << 20);
            if (out.write(chunk) != chunk.size()) { out.close(); return fail(tr("Не хватило места на диске"), 3); }
            done += chunk.size();
            Set(done / total * 0.95, tr("Копирую файлы…"), 1);
        }
        out.setPermissions(in.permissions());
    }
    if (cancel_) return fail(tr("Установка отменена — ничего не осталось"), 4);

    Set(0.96, tr("Настраиваю…"), 1);
    const QString bin = BinIn(staging);
    if (isUpdate) { // работающую копию закрываем, личное (настройки, данные, журналы, модели) переносим в новую версию
        QProcess::execute(ExeIn(target), { QStringLiteral("--quit") });
        const QString oldBin = BinIn(target);
        for (const QString& keep : { QStringLiteral("zaviria.ini"), QStringLiteral("data"), QStringLiteral("logs"), QStringLiteral("models") }) {
            if (!QFileInfo::exists(oldBin + QLatin1Char('/') + keep)) continue;
            if (QFileInfo(bin + QLatin1Char('/') + keep).isDir()) QDir(bin + QLatin1Char('/') + keep).removeRecursively();
            else QFile::remove(bin + QLatin1Char('/') + keep);
            QFile::rename(oldBin + QLatin1Char('/') + keep, bin + QLatin1Char('/') + keep);
        }
    } else { // модули, которые выбрал человек; остальное — по умолчанию программы
        const std::wstring ini = (bin + QStringLiteral("/zaviria.ini")).toStdWString();
        for (auto i = modules.cbegin(); i != modules.cend(); ++i) {
            const QStringList parts = i.key().split(QLatin1Char('/'));
            if (parts.size() != 2) continue;
            const QVariant v = i.value();
            const QString value = v.typeId() == QMetaType::Bool ? (v.toBool() ? QStringLiteral("1") : QStringLiteral("0")) : v.toString();
            Os::IniSet(ini, parts[0].toStdWString(), parts[1].toStdWString(), value.toStdWString());
        }
        if (const QString from = DownloadedFrom(); !from.isEmpty()) Os::IniSet(ini, L"app", L"source", from.toStdWString());
    }
    if (cancel_) return fail(tr("Установка отменена — ничего не осталось"), 4);
    if (QFileInfo::exists(target) && !QDir().rename(target, old)) return fail(tr("Старая версия занята — закрой ZAVIRIA и попробуй ещё раз"), 3);
    if (!QDir().rename(staging, target)) { QDir().rename(old, target); return fail(tr("Не получилось поставить файлы на место"), 3); }
    QDir(old).removeRecursively();

    const QString data = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    const QString exe = ExeIn(target), icon = data + QStringLiteral("/icons/hicolor/256x256/apps/zaviria.png");
    QDir().mkpath(QFileInfo(icon).absolutePath());
    const QImage logo(QStringLiteral(":/img/logo.png"));
    if (!logo.isNull()) logo.scaled(256, 256, Qt::KeepAspectRatio, Qt::SmoothTransformation).save(icon);
    const QString entry = QStringLiteral("[Desktop Entry]\nType=Application\nName=ZAVIRIA\nGenericName=Голосовой ассистент\nGenericName[en]=Voice assistant\n"
                                         "Icon=zaviria\nExec=\"%1\"\nTerminal=false\nCategories=Utility;\nStartupWMClass=zaviria\n"
                                         "X-KDE-DBUS-Restricted-Interfaces=org.kde.KWin.ScreenShot2\n").arg(exe);
    if (menu) WriteText(data + QStringLiteral("/applications/zaviria.desktop"), entry);
    const QString autostartFile = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + QStringLiteral("/autostart/zaviria.desktop");
    if (autostart) WriteText(autostartFile, QString(entry).replace(QStringLiteral("Exec=\"%1\"").arg(exe), QStringLiteral("Exec=\"%1\" --autostart").arg(exe)));
    else if (!isUpdate) QFile::remove(autostartFile);
    QProcess::startDetached(QStringLiteral("kbuildsycoca6"), {});
    Set(1.0, isUpdate ? tr("Обновлено — настройки на месте") : tr("Готово"), 2);
}

void SetupEngine::launch() { QProcess::startDetached(ExeIn(target_), {}); }
void SetupEngine::quit() { QCoreApplication::quit(); }

int RunInstaller(QApplication& app) {
    QApplication::setApplicationName(QStringLiteral("ZAVIRIA Setup"));
    QQmlApplicationEngine engine;
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app, [] { QCoreApplication::exit(1); }, Qt::QueuedConnection);
    engine.loadFromModule("Zaviria", "Installer");
    if (engine.rootObjects().isEmpty()) return 1;
    return app.exec();
}
