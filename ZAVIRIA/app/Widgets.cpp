#include "Widgets.h"
#include "HomeLayout.h"
#include "Lang.h"

#include "Visuals.h"

#include "../ImGui/imgui_internal.h"

#include <algorithm>
#include <cfloat>
#include <cstdarg>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <unordered_map>
#include <vector>

using Theme::Px;

void Widgets::DrawIcon(ImDrawList* dl, Icon icon, ImVec2 c, float s, ImU32 color) {
    const float w = Px(1.7f);
    auto line = [&](float x1, float y1, float x2, float y2, float width) {
        dl->AddLine(ImVec2(c.x + s * x1, c.y + s * y1), ImVec2(c.x + s * x2, c.y + s * y2), color, width);
    };
    switch (icon) {
    case Icon::Lock:
        dl->AddRect(ImVec2(c.x - s * 0.36f, c.y - s * 0.05f), ImVec2(c.x + s * 0.36f, c.y + s * 0.48f), color, Px(2), 0, w);
        dl->PathArcTo(ImVec2(c.x, c.y - s * 0.05f), s * 0.24f, 3.14159f, 6.28318f, 16);
        dl->PathStroke(color, 0, w);
        break;
    case Icon::Book:
        dl->AddRect(ImVec2(c.x - s * 0.42f, c.y - s * 0.4f), ImVec2(c.x + s * 0.42f, c.y + s * 0.4f), color, Px(2), 0, w);
        line(0, -0.4f, 0, 0.4f, w);
        line(-0.28f, -0.16f, -0.12f, -0.16f, w);
        line(0.12f, -0.16f, 0.28f, -0.16f, w);
        break;
    case Icon::Download:
        line(0, -0.46f, 0, 0.18f, w);
        line(-0.26f, -0.06f, 0, 0.18f, w);
        line(0.26f, -0.06f, 0, 0.18f, w);
        line(-0.42f, 0.44f, 0.42f, 0.44f, w);
        break;
    case Icon::Chat:
        dl->AddRect(ImVec2(c.x - s * 0.5f, c.y - s * 0.4f), ImVec2(c.x + s * 0.5f, c.y + s * 0.25f), color, Px(3), 0, w);
        line(-0.3f, 0.25f, -0.38f, 0.5f, w);
        line(-0.38f, 0.5f, -0.08f, 0.25f, w);
        break;
    case Icon::Gear:
        dl->AddCircle(c, s * 0.22f, color, 16, w);
        dl->AddCircle(c, s * 0.36f, color, 20, w);
        for (int i = 0; i < 8; ++i) {
            const float a = i * IM_PI / 4.0f;
            line(std::cos(a) * 0.34f, std::sin(a) * 0.34f, std::cos(a) * 0.5f, std::sin(a) * 0.5f, w * 1.3f);
        }
        break;
    case Icon::Minimize:
        line(-0.35f, 0, 0.35f, 0, w);
        break;
    case Icon::Maximize:
        dl->AddRect(ImVec2(c.x - s * 0.3f, c.y - s * 0.3f), ImVec2(c.x + s * 0.3f, c.y + s * 0.3f), color, Px(2), 0, w);
        break;
    case Icon::Close:
        line(-0.3f, -0.3f, 0.3f, 0.3f, w);
        line(0.3f, -0.3f, -0.3f, 0.3f, w);
        break;
    case Icon::Mic:
        dl->AddRectFilled(ImVec2(c.x - s * 0.17f, c.y - s * 0.45f), ImVec2(c.x + s * 0.17f, c.y + s * 0.12f), color, s * 0.17f);
        dl->PathArcTo(ImVec2(c.x, c.y - s * 0.05f), s * 0.32f, 0.0f, IM_PI, 16);
        dl->PathStroke(color, 0, w * 1.1f);
        line(0, 0.27f, 0, 0.45f, w * 1.1f);
        break;
    case Icon::Send:
        line(-0.35f, 0, 0.35f, 0, w);
        line(0.05f, -0.3f, 0.35f, 0, w);
        line(0.05f, 0.3f, 0.35f, 0, w);
        break;
    case Icon::Stop:
        dl->AddRectFilled(ImVec2(c.x - s * 0.22f, c.y - s * 0.22f), ImVec2(c.x + s * 0.22f, c.y + s * 0.22f), color, Px(3));
        break;
    case Icon::User: // голова и плечи
        dl->AddCircle(ImVec2(c.x, c.y - s * 0.18f), s * 0.2f, color, 20, w);
        dl->PathArcTo(ImVec2(c.x, c.y + s * 0.48f), s * 0.4f, IM_PI * 1.1f, IM_PI * 1.9f, 16);
        dl->PathStroke(color, 0, w);
        break;
    case Icon::Wave: // звуковая волна
        for (int i = 0; i < 5; ++i) {
            static const float kHeight[] = { 0.18f, 0.34f, 0.48f, 0.3f, 0.16f };
            const float x = (i - 2) * 0.2f;
            line(x, -kHeight[i], x, kHeight[i], w * 1.2f);
        }
        break;
    case Icon::Spark: { // четырёхлучевая звёздочка ✦
        const ImVec2 p[] = { { c.x, c.y - s * 0.5f }, { c.x + s * 0.12f, c.y - s * 0.12f }, { c.x + s * 0.5f, c.y }, { c.x + s * 0.12f, c.y + s * 0.12f },
                             { c.x, c.y + s * 0.5f }, { c.x - s * 0.12f, c.y + s * 0.12f }, { c.x - s * 0.5f, c.y }, { c.x - s * 0.12f, c.y - s * 0.12f } };
        dl->AddPolyline(p, 8, color, ImDrawFlags_Closed, w);
        break;
    }
    case Icon::Search: // лупа
        dl->AddCircle(ImVec2(c.x - s * 0.08f, c.y - s * 0.08f), s * 0.28f, color, 20, w);
        line(0.13f, 0.13f, 0.42f, 0.42f, w * 1.2f);
        break;
    case Icon::Layers: // окно поверх окна
        dl->AddRect(ImVec2(c.x - s * 0.45f, c.y - s * 0.2f), ImVec2(c.x + s * 0.2f, c.y + s * 0.4f), color, Px(2), 0, w);
        dl->AddRectFilled(ImVec2(c.x - s * 0.2f, c.y - s * 0.45f), ImVec2(c.x + s * 0.45f, c.y + s * 0.15f), color, Px(2));
        break;
    case Icon::Sun: // солнышко — «Внешний вид»
        dl->AddCircle(c, s * 0.2f, color, 16, w);
        for (int i = 0; i < 8; ++i) {
            const float a = i * IM_PI / 4.0f;
            line(std::cos(a) * 0.32f, std::sin(a) * 0.32f, std::cos(a) * 0.46f, std::sin(a) * 0.46f, w);
        }
        break;
    case Icon::Home: // домик
        line(-0.42f, -0.02f, 0.0f, -0.42f, w);
        line(0.0f, -0.42f, 0.42f, -0.02f, w);
        dl->AddRect(ImVec2(c.x - s * 0.3f, c.y - s * 0.12f), ImVec2(c.x + s * 0.3f, c.y + s * 0.4f), color, Px(2), ImDrawFlags_RoundCornersBottom, w);
        break;
    case Icon::Play: {
        const ImVec2 p[] = { { c.x - s * 0.22f, c.y - s * 0.32f }, { c.x + s * 0.32f, c.y }, { c.x - s * 0.22f, c.y + s * 0.32f } };
        dl->AddTriangleFilled(p[0], p[1], p[2], color);
        break;
    }
    case Icon::Pause:
        dl->AddRectFilled(ImVec2(c.x - s * 0.26f, c.y - s * 0.3f), ImVec2(c.x - s * 0.08f, c.y + s * 0.3f), color, Px(1.5f));
        dl->AddRectFilled(ImVec2(c.x + s * 0.08f, c.y - s * 0.3f), ImVec2(c.x + s * 0.26f, c.y + s * 0.3f), color, Px(1.5f));
        break;
    case Icon::Next:
    case Icon::Previous: {
        const float d = icon == Icon::Next ? 1.0f : -1.0f;
        dl->AddTriangleFilled(ImVec2(c.x - d * s * 0.3f, c.y - s * 0.28f), ImVec2(c.x + d * s * 0.16f, c.y), ImVec2(c.x - d * s * 0.3f, c.y + s * 0.28f), color);
        line(d * 0.26f, -0.28f, d * 0.26f, 0.28f, w * 1.3f);
        break;
    }
    case Icon::Phone:
        dl->AddRect(ImVec2(c.x - s * 0.24f, c.y - s * 0.42f), ImVec2(c.x + s * 0.24f, c.y + s * 0.42f), color, Px(3), 0, w);
        line(-0.06f, 0.3f, 0.06f, 0.3f, w);
        break;
    case Icon::Flow: // блоки, соединённые стрелкой — «Сценарии»
        dl->AddRect(ImVec2(c.x - s * 0.46f, c.y - s * 0.38f), ImVec2(c.x - s * 0.1f, c.y - s * 0.06f), color, Px(2), 0, w);
        dl->AddRect(ImVec2(c.x + s * 0.1f, c.y + s * 0.06f), ImVec2(c.x + s * 0.46f, c.y + s * 0.38f), color, Px(2), 0, w);
        line(-0.28f, -0.06f, -0.28f, 0.22f, w);
        line(-0.28f, 0.22f, 0.1f, 0.22f, w);
        break;
    case Icon::Plus:
        line(-0.3f, 0, 0.3f, 0, w * 1.2f);
        line(0, -0.3f, 0, 0.3f, w * 1.2f);
        break;
    case Icon::Trash:
        line(-0.32f, -0.26f, 0.32f, -0.26f, w);
        line(-0.1f, -0.38f, 0.1f, -0.38f, w);
        dl->AddRect(ImVec2(c.x - s * 0.24f, c.y - s * 0.2f), ImVec2(c.x + s * 0.24f, c.y + s * 0.4f), color, Px(2), ImDrawFlags_RoundCornersBottom, w);
        break;
    case Icon::Chevron: // ⌄
        line(-0.4f, -0.18f, 0.0f, 0.22f, w);
        line(0.0f, 0.22f, 0.4f, -0.18f, w);
        break;
    // ---- линейные значки «Авроры» (как Lucide: тонкая линия, скругления), координаты — доли размера s
    case Icon::Sliders: // «Общие»: три ползунка
        for (int i = 0; i < 3; ++i) {
            const float y = -0.3f + i * 0.3f, k = i == 1 ? 0.18f : (i == 0 ? -0.12f : 0.06f);
            line(-0.42f, y, k - 0.08f, y, w);
            line(k + 0.08f, y, 0.42f, y, w);
            line(k - 0.08f, y - 0.1f, k - 0.08f, y + 0.1f, w);
        }
        break;
    case Icon::Globe:
        dl->AddCircle(c, s * 0.42f, color, 28, w);
        dl->AddEllipse(c, ImVec2(s * 0.18f, s * 0.42f), color, 0.0f, 24, w);
        line(-0.42f, 0, 0.42f, 0, w);
        break;
    case Icon::Palette: {
        dl->PathArcTo(c, s * 0.42f, IM_PI * 0.35f, IM_PI * 2.2f, 28);
        dl->PathLineTo(ImVec2(c.x + s * 0.12f, c.y + s * 0.1f));
        dl->PathLineTo(ImVec2(c.x + s * 0.12f, c.y + s * 0.3f));
        dl->PathStroke(color, 0, w);
        for (const ImVec2 d : { ImVec2(-0.2f, -0.14f), ImVec2(0.0f, -0.26f), ImVec2(0.2f, -0.14f), ImVec2(-0.22f, 0.1f) })
            dl->AddCircleFilled(ImVec2(c.x + s * d.x, c.y + s * d.y), s * 0.055f, color, 10);
        break;
    }
    case Icon::Shield: {
        const ImVec2 p[] = { { c.x, c.y - s * 0.46f }, { c.x + s * 0.36f, c.y - s * 0.32f }, { c.x + s * 0.34f, c.y + s * 0.06f },
                             { c.x, c.y + s * 0.46f }, { c.x - s * 0.34f, c.y + s * 0.06f }, { c.x - s * 0.36f, c.y - s * 0.32f } };
        dl->AddPolyline(p, 6, color, ImDrawFlags_Closed, w);
        break;
    }
    case Icon::Plane: { // бумажный самолётик — Telegram
        const ImVec2 p[] = { { c.x + s * 0.44f, c.y - s * 0.4f }, { c.x - s * 0.44f, c.y - s * 0.02f }, { c.x - s * 0.08f, c.y + s * 0.08f }, { c.x + s * 0.04f, c.y + s * 0.42f } };
        dl->AddPolyline(p, 4, color, ImDrawFlags_Closed, w);
        line(-0.08f, 0.08f, 0.44f, -0.4f, w);
        break;
    }
    case Icon::Keyboard:
        dl->AddRect(ImVec2(c.x - s * 0.46f, c.y - s * 0.28f), ImVec2(c.x + s * 0.46f, c.y + s * 0.28f), color, s * 0.08f, 0, w);
        for (int i = 0; i < 4; ++i) dl->AddCircleFilled(ImVec2(c.x + s * (-0.27f + i * 0.18f), c.y - s * 0.1f), s * 0.035f, color, 6);
        line(-0.2f, 0.12f, 0.2f, 0.12f, w);
        break;
    case Icon::Translate: // «文A»
        line(-0.44f, -0.3f, 0.02f, -0.3f, w);
        line(-0.21f, -0.42f, -0.21f, -0.3f, w);
        line(-0.36f, -0.3f, -0.1f, 0.04f, w);
        line(-0.06f, -0.3f, -0.4f, 0.12f, w);
        line(0.0f, 0.44f, 0.2f, -0.06f, w);
        line(0.2f, -0.06f, 0.42f, 0.44f, w);
        line(0.08f, 0.26f, 0.34f, 0.26f, w);
        break;
    case Icon::Wrench:
        dl->PathArcTo(ImVec2(c.x + s * 0.18f, c.y - s * 0.18f), s * 0.22f, IM_PI * 0.95f, IM_PI * 2.55f, 20);
        dl->PathStroke(color, 0, w);
        line(0.02f, -0.02f, -0.36f, 0.36f, w * 1.15f);
        break;
    case Icon::Window:
        dl->AddRect(ImVec2(c.x - s * 0.42f, c.y - s * 0.38f), ImVec2(c.x + s * 0.42f, c.y + s * 0.38f), color, s * 0.1f, 0, w);
        line(-0.42f, -0.14f, 0.42f, -0.14f, w);
        break;
    case Icon::History:
        dl->PathArcTo(c, s * 0.4f, IM_PI * 1.15f, IM_PI * 2.95f, 28);
        dl->PathStroke(color, 0, w);
        line(-0.42f, -0.3f, -0.38f, -0.12f, w);
        line(-0.38f, -0.12f, -0.2f, -0.16f, w);
        line(0, -0.2f, 0, 0.02f, w);
        line(0, 0.02f, 0.14f, 0.12f, w);
        break;
    case Icon::Cloud: // облако с солнышком — погода
        dl->AddCircle(ImVec2(c.x - s * 0.14f, c.y - s * 0.18f), s * 0.14f, color, 16, w);
        dl->PathArcTo(ImVec2(c.x + s * 0.06f, c.y + s * 0.12f), s * 0.2f, IM_PI * 1.05f, IM_PI * 2.0f, 16);
        dl->PathArcTo(ImVec2(c.x + s * 0.3f, c.y + s * 0.22f), s * 0.12f, IM_PI * 1.5f, IM_PI * 2.5f, 10);
        dl->PathLineTo(ImVec2(c.x - s * 0.3f, c.y + s * 0.34f));
        dl->PathArcTo(ImVec2(c.x - s * 0.3f, c.y + s * 0.2f), s * 0.14f, IM_PI * 0.5f, IM_PI * 1.5f, 10);
        dl->PathStroke(color, ImDrawFlags_Closed, w);
        break;
    case Icon::Cpu:
        dl->AddRect(ImVec2(c.x - s * 0.28f, c.y - s * 0.28f), ImVec2(c.x + s * 0.28f, c.y + s * 0.28f), color, s * 0.07f, 0, w);
        dl->AddRect(ImVec2(c.x - s * 0.1f, c.y - s * 0.1f), ImVec2(c.x + s * 0.1f, c.y + s * 0.1f), color, s * 0.02f, 0, w);
        for (int i = -1; i <= 1; i += 2) {
            const float k = i * 0.12f;
            line(k, -0.28f, k, -0.44f, w); line(k, 0.28f, k, 0.44f, w);
            line(-0.28f, k, -0.44f, k, w); line(0.28f, k, 0.44f, k, w);
        }
        break;
    case Icon::Coins:
        dl->AddCircle(ImVec2(c.x - s * 0.1f, c.y - s * 0.08f), s * 0.28f, color, 24, w);
        dl->PathArcTo(ImVec2(c.x + s * 0.14f, c.y + s * 0.14f), s * 0.28f, -IM_PI * 0.2f, IM_PI * 0.95f, 18);
        dl->PathStroke(color, 0, w);
        line(-0.1f, -0.2f, -0.1f, 0.04f, w);
        break;
    case Icon::Music:
        dl->AddCircle(ImVec2(c.x - s * 0.16f, c.y + s * 0.3f), s * 0.13f, color, 14, w);
        line(-0.03f, 0.3f, -0.03f, -0.42f, w);
        line(-0.03f, -0.42f, 0.3f, -0.28f, w);
        break;
    case Icon::Bell:
        dl->PathArcTo(ImVec2(c.x, c.y - s * 0.08f), s * 0.26f, IM_PI, IM_PI * 2.0f, 16);
        dl->PathLineTo(ImVec2(c.x + s * 0.26f, c.y + s * 0.18f));
        dl->PathLineTo(ImVec2(c.x + s * 0.38f, c.y + s * 0.28f));
        dl->PathLineTo(ImVec2(c.x - s * 0.38f, c.y + s * 0.28f));
        dl->PathLineTo(ImVec2(c.x - s * 0.26f, c.y + s * 0.18f));
        dl->PathStroke(color, ImDrawFlags_Closed, w);
        line(-0.08f, 0.42f, 0.08f, 0.42f, w);
        break;
    case Icon::Timer:
        dl->AddCircle(ImVec2(c.x, c.y + s * 0.06f), s * 0.36f, color, 28, w);
        line(-0.1f, -0.46f, 0.1f, -0.46f, w);
        line(0, 0.06f, 0.12f, -0.1f, w);
        break;
    case Icon::Key:
        dl->AddCircle(ImVec2(c.x - s * 0.2f, c.y + s * 0.18f), s * 0.17f, color, 16, w);
        line(-0.08f, 0.06f, 0.38f, -0.4f, w);
        line(0.22f, -0.24f, 0.32f, -0.14f, w);
        line(0.3f, -0.32f, 0.4f, -0.22f, w);
        break;
    case Icon::Bolt: {
        const ImVec2 p[] = { { c.x + s * 0.06f, c.y - s * 0.46f }, { c.x - s * 0.3f, c.y + s * 0.06f }, { c.x - s * 0.02f, c.y + s * 0.06f },
                             { c.x - s * 0.06f, c.y + s * 0.46f }, { c.x + s * 0.3f, c.y - s * 0.06f }, { c.x + s * 0.02f, c.y - s * 0.06f } };
        dl->AddPolyline(p, 6, color, ImDrawFlags_Closed, w);
        break;
    }
    case Icon::Image:
        dl->AddRect(ImVec2(c.x - s * 0.42f, c.y - s * 0.36f), ImVec2(c.x + s * 0.42f, c.y + s * 0.36f), color, s * 0.08f, 0, w);
        dl->AddCircle(ImVec2(c.x - s * 0.16f, c.y - s * 0.12f), s * 0.07f, color, 10, w);
        line(-0.42f, 0.28f, 0.08f, -0.06f, w);
        line(0.08f, -0.06f, 0.42f, 0.2f, w);
        break;
    case Icon::Font: // «Aa»
        line(-0.42f, 0.32f, -0.2f, -0.34f, w);
        line(-0.2f, -0.34f, 0.02f, 0.32f, w);
        line(-0.33f, 0.08f, -0.07f, 0.08f, w);
        dl->AddCircle(ImVec2(c.x + s * 0.24f, c.y + s * 0.17f), s * 0.15f, color, 14, w);
        line(0.39f, 0.0f, 0.39f, 0.32f, w);
        break;
    case Icon::Eye:
        dl->PathArcTo(ImVec2(c.x, c.y + s * 0.42f), s * 0.62f, IM_PI * 1.2f, IM_PI * 1.8f, 16);
        dl->PathArcTo(ImVec2(c.x, c.y - s * 0.42f), s * 0.62f, IM_PI * 0.2f, IM_PI * 0.8f, 16);
        dl->PathStroke(color, ImDrawFlags_Closed, w);
        dl->AddCircle(c, s * 0.12f, color, 14, w);
        break;
    case Icon::Info:
        dl->AddCircle(c, s * 0.42f, color, 28, w);
        line(0, -0.04f, 0, 0.22f, w);
        dl->AddCircleFilled(ImVec2(c.x, c.y - s * 0.18f), s * 0.045f, color, 8);
        break;
    case Icon::Pie:
        dl->AddCircle(c, s * 0.42f, color, 28, w);
        dl->AddCircle(c, s * 0.14f, color, 16, w);
        for (int i = 0; i < 4; ++i) {
            const float a = IM_PI * 0.25f + i * IM_PI * 0.5f;
            line(std::cos(a) * 0.14f, std::sin(a) * 0.14f, std::cos(a) * 0.42f, std::sin(a) * 0.42f, w);
        }
        break;
    case Icon::Mouse:
        dl->AddRect(ImVec2(c.x - s * 0.26f, c.y - s * 0.42f), ImVec2(c.x + s * 0.26f, c.y + s * 0.42f), color, s * 0.26f, 0, w);
        line(0, -0.26f, 0, -0.1f, w);
        break;
    case Icon::Calendar:
        dl->AddRect(ImVec2(c.x - s * 0.4f, c.y - s * 0.32f), ImVec2(c.x + s * 0.4f, c.y + s * 0.4f), color, s * 0.08f, 0, w);
        line(-0.4f, -0.1f, 0.4f, -0.1f, w);
        line(-0.18f, -0.44f, -0.18f, -0.24f, w);
        line(0.18f, -0.44f, 0.18f, -0.24f, w);
        break;
    case Icon::Moon:
        dl->PathArcTo(c, s * 0.4f, IM_PI * 0.3f, IM_PI * 1.85f, 24);
        dl->PathArcTo(ImVec2(c.x + s * 0.16f, c.y - s * 0.12f), s * 0.28f, IM_PI * 1.5f, IM_PI * 0.55f, 18);
        dl->PathStroke(color, ImDrawFlags_Closed, w);
        break;
    case Icon::Link:
        dl->AddRect(ImVec2(c.x - s * 0.46f, c.y - s * 0.14f), ImVec2(c.x - s * 0.02f, c.y + s * 0.14f), color, s * 0.14f, 0, w);
        dl->AddRect(ImVec2(c.x + s * 0.02f, c.y - s * 0.14f), ImVec2(c.x + s * 0.46f, c.y + s * 0.14f), color, s * 0.14f, 0, w);
        line(-0.16f, 0, 0.16f, 0, w);
        break;
    case Icon::Ruler:
        dl->AddRect(ImVec2(c.x - s * 0.46f, c.y - s * 0.16f), ImVec2(c.x + s * 0.46f, c.y + s * 0.16f), color, s * 0.05f, 0, w);
        for (int i = 0; i < 4; ++i) line(-0.27f + i * 0.18f, -0.16f, -0.27f + i * 0.18f, i % 2 ? -0.02f : 0.04f, w);
        break;
    case Icon::Clip: { // скрепка
        dl->PathArcTo(ImVec2(c.x + s * 0.08f, c.y - s * 0.22f), s * 0.17f, IM_PI, IM_PI * 2.0f, 12);
        dl->PathLineTo(ImVec2(c.x + s * 0.25f, c.y + s * 0.22f));
        dl->PathArcTo(ImVec2(c.x - s * 0.02f, c.y + s * 0.22f), s * 0.27f, 0.0f, IM_PI, 14);
        dl->PathLineTo(ImVec2(c.x - s * 0.29f, c.y - s * 0.1f));
        dl->PathStroke(color, 0, w);
        line(-0.11f, -0.12f, -0.11f, 0.2f, w);
        break;
    }
    case Icon::Grid: // четыре плитки
        for (int i = 0; i < 4; ++i) {
            const float x = (i % 2) ? 0.06f : -0.42f, y = (i / 2) ? 0.06f : -0.42f;
            dl->AddRect(ImVec2(c.x + s * x, c.y + s * y), ImVec2(c.x + s * (x + 0.36f), c.y + s * (y + 0.36f)), color, Px(2), 0, w);
        }
        break;
    }
}

