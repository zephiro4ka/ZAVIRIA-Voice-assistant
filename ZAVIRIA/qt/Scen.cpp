#include "Scen.h"

#include <QJSEngine>
#include <QMetaObject>

#include <algorithm>
#include <map>
#include <mutex>
#include <queue>

using Scenarios::Block;
using Scenarios::Scenario;
using Scenarios::Step;

namespace {
    Scen* g_scen = nullptr;
    std::mutex g_addMutex;
    std::vector<Scenario> g_added;
    QString Q(const std::string& s) { return QString::fromUtf8(s.c_str(), static_cast<qsizetype>(s.size())); }
    std::string S(const QString& s) { return s.toUtf8().toStdString(); }
    constexpr float kRowH = 112.0f, kColW = 360.0f;

    void Layout(Scenario& s) {
        std::map<int, int> depth;
        std::queue<int> q;
        for (const auto& b : s.blocks)
            if (Scenarios::IsTrigger(b.step)) { depth[b.id] = 0; q.push(b.id); }
        if (q.empty() && !s.blocks.empty()) { depth[s.blocks.front().id] = 0; q.push(s.blocks.front().id); }
        auto find = [&](int id) -> const Block* { for (auto& b : s.blocks) if (b.id == id) return &b; return nullptr; };
        while (!q.empty()) {
            const Block* b = find(q.front());
            const int d = depth[q.front()];
            q.pop();
            if (!b) continue;
            for (int p = 0; p < Scenarios::PortCount(*b); ++p)
                for (int to : Scenarios::Port(*b, p))
                    if (!depth.count(to)) { depth[to] = d + 1; q.push(to); }
        }
        int extra = 0;
        for (const auto& b : s.blocks) if (!depth.count(b.id)) depth[b.id] = static_cast<int>(depth.size()) + extra++;
        std::map<int, int> used;
        for (auto& b : s.blocks) {
            const int d = depth[b.id], col = used[d]++;
            b.x = col * kColW;
            b.y = d * kRowH;
        }
        s.hasLayout = true;
    }
}

Scen::Scen(QObject* parent) : QObject(parent) { reload(); }

Scen* Scen::create(QQmlEngine*, QJSEngine*) {
    Scen* s = instance();
    QJSEngine::setObjectOwnership(s, QJSEngine::CppOwnership);
    return s;
}
Scen* Scen::instance() { if (!g_scen) g_scen = new Scen(nullptr); return g_scen; }

void Scen::Add(const Scenario& scenario) {
    {
        std::lock_guard lock(g_addMutex);
        g_added.push_back(scenario);
    }
    QMetaObject::invokeMethod(instance(), [] { instance()->TakeAdded(); }, Qt::QueuedConnection);
}

void Scen::TakeAdded() {
    std::vector<Scenario> got;
    {
        std::lock_guard lock(g_addMutex);
        got.swap(g_added);
    }
    if (got.empty()) return;
    for (auto& s : got) {
        Scenarios::Normalize(s);
        Layout(s);
        m_list.push_back(std::move(s));
    }
    Scenarios::Save(m_list); // открытые правки тоже уходят в файл — так было и раньше
    m_dirty = false;
    m_current = static_cast<int>(m_list.size()) - 1;
    emit changed();
    emit added();
}

void Scen::reload() {
    m_list = Scenarios::Load();
    for (auto& s : m_list) {
        Scenarios::Normalize(s);
        if (!s.hasLayout || s.relayout) { Layout(s); s.relayout = false; }
    }
    m_current = std::clamp(m_current, 0, std::max(0, static_cast<int>(m_list.size()) - 1));
    m_undo.clear();
    m_dirty = false;
    emit changed();
}

QVariantList Scen::scenarios() const {
    QVariantList out;
    for (const auto& s : m_list)
        out.push_back(QVariantMap{ { "name", Q(s.name) }, { "enabled", s.enabled }, { "steps", static_cast<int>(s.blocks.size()) } });
    return out;
}

