// Game layer: resolves Among Us types through IL2CPP metadata and runs the
// per-frame feature tick on the Unity main thread.
#pragma once

#include <mutex>
#include <string>
#include <vector>

namespace game {

struct PlayerEntry {
    std::string name;
    int id = -1;
    int role = 0;
    bool dead = false;
    bool local = false;
    bool impostor = false;
    float x = 0.0f;
    float y = 0.0f;
};

struct State {
    bool resolved = false;
    bool inMatch = false;
    bool isHost = false;
    bool localImpostor = false;
    int localRole = 0;
    int mapId = -1;
    float killTimer = 0.0f;
    std::vector<PlayerEntry> players;
};

// Publishes a snapshot of the last tick. Callers lock while reading.
std::mutex& StateMutex();
const State& Snapshot();

bool Resolve();
void Tick();

// Actions are queued from the UI thread and executed inside Tick.
void QueueKill(int playerIndex);
void QueueKillNearest();
void QueueKillAll();
void QueueTeleport(int playerIndex);
void QueueCompleteTasks();
void QueueVentNearest();
void QueueReportBody();
void QueueForceStart();
void QueueBecomeImpostor();

// Called from hooks.
float SpeedMod(float original);
float LightRadius(float original);

}  // namespace game