// «компактный минимализм»: подписи и текст в элементах — Theme::kControlText (кроме крупных шрифтов заголовков)
static float FontPx(ImFont* f) { return Theme::Aurora() && (f == Theme::semibold || f == Theme::body) ? Px(Theme::kControlText) : f->LegacySize; }

namespace {
    // ---- кнопки по его примерам: «полка» и выпуклая плитка ----
    // тёмная тема — стеклянная полка, выбранное — белая выпуклая плитка; светлая — мягкая светлая полка, выбранное — чёрная
    bool LightLook() { return Theme::Light() || Theme::Paper(); }
    ImU32 TrayFill(float hover) { // плоская подложка невыбранного
        return LightLook() ? IM_COL32(0, 0, 0, static_cast<int>(9 + 9 * hover)) : IM_COL32(255, 255, 255, static_cast<int>(13 + 12 * hover));
    }
    ImU32 RaisedInk() { return Theme::Aurora() ? Theme::kInk : LightLook() ? IM_COL32(255, 255, 255, 255) : IM_COL32(27, 23, 29, 255); }
    void Raised(ImDrawList* dl, ImVec2 a, ImVec2 b, float r, float alpha = 1.0f, float hover = 0.0f, bool held = false) {
        if (alpha <= 0.01f) return;
        if (Theme::Aurora()) { // «Аврора»: выбранный сегмент — плотная плашка цвета поверхности с короткой тенью
            Theme::SoftShadow(dl, a, b, r, Theme::Px(1), Theme::Px(4), Theme::ShadowColor(alpha * (Theme::Light() ? 1.2f : 0.8f)));
            const ImU32 solid = Theme::SurfaceSolid();
            const Theme::Color base{ static_cast<float>(solid & 0xFF), static_cast<float>((solid >> 8) & 0xFF), static_cast<float>((solid >> 16) & 0xFF) };
            dl->AddRectFilled(a, b, base.Mix(Theme::Light() ? Theme::Color{ 250, 249, 252 } : Theme::Accent(), (Theme::Light() ? 0.35f : 0.12f) + 0.06f * hover).WithAlpha(alpha), r);
            dl->AddRect(a, b, Theme::Line(1.2f * alpha), r, 0, Theme::Px(1.0f));
            return;
        }
        const bool light = LightLook();
        if (held) { a = ImVec2(a.x + Theme::Px(1), a.y + Theme::Px(1)); b = ImVec2(b.x - Theme::Px(1), b.y - Theme::Px(1)); }
        const float drop = Theme::Px(held ? 1.5f : 3.0f);
        for (int i = 3; i >= 1; --i) { // мягкая тень снизу
            const float g = Theme::Px(2.0f) * i;
            dl->AddRectFilled(ImVec2(a.x - g * 0.5f, a.y + drop - g * 0.3f), ImVec2(b.x + g * 0.5f, b.y + drop + g), IM_COL32(0, 0, 0, static_cast<int>((light ? 12 : 34) * alpha / i)), r + g);
        }
        const Theme::Color top = light ? Theme::Color{ 66, 58, 72 } : Theme::Color{ 252, 249, 253 };
        const Theme::Color bottom = light ? Theme::Color{ 22, 18, 26 } : Theme::Color{ 222, 214, 228 };
        const Theme::Color lift = light ? Theme::Color{ 90, 80, 98 } : Theme::Color{ 255, 255, 255 };
        Visuals::GradientRoundRect(dl, a, b, r, ImVec2((a.x + b.x) * 0.5f, a.y), top.Mix(lift, 0.3f * hover).WithAlpha(alpha), bottom.Mix(lift, 0.2f * hover).WithAlpha(alpha));
        const int start = dl->VtxBuffer.Size; // блик по верхнему краю
        dl->AddRect(a, b, IM_COL32(255, 255, 255, static_cast<int>((light ? 50 : 140) * alpha)), r, 0, Theme::Px(1.0f));
        const float h = std::max(b.y - a.y, 1.0f);
        for (int i = start; i < dl->VtxBuffer.Size; ++i) {
            ImDrawVert& v = dl->VtxBuffer[i];
            const float k = std::clamp(1.0f - (v.pos.y - a.y) / (h * 0.45f), 0.0f, 1.0f);
            v.col = (v.col & ~IM_COL32_A_MASK) | (static_cast<ImU32>(((v.col >> IM_COL32_A_SHIFT) & 0xFF) * k) << IM_COL32_A_SHIFT);
        }
    }
}

