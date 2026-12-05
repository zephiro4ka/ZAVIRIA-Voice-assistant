#include "Procs.h"

#include "ProcessMonitor.h"
#include "SystemMonitor.h"

#include <QCoreApplication>
#include <QJSEngine>
#include <QPointer>

#include <algorithm>
#include <thread>

namespace {
    Procs* g_procs = nullptr;
    std::atomic<bool> g_open{ false };
    QString Q(const std::string& s) { return QString::fromUtf8(s.c_str(), static_cast<qsizetype>(s.size())); }
    QString Gb(uint64_t bytes) { return QString::number(bytes / 1073741824.0, 'f', 1) + QCoreApplication::translate("Procs", " ГБ"); }
    QString Speed(float kbps) {
        return kbps >= 1024 ? QString::number(kbps / 1024.0, 'f', 1) + QCoreApplication::translate("Procs", " МБ/с")
                            : QString::number(kbps, 'f', 0) + QCoreApplication::translate("Procs", " КБ/с");
    }
    template <size_t N> QVariantList History(const std::array<float, N>& data, float scale) {
        QVariantList out;
        out.reserve(static_cast<qsizetype>(N));
        for (float v : data) out.push_back(std::clamp(v / std::max(scale, 1.0f), 0.0f, 1.0f));
        return out;
    }
}

Procs* Procs::create(QQmlEngine*, QJSEngine*) {
    if (!g_procs) g_procs = new Procs(nullptr);
    QJSEngine::setObjectOwnership(g_procs, QJSEngine::CppOwnership);
    return g_procs;
}

Procs::Procs(QObject* parent) : QObject(parent) {
    m_timer.setInterval(1000);
    connect(&m_timer, &QTimer::timeout, this, &Procs::Refresh);
}

void Procs::setActive(bool on) {
    if (on == m_active) return;
    m_active = on;
    g_open = on;
    ProcessMonitor::SetActive(on);
    if (on) { Refresh(); m_timer.start(); } else m_timer.stop();
    emit activeChanged();
}

void Procs::Refresh() {
    using Kind = ProcessMonitor::Kind;
    const auto snap = ProcessMonitor::Get();
    const uint32_t self = ProcessMonitor::SelfPid();
    m_groups.clear();
    for (const auto& g : snap.groups) {
        QVariantList list;
        bool mine = false;
        for (const auto& p : g.processes) {
            mine |= p.pid == self;
            QStringList services;
            for (const auto& s : p.services) services << Q(s);
            list.push_back(QVariantMap{ { "pid", p.pid }, { "name", Q(p.name) }, { "memory", double(p.memory) }, { "cpu", p.cpu }, { "gpu", p.gpu },
                                        { "disk", p.disk }, { "services", services.join(", ") } });
        }
        m_groups.push_back(QVariantMap{ { "key", Q(g.exe.empty() ? g.title : g.exe) }, { "title", Q(g.title) }, { "exe", Q(g.exe) },
                                        { "kind", static_cast<int>(g.kind) }, { "memory", double(g.memory) }, { "cpu", g.cpu }, { "gpu", g.gpu },
                                        { "disk", g.disk }, { "count", static_cast<int>(g.processes.size()) },
                                        { "canClose", g.kind == Kind::App && !mine }, { "processes", list } });
    }
    m_count = snap.processCount;

    const auto s = SystemMonitor::Snapshot();
    m_metrics.clear();
    const auto add = [&](const char* key, const QString& title, const QString& value, const QString& sub, float temp, QVariantList history) {
        m_metrics.push_back(QVariantMap{ { "key", key }, { "title", title }, { "value", value }, { "sub", sub }, { "temp", temp }, { "history", history } });
    };
    add("cpu", tr("Процессор"), QString::number(s.cpu, 'f', 0) + "%", tr("%1 ГГц · %2 потоков").arg(s.cpuFreqGhz, 0, 'f', 2).arg(s.cores), s.cpuTemp,
        History(s.cpuHistory, 100));
    add("ram", tr("Оперативная память"), QString::number(s.ram, 'f', 0) + "%", tr("%1 из %2 ГБ").arg(s.ramUsedGb, 0, 'f', 1).arg(s.ramTotalGb, 0, 'f', 1), -1,
        History(s.ramHistory, 100));
    if (s.hasGpu)
        add("gpu", s.gpuName.empty() ? tr("Видеокарта") : Q(s.gpuName), QString::number(s.gpu, 'f', 0) + "%",
            tr("%1 из %2 ГБ видеопамяти").arg(s.vramUsedGb, 0, 'f', 1).arg(s.vramTotalGb, 0, 'f', 0), s.gpuTemp, History(s.gpuHistory, 100));
    add("disk", tr("Диск C"), QString::number(s.diskActive, 'f', 0) + "%",
        tr("чтение %1 · запись %2 МБ/с · свободно %3 ГБ").arg(s.diskReadMBs, 0, 'f', 1).arg(s.diskWriteMBs, 0, 'f', 1).arg(s.diskFreeGb, 0, 'f', 0), -1,
        History(s.diskHistory, 100));
    float netMax = 64;
    for (float k : s.netHistory) netMax = std::max(netMax, k);
    add("net", tr("Интернет"), QStringLiteral("↓ ") + Speed(s.netDownKbps), QStringLiteral("↑ ") + Speed(s.netUpKbps), -1, History(s.netHistory, netMax));
    if (s.hasIgpu)
        add("igpu", s.igpuName.empty() ? tr("Встроенная видеокарта") : Q(s.igpuName), QString::number(s.igpu, 'f', 0) + "%",
            tr("встроенная — память берёт из ОЗУ"), -1, History(s.igpuHistory, 100));
    emit updated();
}

bool Procs::endProcess(uint pid) {
    if (pid == ProcessMonitor::SelfPid()) return false;
    const bool ok = ProcessMonitor::EndProcess(pid);
    QMetaObject::invokeMethod(this, &Procs::Refresh, Qt::QueuedConnection);
    return ok;
}

void Procs::clean(bool deep) {
    if (m_cleaning) return;
    m_cleaning = true;
    emit cleanChanged();
    QPointer<Procs> self(this);
    std::thread([self, deep] {
        const auto r = ProcessMonitor::CleanMemory(deep);
        // честно: насколько больше стало именно пустой памяти (кэш и так считается «доступной»)
        const uint64_t gained = r.freeAfter > r.freeBefore ? r.freeAfter - r.freeBefore : 0;
        QString text = r.freeAfter ? tr("Свободно: %1 → %2 (+%3)").arg(Gb(r.freeBefore), Gb(r.freeAfter), Gb(gained)) : tr("Освободила %1").arg(Gb(r.freed));
        if (r.standbyPurged) text += tr(" · процессы, кэш файлов, сжатие памяти");
        else if (r.declined) text += tr(" · без кэша: в окне Windows выбрали «Нет»");
        else text += tr(" · %1 процессов").arg(r.trimmed);
        if (deep && r.tempFiles) text += tr(" · временные файлы: %1 шт., %2").arg(r.tempFiles).arg(Gb(r.tempFreed));
        if (deep && r.dnsFlushed) text += tr(" · кэш DNS");
        QMetaObject::invokeMethod(qApp, [self, text] {
            if (!self) return;
            self->m_cleaning = false;
            self->m_cleanText = text;
            emit self->cleanChanged();
        }, Qt::QueuedConnection);
    }).detach();
}

// ядро спрашивает, открыта ли вкладка (UiHooks.h)
namespace ProcessesPage { bool IsOpen() { return g_open.load(); } }
