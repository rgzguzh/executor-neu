#include "overlay.h"

#include <GLES3/gl3.h>
#include <imgui.h>
#include <imgui_impl_opengl3.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>

#include "game.h"
#include "settings.h"
#include "util.h"

namespace overlay {
namespace {

constexpr int kMaxTouchPoints = 8;
constexpr float kFabSize = 92.0f;

ImGuiContext* g_ctx = nullptr;
bool g_ready = false;
int g_width = 0;
int g_height = 0;
float g_scale = 1.0f;

std::mutex g_touchMutex;
TouchPoint g_pending[kMaxTouchPoints];
int g_pendingCount = 0;

int g_activeFinger = -1;
bool g_mouseDown = false;

float Scale(float value) { return value * g_scale; }

const char* RoleName(int role) {
    switch (role) {
        case 0: return "Crewmate";
        case 1: return "Impostor";
        case 2: return "Scientist";
        case 3: return "Engineer";
        case 4: return "Guardian Angel";
        case 5: return "Shapeshifter";
        case 6: return "Crew Ghost";
        case 7: return "Impostor Ghost";
        case 8: return "Noisemaker";
        case 9: return "Phantom";
        case 10: return "Tracker";
        case 12: return "Detective";
        case 18: return "Viper";
        case 19: return "Judge";
        case 21: return "Spirit Guide";
        default: return "Unknown";
    }
}

const char* MapName(int map) {
    switch (map) {
        case 0: return "The Skeld";
        case 1: return "MIRA HQ";
        case 2: return "Polus";
        case 3: return "The Airship";
        case 4: return "The Fungle";
        default: return "Unknown";
    }
}

ImVec4 RoleColor(int role) {
    switch (role) {
        case 1:
        case 7:
            return ImVec4(0.94f, 0.30f, 0.30f, 1.0f);
        case 5:
            return ImVec4(0.80f, 0.40f, 0.95f, 1.0f);
        case 18:
            return ImVec4(0.55f, 0.85f, 0.35f, 1.0f);
        case 2:
        case 3:
        case 8:
        case 10:
        case 12:
            return ImVec4(0.45f, 0.80f, 0.95f, 1.0f);
        default:
            return ImVec4(0.85f, 0.85f, 0.85f, 1.0f);
    }
}

void ApplyStyle() {
    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowRounding = Scale(12.0f);
    style.ChildRounding = Scale(8.0f);
    style.FrameRounding = Scale(6.0f);
    style.GrabRounding = Scale(6.0f);
    style.ScrollbarRounding = Scale(8.0f);
    style.WindowPadding = ImVec2(Scale(14.0f), Scale(14.0f));
    style.FramePadding = ImVec2(Scale(10.0f), Scale(9.0f));
    style.ItemSpacing = ImVec2(Scale(10.0f), Scale(11.0f));
    style.ItemInnerSpacing = ImVec2(Scale(8.0f), Scale(8.0f));
    style.ScrollbarSize = Scale(26.0f);
    style.GrabMinSize = Scale(26.0f);

    ImVec4* c = style.Colors;
    c[ImGuiCol_WindowBg] = ImVec4(0.055f, 0.065f, 0.085f, 0.95f);
    c[ImGuiCol_ChildBg] = ImVec4(0.09f, 0.10f, 0.13f, 0.85f);
    c[ImGuiCol_TitleBg] = ImVec4(0.58f, 0.07f, 0.09f, 1.00f);
    c[ImGuiCol_TitleBgActive] = ImVec4(0.76f, 0.10f, 0.12f, 1.00f);
    c[ImGuiCol_Button] = ImVec4(0.16f, 0.18f, 0.22f, 1.00f);
    c[ImGuiCol_ButtonHovered] = ImVec4(0.70f, 0.15f, 0.17f, 1.00f);
    c[ImGuiCol_ButtonActive] = ImVec4(0.86f, 0.20f, 0.20f, 1.00f);
    c[ImGuiCol_FrameBg] = ImVec4(0.14f, 0.16f, 0.20f, 1.00f);
    c[ImGuiCol_FrameBgHovered] = ImVec4(0.22f, 0.25f, 0.31f, 1.00f);
    c[ImGuiCol_SliderGrab] = ImVec4(0.90f, 0.22f, 0.22f, 1.00f);
    c[ImGuiCol_SliderGrabActive] = ImVec4(1.00f, 0.35f, 0.35f, 1.00f);
    c[ImGuiCol_CheckMark] = ImVec4(0.95f, 0.27f, 0.27f, 1.00f);
    c[ImGuiCol_Header] = ImVec4(0.18f, 0.20f, 0.25f, 1.00f);
    c[ImGuiCol_HeaderHovered] = ImVec4(0.60f, 0.13f, 0.15f, 1.00f);
    c[ImGuiCol_HeaderActive] = ImVec4(0.80f, 0.17f, 0.18f, 1.00f);
    c[ImGuiCol_Separator] = ImVec4(0.26f, 0.28f, 0.34f, 1.00f);
    c[ImGuiCol_TextDisabled] = ImVec4(0.55f, 0.57f, 0.62f, 1.00f);
}

void LoadFont() {
    ImGuiIO& io = ImGui::GetIO();
    const char* candidates[] = {
        "/system/fonts/Roboto-Regular.ttf",
        "/system/fonts/NotoSans-Regular.ttf",
        "/system/fonts/DroidSans.ttf",
    };
    const float size = std::max(20.0f, g_height * 0.027f);
    for (const char* path : candidates) {
        if (io.Fonts->AddFontFromFileTTF(path, size)) return;
    }
    io.Fonts->AddFontDefault();
    io.FontGlobalScale = std::max(1.0f, g_height / 900.0f);
}

bool Initialize(int width, int height) {
    if (!g_ctx) {
        g_ctx = ImGui::CreateContext();
        if (!g_ctx) return false;
        ImGui::SetCurrentContext(g_ctx);
        g_width = width;
        g_height = height;
        g_scale = std::max(1.0f, static_cast<float>(height) / 900.0f);
        ApplyStyle();
        LoadFont();
        ImGuiIO& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
        if (!ImGui_ImplOpenGL3_Init("#version 300 es")) {
            LOGE("ImGui GL3 backend failed to initialize");
            g_ctx = nullptr;
            return false;
        }
    }
    g_width = width;
    g_height = height;
    g_ready = true;
    return true;
}

void PushTouch(float x, float y, bool down) {
    ImGuiIO& io = ImGui::GetIO();
    io.AddMousePosEvent(x, y);
    io.AddMouseButtonEvent(0, down);
}

void PumpTouches() {
    TouchPoint points[kMaxTouchPoints];
    int count = 0;
    {
        std::lock_guard<std::mutex> lock(g_touchMutex);
        count = g_pendingCount;
        std::memcpy(points, g_pending, sizeof(TouchPoint) * count);
        g_pendingCount = 0;
    }
    if (count == 0) return;

    ImGuiIO& io = ImGui::GetIO();
    io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);