namespace {
    // Плавная анимация наведения для любого элемента: 0 — нет, 1 — мышь на нём
    float HoverAnim(ImGuiID id, bool hovered, float speed = 10.0f) {
        static std::unordered_map<ImGuiID, float> s_hover;
        float& t = s_hover[id];
        (void)speed; // все наведения — одной длительностью, не зависят от частоты кадров
        Theme::Motion::To(t, hovered ? 1.0f : 0.0f, ImGui::GetIO().DeltaTime, Theme::Motion::kFast);
        return t;
    }

    ImU32 Lerp(ImU32 a, ImU32 b, float t) {
        const ImVec4 x = ImGui::ColorConvertU32ToFloat4(a), y = ImGui::ColorConvertU32ToFloat4(b);
        return ImGui::ColorConvertFloat4ToU32(ImVec4(x.x + (y.x - x.x) * t, x.y + (y.y - x.y) * t, x.z + (y.z - x.z) * t, x.w + (y.w - x.w) * t));
    }
}

Widgets::Icon Widgets::IconFor(const char* title) {
    if (!title) return Icon::Spark;
    struct Pair { const char* word; Icon icon; };
    static const Pair kWords[] = { // по словам в русском названии (первое совпадение); порядок важен — частное раньше общего
        { "Настроить", Icon::Wrench }, { "Сочетание", Icon::Keyboard }, { "Раскладка", Icon::Keyboard }, { "клавиш", Icon::Keyboard },
        { "Переводить на", Icon::Globe }, { "Как переводить", Icon::Spark }, { "еревод", Icon::Translate },
        { "Чем открывать", Icon::Mouse }, { "нажатием", Icon::Mouse }, { "руговое", Icon::Pie }, { "руговом", Icon::Pie },
        { "Островок", Icon::Window }, { "островк", Icon::Window }, { "Оверлей", Icon::Window }, { "Окно", Icon::Window }, { "кнопками окна", Icon::Window },
        { "Общ", Icon::Sliders }, { "Синхрониз", Icon::Phone }, { "елефон", Icon::Phone },
        { "Телеграм", Icon::Plane }, { "телеграм", Icon::Plane }, { "Telegram", Icon::Plane },
        { "Токен", Icon::Key }, { "Ключ", Icon::Key }, { "Код", Icon::Lock }, { "Блокир", Icon::Lock }, { "Безопас", Icon::Shield }, { "Кому можно", Icon::Shield },
        { "Уведомлен", Icon::Bell }, { "Напомина", Icon::Bell }, { "Музык", Icon::Music }, { "песен", Icon::Music }, { "Волна", Icon::Music },
        { "Секундомер", Icon::Timer }, { "Фокусировка", Icon::Timer }, { "Время", Icon::Timer }, { "Часы", Icon::Timer },
        { "Погода", Icon::Cloud }, { "Город", Icon::Cloud }, { "облак", Icon::Cloud }, { "Облак", Icon::Cloud },
        { "Календарь", Icon::Calendar }, { "Курс", Icon::Coins }, { "Валют", Icon::Coins }, { "Мониторинг", Icon::Cpu }, { "видеокарт", Icon::Cpu },
        { "процессор", Icon::Cpu }, { "Слои", Icon::Cpu }, { "Потоки", Icon::Cpu }, { "нагрузки", Icon::Cpu },
        { "Виджет", Icon::Grid }, { "Заметки", Icon::Book }, { "Журнал", Icon::Book }, { "Свои указания", Icon::Book }, { "База знаний", Icon::Book },
        { "Что помнить", Icon::Book }, { "Памят", Icon::Book }, { "памят", Icon::Book },
        { "Скачать", Icon::Download }, { "Загрузки", Icon::Download }, { "Удал", Icon::Trash },
        { "Шрифт", Icon::Font }, { "Размер", Icon::Ruler }, { "Фон", Icon::Image }, { "обои", Icon::Image }, { "Обои", Icon::Image }, { "Снимки", Icon::Image },
        { "Внешний", Icon::Palette }, { "Тема", Icon::Palette }, { "вет", Icon::Palette }, { "Стекло", Icon::Palette }, { "Форма", Icon::Palette }, { "Эффект", Icon::Palette },
        { "Глаз", Icon::Eye }, { "глаз", Icon::Eye }, { "Зарядка", Icon::Bolt }, { "Запуск", Icon::Bolt }, { "Загружать", Icon::Bolt },
        { "Фоновый", Icon::Moon }, { "фоне", Icon::Moon }, { "Адрес", Icon::Link }, { "Поиск", Icon::Search }, { "Поисковик", Icon::Search },
        { "Язык", Icon::Globe }, { "язык", Icon::Globe }, { "Имя", Icon::User }, { "зовут", Icon::User }, { "Обращаться", Icon::User },
        { "распознав", Icon::Mic }, { "кашель", Icon::Mic }, { "Пауза", Icon::Mic }, { "олос", Icon::Wave }, { "речи", Icon::Wave },
        { "произносить", Icon::Wave }, { "Высота", Icon::Wave }, { "Обновлен", Icon::History }, { "Автообнов", Icon::History },
        { "По умолчанию", Icon::History }, { "Версия", Icon::Info }, { "О прил", Icon::Info }, { "О програм", Icon::Info },
        { "простыми словами", Icon::Info }, { "Как это", Icon::Info }, { "Обучение", Icon::Info },
        { "Discord", Icon::Play }, { "игры", Icon::Play }, { "видео", Icon::Play }, { "Анимир", Icon::Play }, { "анимац", Icon::Play },
    };
    for (const Pair& p : kWords) if (std::strstr(title, p.word)) return p.icon;
    return Icon::Spark; // ИИ, нейросеть, характер и всё остальное
}

