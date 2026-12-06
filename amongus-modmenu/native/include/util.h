// Small helpers over the IL2CPP surface: field access, managed strings,
// List<T>/T[] walking, and a checked invoke wrapper.
#pragma once

#include <android/log.h>
#include <string>
#include <cstdint>

#include "il2cpp_api.h"

#define LOG_TAG "modmenu"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN, LOG_TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

namespace mg {

// Il2CppObject header is 0x10 bytes; arrays carry max_length at 0x18 and the
// first element at 0x20. Both are stable across IL2CPP metadata versions 24-31.
constexpr size_t kListItemsOffset = 0x10;
constexpr size_t kListSizeOffset = 0x18;
constexpr size_t kArrayDataOffset = 0x20;

template <typename T>
inline T& At(void* obj, size_t offset) {
    return *reinterpret_cast<T*>(reinterpret_cast<char*>(obj) + offset);
}

inline bool LooksLikeObject(void* p) {
    return p != nullptr && reinterpret_cast<uintptr_t>(p) > 0x10000;
}

std::string ToUtf8(Il2CppString* s);
bool Invoke(const MethodInfo* method, void* self, void** args = nullptr, void** result = nullptr);
// Invokes and returns the reference-type return value, or nullptr.
void* InvokeObject(const MethodInfo* method, void* self, void** args = nullptr);
float InvokeFloat(const MethodInfo* method, void* self, void** args = nullptr);

// Reads a field by name; returns false when the field does not exist.
bool FieldRef(Il2CppClass* klass, const char* name, size_t* out_offset);
bool ReadStaticObject(Il2CppClass* klass, const char* name, void** out);
bool ReadStaticFloat(Il2CppClass* klass, const char* name, float* out);

// List<T> element access without knowing T.
void* ListGet(void* list, int index);
int ListCount(void* list);
void* ArrayGet(void* array, int index);
int ArrayCount(void* array);

}  // namespace mg
