#include "hooks.h"

#include <EGL/egl.h>
#include <dlfcn.h>

#include "And64InlineHook.hpp"
#include "game.h"
#include "overlay.h"
#include "settings.h"
#include "util.h"

// IL2CPP compiles every managed method with the MethodInfo pointer as a
// trailing argument (and as the only argument for static methods). Replacements
// must keep that slot intact and forward it, or generic/static paths read junk.
namespace hooks {
namespace {

using SwapFn = EGLBoolean (*)(EGLDisplay, EGLSurface);
using FrameFn = void (*)(void* self, const void* method);
using SpeedFn = float (*)(void* self, const void* method);
using LightFn = float (*)(void* self, void* player, const void* method);
using TouchCountFn = int32_t (*)(const void* method);

SwapFn g_origSwap = nullptr;
FrameFn g_origFrame = nullptr;
SpeedFn g_origSpeed = nullptr;
LightFn g_origLight = nullptr;
TouchCountFn g_origTouchCount = nullptr;

thread_local bool g_inSwap = false;

EGLBoolean HookSwap(EGLDisplay display, EGLSurface surface) {
    if (!g_inSwap) {
        g_inSwap = true;
        int width = 0;
        int height = 0;
        eglQuerySurface(display, surface, EGL_WIDTH, &width);
        eglQuerySurface(display, surface, EGL_HEIGHT, &height);
        if (width > 0 && height > 0) overlay::Frame(width, height);
        g_inSwap = false;
    }
    return g_origSwap ? g_origSwap(display, surface) : EGL_FALSE;
}

void HookFrame(void* self, const void* method) {
    if (g_origFrame) g_origFrame(self, method);
    game::Tick();
}

float HookSpeedMod(void* self, const void* method) {
    const float original = g_origSpeed ? g_origSpeed(self, method) : 1.0f;
    return game::SpeedMod(original);
}

float HookLightRadius(void* self, void* player, const void* method) {
    const float original = g_origLight ? g_origLight(self, player, method) : 1.0f;
    return game::LightRadius(original);
}

int32_t HookTouchCount(const void* method) {
    if (settings::v.menuOpen.load()) return 0;
    return g_origTouchCount ? g_origTouchCount(method) : 0;
}

template <typename T>
bool Hook(void* target, void* replacement, T* trampoline) {
    if (!target) {
        LOGE("hook target is null");
        return false;
    }
    *trampoline = nullptr;
    A64HookFunction(target, replacement, reinterpret_cast<void**>(trampoline));
    if (!*trampoline) {
        LOGE("A64HookFunction failed at %p", target);
        return false;
    }
    return true;
}

}  // namespace

void InstallRender() {
    static bool installed = false;
    if (installed) return;
    void* lib = dlopen("libEGL.so", RTLD_NOW);
    if (!lib) {
        LOGE("libEGL.so not available");
        return;
    }
    void* target = dlsym(lib, "eglSwapBuffers");
    installed = Hook(target, reinterpret_cast<void*>(HookSwap), &g_origSwap);
    LOGI("render hook %s", installed ? "installed" : "failed");
}

void InstallFrame(void* updateFn) {
    static bool installed = false;
    if (installed) return;
    installed = Hook(updateFn, reinterpret_cast<void*>(HookFrame), &g_origFrame);
    LOGI("frame hook %s", installed ? "installed" : "failed");
}

void InstallSpeedMod(void* speedModFn) {
    static bool installed = false;
    if (installed) return;
    installed = Hook(speedModFn, reinterpret_cast<void*>(HookSpeedMod), &g_origSpeed);
    LOGI("speed hook %s", installed ? "installed" : "failed");
}

void InstallLightRadius(void* lightRadiusFn) {
    static bool installed = false;
    if (installed) return;
    installed = Hook(lightRadiusFn, reinterpret_cast<void*>(HookLightRadius), &g_origLight);
    LOGI("vision hook %s", installed ? "installed" : "failed");
}

void InstallTouchGate(void* touchCountFn) {
    static bool installed = false;
    if (installed) return;
    installed = Hook(touchCountFn, reinterpret_cast<void*>(HookTouchCount), &g_origTouchCount);
    LOGI("touch gate %s", installed ? "installed" : "failed");
}

int RealTouchCount() {
    if (!g_origTouchCount) return 0;
    return g_origTouchCount(nullptr);
}

bool TouchGateInstalled() { return g_origTouchCount != nullptr; }

}  // namespace hooks
