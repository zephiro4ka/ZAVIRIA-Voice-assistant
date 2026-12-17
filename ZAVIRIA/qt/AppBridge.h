#pragma once
// Мост ядро ↔ QML. Ядро живёт в своих потоках и отдаёт снимки состояния (g_app, Chat, MediaNow, Weather…);
// мост раз в тик (~30 раз в секунду) забирает их в потоке интерфейса и сообщает QML только об изменениях.
// Вызовы из QML уходят в ядро сразу (Brain::Submit и т. п. сами не блокируют).

#include <QColor>
#include <QObject>
#include <QStringList>
#include <QTimer>
#include <QVariantList>
#include <QElapsedTimer>
#include <QtQml/qqmlregistration.h>

class ChatModel;
class CoverProvider;
class WindowFrame;
class QQmlEngine;
class QJSEngine;

class AppBridge : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    // Ави
    Q_PROPERTY(QString assistantName READ assistantName NOTIFY stateChanged)
    Q_PROPERTY(QString caption READ caption NOTIFY stateChanged)
    Q_PROPERTY(bool captionLive READ captionLive NOTIFY stateChanged)
    Q_PROPERTY(QString clock READ clock NOTIFY clockChanged)
    Q_PROPERTY(bool candyVisible READ candyVisible NOTIFY candyChanged)
    Q_PROPERTY(bool listening READ listening NOTIFY stateChanged)
    Q_PROPERTY(bool thinking READ thinking NOTIFY stateChanged)
    Q_PROPERTY(bool speaking READ speaking NOTIFY stateChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY stateChanged)
    Q_PROPERTY(bool micEnabled READ micEnabled WRITE setMicEnabled NOTIFY stateChanged)
    Q_PROPERTY(bool wakeWord READ wakeWord WRITE setWakeWord NOTIFY stateChanged)
    Q_PROPERTY(double micLevel READ micLevel NOTIFY levelChanged)
    Q_PROPERTY(QObject* chat READ chat CONSTANT)
    Q_PROPERTY(QVariantList pastChats READ pastChats NOTIFY pastChatsChanged)

    // запуск
    Q_PROPERTY(double loadProgress READ loadProgress NOTIFY loadChanged)
    Q_PROPERTY(QString loadStage READ loadStage NOTIFY loadChanged)
    Q_PROPERTY(bool loaded READ loaded NOTIFY loadChanged)

    // тема (источник — ThemeCore; QML-синглтон Theme берёт цвета отсюда)
    Q_PROPERTY(bool light READ light NOTIFY themeChanged)
    Q_PROPERTY(QColor accent READ accent NOTIFY themeChanged)
    Q_PROPERTY(QColor bgTop READ bgTop NOTIFY themeChanged)
    Q_PROPERTY(QColor bgBottom READ bgBottom NOTIFY themeChanged)
    Q_PROPERTY(QColor surface READ surface NOTIFY themeChanged)
    Q_PROPERTY(QColor ink READ ink NOTIFY themeChanged)
    Q_PROPERTY(bool backdropOn READ backdropOn NOTIFY themeChanged)
    Q_PROPERTY(double backdropSpeed READ backdropSpeed NOTIFY themeChanged)
    Q_PROPERTY(int backdropStyle READ backdropStyle NOTIFY themeChanged)       // Backdrop из Settings.h (20…28)
    Q_PROPERTY(QVariantList backdropTones READ backdropTones NOTIFY themeChanged) // 4 цвета фона: любимый, синий, розовый, бирюзовый
    Q_PROPERTY(double voiceLevel READ voiceLevel NOTIFY levelChanged)          // громкость: слушает — микрофон, говорит — рот (фон «Голос»)
    Q_PROPERTY(bool reduceMotion READ reduceMotion NOTIFY themeChanged)
    Q_PROPERTY(QString fontFamily READ fontFamily NOTIFY themeChanged)
    Q_PROPERTY(double uiScale READ uiScale NOTIFY themeChanged)

    // музыка
    Q_PROPERTY(bool mediaPresent READ mediaPresent NOTIFY mediaChanged)
    Q_PROPERTY(bool mediaPlaying READ mediaPlaying NOTIFY mediaChanged)
    Q_PROPERTY(QString mediaTitle READ mediaTitle NOTIFY mediaChanged)
    Q_PROPERTY(QString mediaArtist READ mediaArtist NOTIFY mediaChanged)
    Q_PROPERTY(QString coverSource READ coverSource NOTIFY mediaChanged)
    Q_PROPERTY(QColor coverTint READ coverTint NOTIFY mediaChanged)
    Q_PROPERTY(QVariantList spectrum READ spectrum NOTIFY levelChanged)

    // погода
    Q_PROPERTY(bool weatherReady READ weatherReady NOTIFY weatherChanged)
    Q_PROPERTY(QString weatherCity READ weatherCity NOTIFY weatherChanged)
    Q_PROPERTY(int weatherTemp READ weatherTemp NOTIFY weatherChanged)
    Q_PROPERTY(int weatherFeels READ weatherFeels NOTIFY weatherChanged)
    Q_PROPERTY(QString weatherText READ weatherText NOTIFY weatherChanged)
    Q_PROPERTY(int weatherSky READ weatherSky NOTIFY weatherChanged)
    Q_PROPERTY(bool weatherNight READ weatherNight NOTIFY weatherChanged)
    Q_PROPERTY(bool weatherUmbrella READ weatherUmbrella NOTIFY weatherChanged)
    Q_PROPERTY(QString weatherWear READ weatherWear NOTIFY weatherChanged)
    Q_PROPERTY(QVariantList weatherHours READ weatherHours NOTIFY weatherChanged)
    Q_PROPERTY(QVariantList weatherForecast READ weatherForecast NOTIFY weatherChanged)
    Q_PROPERTY(int weatherWind READ weatherWind NOTIFY weatherChanged)
    Q_PROPERTY(int weatherHumidity READ weatherHumidity NOTIFY weatherChanged)

    // показатели ПК
    Q_PROPERTY(double cpu READ cpu NOTIFY statsChanged)
    Q_PROPERTY(double ram READ ram NOTIFY statsChanged)