void Widgets::SettingIcon(ImDrawList* dl, ImVec2 at, float size, const char* title) {
    Theme::IconTile(dl, at, size, size * 0.34f);
    DrawIcon(dl, IconFor(title), ImVec2(at.x + size * 0.5f, at.y + size * 0.5f), size * 0.5f, Theme::Accent().WithAlpha(1.0f));
}

bool Widgets::IconButton(const char* id, ImVec2 pos, float size, Icon icon, bool danger, bool plate) {
    ImGui::SetCursorScreenPos(pos);
    const bool pressed = ImGui::InvisibleButton(id, ImVec2(size, size));
    const bool held = ImGui::IsItemActive();
    const float t = HoverAnim(ImGui::GetItemID(), ImGui::IsItemHovered());
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 max(pos.x + size, pos.y + size);
    const float round = Px(8);
    // как кнопки окна Windows 11: в покое почти не видно, под мышью — ровная подложка, «закрыть» — красная
    if (plate) dl->AddRectFilled(pos, max, Theme::Overlay(8), round);
    if (danger && t > 0.01f) dl->AddRectFilled(pos, max, IM_COL32(196, 43, 28, static_cast<int>((held ? 190 : 235) * t)), round);
    else if (t > 0.01f) dl->AddRectFilled(pos, max, Theme::Overlay(static_cast<int>((held ? 12 : 20) * t)), round);
    if (plate) dl->AddRect(pos, max, Theme::Overlay(16), round, 0, Px(1.0f));
    const ImU32 ink = danger ? Lerp(Theme::kInkSoft, IM_COL32(255, 255, 255, 255), t) : Lerp(Theme::kInkSoft, Theme::kInk, t);
    DrawIcon(dl, icon, ImVec2(pos.x + size * 0.5f, pos.y + size * 0.5f), size * 0.42f, ink);
    return pressed;
}

// всплывающий список: плотная поверхность на тон светлее панели — в одном семействе со стеклянными плашками, но читается поверх них
static ImU32 MenuFill() {
    if (Theme::Light()) return Theme::SurfaceSolid();
    const ImU32 solid = Theme::SurfaceSolid();
    const Theme::Color base{ static_cast<float>(solid & 0xFF), static_cast<float>((solid >> 8) & 0xFF), static_cast<float>((solid >> 16) & 0xFF) };
    return base.Mix(Theme::Color{ 255, 255, 255 }, 0.07f).Mix(Theme::Accent(), 0.06f).WithAlpha(1.0f);
}

// ─── Единый вид всех всплывающих панелей: списки, меню, выбор цвета ───
// Раньше у них было 5 разных фонов (часть полупрозрачные — содержимое просвечивало), скругления 8/12/14/16 и ни одной тени:
// панель выглядела наклеенной поверх страницы. Теперь: плотный фон на тон светлее страницы, тонкий край, мягкая тень,
// одно скругление, появление 170 мс (прозрачность + сдвиг 4 px от поля, к которому панель привязана).
static constexpr float kMenuRound = 12.0f;
static constexpr float kMenuGap = 6.0f; // зазор между полем и его списком

static ImU32 MulAlpha(ImU32 c, float k) {
    const ImU32 a = static_cast<ImU32>(((c >> IM_COL32_A_SHIFT) & 0xFF) * std::clamp(k, 0.0f, 1.0f) + 0.5f);
    return (c & ~IM_COL32_A_MASK) | (a << IM_COL32_A_SHIFT);
}

static void PushMenuStyle() {
    ImGui::PushStyleColor(ImGuiCol_PopupBg, MenuFill());
    ImGui::PushStyleColor(ImGuiCol_Border, Theme::Light() ? IM_COL32(20, 22, 30, 30) : IM_COL32(255, 255, 255, 26));
    ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, Px(kMenuRound));
    ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, Px(1.0f));
}
static void PopMenuStyle() { ImGui::PopStyleVar(2); ImGui::PopStyleColor(2); }

// Тень под текущей всплывающей панелью. Рисуется в её же слое, но только снаружи прямоугольника (полосы вокруг),
// чтобы не затемнить фон и полосу прокрутки, которые ImGui уже нарисовал; в углах фон и край дорисовываются поверх тени.
static void PaintMenuShadow(float alpha) {
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    ImDrawList* dl = w->DrawList;
    const ImVec2 a = w->Pos, b(w->Pos.x + w->Size.x, w->Pos.y + w->Size.y);
    const float r = Px(kMenuRound), off = Px(6), blur = Px(24), reach = blur * 0.5f + off + Px(1);
    const ImU32 shadow = Theme::Light() ? IM_COL32(20, 16, 40, static_cast<int>(40 * alpha)) : IM_COL32(0, 0, 0, static_cast<int>(130 * alpha));
    const ImVec2 strips[4][2] = {
        { ImVec2(a.x - reach, a.y - reach), ImVec2(b.x + reach, a.y + r) },  // сверху (с углами)
        { ImVec2(a.x - reach, b.y - r), ImVec2(b.x + reach, b.y + reach) },  // снизу (с углами)
        { ImVec2(a.x - reach, a.y + r), ImVec2(a.x, b.y - r) },              // слева
        { ImVec2(b.x, a.y + r), ImVec2(b.x + reach, b.y - r) },              // справа
    };
    const ImGuiStyle& st = ImGui::GetStyle();
    const ImU32 fill = MulAlpha(ImGui::GetColorU32(ImGuiCol_PopupBg), alpha), edge = MulAlpha(ImGui::GetColorU32(ImGuiCol_Border), alpha);
    for (int i = 0; i < 4; ++i) {
        dl->PushClipRect(strips[i][0], strips[i][1], false);
        Theme::SoftShadow(dl, a, b, r, off, blur, shadow);
        if (i < 2) { // углы: вернуть фон и край поверх тени (содержимое ещё не нарисовано — оно ляжет сверху)
            const float y0 = i == 0 ? a.y : b.y - r, y1 = i == 0 ? a.y + r : b.y;
            for (float x0 : { a.x, b.x - r }) {
                dl->PushClipRect(ImVec2(x0, y0), ImVec2(x0 + r, y1), true);
                dl->AddRectFilled(a, b, fill, st.PopupRounding);
                if (st.PopupBorderSize > 0.0f) dl->AddRect(a, b, edge, st.PopupRounding, 0, st.PopupBorderSize);
                dl->PopClipRect();
            }
        }
        dl->PopClipRect();
    }
}

