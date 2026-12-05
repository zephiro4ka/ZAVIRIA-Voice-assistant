#pragma once
// Окно без системной шапки, но с рамкой Windows 11: тень, скругление, привязка к краям (Snap), растягивание за края.
// Своя шапка рисуется в QML; перетаскивание — startSystemMove(), здесь — только края и стиль DWM.

#include <QAbstractNativeEventFilter>
#include <QColor>
#include <QObject>

class QQuickWindow;

class WindowFrame : public QObject, public QAbstractNativeEventFilter {
    Q_OBJECT
public:
    explicit WindowFrame(QObject* parent = nullptr);
    void Attach(QQuickWindow* window);
    bool nativeEventFilter(const QByteArray& type, void* message, qintptr* result) override;

    Q_INVOKABLE void minimize();
    Q_INVOKABLE void toggleMaximize();
    Q_INVOKABLE void startMove();
    void CenterNormal(int width, int height); // обычный размер по центру экрана — куда окно вернётся из «развернуть»
    Q_INVOKABLE bool isMaximized() const;
    void SetBorderColor(const QColor& color, bool dark);

private:
    QQuickWindow* m_window = nullptr;
    void* m_hwnd = nullptr;
    unsigned m_border = 0xFFFFFFFF;
};