QVariantList Scen::blocks() const {
    QVariantList out;
    if (m_current < 0 || m_current >= static_cast<int>(m_list.size())) return out;
    for (const auto& b : m_list[m_current].blocks) {
        QVariantList ports;
        for (int p = 0; p < Scenarios::PortCount(b); ++p) {
            QVariantList ids;
            for (int to : Scenarios::Port(b, p)) ids.push_back(to);
            ports.push_back(ids);
        }
        out.push_back(QVariantMap{ { "id", b.id }, { "step", static_cast<int>(b.step) }, { "x", b.x }, { "y", b.y },
            { "text", Q(b.text) }, { "extra", Q(b.extra) }, { "number", b.number }, { "position", b.position },
            { "monitor", b.monitor }, { "title", Q(b.title) }, { "trigger", Scenarios::IsTrigger(b.step) }, { "ports", ports } });
    }
    return out;
}

int Scen::monitors() const { return std::max(1, Scenarios::MonitorCount()); }

Scenario* Scen::Cur() { return m_current >= 0 && m_current < static_cast<int>(m_list.size()) ? &m_list[m_current] : nullptr; }
Block* Scen::Find(int id) {
    if (Scenario* s = Cur())
        for (auto& b : s->blocks) if (b.id == id) return &b;
    return nullptr;
}
void Scen::Snapshot() {
    m_undo.emplace_back(m_list, m_current);
    if (m_undo.size() > 60) m_undo.erase(m_undo.begin());
}
void Scen::Touch() { m_dirty = true; emit changed(); }

void Scen::select(int index) {
    if (index == m_current || index < 0 || index >= static_cast<int>(m_list.size())) return;
    m_current = index;
    emit changed();
}

void Scen::createScenario() {
    Snapshot();
    Scenario s;
    s.name = S(tr("Новый сценарий"));
    Block trigger;
    trigger.step = Step::Phrase;
    s.blocks.push_back(trigger);
    Scenarios::Normalize(s);
    Layout(s);
    m_list.push_back(std::move(s));
    m_current = static_cast<int>(m_list.size()) - 1;
    Touch();
}

void Scen::removeScenario(int index) {
    if (index < 0 || index >= static_cast<int>(m_list.size())) return;
    Snapshot();
    m_list.erase(m_list.begin() + index);
    m_current = std::clamp(m_current, 0, std::max(0, static_cast<int>(m_list.size()) - 1));
    Touch();
}

void Scen::rename(const QString& name) {
    Scenario* s = Cur();
    const std::string n = S(name.trimmed());
    if (!s || n.empty() || n == s->name) return;
    Snapshot();
    s->name = n;
    Touch();
}

void Scen::setEnabled(int index, bool on) {
    if (index < 0 || index >= static_cast<int>(m_list.size()) || m_list[index].enabled == on) return;
    Snapshot();
    m_list[index].enabled = on;
    Touch();
}

int Scen::addBlock(int step, double x, double y, int fromId, int port) {
    Scenario* s = Cur();
    if (!s || step < 0 || step >= static_cast<int>(Step::kCount)) return -1;
    Snapshot();
    int id = 1;
    for (const auto& b : s->blocks) id = std::max(id, b.id + 1);
    Block nb;
    nb.step = static_cast<Step>(step);
    nb.id = id;
    nb.x = static_cast<float>(x);
    nb.y = static_cast<float>(y);
    if (nb.step == Step::Wait) nb.number = 1;
    if (nb.step == Step::Volume) nb.number = 50;
    if (nb.step == Step::Loop) nb.number = 2;
    if (Block* from = Find(fromId); from && !Scenarios::IsTrigger(nb.step)) {
        auto& out = Scenarios::Port(*from, std::clamp(port, 0, Scenarios::PortCount(*from) - 1));
        nb.next = out; // вставка в цепочку: новый блок ведёт туда, куда вёл прошлый
        out.assign(1, id);
    }
    s->blocks.push_back(std::move(nb));
    Touch();
    return id;
}

void Scen::moveBlock(int id, double x, double y, bool record) {
    Block* b = Find(id);
    if (!b) return;
    if (record) Snapshot();
    b->x = static_cast<float>(x);
    b->y = static_cast<float>(y);
    Touch();
}