public:
    explicit AppBridge(QObject* parent); // без значения по умолчанию: иначе QML создаёт вторую копию в обход create()
    static AppBridge* instance();
    static AppBridge* create(QQmlEngine*, QJSEngine*);
    void SetFrame(WindowFrame* frame) { m_frame = frame; }
    void SetCovers(CoverProvider* covers) { m_covers = covers; }
    void SetThemeOverride(int mode) { m_themeOverride = mode; } // для снимков: -1 как в настройках, 0 тёмная, 1 светлая

    QString assistantName() const { return m_assistant; }
    QString caption() const { return m_caption; }
    bool captionLive() const { return m_captionLive; }
    QString clock() const { return m_clock; }
    bool candyVisible() const { return m_candy; }
    bool listening() const { return m_listening; }
    bool thinking() const { return m_thinking; }
    bool speaking() const { return m_speaking; }
    bool busy() const { return m_thinking || m_speaking; }
    bool micEnabled() const { return m_micEnabled; }
    void setMicEnabled(bool on);
    bool wakeWord() const { return m_wakeWord; }
    void setWakeWord(bool on);
    double micLevel() const { return m_micLevel; }
    QObject* chat() const;
    QVariantList pastChats() const { return m_pastChats; }

    double loadProgress() const { return m_loadProgress; }
    QString loadStage() const { return m_loadStage; }
    bool loaded() const { return m_loaded; }

    bool light() const { return m_light; }
    QColor accent() const { return m_accent; }
    QColor bgTop() const { return m_bgTop; }
    QColor bgBottom() const { return m_bgBottom; }
    QColor surface() const { return m_surface; }
    QColor ink() const { return m_ink; }
    bool backdropOn() const { return m_backdropOn; }
    double backdropSpeed() const { return m_backdropSpeed; }
    int backdropStyle() const { return m_backdropStyle; }
    QVariantList backdropTones() const { return m_backdropTones; }
    double voiceLevel() const { return m_voiceLevel; }
    bool reduceMotion() const { return m_reduceMotion; }
    QString fontFamily() const { return m_fontFamily; }
    double uiScale() const { return m_uiScale; }

    bool mediaPresent() const { return m_mediaPresent; }
    bool mediaPlaying() const { return m_mediaPlaying; }
    QString mediaTitle() const { return m_mediaTitle; }
    QString mediaArtist() const { return m_mediaArtist; }
    QString coverSource() const { return m_coverSource; }
    QColor coverTint() const { return m_coverTint; }
    QVariantList spectrum() const { return m_spectrum; }

    bool weatherReady() const { return m_weatherReady; }
    QString weatherCity() const { return m_weatherCity; }
    int weatherTemp() const { return m_weatherTemp; }
    int weatherFeels() const { return m_weatherFeels; }
    QString weatherText() const { return m_weatherText; }
    int weatherSky() const { return m_weatherSky; }
    bool weatherNight() const { return m_weatherNight; }
    bool weatherUmbrella() const { return m_weatherUmbrella; }
    QString weatherWear() const { return m_weatherWear; }
    QVariantList weatherHours() const { return m_weatherHours; }
    QVariantList weatherForecast() const { return m_weatherForecast; }
    int weatherWind() const { return m_weatherWind; }
    int weatherHumidity() const { return m_weatherHumidity; }

    double cpu() const { return m_cpu; }
    double ram() const { return m_ram; }

    Q_INVOKABLE void submit(const QString& text);
    Q_INVOKABLE void toggleListening();
    Q_INVOKABLE void interrupt();
    Q_INVOKABLE void newChat();
    Q_INVOKABLE void refreshPastChats();
    Q_INVOKABLE void openChat(const QString& id);
    Q_INVOKABLE void removeChat(const QString& id);
    Q_INVOKABLE void mediaControl(int action); // 0 пауза/играть, 1 дальше, 2 назад
    Q_INVOKABLE void minimize();
    Q_INVOKABLE void toggleMaximize();
    Q_INVOKABLE void startMove();
    Q_INVOKABLE bool trayOnClose() const;
    Q_INVOKABLE void hideToTray();
    Q_INVOKABLE void quit();
    Q_INVOKABLE QVariantList notifications(int count = 20) const; // [{app, title, body, time (сек Unix), own}] — свои и Windows
    Q_INVOKABLE void clearNotifications();
    Q_INVOKABLE QString coreText(const QString& russian) const; // строки, которые приходят из ядра (подписи Ави)

    // вложение к вопросу: картинка уходит нейросети картинкой, текстовый файл — содержимым, папка — списком
    Q_PROPERTY(QString attachmentName READ attachmentName NOTIFY attachmentChanged)
    QString attachmentName() const;
    Q_INVOKABLE void giveCandy(); // отдал конфету с рабочего стола
    Q_INVOKABLE void giveGift(const QStringList& urls, const QString& hint); // картинку перетащили на окно — подарок Ави
    Q_INVOKABLE void pickAttachment(bool folder);
    Q_INVOKABLE void attachScreenshot();
    Q_INVOKABLE bool pasteImage(); // Ctrl+V: в буфере картинка — прикрепить её
    Q_INVOKABLE void clearAttachment();