// Появление: 0 → 1 за ~170 мс (ease-out). Ключ — id панели; закрылась — счётчик сбрасывается.
static float MenuOpenAnim(ImGuiID key, bool open) {
    static std::unordered_map<ImGuiID, float> s_t;
    float& t = s_t[key];
    if (!open) { t = 0.0f; return 0.0f; }
    t = std::min(1.0f, t + ImGui::GetIO().DeltaTime * 6.0f);
    return 1.0f - std::pow(1.0f - t, 3.0f);
}

void Widgets::Tooltip(const char* fmt, ...) {
    // было: подсказка брала шрифт того места, где её вызвали (у капсулы — крупный) и стиль ImGui по умолчанию
    char text[512];
    va_list args; va_start(args, fmt); vsnprintf(text, sizeof(text), fmt, args); va_end(args);
    ImGui::PushStyleColor(ImGuiCol_PopupBg, MenuFill());
    ImGui::PushStyleColor(ImGuiCol_Border, Theme::Overlay(30));
    ImGui::PushStyleColor(ImGuiCol_Text, Theme::kInkSoft);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Px(10), Px(6)));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, Px(8));
    ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, Px(8));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, Px(1));
    ImGui::PushFont(Theme::semibold, Px(12.5f));
    if (ImGui::BeginTooltip()) {
        ImGui::PushTextWrapPos(Px(320));
        ImGui::TextUnformatted(text);
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
    ImGui::PopFont();
    ImGui::PopStyleVar(4);
    ImGui::PopStyleColor(3);
}

bool Widgets::BeginCombo(const char* id, const char* preview, float width, int flags) {
    // поле выбора — как в Windows 11: светлая полупрозрачная кнопка, у открытого — полоска любимого цвета снизу
    ImGui::PushStyleColor(ImGuiCol_FrameBg, Theme::Control(Theme::Paper() ? 9 : 15));
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, Theme::Control(Theme::Paper() ? 14 : 24));
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, Theme::Control(Theme::Paper() ? 11 : 12));
    ImGui::PushStyleColor(ImGuiCol_Border, Theme::Overlay(Theme::Paper() ? 22 : 30));
    PushMenuStyle(); // список — общим видом всплывающих панелей (фон, край, скругление), а не своим отдельным оттенком
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, Px(8)); // поля и кнопки — 8, как во всём приложении (было 10)
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Px(6), Px(6)));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(Px(14), Px(9))); // поле — той же высоты, что кнопки (≈36)
    ImGui::PushFont(Theme::semibold, FontPx(Theme::semibold));
    ImGui::SetNextItemWidth(width);
    ImDrawList* dl = ImGui::GetWindowDrawList(); // стрелка и полоска — в окне поля, под списком (раньше рисовались поверх него)
    const ImGuiID comboId = ImGui::GetID(id);
    const float appear = MenuOpenAnim(comboId, ImGui::IsPopupOpen(comboId, ImGuiPopupFlags_None));
    if (appear > 0.0f) ImGui::SetNextWindowBgAlpha(ImGui::GetStyleColorVec4(ImGuiCol_PopupBg).w * appear); // фон списка проявляется, поле — нет
    // место поля — до BeginCombo: у открытого «последний элемент» уже окно списка, и стрелка уезжала
    const ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + width, a.y + ImGui::GetFrameHeight());
    const bool open = ImGui::BeginCombo(id, preview, flags | ImGuiComboFlags_NoArrowButton);
    const float t = HoverAnim(comboId, ImGui::IsMouseHoveringRect(a, b) || open);
    if (open) dl->AddRectFilled(ImVec2(a.x + Px(8), b.y - Px(2)), ImVec2(b.x - Px(8), b.y), Theme::Accent().WithAlpha(1.0f), Px(1));
    // стрелка: вниз, а у открытого — вверх
    const ImVec2 c(b.x - Px(16), (a.y + b.y) * 0.5f + Px(1));
    const float s = Px(10) * 0.4f;
    const float flip = open ? -1.0f : 1.0f;
    const ImU32 color = Lerp(Theme::kInkMuted, Theme::kInk, t);
    dl->AddLine(ImVec2(c.x - s, c.y - s * 0.45f * flip), ImVec2(c.x, c.y + s * 0.55f * flip), color, Px(1.5f));
    dl->AddLine(ImVec2(c.x, c.y + s * 0.55f * flip), ImVec2(c.x + s, c.y - s * 0.45f * flip), color, Px(1.5f));
    if (!open) { // закрыт — стиль снимаем сразу; открыт — в EndCombo, после того как список закроется
        ImGui::PopFont();
        ImGui::PopStyleVar(3);
        PopMenuStyle();
        ImGui::PopStyleColor(4);
        return false;
    }
    { // список отходит от поля на 6 px (вниз или вверх — куда ImGui его поставил) и приезжает к этому месту на 4 px
        const ImVec2 pos = ImGui::GetWindowPos();
        const bool below = pos.y >= b.y - 1.0f;
        const float shift = (Px(kMenuGap) + Px(4) * (1.0f - appear)) * (below ? 1.0f : -1.0f);
        ImGui::SetWindowPos(ImVec2(pos.x, pos.y + shift));
    }
    PaintMenuShadow(appear);
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * appear); // пункты проявляются вместе с фоном
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(Px(2), Px(2))); // только внутри списка
    return true;
}

void Widgets::EndCombo() {
    ImGui::PopStyleVar(2); // отступы и прозрачность пунктов — внутри списка
    ImGui::EndCombo();
    ImGui::PopFont();     // и стиль поля — снаружи, где его ставили
    ImGui::PopStyleVar(3);
    PopMenuStyle();
    ImGui::PopStyleColor(4);
}

// Пункт списка: высокий, у выбранного — галочка справа
bool Widgets::ComboItem(const char* label, bool selected, ImFont* font) {
    // пункт как в списках Windows 11: подсветка-подложка, у выбранного — короткая полоска любимого цвета слева
    for (ImGuiCol col : { ImGuiCol_Header, ImGuiCol_HeaderHovered, ImGuiCol_HeaderActive, ImGuiCol_Text }) ImGui::PushStyleColor(col, IM_COL32(0, 0, 0, 0));
    const bool clicked = ImGui::Selectable(label, selected, 0, ImVec2(0, Px(34)));
    ImGui::PopStyleColor(4);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    // подсветка — на всю ширину списка с одинаковым полем 6–7 px со всех сторон (ImGui сдвигает пункты списка на отступ поля,
    // и подложка висела с большим зазором слева и справа)
    const ImVec2 a(dl->GetClipRectMin().x, ImGui::GetItemRectMin().y), b(dl->GetClipRectMax().x, ImGui::GetItemRectMax().y);
    const float hover = HoverAnim(ImGui::GetItemID(), ImGui::IsItemHovered());
    const float pick = HoverAnim(ImGui::GetItemID() + 1, selected, 14.0f);
    if (pick > 0.01f) dl->AddRectFilled(a, b, Theme::Overlay(static_cast<int>(16 * pick)), Px(6));
    if (hover > 0.01f) dl->AddRectFilled(a, b, Theme::Overlay(static_cast<int>(14 * hover)), Px(6));
    if (pick > 0.01f) {
        const float cy = (a.y + b.y) * 0.5f, half = Px(8) * pick;
        dl->AddRectFilled(ImVec2(a.x + Px(1), cy - half), ImVec2(a.x + Px(4), cy + half), Theme::Accent().WithAlpha(1.0f), Px(2));
    }
    // все пункты — шрифтом приложения одного размера; у выбора шрифта образец «Аа» этим шрифтом справа (было: каждое название
    // своим шрифтом — строки разной высоты и ширины, «как вырезано и вставлено»)
    const float size = FontPx(Theme::semibold); // тем же размером, что и текст в самом поле (было 13.5 — мельче поля, «как вырезано»)
    const float sample = font ? Px(30) : 0.0f;
    dl->PushClipRect(a, ImVec2(b.x - Px(8) - sample, b.y), true);
    dl->AddText(Theme::semibold, size, ImVec2(std::round(ImGui::GetWindowPos().x + Px(14)), std::round((a.y + b.y) * 0.5f - size * 0.55f)), selected ? Theme::kInk : Theme::kInkSoft, label);
    dl->PopClipRect();
    if (font) {
        const float fs = Px(15.0f);
        const ImVec2 ts = font->CalcTextSizeA(fs, FLT_MAX, 0.0f, "Аа");
        dl->AddText(font, fs, ImVec2(std::round(b.x - Px(12) - ts.x), std::round((a.y + b.y) * 0.5f - ts.y * 0.5f)), Theme::kInkMuted, "Аа");
    }
    return clicked;
}

bool Widgets::Combo(const char* id, int* current, const char* const items[], int count, float width) {
    bool changed = false;
    if (BeginCombo(id, *current >= 0 && *current < count ? items[*current] : "", width)) {
        for (int i = 0; i < count; ++i)
            if (ComboItem(items[i], i == *current)) { *current = i; changed = true; }
        EndCombo();
    }
    return changed;
}

