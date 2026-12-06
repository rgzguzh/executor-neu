#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tlhelp32.h>
#include <shlwapi.h>
#include <iostream>
#include <string>
#include <vector>
#include <cstdio>

#pragma comment(lib, "Advapi32.lib")
#pragma comment(lib, "Shlwapi.lib")

// ============================================================================
// GEMEINSAMER CODE
// ============================================================================
struct lua_State;
using luau_load_t   = int  (*)(lua_State*, const char*, const char*, size_t, int);
using luau_execute_t= void (*)(lua_State*);
using lua_newthread_t = lua_State* (*)(lua_State*);
using lua_resume_t  = int  (*)(lua_State*, lua_State*, int);
using lua_tolstring_t = const char* (*)(lua_State*, int, size_t*);
using lua_gettop_t  = int  (*)(lua_State*);
using lua_settop_t  = void (*)(lua_State*, int);
using lua_getmainthread_t = lua_State* (*)(lua_State*);

static std::vector<int> ParsePattern(const std::string& s) {
    std::vector<int> bytes;
    for (size_t i = 0; i < s.size(); ) {
        if (s[i] == ' ') { ++i; continue; }
        if (s[i] == '?') {
            bytes.push_back(-1);
            while (i < s.size() && s[i] == '?') ++i;
        } else {
            bytes.push_back(std::stoi(s.substr(i, 2), nullptr, 16));
            i += 2;
        }
    }
    return bytes;
}

static void* ScanPattern(void* moduleBase, size_t moduleSize, const std::string& pattern) {
    auto pat = ParsePattern(pattern);
    if (pat.empty()) return nullptr;
    auto* base = static_cast<uint8_t*>(moduleBase);
    size_t n = pat.size();
    for (size_t i = 0; i + n <= moduleSize; ++i) {
        bool hit = true;
        for (size_t j = 0; j < n; ++j) {
            if (pat[j] != -1 && base[i + j] != (uint8_t)pat[j]) { hit = false; break; }
        }
        if (hit) return base + i;
    }
    return nullptr;
}

// ============================================================================
// EXECUTOR
// ============================================================================
#ifdef BUILD_EXECUTOR

static luau_load_t         p_luau_load        = nullptr;
static luau_execute_t      p_luau_execute     = nullptr;
static lua_newthread_t     p_lua_newthread    = nullptr;
static lua_resume_t        p_lua_resume       = nullptr;
static lua_tolstring_t     p_lua_tolstring    = nullptr;
static lua_gettop_t        p_lua_gettop       = nullptr;
static lua_settop_t        p_lua_settop       = nullptr;
static lua_getmainthread_t p_lua_getmainthread= nullptr;

static lua_State* volatile g_L = nullptr;
static void* g_luauExecute = nullptr;
static PVOID g_veh = nullptr;
static const wchar_t* kPipeName = L"\\\\.\\pipe\\rbxexec";

static void ArmThread(HANDLE thread) {
    CONTEXT ctx{};
    ctx.ContextFlags = CONTEXT_DEBUG_REGISTERS;
    if (!GetThreadContext(thread, &ctx)) return;
    ctx.Dr0 = (DWORD64)g_luauExecute;
    ctx.Dr7 = (ctx.Dr7 & ~0xFFull) | 0x1;
    ctx.ContextFlags = CONTEXT_DEBUG_REGISTERS;
    SetThreadContext(thread, &ctx);
}

static void ArmAllThreads() {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snap == INVALID_HANDLE_VALUE) return;
    THREADENTRY32 te{ sizeof(te) };
    DWORD me = GetCurrentProcessId(), cur = GetCurrentThreadId();
    if (Thread32First(snap, &te)) {
        do {
            if (te.th32OwnerProcessID == me && te.th32ThreadID != cur) {
                HANDLE t = OpenThread(THREAD_GET_CONTEXT | THREAD_SET_CONTEXT, FALSE, te.th32ThreadID);
                if (t) { ArmThread(t); CloseHandle(t); }
            }
        } while (Thread32Next(snap, &te));
    }
    CloseHandle(snap);
}

static LONG CALLBACK VehHandler(EXCEPTION_POINTERS* info) {
    if (info->ExceptionRecord->ExceptionCode != EXCEPTION_SINGLE_STEP)
        return EXCEPTION_CONTINUE_SEARCH;
    if (info->ExceptionRecord->ExceptionAddress != g_luauExecute)
        return EXCEPTION_CONTINUE_SEARCH;

    lua_State* L = (lua_State*)info->ContextRecord->Rcx;
    if (L && !g_L) g_L = L;

    info->ContextRecord->Dr0 = 0;
    info->ContextRecord->Dr7 = 0;
    info->ContextRecord->Dr6 = 0;
    return EXCEPTION_CONTINUE_EXECUTION;
}