signals:
    void attachmentChanged();
    void stateChanged();
    void levelChanged();
    void clockChanged();
    void candyChanged();
    void loadChanged();
    void themeChanged();
    void mediaChanged();
    void weatherChanged();
    void statsChanged();
    void pastChatsChanged();

private:
    void Tick();
    void TickState();
    void TickTheme(float dt);
    void TickMedia(float dt);
    void TickWeather();
    void TickLoad();

    QTimer m_timer;
    QElapsedTimer m_clockTimer, m_started;
    qint64 m_lastTick = 0;
    int m_slow = 0;
    int m_themeOverride = -1;
    ChatModel* m_chat = nullptr;
    WindowFrame* m_frame = nullptr;
    CoverProvider* m_covers = nullptr;

    QString m_assistant, m_caption, m_clock;
    bool m_candy = false;
    bool m_captionLive = false, m_listening = false, m_thinking = false, m_speaking = false, m_micEnabled = true, m_wakeWord = false;
    double m_micLevel = 0;
    QVariantList m_pastChats;

    double m_loadProgress = 0;
    QString m_loadStage;
    bool m_loaded = false;

    bool m_light = false, m_backdropOn = true, m_reduceMotion = false;
    QColor m_accent, m_bgTop, m_bgBottom, m_surface, m_ink;
    double m_backdropSpeed = 1, m_uiScale = 1, m_voiceLevel = 0;
    int m_backdropStyle = 24;
    QVariantList m_backdropTones;
    QString m_fontFamily;

    bool m_mediaPresent = false, m_mediaPlaying = false;
    QString m_mediaTitle, m_mediaArtist, m_coverSource;
    QColor m_coverTint;
    unsigned m_coverGen = ~0u;
    QVariantList m_spectrum;

    bool m_weatherReady = false, m_weatherNight = false, m_weatherUmbrella = false;
    QString m_weatherCity, m_weatherText, m_weatherWear;
    int m_weatherTemp = 0, m_weatherFeels = 0, m_weatherSky = 0;
    QVariantList m_weatherHours, m_weatherForecast;
    int m_weatherWind = 0, m_weatherHumidity = 0;
    QString m_weatherKey;

    double m_cpu = 0, m_ram = 0;
};
