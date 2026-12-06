#pragma once

#include <cstdint>

namespace hooks {

// eglSwapBuffers: renders the ImGui frame on the GL thread.
void InstallRender();

// Frame anchor on the Unity main thread and the two gameplay getters.
void InstallFrame(void* updateFn);
void InstallSpeedMod(void* speedModFn);
void InstallLightRadius(void* lightRadiusFn);

// UnityEngine.Input.get_touchCount. While the menu is open the game sees zero
// touches, which is what stops the HUD from receiving taps.
void InstallTouchGate(void* touchCountFn);

// Real touch state, read through the trampoline while the menu is open.
int RealTouchCount();
bool TouchGateInstalled();

enum class TouchPhase : int { Began = 0, Moved = 1, Stationary = 2, Ended = 3, Canceled = 4 };

struct TouchSample {
    int fingerId;
    float x;
    float y;
    TouchPhase phase;
};

bool RealTouch(int index, TouchSample* out);

}  // namespace hooks
