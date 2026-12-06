#include "il2cpp_api.h"

#include <dlfcn.h>
#include <link.h>
#include <android/log.h>
#include <cstring>

#define LOG_TAG "modmenu"
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

namespace il2 {

Api g_api{};

namespace {

void* g_base = nullptr;

struct ModuleFind {
    const char* soname;
    void* base;
    size_t size;
};

int FindModuleCallback(struct dl_phdr_info* info, size_t, void* data) {
    auto* find = static_cast<ModuleFind*>(data);
    if (!info->dlpi_name) return 0;
    const char* slash = strrchr(info->dlpi_name, '/');
    const char* name = slash ? slash + 1 : info->dlpi_name;
    if (strcmp(name, find->soname) != 0) return 0;
    find->base = reinterpret_cast<void*>(info->dlpi_addr);
    uintptr_t end = 0;
    for (int i = 0; i < info->dlpi_phnum; ++i) {
        const auto& ph = info->dlpi_phdr[i];
        if (ph.p_type != PT_LOAD) continue;
        uintptr_t seg = info->dlpi_addr + ph.p_vaddr + ph.p_memsz;
        if (seg > end) end = seg;
    }
    find->size = end - reinterpret_cast<uintptr_t>(find->base);
    return 1;
}

template <typename T>
bool Bind(void* handle, const char* symbol, T& target) {
    void* p = dlsym(handle, symbol);
    if (!p) {
        LOGE("missing symbol %s", symbol);
        return false;
    }
    target = reinterpret_cast<T>(p);
    return true;
}

}  // namespace

void* ModuleBase() {
    if (g_base) return g_base;
    ModuleFind find{"libil2cpp.so", nullptr, 0};
    dl_iterate_phdr(FindModuleCallback, &find);
    g_base = find.base;
    return g_base;
}

bool Load() {
    if (g_api.domain_get) return true;
    void* handle = dlopen("libil2cpp.so", RTLD_NOW | RTLD_NOLOAD);
    if (!handle) return false;

    bool ok = true;
    ok &= Bind(handle, "il2cpp_domain_get", g_api.domain_get);
    ok &= Bind(handle, "il2cpp_thread_attach", g_api.thread_attach);
    ok &= Bind(handle, "il2cpp_thread_detach", g_api.thread_detach);
    ok &= Bind(handle, "il2cpp_thread_current", g_api.thread_current);
    ok &= Bind(handle, "il2cpp_domain_get_assemblies", g_api.domain_get_assemblies);
    ok &= Bind(handle, "il2cpp_assembly_get_image", g_api.assembly_get_image);
    ok &= Bind(handle, "il2cpp_image_get_name", g_api.image_get_name);
    ok &= Bind(handle, "il2cpp_class_from_name", g_api.class_from_name);
    ok &= Bind(handle, "il2cpp_class_get_name", g_api.class_get_name);
    ok &= Bind(handle, "il2cpp_class_get_namespace", g_api.class_get_namespace);
    ok &= Bind(handle, "il2cpp_class_get_parent", g_api.class_get_parent);
    ok &= Bind(handle, "il2cpp_object_get_class", g_api.object_get_class);
    ok &= Bind(handle, "il2cpp_class_get_field_from_name", g_api.class_get_field_from_name);
    ok &= Bind(handle, "il2cpp_class_get_method_from_name", g_api.class_get_method_from_name);
    ok &= Bind(handle, "il2cpp_field_get_offset", g_api.field_get_offset);
    ok &= Bind(handle, "il2cpp_field_static_get_value", g_api.field_static_get_value);
    ok &= Bind(handle, "il2cpp_runtime_invoke", g_api.runtime_invoke);
    ok &= Bind(handle, "il2cpp_string_chars", g_api.string_chars);
    ok &= Bind(handle, "il2cpp_string_length", g_api.string_length);
    ok &= Bind(handle, "il2cpp_array_length", g_api.array_length);
    ok &= Bind(handle, "il2cpp_method_get_name", g_api.method_get_name);
    if (!ok) {
        g_api = Api{};
        return false;
    }
    return true;
}

void* EntryPoint(const MethodInfo* method) {
    if (!method) return nullptr;
    return *reinterpret_cast<void* const*>(method);
}

const MethodInfo* FindMethod(Il2CppClass* klass, const char* name, int argc) {
    for (Il2CppClass* k = klass; k; k = g_api.class_get_parent(k)) {
        const MethodInfo* m = g_api.class_get_method_from_name(k, name, argc);
        if (m) return m;
    }
    return nullptr;
}

Il2CppClass* FindClass(const char* namespc, const char* name) {
    Il2CppDomain* domain = g_api.domain_get();
    if (!domain) return nullptr;
    size_t count = 0;
    const Il2CppAssembly** assemblies = g_api.domain_get_assemblies(domain, &count);
    if (!assemblies) return nullptr;
    for (size_t i = 0; i < count; ++i) {
        Il2CppImage* image = g_api.assembly_get_image(assemblies[i]);
        if (!image) continue;
        Il2CppClass* k = g_api.class_from_name(image, namespc, name);
        if (k) return k;
    }
    return nullptr;
}

}  // namespace il2