static std::string Execute(const std::string& src) {
    if (!g_L) return "error: lua_State not captured yet\n";
    lua_State* main = p_lua_getmainthread ? p_lua_getmainthread(g_L) : g_L;
    lua_State* co = p_lua_newthread(main);
    if (!co) return "error: lua_newthread failed\n";

    int status = p_luau_load(co, "=executor", src.c_str(), src.size(), 0);
    if (status != 0) {
        size_t len = 0;
        const char* msg = p_lua_tolstring(co, -1, &len);
        std::string err = "compile error: ";
        err.append(msg ? msg : "?", len);
        err.push_back('\n');
        p_lua_settop(co, 0);
        p_lua_settop(main, p_lua_gettop(main) - 1);
        return err;
    }

    status = p_lua_resume(co, main, 0);
    std::string result;
    if (status != 0) {
        size_t len = 0;
        const char* msg = p_lua_tolstring(co, -1, &len);
        result = "runtime error: ";
        result.append(msg ? msg : "?", len);
        result.push_back('\n');
    } else {
        int n = p_lua_gettop(co);
        if (n > 0) {
            size_t len = 0;
            const char* v = p_lua_tolstring(co, -1, &len);
            if (v) { result.append(v, len); result.push_back('\n'); }
        }
        if (result.empty()) result = "ok\n";
    }
    p_lua_settop(co, 0);
    p_lua_settop(main, p_lua_gettop(main) - 1);
    return result;
}

static DWORD WINAPI PipeThread(LPVOID) {
    while (!g_L) Sleep(200);
    for (;;) {
        HANDLE pipe = CreateNamedPipeW(
            kPipeName, PIPE_ACCESS_DUPLEX,
            PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT,
            1, 64 * 1024, 64 * 1024, 0, nullptr);
        if (pipe == INVALID_HANDLE_VALUE) { Sleep(500); continue; }

        BOOL connected = ConnectNamedPipe(pipe, nullptr) || (GetLastError() == ERROR_PIPE_CONNECTED);
        if (connected) {
            std::string src;
            char buf[4096];
            DWORD read = 0;
            while (ReadFile(pipe, buf, sizeof(buf), &read, nullptr) && read > 0)
                src.append(buf, read);

            std::string out = Execute(src);
            DWORD written = 0;
            WriteFile(pipe, out.data(), (DWORD)out.size(), &written, nullptr);
            FlushFileBuffers(pipe);
        }
        DisconnectNamedPipe(pipe);
        CloseHandle(pipe);
    }
}

static bool ResolveFunctions() {
    HMODULE mod = GetModuleHandleW(nullptr);
    auto* dos = (IMAGE_DOS_HEADER*)mod;
    auto* nt  = (IMAGE_NT_HEADERS64*)((uint8_t*)mod + dos->e_lfanew);
    size_t imageSize = nt->OptionalHeader.SizeOfImage;
    void* base = mod;

    void* exec = ScanPattern(base, imageSize, "48 89 5C 24 ?? 48 89 74 24 ?? 57 48 83 EC 20 48 8B F9 48 8B 5A");
    if (!exec) return false;
    g_luauExecute  = exec;
    p_luau_execute = (luau_execute_t)exec;

    p_luau_load = (luau_load_t)ScanPattern(base, imageSize, "48 89 5C 24 ?? 55 56 57 41 54 41 55 41 56 41 57 48 8B EC");
    if (!p_luau_load) return false;

    p_lua_newthread     = (lua_newthread_t)    ScanPattern(base, imageSize, "48 89 5C 24 ?? 57 48 83 EC 20 48 8B D9 E8");
    p_lua_resume        = (lua_resume_t)       ScanPattern(base, imageSize, "48 89 5C 24 ?? 55 56 57 41 54 41 55 41 56 41 57 48 8B EC");
    p_lua_tolstring     = (lua_tolstring_t)    ScanPattern(base, imageSize, "48 89 5C 24 ?? 48 89 74 24 ?? 57 48 83 EC 20 48 8B F2");
    p_lua_gettop        = (lua_gettop_t)       ScanPattern(base, imageSize, "8B 41 ?? 2B 41 ?? C3");
    p_lua_settop        = (lua_settop_t)       ScanPattern(base, imageSize, "48 89 5C 24 ?? 57 48 83 EC 20 48 8B D9 85 D2");
    p_lua_getmainthread = (lua_getmainthread_t)ScanPattern(base, imageSize, "48 8B 41 ?? C3");
    return true;
}