bool Widgets::Check(const char* label, bool* value) {
    const float box = Px(20), gap = Px(10);
    const float wrap = std::max(Px(120), ImGui::GetContentRegionAvail().x - box - gap);
    const ImVec2 textSize = Theme::semibold->CalcTextSizeA(FontPx(Theme::semibold), FLT_MAX, wrap, label);
    const ImVec2 pos = ImGui::GetCursorScreenPos(), size(box + gap + textSize.x, std::max(Px(32), textSize.y + Px(10)));
    ImGui::PushID(label);
    const bool clicked = ImGui::InvisibleButton("##check", size);
    const ImGuiID id = ImGui::GetItemID();
    ImGui::PopID();
    if (clicked) *value = !*value;
    const float hover = HoverAnim(id, ImGui::IsItemHovered());
    const float on = HoverAnim(id + 1, *value, 14.0f);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float y = std::floor(pos.y + (size.y - box) * 0.5f);
    const ImVec2 a(pos.x, y), b(pos.x + box, y + box);
    // квадратик по его примерам: пустой — плоский на «полке», отмеченный — выпуклая плитка с галочкой
    dl->AddRectFilled(a, b, TrayFill(hover), Px(7));
    Raised(dl, a, b, Px(7), on, hover);
    {
        const ImVec2 c(a.x + box * 0.5f, a.y + box * 0.5f);
        const ImU32 ink = RaisedInk();
        const ImU32 mark = on > 0.02f ? (ink & ~IM_COL32_A_MASK) | (static_cast<ImU32>(255 * on) << IM_COL32_A_SHIFT) : Theme::Overlay(static_cast<int>(40 + 40 * hover));
        dl->AddLine(ImVec2(c.x - Px(5), c.y + Px(0.5f)), ImVec2(c.x - Px(1.5f), c.y + Px(4)), mark, Px(1.8f));
        dl->AddLine(ImVec2(c.x - Px(1.5f), c.y + Px(4)), ImVec2(c.x + Px(5.5f), c.y - Px(4)), mark, Px(1.8f));
    }
    dl->AddText(Theme::semibold, FontPx(Theme::semibold), ImVec2(pos.x + box + gap, pos.y + (size.y - textSize.y) * 0.5f), *value ? Theme::kInk : Theme::kInkSoft, label, nullptr, wrap);
    return clicked;
}

bool Widgets::Radio(const char* label, bool active) {
    const ImVec2 textSize = TextSize(Theme::semibold, label);
    const ImVec2 pos = ImGui::GetCursorScreenPos(), size(textSize.x + Px(30), std::max(Px(34), textSize.y + Px(12)));
    ImGui::PushID(label);
    const bool clicked = ImGui::InvisibleButton("##radio", size);
    const ImGuiID id = ImGui::GetItemID();
    ImGui::PopID();
    const float hover = HoverAnim(id, ImGui::IsItemHovered());
    const float on = HoverAnim(id + 1, active, 14.0f);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 b(pos.x + size.x, pos.y + size.y);
    const float round = size.y * 0.5f;
    // по его примерам: невыбранная — плоская на «полке», выбранная — выпуклая плитка (белая в тёмной теме, чёрная в светлой)
    dl->AddRectFilled(pos, b, TrayFill(hover), round);
    Raised(dl, pos, b, round, on, hover, ImGui::IsItemActive());
    Text(dl, Theme::semibold, ImVec2(pos.x + Px(15), pos.y + (size.y - textSize.y) * 0.5f), Lerp(Lerp(Theme::kInkMuted, Theme::kInk, hover), RaisedInk(), on), label);
    return clicked;
}

bool Widgets::Slider(const char* id, int* value, int min, int max, const char* format, float width) {
    char text[32];
    snprintf(text, sizeof(text), format, *value);
    const float valueWidth = Px(62), height = Px(28), knobR = Px(10), trackH = Px(4);
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    // ручка целиком внутри дорожки: 0% — ровно с левого края, 100% — с правого, середина значения — ровно посередине
    const float trackLeft = std::floor(pos.x + knobR), trackWidth = std::floor(std::max(Px(60), width - valueWidth - knobR * 2));
    ImGui::InvisibleButton(id, ImVec2(width, height));
    const ImGuiID item = ImGui::GetItemID();
    const bool active = ImGui::IsItemActive();
    bool changed = false;
    if (active && max > min) {
        const float k = std::clamp((ImGui::GetIO().MousePos.x - trackLeft) / trackWidth, 0.0f, 1.0f);
        const int next = min + static_cast<int>(std::lround(k * (max - min)));
        if (next != *value) { *value = next; changed = true; ImGui::MarkItemEdited(item); }
    }
    const float hover = HoverAnim(item, ImGui::IsItemHovered() || active);
    const float press = HoverAnim(item + 1, active, 14.0f);
    const float k = max > min ? std::clamp(static_cast<float>(*value - min) / (max - min), 0.0f, 1.0f) : 0.0f;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float cy = std::floor(pos.y + height * 0.5f) + 0.5f, knobX = std::round(trackLeft + trackWidth * k);
    const ImVec2 a(trackLeft, cy - trackH * 0.5f), b(trackLeft + trackWidth, cy + trackH * 0.5f);
    dl->AddRectFilled(a, b, Theme::Overlay(Theme::Paper() ? 26 : 40), trackH * 0.5f);
    if (knobX - a.x >= trackH) dl->AddRectFilled(a, ImVec2(knobX, b.y), LightLook() ? IM_COL32(40, 34, 46, 230) : IM_COL32(240, 234, 244, 220), trackH * 0.5f);
    const float middle = std::round(trackLeft + trackWidth * 0.5f); // метка середины
    dl->AddLine(ImVec2(middle, b.y + Px(5)), ImVec2(middle, b.y + Px(8)), Theme::Overlay(36), Px(1));
    // ручка Windows 11: светлый кружок с точкой любимого цвета, под мышью точка больше, при нажатии — меньше
    Raised(dl, ImVec2(knobX - knobR, cy - knobR), ImVec2(knobX + knobR, cy + knobR), knobR, 1.0f, hover, press > 0.5f); // ручка — выпуклая плитка
    dl->AddCircleFilled(ImVec2(knobX, cy), Px(3) + Px(1) * hover, (RaisedInk() & ~IM_COL32_A_MASK) | IM_COL32(0, 0, 0, 120), 16);
    const float tw = TextSize(Theme::semibold, text).x;
    Text(dl, Theme::semibold, ImVec2(pos.x + width - tw, cy - FontPx(Theme::semibold) * 0.55f), Theme::kInkSoft, text);
    return changed;
}

void Widgets::SmoothScroll(float* scrollTo) {
    static std::unordered_map<ImGuiID, float> s_target, s_last;
    const ImGuiID id = ImGui::GetID("##smoothScroll");
    const float now = ImGui::GetScrollY(), max = ImGui::GetScrollMaxY();
    auto [target, fresh] = s_target.try_emplace(id, now);
    float& last = s_last.try_emplace(id, now).first->second;
    if (std::fabs(now - last) > 1.0f) target->second = now; // полосу прокрутки потянули мышью — догоняем её
    const ImGuiIO& io = ImGui::GetIO();
    // в «Редактировании» страницу накрывает слой правки — колесо всё равно листает то, что под мышью
    const ImVec2 winPos = ImGui::GetWindowPos(), winSize = ImGui::GetWindowSize();
    const bool under = HomeLayout::Editing() && ImGui::IsMouseHoveringRect(winPos, ImVec2(winPos.x + winSize.x, winPos.y + winSize.y), false);
    if (io.MouseWheel != 0.0f && (ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) || under) && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId))
        target->second = std::clamp(target->second - io.MouseWheel * Px(140), 0.0f, max);
    if (scrollTo && *scrollTo >= 0.0f) { target->second = *scrollTo; *scrollTo = -1.0f; }
    target->second = std::clamp(target->second, 0.0f, max);
    const float next = now + (target->second - now) * Theme::Ease(io.DeltaTime, 6.0f); // мягкое торможение
    ImGui::SetScrollY(std::fabs(target->second - next) < 0.5f ? target->second : next);
    last = std::fabs(target->second - next) < 0.5f ? target->second : next;
}

bool Widgets::BeginPopupAnimated(const char* id) {
    const ImGuiID key = ImGui::GetID(id);
    const float ease = MenuOpenAnim(key, ImGui::IsPopupOpen(id));
    if (ease <= 0.0f) { GImGui->NextWindowData.ClearFlags(); return false; } // как BeginPopup: SetNextWindow* не утекает в чужое окно
    PushMenuStyle(); // общий вид: тот же фон, край и скругление, что у выпадающих списков
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * ease);
    if (ImGui::BeginPopup(id)) { // место меню считает ImGui (у мыши или у кнопки, с учётом краёв окна) и держит его — без сдвига
        PaintMenuShadow(ease);
        return true;
    }
    ImGui::PopStyleVar();
    PopMenuStyle();
    return false;
}

void Widgets::EndPopupAnimated() {
    ImGui::EndPopup();
    ImGui::PopStyleVar();
    PopMenuStyle();
}

bool Widgets::Swatch(const char* id, ImVec2 center, float radius, ImU32 color, bool selected) {
    ImGui::SetCursorScreenPos(ImVec2(center.x - radius - Px(4), center.y - radius - Px(4)));
    const bool pressed = ImGui::InvisibleButton(id, ImVec2(radius * 2 + Px(8), radius * 2 + Px(8)));
    const ImGuiID item = ImGui::GetItemID();
    const float hover = HoverAnim(item, ImGui::IsItemHovered());
    const float pick = HoverAnim(item + 1, selected, 12.0f); // кольцо выбора появляется плавно
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddCircleFilled(center, radius * (1.0f + 0.08f * hover), color, 32);
    if (pick > 0.01f) dl->AddCircle(center, radius + Px(4), IM_COL32(255, 255, 255, static_cast<int>(200 * pick)), 32, Px(1.8f));
    return pressed;
}

