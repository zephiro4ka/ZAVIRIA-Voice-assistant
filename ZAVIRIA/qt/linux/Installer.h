#pragma once
// Установщик для Linux: ZAVIRIA-Setup.run распаковывает программу во временную папку и запускает её с --install.
// Окно (qml/Installer.qml): что включить сразу (лишнее выключено), куда ставить, ход и «Отмена» в любой момент —
// при отмене всё, что успело скопироваться, удаляется. Ставится в ~/.local/share/zaviria (без root, на любом дистрибутиве).
#include <QObject>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include <atomic>

class QApplication;

class SetupEngine : public QObject {
    Q_OBJECT
    QML_NAMED_ELEMENT(Setup)
    QML_SINGLETON
    Q_PROPERTY(QString target READ target WRITE setTarget NOTIFY changed)
    Q_PROPERTY(double progress READ progress NOTIFY changed)
    Q_PROPERTY(QString stage READ stage NOTIFY changed)
    Q_PROPERTY(int state READ state NOTIFY changed)     // 0 выбор, 1 ставлю, 2 готово, 3 ошибка, 4 отменено
    Q_PROPERTY(bool update READ update NOTIFY changed)  // в папке уже есть ZAVIRIA — обновляем, настройки не трогаем
    Q_PROPERTY(double needMb READ needMb CONSTANT)
    Q_PROPERTY(double freeMb READ freeMb NOTIFY changed)
public:
    explicit SetupEngine(QObject* parent = nullptr);
    static SetupEngine* create(class QQmlEngine*, class QJSEngine*);

    QString target() const { return target_; }
    void setTarget(const QString& t);
    double progress() const { return progress_; }
    QString stage() const { return stage_; }
    int state() const { return state_; }
    bool update() const;
    double needMb() const;
    double freeMb() const;

    Q_INVOKABLE void start(const QVariantMap& modules, bool menu, bool autostart);
    Q_INVOKABLE void cancel();
    Q_INVOKABLE void launch();
    Q_INVOKABLE void quit();

signals:
    void changed();

private:
    void Work(QVariantMap modules, bool menu, bool autostart);
    void Set(double progress, const QString& stage, int state);
    QString target_, stage_;
    double progress_ = 0;
    int state_ = 0;
    std::atomic<bool> cancel_{ false };
};

int RunInstaller(QApplication& app);
