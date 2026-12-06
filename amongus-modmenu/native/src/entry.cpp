// Library entry point. Loaded as a DT_NEEDED of libmain.so, which means this
// constructor runs before Unity starts il2cpp, so the runtime is watched for
// asynchronously and the game hooks are installed as soon as it is usable.
#include <unistd.h>

#include <pthread.h>

#include "game.h"
#include "hooks.h"
#include "il2cpp_api.h"
#include "util.h"

namespace {

void* Bootstrap(void*) {
    LOGI("modmenu loader started");

    // libil2cpp.so is not a dependency of libmain.so; libmain dlopens it during
    // its own JNI_OnLoad, so wait for the module and for the runtime to come up.
    for (int attempt = 0; attempt < 600; ++attempt) {
        if (il2::ModuleBase() && il2::Load()) {
            Il2CppDomain* domain = il2::g_api.domain_get();
            if (domain) {
                il2::g_api.thread_attach(domain);
                // Assembly-CSharp is loaded after il2cpp_init returns; retry
                // until the game types are actually present.
                for (int resolve = 0; resolve < 240; ++resolve) {
                    if (game::Resolve()) {
                        LOGI("modmenu attached");
                        return nullptr;
                    }
                    usleep(250 * 1000);
                }
                LOGE("game types never became resolvable");
                return nullptr;
            }
        }
        usleep(250 * 1000);
    }
    LOGE("timed out waiting for il2cpp");
    return nullptr;
}

__attribute__((constructor)) void OnLibraryLoad() {
    hooks::InstallRender();

    pthread_t thread;
    if (pthread_create(&thread, nullptr, Bootstrap, nullptr) == 0) {
        pthread_detach(thread);
    } else {
        LOGE("failed to start bootstrap thread");
    }
}

}  // namespace