bool Widgets::ThemeTile(const char* id, ImVec2 pos, ImVec2 size, ImU32 top, ImU32 bottom, ImU32 panel, const char* label, bool selected) {
    const float labelHeight = FontPx(Theme::semibold) + Px(8);
    ImGui::SetCursorScreenPos(pos);
    const bool pressed = ImGui::InvisibleButton(id, ImVec2(size.x, size.y + labelHeight));
    const ImGuiID item = ImGui::GetItemID();
    const float hover = HoverAnim(item, ImGui::IsItemHovered());
    const float pick = HoverAnim(item + 1, selected, 12.0f);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float lift = Px(2) * hover;
    const ImVec2 a(pos.x, pos.y - lift), b(pos.x + size.x, pos.y + size.y - lift);
    const float rounding = Px(14);
    dl->AddRectFilled(a, b, top, rounding);
    dl->AddRectFilledMultiColor(ImVec2(a.x, a.y + size.y * 0.45f), ImVec2(b.x, b.y - rounding * 0.5f), Lerp(top, bottom, 0.3f), Lerp(top, bottom, 0.3f), bottom, bottom);
    dl->AddRectFilled(ImVec2(a.x, b.y - rounding), b, bottom, rounding, ImDrawFlags_RoundCornersBottom);
    // «панель» внутри превью
    dl->AddRectFilled(ImVec2(a.x + size.x * 0.18f, a.y + size.y * 0.42f), ImVec2(b.x - size.x * 0.18f, b.y + Px(1)), panel, Px(8), ImDrawFlags_RoundCornersTop);
    dl->AddRect(a, b, Lerp(IM_COL32(255, 255, 255, 30), Theme::Accent().WithAlpha(1.0f), pick), rounding, 0, Px(1.0f + 1.2f * pick));
    const float textWidth = TextSize(Theme::semibold, label).x;
    Text(dl, Theme::semibold, ImVec2(pos.x + (size.x - textWidth) * 0.5f, pos.y + size.y + Px(6)), selected ? Theme::kInk : Theme::kInkMuted, label);
    return pressed;
}

namespace { ImVec2 g_toggleHitMin(0, 0), g_toggleHitMax(0, 0); bool g_toggleHit = false; }
void Widgets::SetNextToggleHit(ImVec2 min, ImVec2 max) { g_toggleHitMin = min; g_toggleHitMax = max; g_toggleHit = true; }

bool Widgets::Toggle(const char* id, ImVec2 pos, bool* value, ImU32 accent) {
    const float h = Px(18), w = Px(34);
    const bool wideHit = g_toggleHit;
    g_toggleHit = false;
    ImGui::SetCursorScreenPos(wideHit ? g_toggleHitMin : pos);
    const bool pressed = ImGui::InvisibleButton(id, wideHit ? ImVec2(g_toggleHitMax.x - g_toggleHitMin.x, g_toggleHitMax.y - g_toggleHitMin.y) : ImVec2(w, h));
    if (wideHit && ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    if (pressed) *value = !*value;
    const float hover = HoverAnim(ImGui::GetItemID() + 7, ImGui::IsItemHovered());

    static std::unordered_map<ImGuiID, float> s_anim; // плавное движение «шарика»
    float& t = s_anim[ImGui::GetItemID()];
    Theme::Motion::To(t, *value ? 1.0f : 0.0f, ImGui::GetIO().DeltaTime, Theme::Motion::kNormal);

    // переключатель Windows 11: выключен — пустой с обводкой и тёмным шариком, включён — залит цветом, шарик белый
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 b(pos.x + w, pos.y + h);
    if (Theme::Aurora()) { // «Аврора»: выключен — дымка с тонким краем, включён — градиент G со свечением, ручка почти белая
        dl->AddRectFilled(pos, b, Theme::Light() ? IM_COL32(40, 24, 90, static_cast<int>(14 + 8 * hover)) : IM_COL32(255, 255, 255, static_cast<int>(15 + 10 * hover)), h * 0.5f);
        dl->AddRect(pos, b, Theme::Line(1.4f), h * 0.5f, 0, Px(1.0f));
        if (t > 0.01f) Theme::FillG(dl, pos, b, h * 0.5f, t, false); // без свечения: настройки — спокойные
        const ImU32 knob = Lerp(Theme::InkFaint(), IM_COL32(251, 250, 255, 255), t);
        dl->AddCircleFilled(ImVec2(pos.x + h * 0.5f + t * (w - h), pos.y + h * 0.5f), h * (0.32f + 0.02f * hover), knob, 20);
        return pressed;
    }
    (void)accent; // по его примерам: выключен — плоская «полка», включён — выпуклая плитка, шарик контрастный
    dl->AddRectFilled(pos, b, TrayFill(hover), h * 0.5f);
    Raised(dl, pos, b, h * 0.5f, t, hover);
    const float r = h * (0.26f + 0.06f * t + 0.03f * hover);
    const ImU32 knob = Lerp(Theme::kInkMuted, RaisedInk(), t);
    dl->AddCircleFilled(ImVec2(pos.x + h * 0.5f + t * (w - h), pos.y + h * 0.5f), r, knob, 20);
    return pressed;
}

bool Widgets::Chip(const char* id, ImVec2 pos, const char* label, ImVec2* outSize) {
    const ImVec2 text = TextSize(Theme::semibold, label);
    const ImVec2 size(text.x + Px(28), text.y + Px(14));
    if (outSize) *outSize = size;

    ImGui::SetCursorScreenPos(pos);
    const bool pressed = ImGui::InvisibleButton(id, size);
    const float hover = HoverAnim(ImGui::GetItemID(), ImGui::IsItemHovered());
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 max(pos.x + size.x, pos.y + size.y);
    dl->AddRectFilled(pos, max, TrayFill(hover), size.y * 0.5f);
    Text(dl, Theme::semibold, ImVec2(pos.x + Px(14), pos.y + Px(7)), Lerp(Theme::kInkMuted, Theme::kInk, hover), label);
    return pressed;
}

bool Widgets::Action(const char* label, Icon icon, ActionStyle style, bool sameLine) {
    const char* shown = Lang::Tr(label);
    const float fs = Theme::Aurora() ? Px(Theme::kControlText) : Theme::semibold->LegacySize; // минимализм: подпись кнопки — kControlText
    const ImVec2 textSize = Theme::semibold->CalcTextSizeA(fs, FLT_MAX, 0.0f, shown);
    const float height = Theme::Aurora() ? Px(36) : std::max(Px(36), textSize.y + Px(14)), iconSize = Theme::Aurora() ? Px(13) : Px(15), padL = Px(14), gap = Px(9), padR = Px(16);
    const ImVec2 size(padL + iconSize + gap + textSize.x + padR, height);
    if (sameLine) {
        ImGui::SameLine(0, Px(8));
        if (ImGui::GetCursorScreenPos().x + size.x > ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x) ImGui::NewLine();
    }
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImGui::PushID(label);
    const bool clicked = ImGui::InvisibleButton("##action", size);
    const ImGuiID id = ImGui::GetItemID();
    ImGui::PopID();
    const bool held = ImGui::IsItemActive();
    const float hover = HoverAnim(id, ImGui::IsItemHovered());
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 b(pos.x + size.x, pos.y + size.y);
    const float round = Px(8);
    const Theme::Color danger{ 251, 113, 133 };
    ImU32 fill, edge, ink;
    switch (style) {
    case ActionStyle::Primary:
        fill = Theme::Accent().Mix({ 255, 255, 255 }, 0.08f * hover).WithAlpha(held ? 0.8f : 1.0f);
        edge = Theme::Accent().Mix({ 255, 255, 255 }, 0.3f).WithAlpha(0.6f);
        ink = IM_COL32(255, 255, 255, 255);
        break;
    case ActionStyle::Danger:
        fill = danger.WithAlpha((held ? 0.26f : 0.12f) + 0.08f * hover);
        edge = danger.WithAlpha(0.35f + 0.3f * hover);
        ink = Theme::Paper() ? danger.Mix({ 120, 20, 40 }, 0.4f).WithAlpha(1.0f) : danger.Mix({ 255, 255, 255 }, 0.55f).WithAlpha(1.0f);
        break;
    default:
        fill = Theme::Control(12 + static_cast<int>(10 * hover) - (held ? 5 : 0));
        edge = Theme::Overlay(26 + static_cast<int>(12 * hover));
        ink = hover > 0.5f ? Theme::kInk : Theme::kInkSoft;
        break;
    }
    (void)edge;
    if (Theme::Aurora() && style != ActionStyle::Danger) { // «Аврора»: главная — градиент G со свечением, обычная — дымка с тонким краем
        if (style == ActionStyle::Primary) { // главная — тихая подложка акцента, без градиента и свечения (её просьба: настройки минималистичные)
            if (Theme::Light()) { // светлая (как Telegram): ровная кнопка цвета акцента, белый текст
                dl->AddRectFilled(pos, b, Theme::Accent().Mix({ 0, 0, 0 }, 0.10f * hover + (held ? 0.12f : 0.0f)).WithAlpha(1.0f), Px(12));
                ink = IM_COL32(252, 252, 254, 255);
            } else {
            dl->AddRectFilled(pos, b, Theme::AccentSoft(1.1f + 0.5f * hover + (held ? 0.4f : 0.0f)), Px(12));
            dl->AddRect(pos, b, Theme::Accent().WithAlpha(0.22f + 0.15f * hover), Px(12), 0, Px(1.0f));
            ink = Theme::Accent().Mix(Theme::Color{ 255, 255, 255 }, 0.45f).WithAlpha(1.0f);
            }
        }
        else {
            dl->AddRectFilled(pos, b, Theme::Light() ? (Theme::SurfaceSolid() & ~IM_COL32_A_MASK) | (static_cast<ImU32>(200 + 40 * hover) << IM_COL32_A_SHIFT) : IM_COL32(255, 255, 255, static_cast<int>(15 + 12 * hover + (held ? 8 : 0))), Px(12));
            dl->AddRect(pos, b, Theme::Line(1.3f + hover), Px(12), 0, Px(1.0f));
            ink = Theme::kInk;
        }
    }
    else if (style == ActionStyle::Primary) { Raised(dl, pos, b, Px(12), 1.0f, hover, held); ink = RaisedInk(); } // главная — выпуклая плитка
    else if (style == ActionStyle::Normal) dl->AddRectFilled(pos, b, TrayFill(hover + (held ? 0.6f : 0.0f)), Px(12)); // обычная — плоская на «полке»
    else if (!Theme::Frame(dl, pos, b, fill, edge, round)) {
        {
            dl->AddRectFilled(pos, b, fill, round);
        }
        const int start = dl->VtxBuffer.Size; // край светлее сверху
        dl->AddRect(pos, b, edge, round, 0, Px(1.0f));
        for (int i = start; i < dl->VtxBuffer.Size; ++i) {
            ImDrawVert& v = dl->VtxBuffer[i];
            const float k = 1.0f - 0.5f * std::clamp((v.pos.y - pos.y) / std::max(size.y, 1.0f), 0.0f, 1.0f);
            v.col = (v.col & ~IM_COL32_A_MASK) | (static_cast<ImU32>(((v.col >> IM_COL32_A_SHIFT) & 0xFF) * k) << IM_COL32_A_SHIFT);
        }
    }
    DrawIcon(dl, icon, ImVec2(pos.x + padL + iconSize * 0.5f, pos.y + size.y * 0.5f), iconSize, ink);
    dl->AddText(Theme::semibold, fs, ImVec2(pos.x + padL + iconSize + gap, pos.y + (size.y - textSize.y) * 0.5f), ink, shown);
    return clicked;
}

void Widgets::StatusDot(ImDrawList* dl, ImVec2 pos, const char* label, int state) {
    const ImU32 color = state == 1 ? Theme::kOk : state == 2 ? Theme::kBad : IM_COL32(255, 255, 255, 80);
    const float r = Px(3.2f);
    const ImVec2 dot(pos.x + r, pos.y + FontPx(Theme::semibold) * 0.5f);
    if (state == 1) dl->AddCircleFilled(dot, r * 2.4f, IM_COL32(110, 231, 183, 40), 16);
    dl->AddCircleFilled(dot, r, color, 12);
    Text(dl, Theme::semibold, ImVec2(pos.x + r * 2 + Px(7), pos.y), IM_COL32(244, 239, 250, 110), label);
}

void Widgets::ChatBubble(const ChatMessage& message, float width) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float pad = Px(12);
    ImGui::PushFont(Theme::body, Theme::body->LegacySize);

    if (message.role == Role::System) {
        const ImVec2 size = ImGui::CalcTextSize(message.text.c_str(), nullptr, false, width - pad * 2);
        ImGui::SetCursorPosX(std::max(0.0f, (width - size.x) * 0.5f));
        ImGui::PushStyleColor(ImGuiCol_Text, Theme::kInkMuted);
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + size.x + 1);
        ImGui::TextUnformatted(message.text.c_str());
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
        ImGui::Dummy(ImVec2(0, Px(4)));
        ImGui::PopFont();
        return;
    }

    const float maxWidth = width * 0.82f;
    const ImVec2 textSize = ImGui::CalcTextSize(message.text.c_str(), nullptr, false, maxWidth - pad * 2);
    const ImVec2 size(textSize.x + pad * 2, textSize.y + pad * 1.6f);
    const bool fromUser = message.role == Role::User;

    ImGui::SetCursorPosX(fromUser ? width - size.x : 0.0f);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const ImVec2 max(p.x + size.x, p.y + size.y);
    const float rounding = Px(16);
    if (fromUser) { // свои — в цвете темы (акцент → розовый), как у логотипа
        const Theme::Color a = Theme::Accent(), b = Theme::Accent().Mix({ 244, 114, 182 }, 0.5f);
        Visuals::GradientRoundRect(dl, p, max, rounding, ImVec2(p.x, p.y + size.y * 0.5f), a.WithAlpha(0.55f), b.WithAlpha(0.45f));
    } else {
        dl->AddRectFilled(p, max, Theme::Overlay(14), rounding);
        dl->AddRect(p, max, Theme::Overlay(22), rounding, 0, Px(1.0f));
    }

    ImGui::SetCursorScreenPos(ImVec2(p.x + pad, p.y + pad * 0.8f));
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + maxWidth - pad * 2);
    ImGui::TextUnformatted(message.text.c_str());
    ImGui::PopTextWrapPos();
    ImGui::SetCursorScreenPos(ImVec2(p.x, max.y + Px(8)));
    ImGui::Dummy(ImVec2(1, 1));
    ImGui::PopFont();
}

