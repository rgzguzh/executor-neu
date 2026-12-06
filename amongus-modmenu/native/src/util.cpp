#include "util.h"

namespace mg {

std::string ToUtf8(Il2CppString* s) {
    if (!s) return {};
    const int32_t length = il2::g_api.string_length(s);
    if (length <= 0) return {};
    const uint16_t* chars = il2::g_api.string_chars(s);
    if (!chars) return {};
    std::string out;
    out.reserve(static_cast<size_t>(length));
    for (int32_t i = 0; i < length; ++i) {
        uint32_t cp = chars[i];
        if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < length) {
            const uint32_t low = chars[i + 1];
            if (low >= 0xDC00 && low <= 0xDFFF) {
                cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                ++i;
            }
        }
        if (cp < 0x80) {
            out.push_back(static_cast<char>(cp));
        } else if (cp < 0x800) {
            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp < 0x10000) {
            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else {
            out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }
    return out;
}

bool Invoke(const MethodInfo* method, void* self, void** args, void** result) {
    if (!method) return false;
    Il2CppException* exc = nullptr;
    Il2CppObject* ret = il2::g_api.runtime_invoke(method, self, args, &exc);
    if (exc) {
        LOGW("managed exception thrown by %s", il2::g_api.method_get_name(method));
        return false;
    }
    if (result) *result = ret;
    return true;
}

void* InvokeObject(const MethodInfo* method, void* self, void** args) {
    void* out = nullptr;
    return Invoke(method, self, args, &out) ? out : nullptr;
}

float InvokeFloat(const MethodInfo* method, void* self, void** args) {
    float value = 0.0f;
    // Value-type returns come back boxed; the payload sits right after the header.
    void* out = InvokeObject(method, self, args);
    if (out) value = At<float>(out, 0x10);
    return value;
}

bool FieldRef(Il2CppClass* klass, const char* name, size_t* out_offset) {
    for (Il2CppClass* k = klass; k; k = il2::g_api.class_get_parent(k)) {
        FieldInfo* f = il2::g_api.class_get_field_from_name(k, name);
        if (f) {
            *out_offset = il2::g_api.field_get_offset(f);
            return true;
        }
    }
    return false;
}

bool ReadStaticObject(Il2CppClass* klass, const char* name, void** out) {
    for (Il2CppClass* k = klass; k; k = il2::g_api.class_get_parent(k)) {
        FieldInfo* f = il2::g_api.class_get_field_from_name(k, name);
        if (f) {
            *out = nullptr;
            il2::g_api.field_static_get_value(f, out);
            return true;
        }
    }
    return false;
}

bool ReadStaticFloat(Il2CppClass* klass, const char* name, float* out) {
    for (Il2CppClass* k = klass; k; k = il2::g_api.class_get_parent(k)) {
        FieldInfo* f = il2::g_api.class_get_field_from_name(k, name);
        if (f) {
            *out = 0.0f;
            il2::g_api.field_static_get_value(f, out);
            return true;
        }
    }
    return false;
}

void* ListGet(void* list, int index) {
    if (!LooksLikeObject(list) || index < 0) return nullptr;
    const int32_t size = At<int32_t>(list, kListSizeOffset);
    if (index >= size) return nullptr;
    void* items = At<void*>(list, kListItemsOffset);
    return ArrayGet(items, index);
}

int ListCount(void* list) {
    if (!LooksLikeObject(list)) return 0;
    return At<int32_t>(list, kListSizeOffset);
}

void* ArrayGet(void* array, int index) {
    if (!LooksLikeObject(array) || index < 0) return nullptr;
    const uint32_t length = il2::g_api.array_length(static_cast<Il2CppObject*>(array));
    if (static_cast<uint32_t>(index) >= length) return nullptr;
    return At<void*>(array, kArrayDataOffset + sizeof(void*) * index);
}

int ArrayCount(void* array) {
    if (!LooksLikeObject(array)) return 0;
    return static_cast<int>(il2::g_api.array_length(static_cast<Il2CppObject*>(array)));
}

}  // namespace mg