    for (int i = 0; i < count; ++i) {
        const TouchPoint& p = points[i];
        const bool began = p.phase == 0;
        const bool moving = p.phase == 1 || p.phase == 2;
        const bool ended = p.phase == 3 || p.phase == 4;

        if (began && g_activeFinger < 0) {
            g_activeFinger = p.fingerId;
            g_mouseDown = true;
            PushTouch(p.x, p.y, true);
            continue;
        }
        if (p.fingerId != g_activeFinger) continue;

        if (moving) {
            PushTouch(p.x, p.y, g_mouseDown);
        } else if (ended) {
            PushTouch(p.x, p.y, false);
            g_activeFinger = -1;
            g_mouseDown = false;
        }
    }
}

bool Toggle(const char* label, std::atomic<bool>& value) {
    bool local = value.load();
    if (ImGui::Checkbox(label, &local)) {
        value.store(local);
        return true;
    }
    return false;
}

bool Slider(const char* label, std::atomic<float>& value, float low, float high, const char* fmt) {
    float local = value.load();
    if (ImGui::SliderFloat(label, &local, low, high, fmt)) {
        value.store(local);
        return true;
    }
    return false;
}

void DrawFab() {
    ImGui::SetNextWindowPos(ImVec2(Scale(14.0f), Scale(14.0f)), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(Scale(kFabSize), Scale(kFabSize)), ImGuiCond_Always);
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                   ImGuiWindowFlags_NoSavedSettings |
                                   ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, Scale(46.0f));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.62f, 0.08f, 0.10f, 0.90f));
    if (ImGui::Begin("modmenu_button", nullptr, flags)) {
        const bool open = settings::v.menuOpen.load();
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(1, 1, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(1, 1, 1, 0.10f));
        if (ImGui::Button(open ? "X" : "MOD", ImVec2(Scale(kFabSize), Scale(kFabSize)))) {
            settings::v.menuOpen.store(!open);
        }
        ImGui::PopStyleColor(3);
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}