ImVec2 Widgets::TextSize(ImFont* font, const char* text) {
    return font->CalcTextSizeA(FontPx(font), FLT_MAX, 0.0f, text);
}

void Widgets::Text(ImDrawList* dl, ImFont* font, ImVec2 pos, ImU32 color, const char* text) {
    dl->AddText(font, FontPx(font), pos, color, text);
}

void Widgets::TextWrappedCentered(ImDrawList* dl, ImFont* font, float centerX, float top, float maxWidth, ImU32 color, const std::string& text, int maxLines) {
    std::vector<std::string> lines;
    std::string line, word;
    auto commitWord = [&] {
        if (word.empty()) return;
        const std::string candidate = line.empty() ? word : line + " " + word;
        if (!line.empty() && TextSize(font, candidate.c_str()).x > maxWidth) {
            lines.push_back(line);
            line = word;
        } else {
            line = candidate;
        }
        word.clear();
    };
    for (char ch : text) {
        if (ch == ' ' || ch == '\n') commitWord();
        else word.push_back(ch);
    }
    commitWord();
    if (!line.empty()) lines.push_back(line);

    if (static_cast<int>(lines.size()) > maxLines) { // показываем хвост — то, что звучит прямо сейчас
        lines.erase(lines.begin(), lines.end() - maxLines);
        lines.front() = "… " + lines.front();
    }
    const float lineHeight = font->LegacySize * 1.35f;
    for (size_t i = 0; i < lines.size(); ++i) {
        const float w = TextSize(font, lines[i].c_str()).x;
        Text(dl, font, ImVec2(centerX - w * 0.5f, top + i * lineHeight), color, lines[i].c_str());
    }
}

bool Widgets::ThemePreview(const char* id, ImVec2 pos, ImVec2 size, ImU32 top, ImU32 bottom, ImU32 panel, ImU32 accent, ImU32 ink, const char* label, bool selected) {
    ImGui::SetCursorScreenPos(pos);
    const float labelH = Px(Theme::kControlText) + Px(10);
    const bool pressed = ImGui::InvisibleButton(id, ImVec2(size.x, size.y + labelH));
    const bool hovered = ImGui::IsItemHovered();
    if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    const float t = HoverAnim(ImGui::GetItemID(), hovered);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 a = pos, b(pos.x + size.x, pos.y + size.y);
    const float r = Px(12);
    Visuals::GradientRoundRect(dl, a, b, r, ImVec2((a.x + b.x) * 0.5f, a.y), top, bottom); // фон темы сверху вниз
    const auto alpha = [](ImU32 c, float k) { return (c & ~IM_COL32_A_MASK) | (static_cast<ImU32>(((c >> IM_COL32_A_SHIFT) & 0xFF) * k) << IM_COL32_A_SHIFT); };
    const float w = size.x, h = size.y, cx = (a.x + b.x) * 0.5f;
    // меню-таблетка сверху
    dl->AddRectFilled(ImVec2(cx - w * 0.2f, a.y + h * 0.08f), ImVec2(cx + w * 0.2f, a.y + h * 0.18f), alpha(panel, 0.95f), h * 0.05f);
    dl->AddRectFilled(ImVec2(cx - w * 0.19f, a.y + h * 0.095f), ImVec2(cx - w * 0.08f, a.y + h * 0.165f), alpha(accent, 0.55f), h * 0.04f);
    // имя помощницы — штрих акцентом
    dl->AddRectFilled(ImVec2(cx - w * 0.14f, a.y + h * 0.30f), ImVec2(cx + w * 0.14f, a.y + h * 0.40f), alpha(ink, 0.85f), h * 0.05f);
    dl->AddRectFilled(ImVec2(cx - w * 0.09f, a.y + h * 0.44f), ImVec2(cx + w * 0.09f, a.y + h * 0.47f), alpha(ink, 0.35f), h * 0.015f);
    // поле ввода с кнопкой микрофона
    const ImVec2 f0(a.x + w * 0.14f, a.y + h * 0.53f), f1(b.x - w * 0.14f, a.y + h * 0.66f);
    dl->AddRectFilled(f0, f1, alpha(panel, 1.0f), (f1.y - f0.y) * 0.5f);
    dl->AddCircleFilled(ImVec2(f1.x - (f1.y - f0.y) * 0.5f, (f0.y + f1.y) * 0.5f), (f1.y - f0.y) * 0.36f, accent, 16);
    // ряд из трёх виджетов
    const float tw = (f1.x - f0.x - w * 0.04f) / 3.0f;
    for (int i = 0; i < 3; ++i) {
        const ImVec2 t0(f0.x + i * (tw + w * 0.02f), a.y + h * 0.73f), t1(t0.x + tw, a.y + h * 0.90f);
        dl->AddRectFilled(t0, t1, alpha(panel, 0.9f), h * 0.04f);
        dl->AddRectFilled(ImVec2(t0.x + tw * 0.14f, t0.y + h * 0.04f), ImVec2(t0.x + tw * 0.5f, t0.y + h * 0.08f), alpha(ink, 0.6f), h * 0.02f);
    }
    // рамка: у выбранной — любимым цветом приложения, у остальных — тонкая линия
    if (selected) dl->AddRect(ImVec2(a.x - Px(3), a.y - Px(3)), ImVec2(b.x + Px(3), b.y + Px(3)), Theme::Accent().WithAlpha(1.0f), r + Px(3), 0, Px(2));
    dl->AddRect(a, b, hovered || selected ? Theme::Line(1.6f) : Theme::Line(1.0f), r, 0, Px(1));
    (void)t;
    const float fs = Px(Theme::kControlText);
    const ImFont* font = selected ? Theme::semibold : Theme::body;
    const ImVec2 ts = const_cast<ImFont*>(font)->CalcTextSizeA(fs, FLT_MAX, 0.0f, Lang::Tr(label));
    dl->AddText(const_cast<ImFont*>(font), fs, ImVec2(cx - ts.x * 0.5f, b.y + Px(6)), selected ? Theme::kInk : Theme::kInkMuted, Lang::Tr(label));
    return pressed;
}