void Scen::setField(int id, const QString& key, const QVariant& value) {
    Block* b = Find(id);
    if (!b) return;
    Snapshot();
    if (key == "text") b->text = S(value.toString());
    else if (key == "extra") b->extra = S(value.toString());
    else if (key == "title") b->title = S(value.toString());
    else if (key == "number") b->number = value.toInt();
    else if (key == "position") b->position = value.toInt();
    else if (key == "monitor") b->monitor = std::clamp(value.toInt(), 1, monitors());
    else if (key == "step") {
        const int st = value.toInt();
        if (st < 0 || st >= static_cast<int>(Step::kCount)) { m_undo.pop_back(); return; }
        b->step = static_cast<Step>(st);
        if (b->alt.size() + 1 > static_cast<size_t>(Scenarios::PortCount(*b))) b->alt.resize(std::max(0, Scenarios::PortCount(*b) - 1));
    } else { m_undo.pop_back(); return; }
    Touch();
}

void Scen::removeBlock(int id) {
    Scenario* s = Cur();
    if (!s || !Find(id)) return;
    Snapshot();
    std::vector<int> after;
    for (const auto& b : s->blocks) if (b.id == id) after = b.next;
    for (auto& b : s->blocks)
        for (int p = 0; p < Scenarios::PortCount(b); ++p) {
            auto& out = Scenarios::Port(b, p);
            auto it = std::find(out.begin(), out.end(), id);
            if (it == out.end()) continue;
            out.erase(it); // цепочка не рвётся: прошлый блок ведёт туда, куда вёл удалённый
            for (int a : after) if (a != b.id && std::find(out.begin(), out.end(), a) == out.end()) out.push_back(a);
        }
    s->blocks.erase(std::remove_if(s->blocks.begin(), s->blocks.end(), [id](const Block& b) { return b.id == id; }), s->blocks.end());
    Touch();
}

int Scen::duplicate(int id) {
    Scenario* s = Cur();
    Block* b = Find(id);
    if (!s || !b) return -1;
    Snapshot();
    Block copy = *b;
    int nid = 1;
    for (const auto& x : s->blocks) nid = std::max(nid, x.id + 1);
    copy.id = nid;
    copy.x += 40;
    copy.y += 40;
    copy.next.clear();
    copy.alt.assign(copy.alt.size(), {});
    s->blocks.push_back(std::move(copy));
    Touch();
    return nid;
}

void Scen::link(int from, int port, int to) {
    Block* b = Find(from);
    if (!b || !Find(to) || from == to || port < 0 || port >= Scenarios::PortCount(*b)) return;
    if (Block* t = Find(to); Scenarios::IsTrigger(t->step)) return;
    auto& out = Scenarios::Port(*b, port);
    if (std::find(out.begin(), out.end(), to) != out.end()) return;
    Snapshot();
    out.push_back(to);
    Touch();
}

void Scen::unlink(int from, int port, int to) {
    Block* b = Find(from);
    if (!b || port < 0 || port >= Scenarios::PortCount(*b)) return;
    auto& out = Scenarios::Port(*b, port);
    auto it = std::find(out.begin(), out.end(), to);
    if (it == out.end()) return;
    Snapshot();
    out.erase(it);
    Touch();
}

void Scen::tidy() {
    Scenario* s = Cur();
    if (!s) return;
    Snapshot();
    Layout(*s);
    Touch();
}

void Scen::undo() {
    if (m_undo.empty()) return;
    m_list = std::move(m_undo.back().first);
    m_current = m_undo.back().second;
    m_undo.pop_back();
    Touch();
}

void Scen::save() {
    Scenarios::Save(m_list);
    m_dirty = false;
    emit changed();
}

void Scen::test() {
    if (Scenario* s = Cur()) Scenarios::Run(*s);
}

void Scen::testStep(int id) {
    Block* b = Find(id);
    if (!b || Scenarios::IsTrigger(b->step)) return;
    Scenario one;
    one.name = Cur()->name;
    Block copy = *b;
    copy.next.clear();
    copy.alt.assign(copy.alt.size(), {});
    one.blocks.push_back(copy);
    one.hasLayout = true;
    Scenarios::Run(one);
}

QString Scen::stepName(int step) const {
    return step >= 0 && step < static_cast<int>(Step::kCount) ? Q(Scenarios::StepName(static_cast<Step>(step))) : QString();
}