void DrawStatus(const game::State& state) {
    if (!state.resolved) {
        ImGui::TextColored(ImVec4(0.95f, 0.65f, 0.25f, 1.0f), "Resolving game classes...");
        return;
    }
    if (!state.inMatch) {
        ImGui::TextColored(ImVec4(0.75f, 0.78f, 0.85f, 1.0f), "Not in a match");
        return;
    }
    ImGui::TextColored(RoleColor(state.localRole), "You: %s", RoleName(state.localRole));
    ImGui::SameLine();
    ImGui::TextDisabled("|");
    ImGui::SameLine();
    ImGui::Text("Map: %s", MapName(state.mapId));
    if (state.isHost) {
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(0.95f, 0.85f, 0.35f, 1.0f), "| HOST");
    }
}

void DrawMovement() {
    if (!ImGui::CollapsingHeader("Movement", ImGuiTreeNodeFlags_DefaultOpen)) return;
    Toggle("Player speed", settings::v.speedEnabled);
    ImGui::SameLine();
    ImGui::TextDisabled("%.1fx", settings::v.speedMultiplier.load());
    Slider("##speed", settings::v.speedMultiplier, 1.0f, 5.0f, "%.1f x");
    Toggle("No-clip (walk through walls)", settings::v.noclip);
}

void DrawVision() {
    if (!ImGui::CollapsingHeader("Vision", ImGuiTreeNodeFlags_DefaultOpen)) return;
    Toggle("Extended light radius", settings::v.visionEnabled);
    ImGui::SameLine();
    ImGui::TextDisabled("%.1fx", settings::v.visionMultiplier.load());
    Slider("##vision", settings::v.visionMultiplier, 1.0f, 10.0f, "%.1f x light");
}

void DrawCombat() {
    if (!ImGui::CollapsingHeader("Kill / Role", ImGuiTreeNodeFlags_DefaultOpen)) return;
    Toggle("No kill cooldown", settings::v.noKillCooldown);
    if (ImGui::Button("Kill nearest player", ImVec2(-1, 0))) game::QueueKillNearest();
    if (ImGui::Button("Kill everyone", ImVec2(-1, 0))) game::QueueKillAll();
    if (ImGui::Button("Become impostor (local)", ImVec2(-1, 0))) game::QueueBecomeImpostor();
}

void DrawActions() {
    if (!ImGui::CollapsingHeader("Tasks / Match", ImGuiTreeNodeFlags_DefaultOpen)) return;
    if (ImGui::Button("Complete all tasks", ImVec2(-1, 0))) game::QueueCompleteTasks();
    if (ImGui::Button("Vent (nearest)", ImVec2(-1, 0))) game::QueueVentNearest();
    if (ImGui::Button("Report nearest body", ImVec2(-1, 0))) game::QueueReportBody();
    if (ImGui::Button("Force start game (host)", ImVec2(-1, 0))) game::QueueForceStart();
}