static DWORD WINAPI InitThread(LPVOID) {
    if (!ResolveFunctions()) return 0;
    g_veh = AddVectoredExceptionHandler(1, VehHandler);
    ArmAllThreads();
    CreateThread(nullptr, 0, PipeThread, nullptr, 0, nullptr);
    return 0;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        CreateThread(nullptr, 0, InitThread, nullptr, 0, nullptr);
    }
    return TRUE;
}

#endif // BUILD_EXECUTOR

// ============================================================================
// INJECTOR
// ============================================================================
#ifdef BUILD_INJECTOR

static DWORD FindProcess(const wchar_t* name) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W pe{ sizeof(pe) };
    DWORD pid = 0;
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, name) == 0) { pid = pe.th32ProcessID; break; }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return pid;
}

static bool IsElevated() {
    HANDLE tok = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) return false;
    TOKEN_ELEVATION elev{};
    DWORD sz = sizeof(elev);
    bool ok = GetTokenInformation(tok, TokenElevation, &elev, sz, &sz) && elev.TokenIsElevated;
    CloseHandle(tok);
    return ok;
}

static bool InjectDll(DWORD pid, const std::wstring& dllPath) {
    HANDLE proc = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION | PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ, FALSE, pid);
    if (!proc) { std::wcerr << L"OpenProcess failed: " << GetLastError() << L"\n"; return false; }

    SIZE_T size = (dllPath.size() + 1) * sizeof(wchar_t);
    void* remote = VirtualAllocEx(proc, nullptr, size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!remote) { CloseHandle(proc); return false; }

    if (!WriteProcessMemory(proc, remote, dllPath.c_str(), size, nullptr)) {
        VirtualFreeEx(proc, remote, 0, MEM_RELEASE); CloseHandle(proc); return false;
    }

    HMODULE kernel32 = GetModuleHandleW(L"kernel32.dll");
    auto loadLib = reinterpret_cast<LPTHREAD_START_ROUTINE>(GetProcAddress(kernel32, "LoadLibraryW"));
    if (!loadLib) { VirtualFreeEx(proc, remote, 0, MEM_RELEASE); CloseHandle(proc); return false; }

    HANDLE thread = CreateRemoteThread(proc, nullptr, 0, loadLib, remote, 0, nullptr);
    if (!thread) { VirtualFreeEx(proc, remote, 0, MEM_RELEASE); CloseHandle(proc); return false; }

    WaitForSingleObject(thread, 15000);
    CloseHandle(thread);
    VirtualFreeEx(proc, remote, 0, MEM_RELEASE);
    CloseHandle(proc);
    return true;
}

static bool RunScript(const std::string& source) {
    const wchar_t* pipeName = L"\\\\.\\pipe\\rbxexec";
    if (!WaitNamedPipeW(pipeName, 10000)) { std::cerr << "DLL pipe not available\n"; return false; }
    HANDLE pipe = CreateFileW(pipeName, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    if (pipe == INVALID_HANDLE_VALUE) { std::cerr << "CreateFile pipe failed: " << GetLastError() << "\n"; return false; }

    DWORD mode = PIPE_READMODE_MESSAGE;
    SetNamedPipeHandleState(pipe, &mode, nullptr, nullptr);

    DWORD written = 0;
    WriteFile(pipe, source.data(), (DWORD)source.size(), &written, nullptr);

    char buf[4096]; DWORD read = 0;
    if (ReadFile(pipe, buf, sizeof(buf) - 1, &read, nullptr)) {
        buf[read] = 0; std::cout << buf;
    }
    CloseHandle(pipe);
    return true;
}

static std::string ReadFileToString(const char* path) {
    FILE* f = nullptr; fopen_s(&f, path, "rb");
    if (!f) return {};
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    std::string out(n, 0); fread(out.data(), 1, n, f); fclose(f);
    return out;
}

int wmain(int argc, wchar_t** argv) {
    if (argc < 2) { std::wcerr << L"usage: injector <path-to-executor.dll> [script.lua]\n"; return 1; }
    if (!IsElevated()) std::wcerr << L"warning: not elevated\n";

    DWORD pid = FindProcess(L"RobloxPlayerBeta.exe");
    if (!pid) { std::wcerr << L"RobloxPlayerBeta.exe not running\n"; return 2; }
    std::wcout << L"target pid: " << pid << L"\n";

    std::wstring dll = argv[1];
    if (!InjectDll(pid, dll)) { std::wcerr << L"injection failed\n"; return 3; }

    if (argc >= 3) {
        Sleep(1500);
        std::string src = ReadFileToString((const char*)argv[2]);
        if (!src.empty()) RunScript(src);
    }
    return 0;
}

#endif // BUILD_INJECTOR
