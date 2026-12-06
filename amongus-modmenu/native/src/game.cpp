#include "game.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <map>
#include <utility>
#include <vector>

#include "hooks.h"
#include "overlay.h"
#include "settings.h"
#include "util.h"

namespace game {
namespace {

struct Vector2 {
    float x;
    float y;
};

struct CachedField {
    FieldInfo* field = nullptr;
    size_t offset = 0;

    bool Bind(Il2CppClass* klass, const char* name) {
        if (!klass) return false;
        for (Il2CppClass* k = klass; k; k = il2::g_api.class_get_parent(k)) {
            FieldInfo* f = il2::g_api.class_get_field_from_name(k, name);
            if (f) {
                field = f;
                offset = il2::g_api.field_get_offset(f);
                return true;
            }
        }
        return false;
    }

    bool valid() const { return field != nullptr; }
    template <typename T>
    T Get(void* obj) const {
        return mg::At<T>(obj, offset);
    }
    template <typename T>
    void Set(void* obj, T value) const {
        mg::At<T>(obj, offset) = value;
    }
    void* GetObject(void* obj) const { return mg::At<void*>(obj, offset); }
};

struct Ctx {
    bool ready = false;

    Il2CppClass* playerControl = nullptr;
    Il2CppClass* playerPhysics = nullptr;
    Il2CppClass* shipStatus = nullptr;
    Il2CppClass* hudManager = nullptr;
    Il2CppClass* playerInfo = nullptr;
    Il2CppClass* playerTask = nullptr;
    Il2CppClass* vent = nullptr;
    Il2CppClass* roleManager = nullptr;
    Il2CppClass* amongUsClient = nullptr;
    Il2CppClass* collider2d = nullptr;
    Il2CppClass* input = nullptr;
    Il2CppClass* touch = nullptr;

    CachedField localPlayer;
    CachedField allPlayers;
    CachedField playerId;
    CachedField myTasks;
    CachedField netTransform;
    CachedField collider;
    CachedField infoRoleType;
    CachedField infoIsDead;
    CachedField infoPlayerId;
    CachedField taskIndex;
    CachedField shipType;
    CachedField netPosition;
    CachedField touchPosition;
    CachedField touchPhase;
    CachedField touchFinger;