void DrawPlayers(const game::State& state) {
    if (!ImGui::CollapsingHeader("Players", ImGuiTreeNodeFlags_DefaultOpen)) return;
    if (!state.inMatch) {
        ImGui::TextDisabled("Available inside a match.");
        return;
    }
    if (!ImGui::BeginTable("players", 4,
                           ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH |
                               ImGuiTableFlags_SizingStretchProp)) {
        return;
    }
    ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 2.2f);
    ImGui::TableSetupColumn("Role", ImGuiTableColumnFlags_WidthStretch, 1.8f);
    ImGui::TableSetupColumn("State", ImGuiTableColumnFlags_WidthStretch, 0.9f);
    ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthStretch, 2.0f);
    ImGui::TableHeadersRow();

    for (size_t i = 0; i < state.players.size(); ++i) {
        const game::PlayerEntry& p = state.players[i];
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        if (p.local) {
            ImGui::TextColored(ImVec4(0.95f, 0.85f, 0.35f, 1.0f), "%s (you)", p.name.c_str());
        } else {
            ImGui::TextUnformatted(p.name.c_str());
        }
        ImGui::TableNextColumn();
        ImGui::TextColored(RoleColor(p.role), "%s", RoleName(p.role));
        ImGui::TableNextColumn();
        ImGui::TextColored(p.dead ? ImVec4(0.6f, 0.3f, 0.3f, 1.0f) : ImVec4(0.5f, 0.85f, 0.5f, 1.0f),
                           "%s", p.dead ? "dead" : "alive");
        ImGui::TableNextColumn();
        if (!p.local && !p.dead) {
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::SmallButton("Kill")) game::QueueKill(static_cast<int>(i));
            ImGui::SameLine();
            if (ImGui::SmallButton("Teleport")) game::QueueTeleport(static_cast<int>(i));
            ImGui::PopID();
        }
    }
    ImGui::EndTable();
}

void DrawMenu(const game::State& state) {
    const float width = std::min(Scale(560.0f), g_width * 0.62f);
    const float height = std::min(Scale(660.0f), g_height * 0.90f);
    ImGui::SetNextWindowPos(ImVec2(Scale(118.0f), Scale(14.0f)), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(width, height), ImGuiCond_FirstUseEver);

    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoSavedSettings;
    if (!ImGui::Begin("AMONG US  //  MOD MENU", nullptr, flags)) {
        ImGui::End();
        return;
    }

    DrawStatus(state);
    ImGui::Separator();

    ImGui::BeginChild("scroll", ImVec2(0, 0), false, ImGuiWindowFlags_None);
    DrawMovement();
    DrawVision();
    DrawCombat();
    DrawActions();
    DrawPlayers(state);
    ImGui::EndChild();

    ImGui::End();
}

}  // namespace

void Frame(int width, int height) {
    if (!Initialize(width, height)) return;
    ImGui::SetCurrentContext(g_ctx);

    if (width != g_width || height != g_height) {
        g_width = width;
        g_height = height;
    }

    game::State state;
    {
        std::lock_guard<std::mutex> lock(game::StateMutex());
        state = game::Snapshot();
    }

    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(static_cast<float>(width), static_cast<float>(height));
    io.DeltaTime = 1.0f / 60.0f;

    PumpTouches();
    ImGui::NewFrame();
    DrawFab();
    if (settings::v.menuOpen.load()) DrawMenu(state);
    ImGui::Render();

    GLint previousFbo = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &previousFbo);
    glViewport(0, 0, width, height);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(previousFbo));
}

void PublishTouches(const TouchPoint* points, int count) {
    std::lock_guard<std::mutex> lock(g_touchMutex);
    g_pendingCount = std::min(count, kMaxTouchPoints);
    std::memcpy(g_pending, points, sizeof(TouchPoint) * g_pendingCount);
}

int Height() { return g_height; }

}  // namespace overlay
