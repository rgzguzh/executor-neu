// Minimal IL2CPP embedding API, resolved from libil2cpp.so at runtime.
// Only the entry points this mod actually calls are declared; every one of them
// is an exported symbol in the game's libil2cpp.so (verified against 2026.12.1).
#pragma once

#include <cstddef>
#include <cstdint>

struct Il2CppClass;
struct Il2CppObject;
struct Il2CppString;
struct Il2CppDomain;
struct Il2CppAssembly;
struct Il2CppImage;
struct Il2CppThread;
struct Il2CppException;
struct Il2CppType;
struct MethodInfo;
struct FieldInfo;

namespace il2 {

struct Api {
    Il2CppDomain* (*domain_get)();
    Il2CppThread* (*thread_attach)(Il2CppDomain*);
    void (*thread_detach)(Il2CppThread*);
    Il2CppThread* (*thread_current)();
    const Il2CppAssembly** (*domain_get_assemblies)(const Il2CppDomain*, size_t*);
    Il2CppImage* (*assembly_get_image)(const Il2CppAssembly*);
    const char* (*image_get_name)(const Il2CppImage*);
    Il2CppClass* (*class_from_name)(const Il2CppImage*, const char*, const char*);
    const char* (*class_get_name)(Il2CppClass*);
    const char* (*class_get_namespace)(Il2CppClass*);
    Il2CppClass* (*class_get_parent)(Il2CppClass*);
    Il2CppClass* (*object_get_class)(Il2CppObject*);
    FieldInfo* (*class_get_field_from_name)(Il2CppClass*, const char*);
    const MethodInfo* (*class_get_method_from_name)(Il2CppClass*, const char*, int);
    size_t (*field_get_offset)(FieldInfo*);
    void (*field_static_get_value)(FieldInfo*, void*);
    Il2CppObject* (*runtime_invoke)(const MethodInfo*, void*, void**, Il2CppException**);
    const uint16_t* (*string_chars)(Il2CppString*);
    int32_t (*string_length)(Il2CppString*);
    uint32_t (*array_length)(Il2CppObject*);
    const char* (*method_get_name)(const MethodInfo*);
};

// Resolves every entry point against the already-loaded libil2cpp.so.
// Returns false (and logs the missing symbol) if the runtime is not ready yet.
bool Load();

// Base address of libil2cpp.so in the current process, or nullptr.
void* ModuleBase();

// MethodInfo layout: methodPointer occupies the first pointer slot.
void* EntryPoint(const MethodInfo* method);

extern Api g_api;

// Convenience: walks the parent chain, because Instance getters and several
// overrides live on base classes rather than on the concrete type.
const MethodInfo* FindMethod(Il2CppClass* klass, const char* name, int argc);
Il2CppClass* FindClass(const char* namespc, const char* name);

}  // namespace il2