    const MethodInfo* getData = nullptr;
    const MethodInfo* getPlayerName = nullptr;
    const MethodInfo* murderPlayer = nullptr;
    const MethodInfo* completeTask = nullptr;
    const MethodInfo* setKillTimer = nullptr;
    const MethodInfo* reportClosest = nullptr;
    const MethodInfo* snapTo = nullptr;
    const MethodInfo* ventUse = nullptr;
    const MethodInfo* getAllVents = nullptr;
    const MethodInfo* roleSetRole = nullptr;
    const MethodInfo* roleGetInstance = nullptr;
    const MethodInfo* clientGetAmHost = nullptr;
    const MethodInfo* clientStartGame = nullptr;
    const MethodInfo* colliderSetEnabled = nullptr;
    const MethodInfo* getTouch = nullptr;
    const MethodInfo* getTouchCount = nullptr;
    const MethodInfo* updateMethod = nullptr;
    const MethodInfo* speedModMethod = nullptr;
    const MethodInfo* lightRadiusMethod = nullptr;
};

Ctx g_ctx;
State g_state;
std::mutex g_stateMutex;
std::map<int, std::string> g_nameCache;
int g_nameCacheTick = 0;
bool g_noclipApplied = false;
void* g_noclipTarget = nullptr;

bool InvokeBool(const MethodInfo* method, void* self) {
    void* boxed = mg::InvokeObject(method, self);
    return boxed && mg::At<uint8_t>(boxed, 0x10) != 0;
}

// Reads a static reference field that already lives on `klass`.
void* StaticObject(Il2CppClass* klass, const char* name) {
    if (!klass) return nullptr;
    FieldInfo* field = il2::g_api.class_get_field_from_name(klass, name);
    if (!field) return nullptr;
    void* value = nullptr;
    il2::g_api.field_static_get_value(field, &value);
    return mg::LooksLikeObject(value) ? value : nullptr;
}

void SetColliderEnabled(void* collider, bool enabled) {
    if (!mg::LooksLikeObject(collider) || !g_ctx.colliderSetEnabled) return;
    uint8_t value = enabled ? 1 : 0;
    void* args[] = {&value};
    mg::Invoke(g_ctx.colliderSetEnabled, collider, args);
}

enum class ActionType { Kill, KillNearest, KillAll, Teleport, CompleteTasks, Vent, Report, ForceStart, BecomeImpostor };

struct Action {
    ActionType type;
    int index;
};

std::mutex g_queueMutex;
std::vector<Action> g_queue;

void Push(ActionType type, int index = -1) {
    std::lock_guard<std::mutex> lock(g_queueMutex);
    g_queue.push_back({type, index});
}

std::vector<Action> Drain() {
    std::lock_guard<std::mutex> lock(g_queueMutex);
    std::vector<Action> out;
    out.swap(g_queue);
    return out;
}

void* LocalPlayer() {
    if (!g_ctx.localPlayer.valid()) return nullptr;
    void* local = nullptr;
    il2::g_api.field_static_get_value(g_ctx.localPlayer.field, &local);
    return mg::LooksLikeObject(local) ? local : nullptr;
}

void* InfoOf(void* player) {
    if (!mg::LooksLikeObject(player) || !g_ctx.getData) return nullptr;
    return mg::InvokeObject(g_ctx.getData, player);
}

std::vector<void*> AllPlayers() {
    std::vector<void*> out;
    if (!g_ctx.allPlayers.valid()) return out;
    void* list = nullptr;
    il2::g_api.field_static_get_value(g_ctx.allPlayers.field, &list);
    const int count = mg::ListCount(list);
    for (int i = 0; i < count; ++i) {
        void* p = mg::ListGet(list, i);
        if (mg::LooksLikeObject(p)) out.push_back(p);
    }
    return out;
}

Vector2 PositionOf(void* player) {
    if (!player || !g_ctx.netTransform.valid() || !g_ctx.netPosition.valid()) return {0, 0};
    void* transform = g_ctx.netTransform.GetObject(player);
    if (!mg::LooksLikeObject(transform)) return {0, 0};
    return g_ctx.netPosition.Get<Vector2>(transform);
}

std::string NameOf(void* info, int id) {
    auto it = g_nameCache.find(id);
    if (it != g_nameCache.end()) return it->second;
    if (!info || !g_ctx.getPlayerName) return "?";
    std::string name = mg::ToUtf8(static_cast<Il2CppString*>(mg::InvokeObject(g_ctx.getPlayerName, info)));
    if (name.empty()) name = "Player " + std::to_string(id);
    g_nameCache[id] = name;
    return name;
}

void ApplyNoclip(void* local, bool enabled) {
    if (!g_ctx.collider.valid()) return;
    if (!enabled) {
        if (!g_noclipApplied) return;
        SetColliderEnabled(g_noclipTarget, true);
        g_noclipApplied = false;
        g_noclipTarget = nullptr;
        return;
    }
    if (!mg::LooksLikeObject(local)) return;
    void* collider = g_ctx.collider.GetObject(local);
    if (!mg::LooksLikeObject(collider)) return;
    if (g_noclipApplied && g_noclipTarget == collider) return;
    if (g_noclipApplied) SetColliderEnabled(g_noclipTarget, true);
    SetColliderEnabled(collider, false);
    g_noclipApplied = true;
    g_noclipTarget = collider;
}

void KillTarget(void* target) {
    void* local = LocalPlayer();
    if (!local || !mg::LooksLikeObject(target) || target == local || !g_ctx.murderPlayer) return;
    void* info = InfoOf(target);
    if (info && g_ctx.infoIsDead.valid() && g_ctx.infoIsDead.Get<uint8_t>(info)) return;
    int32_t result = 1;  // MurderResultFlags.Succeeded
    void* args[] = {target, &result};
    mg::Invoke(g_ctx.murderPlayer, local, args);
}

void CompleteTasks() {
    void* local = LocalPlayer();
    if (!local || !g_ctx.myTasks.valid() || !g_ctx.taskIndex.valid() || !g_ctx.completeTask) return;
    void* tasks = g_ctx.myTasks.GetObject(local);
    const int count = mg::ListCount(tasks);
    for (int i = 0; i < count; ++i) {
        void* task = mg::ListGet(tasks, i);
        if (!mg::LooksLikeObject(task)) continue;
        const int32_t index = g_ctx.taskIndex.Get<int32_t>(task);
        uint32_t arg = static_cast<uint32_t>(index);
        void* args[] = {&arg};
        mg::Invoke(g_ctx.completeTask, local, args);
    }
}

void VentNearest() {
    void* ship = StaticObject(g_ctx.shipStatus, "Instance");
    if (!ship || !g_ctx.getAllVents) return;
    void* vents = mg::InvokeObject(g_ctx.getAllVents, ship);
    const int count = mg::ArrayCount(vents);
    void* local = LocalPlayer();
    if (!local || count == 0) return;
    const Vector2 pos = PositionOf(local);

    void* best = nullptr;
    float bestDistance = 1e9f;
    for (int i = 0; i < count; ++i) {
        void* vent = mg::ArrayGet(vents, i);
        if (!mg::LooksLikeObject(vent)) continue;
        // Vent components sit on their own transform; compare through the
        // component's position via the Transform of the vent object.
        void* transform = nullptr;
        const MethodInfo* getTransform = il2::FindMethod(
            il2::g_api.object_get_class(static_cast<Il2CppObject*>(vent)), "get_transform", 0);
        if (!getTransform) continue;
        transform = mg::InvokeObject(getTransform, vent);
        if (!mg::LooksLikeObject(transform)) continue;
        const MethodInfo* getPosition = il2::FindMethod(
            il2::g_api.object_get_class(static_cast<Il2CppObject*>(transform)), "get_position", 0);
        if (!getPosition) continue;
        void* boxed = mg::InvokeObject(getPosition, transform);
        if (!boxed) continue;
        const float vx = mg::At<float>(boxed, 0x10);
        const float vy = mg::At<float>(boxed, 0x14);
        const float dx = vx - pos.x;
        const float dy = vy - pos.y;
        const float distance = dx * dx + dy * dy;
        if (distance < bestDistance) {
            bestDistance = distance;
            best = vent;
        }
    }
    if (best && g_ctx.ventUse) mg::Invoke(g_ctx.ventUse, best);
}

void TeleportTo(int index) {
    std::vector<void*> players = AllPlayers();
    if (index < 0 || index >= static_cast<int>(players.size())) return;
    void* local = LocalPlayer();
    if (!local || !g_ctx.netTransform.valid() || !g_ctx.snapTo) return;
    void* transform = g_ctx.netTransform.GetObject(local);
    if (!mg::LooksLikeObject(transform)) return;
    const Vector2 target = PositionOf(players[index]);
    Vector2 position{target.x, target.y};
    void* args[] = {&position};
    mg::Invoke(g_ctx.snapTo, transform, args);
}

void Execute(const Action& action) {
    switch (action.type) {
        case ActionType::Kill: {
            std::vector<void*> players = AllPlayers();
            if (action.index >= 0 && action.index < static_cast<int>(players.size())) {
                KillTarget(players[action.index]);
            }
            break;
        }
        case ActionType::KillNearest: {
            void* local = LocalPlayer();
            if (!local) break;
            const Vector2 origin = PositionOf(local);
            void* best = nullptr;
            float bestDistance = 1e9f;
            for (void* p : AllPlayers()) {
                if (p == local) continue;
                void* info = InfoOf(p);
                if (info && g_ctx.infoIsDead.valid() && g_ctx.infoIsDead.Get<uint8_t>(info)) continue;
                const Vector2 pos = PositionOf(p);
                const float dx = pos.x - origin.x;
                const float dy = pos.y - origin.y;
                const float distance = dx * dx + dy * dy;
                if (distance < bestDistance) {
                    bestDistance = distance;
                    best = p;
                }
            }
            if (best) KillTarget(best);
            break;
        }
        case ActionType::KillAll: {
            void* local = LocalPlayer();
            for (void* p : AllPlayers()) {
                if (p != local) KillTarget(p);
            }
            break;
        }
        case ActionType::Teleport:
            TeleportTo(action.index);
            break;
        case ActionType::CompleteTasks:
            CompleteTasks();
            break;
        case ActionType::Vent:
            VentNearest();
            break;
        case ActionType::Report: {
            void* local = LocalPlayer();
            if (local && g_ctx.reportClosest) mg::Invoke(g_ctx.reportClosest, local);
            break;
        }
        case ActionType::ForceStart: {
            void* client = StaticObject(g_ctx.amongUsClient, "Instance");
            if (client && g_ctx.clientStartGame) mg::Invoke(g_ctx.clientStartGame, client);
            break;
        }
        case ActionType::BecomeImpostor: {
            void* local = LocalPlayer();
            if (!local || !g_ctx.roleGetInstance || !g_ctx.roleSetRole) break;
            void* manager = mg::InvokeObject(g_ctx.roleGetInstance, nullptr);
            if (!mg::LooksLikeObject(manager)) break;
            uint16_t role = 1;  // RoleTypes.Impostor
            void* args[] = {local, &role};
            mg::Invoke(g_ctx.roleSetRole, manager, args);
            break;
        }
    }
}

int TouchCount() {
    if (hooks::TouchGateInstalled()) return hooks::RealTouchCount();
    // Gate failed to install: the game sees these touches too, but the menu at
    // least stays usable. Read the value through IL2CPP instead.
    if (!g_ctx.getTouchCount) return 0;
    void* boxed = mg::InvokeObject(g_ctx.getTouchCount, nullptr);
    return boxed ? mg::At<int32_t>(boxed, 0x10) : 0;
}

void SampleTouches() {
    if (!g_ctx.getTouch || !g_ctx.getTouchCount) return;
    const int count = std::min(TouchCount(), 2);
    if (count <= 0) return;

    overlay::TouchPoint points[2];
    int published = 0;
    for (int i = 0; i < count; ++i) {
        int32_t index = i;
        void* args[] = {&index};
        void* boxed = mg::InvokeObject(g_ctx.getTouch, nullptr, args);
        if (!boxed) continue;
        const float x = mg::At<float>(boxed, 0x10 + g_ctx.touchPosition.offset);
        const float y = mg::At<float>(boxed, 0x10 + g_ctx.touchPosition.offset + 4);
        const int32_t phase = mg::At<int32_t>(boxed, 0x10 + g_ctx.touchPhase.offset);
        const int32_t finger = g_ctx.touchFinger.valid()
                                   ? mg::At<int32_t>(boxed, 0x10 + g_ctx.touchFinger.offset)
                                   : i;
        points[published].fingerId = finger;
        points[published].x = x;
        // Unity reports touch positions from the bottom-left; ImGui is top-left.
        points[published].y = static_cast<float>(overlay::Height()) - y;
        points[published].phase = phase;
        ++published;
    }
    if (published > 0) overlay::PublishTouches(points, published);
}

void RefreshState(void* local) {
    State next;
    next.resolved = true;
    next.inMatch = false;
    next.isHost = false;
    next.localRole = 0;
    next.localImpostor = false;
    next.mapId = -1;
    next.killTimer = 0.0f;

    void* ship = StaticObject(g_ctx.shipStatus, "Instance");

    if (mg::LooksLikeObject(local) && ship) {
        next.inMatch = true;
        if (g_ctx.shipType.valid()) next.mapId = g_ctx.shipType.Get<int32_t>(ship);
    }

    if (g_ctx.clientGetAmHost && g_ctx.amongUsClient) {
        void* client = StaticObject(g_ctx.amongUsClient, "Instance");
        if (client) next.isHost = InvokeBool(g_ctx.clientGetAmHost, client);
    }

    for (void* p : AllPlayers()) {
        PlayerEntry entry;
        void* info = InfoOf(p);
        if (!mg::LooksLikeObject(info)) continue;
        entry.id = g_ctx.playerId.valid() ? g_ctx.playerId.Get<uint8_t>(p) : 0;
        entry.local = (p == local);
        entry.role = g_ctx.infoRoleType.valid() ? g_ctx.infoRoleType.Get<uint16_t>(info) : 0;
        entry.dead = g_ctx.infoIsDead.valid() && g_ctx.infoIsDead.Get<uint8_t>(info);
        entry.impostor = (entry.role == 1 || entry.role == 7);
        entry.name = NameOf(info, entry.id);
        const Vector2 pos = PositionOf(p);
        entry.x = pos.x;
        entry.y = pos.y;
        if (entry.local) {
            next.localRole = entry.role;
            next.localImpostor = entry.impostor;
        }
        next.players.push_back(std::move(entry));
    }

    {
        std::lock_guard<std::mutex> lock(g_stateMutex);
        g_state = std::move(next);
    }
}

}  // namespace

std::mutex& StateMutex() { return g_stateMutex; }

const State& Snapshot() { return g_state; }

bool Resolve() {
    if (g_ctx.ready) return true;
    if (!il2::Load()) return false;
    Il2CppDomain* domain = il2::g_api.domain_get();
    if (!domain) return false;

    g_ctx.playerControl = il2::FindClass("", "PlayerControl");
    g_ctx.playerPhysics = il2::FindClass("", "PlayerPhysics");
    g_ctx.shipStatus = il2::FindClass("", "ShipStatus");
    g_ctx.hudManager = il2::FindClass("", "HudManager");
    g_ctx.playerInfo = il2::FindClass("", "NetworkedPlayerInfo");
    g_ctx.playerTask = il2::FindClass("", "PlayerTask");
    g_ctx.vent = il2::FindClass("", "Vent");
    g_ctx.roleManager = il2::FindClass("", "RoleManager");
    g_ctx.amongUsClient = il2::FindClass("", "AmongUsClient");
    g_ctx.collider2d = il2::FindClass("UnityEngine", "Collider2D");
    g_ctx.input = il2::FindClass("UnityEngine", "Input");
    g_ctx.touch = il2::FindClass("UnityEngine", "Touch");

    if (!g_ctx.playerControl || !g_ctx.playerInfo || !g_ctx.shipStatus || !g_ctx.hudManager) {
        return false;
    }

    g_ctx.localPlayer.Bind(g_ctx.playerControl, "LocalPlayer");
    g_ctx.allPlayers.Bind(g_ctx.playerControl, "AllPlayerControls");
    g_ctx.playerId.Bind(g_ctx.playerControl, "PlayerId");
    g_ctx.myTasks.Bind(g_ctx.playerControl, "myTasks");
    g_ctx.netTransform.Bind(g_ctx.playerControl, "NetTransform");
    g_ctx.collider.Bind(g_ctx.playerControl, "Collider");
    g_ctx.infoRoleType.Bind(g_ctx.playerInfo, "RoleType");
    g_ctx.infoIsDead.Bind(g_ctx.playerInfo, "IsDead");
    g_ctx.infoPlayerId.Bind(g_ctx.playerInfo, "PlayerId");
    g_ctx.taskIndex.Bind(g_ctx.playerTask, "Index");
    g_ctx.shipType.Bind(g_ctx.shipStatus, "Type");
    g_ctx.touchPosition.Bind(g_ctx.touch, "m_Position");
    g_ctx.touchPhase.Bind(g_ctx.touch, "m_Phase");
    g_ctx.touchFinger.Bind(g_ctx.touch, "m_FingerId");

    Il2CppClass* networkTransform = il2::FindClass("", "CustomNetworkTransform");
    if (networkTransform) g_ctx.netPosition.Bind(networkTransform, "lastPosition");

    g_ctx.getData = il2::FindMethod(g_ctx.playerControl, "get_Data", 0);
    g_ctx.getPlayerName = il2::FindMethod(g_ctx.playerInfo, "get_PlayerName", 0);
    g_ctx.murderPlayer = il2::FindMethod(g_ctx.playerControl, "MurderPlayer", 2);
    g_ctx.completeTask = il2::FindMethod(g_ctx.playerControl, "CompleteTask", 1);
    g_ctx.setKillTimer = il2::FindMethod(g_ctx.playerControl, "SetKillTimer", 1);
    g_ctx.reportClosest = il2::FindMethod(g_ctx.playerControl, "ReportClosest", 0);
    if (networkTransform) g_ctx.snapTo = il2::FindMethod(networkTransform, "SnapTo", 1);
    if (g_ctx.vent) g_ctx.ventUse = il2::FindMethod(g_ctx.vent, "Use", 0);
    if (g_ctx.shipStatus) g_ctx.getAllVents = il2::FindMethod(g_ctx.shipStatus, "get_AllVents", 0);
    if (g_ctx.roleManager) {
        g_ctx.roleSetRole = il2::FindMethod(g_ctx.roleManager, "SetRole", 2);
        g_ctx.roleGetInstance = il2::FindMethod(g_ctx.roleManager, "get_Instance", 0);
    }
    if (g_ctx.collider2d) g_ctx.colliderSetEnabled = il2::FindMethod(g_ctx.collider2d, "set_enabled", 1);
    if (g_ctx.amongUsClient) {
        g_ctx.clientStartGame = il2::FindMethod(g_ctx.amongUsClient, "StartGame", 0);
        g_ctx.clientGetAmHost = il2::FindMethod(g_ctx.amongUsClient, "get_AmHost", 0);
    }
    if (g_ctx.input) {
        g_ctx.getTouch = il2::FindMethod(g_ctx.input, "GetTouch", 1);
        g_ctx.getTouchCount = il2::FindMethod(g_ctx.input, "get_touchCount", 0);
    }

    g_ctx.updateMethod = il2::FindMethod(g_ctx.hudManager, "Update", 0);
    if (g_ctx.playerPhysics) g_ctx.speedModMethod = il2::FindMethod(g_ctx.playerPhysics, "get_SpeedMod", 0);
    if (g_ctx.shipStatus) g_ctx.lightRadiusMethod = il2::FindMethod(g_ctx.shipStatus, "CalculateLightRadius", 1);

    if (!g_ctx.updateMethod || !g_ctx.speedModMethod || !g_ctx.lightRadiusMethod) {
        LOGW("required methods missing (update=%p speed=%p light=%p)",
             il2::EntryPoint(g_ctx.updateMethod), il2::EntryPoint(g_ctx.speedModMethod),
             il2::EntryPoint(g_ctx.lightRadiusMethod));
        return false;
    }

    hooks::InstallSpeedMod(il2::EntryPoint(g_ctx.speedModMethod));
    hooks::InstallLightRadius(il2::EntryPoint(g_ctx.lightRadiusMethod));
    if (g_ctx.getTouchCount) hooks::InstallTouchGate(il2::EntryPoint(g_ctx.getTouchCount));
    hooks::InstallFrame(il2::EntryPoint(g_ctx.updateMethod));

    g_ctx.ready = true;
    {
        std::lock_guard<std::mutex> lock(g_stateMutex);
        g_state.resolved = true;
    }
    LOGI("resolved Among Us types");
    return true;
}

void Tick() {
    if (!g_ctx.ready) return;

    for (const Action& action : Drain()) Execute(action);

    void* local = LocalPlayer();
    if (mg::LooksLikeObject(local)) {
        if (settings::v.noclip.load()) {
            ApplyNoclip(local, true);
        } else {
            ApplyNoclip(local, false);
        }
        if (settings::v.noKillCooldown.load() && g_ctx.setKillTimer) {
            float zero = 0.0f;
            void* args[] = {&zero};
            mg::Invoke(g_ctx.setKillTimer, local, args);
        }
        SampleTouches();
        RefreshState(local);
    } else {
        ApplyNoclip(nullptr, false);
        std::lock_guard<std::mutex> lock(g_stateMutex);
        if (g_state.inMatch || !g_state.players.empty()) {
            g_state.inMatch = false;
            g_state.players.clear();
        }
    }

    // Names are stable during a match but change between them; refresh the
    // cache about twice a second instead of on every frame.
    if (++g_nameCacheTick >= 30) {
        g_nameCacheTick = 0;
        g_nameCache.clear();
    }
}

float SpeedMod(float original) {
    if (!settings::v.speedEnabled.load()) return original;
    // Menu open means the player is reading, not moving.
    if (settings::v.menuOpen.load()) return 0.0f;
    return original * settings::v.speedMultiplier.load();
}

float LightRadius(float original) {
    if (!settings::v.visionEnabled.load()) return original;
    return original * settings::v.visionMultiplier.load();
}

void QueueKill(int playerIndex) { Push(ActionType::Kill, playerIndex); }
void QueueKillNearest() { Push(ActionType::KillNearest); }
void QueueKillAll() { Push(ActionType::KillAll); }
void QueueTeleport(int playerIndex) { Push(ActionType::Teleport, playerIndex); }
void QueueCompleteTasks() { Push(ActionType::CompleteTasks); }
void QueueVentNearest() { Push(ActionType::Vent); }
void QueueReportBody() { Push(ActionType::Report); }
void QueueForceStart() { Push(ActionType::ForceStart); }
void QueueBecomeImpostor() { Push(ActionType::BecomeImpostor); }

}  // namespace game
