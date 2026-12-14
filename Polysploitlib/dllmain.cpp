#include "pch.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <algorithm>
#include <atomic>
#include <deque>
#include <mutex>
#include <unordered_map>
#include <psapi.h>
#include <windows.h>
#include <winhttp.h>
#include "LuauTypes.h"
#include "LuauDumper.h"
#include "LuauDecompiler.h"
#include "MinHook/MinHook.h"
#include "DrawingLib.h"
#include <d3d12.h>
#include <dxgi1_4.h>
#pragma comment(lib, "d3d12.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "psapi.lib")
#pragma comment(lib, "winhttp.lib")

#define VERSION "2.01"
#define LUA_GLOBALSINDEX (-10002)
#define LUA_REGISTRYINDEX (-1001000)

// Luau API typedefs
typedef void*(__fastcall* fn_newthread)(void*);
typedef int(__fastcall* fn_load)(void*, const char*, const char*, size_t, int);
typedef int(__fastcall* fn_pcall)(void*, int, int, int);
typedef const char*(__fastcall* fn_tolstring)(void*, int, size_t*);
typedef int(__fastcall* fn_gettop)(void*);
typedef void(__fastcall* fn_settop)(void*, int);
typedef void(__fastcall* fn_rawsetfield)(void*, int, const char*);
typedef void(__fastcall* fn_getfield)(void*, int, const char*);
typedef int(__fastcall* fn_type)(void*, int);
typedef void(__fastcall* fn_pushcclosurek)(void*, void*, const char*, int, void*);
typedef void(__fastcall* fn_pushstring)(void*, const char*);
typedef void(__fastcall* fn_pushnil)(void*);
typedef void(__fastcall* fn_pushlstring)(void*, const char*, size_t);
typedef void(__fastcall* fn_pushboolean)(void*, int);
typedef void(__fastcall* fn_pushinteger)(void*, int);
typedef void(__fastcall* fn_createtable)(void*, int, int);
typedef void(__fastcall* fn_rawseti)(void*, int, int);
typedef void(__fastcall* fn_pushvalue)(void*, int);
typedef int(__fastcall* fn_toboolean)(void*, int);
typedef void(__fastcall* fn_setreadonly)(void*, int, int);
typedef int(__fastcall* fn_getmetatable)(void*, int);
typedef int(__fastcall* fn_setmetatable)(void*, int);
typedef int(__fastcall* fn_resume)(void*, void*, int);
typedef double(__fastcall* fn_tonumber)(void*, int);
typedef void(__fastcall* fn_setfield)(void*, int, const char*);
typedef void(__fastcall* fn_pushnumber)(void*, double);
typedef void(__fastcall* fn_pop)(void*, int);
typedef void*(__fastcall* fn_newuserdata)(void*, size_t);
typedef void*(__fastcall* fn_touserdata)(void*, int);
typedef void(__fastcall* fn_pushlightuserdata)(void*, void*);
typedef void*(__fastcall* fn_rawgetfield)(void*, int, const char*);
typedef void* (*luau_compile_fn)(const char* source, size_t sourceSize, void* options, size_t* outSize);
typedef void(__fastcall* fn_xmove)(void*, void*, int);
typedef int(__fastcall* fn_gc)(void*, int, int);
typedef void(__fastcall* fn_insert)(void*, int);
typedef int(__fastcall* fn_error)(void*);
typedef int(__fastcall* fn_getfenv)(void*, int);
typedef int(__fastcall* fn_setfenv)(void*, int);
typedef void(__fastcall* fn_clonefunction)(void*, int);
typedef int(__fastcall* fn_isLfunction)(void*, int);
typedef int(__fastcall* fn_iscfunction)(void*, int);
typedef const char*(__fastcall* fn_namecallatom)(void*, int*);
typedef int(__fastcall* fn_getreadonly)(void*, int);
typedef const char*(__fastcall* fn_getupvalue)(void*, int, int);
typedef void*(__fastcall* fn_tocfunction)(void*, int);
typedef const char*(__fastcall* fn_tolstringatom)(void*, int, int*);
typedef void*(__fastcall* fn_topointer)(void*, int);

static void* L_game = nullptr;
static int l_G_off = 0;            // lua_State -> global_State*
static int l_frealloc_off = -1;    // global_State -> frealloc
static int l_mainthread_off = -1;  // global_State -> main thread
static void* l_default_alloc = nullptr; // Luau's own l_alloc (for comparison)
static bool l_alloc_replaced = false;
static void* saved_frealloc = nullptr;
static void* gl_game = nullptr;

static fn_newthread my_newthread = nullptr;
static fn_load my_load = nullptr;
static fn_pcall my_pcall = nullptr;
static fn_resume my_resume = nullptr;
static fn_tolstring my_tolstring = nullptr;
static fn_gettop my_gettop = nullptr;
static fn_settop my_settop = nullptr;
static fn_getfield my_getfield = nullptr;
static fn_rawsetfield my_rawsetfield = nullptr;
static fn_type my_type = nullptr;
static fn_pushcclosurek my_pushcclosurek = nullptr;
static fn_pushstring my_pushstring = nullptr;
static fn_pushnil my_pushnil = nullptr;
static fn_pushlstring my_pushlstring = nullptr;
static fn_pushboolean my_pushboolean = nullptr;
static fn_pushinteger my_pushinteger = nullptr;
static fn_createtable my_createtable = nullptr;
static fn_rawseti my_rawseti = nullptr;
static fn_pushvalue my_pushvalue = nullptr;
static fn_toboolean my_toboolean = nullptr;
static fn_setreadonly my_setreadonly = nullptr;
static fn_getmetatable my_getmetatable = nullptr;
static fn_setmetatable my_setmetatable = nullptr;
static fn_tonumber my_tonumber = nullptr;
static fn_setfield my_setfield = nullptr;
static fn_pushnumber my_pushnumber = nullptr;
static fn_pop my_pop = nullptr;
static fn_newuserdata my_newuserdata = nullptr;
static fn_touserdata my_touserdata = nullptr;
static fn_pushlightuserdata my_pushlightuserdata = nullptr;
static fn_rawgetfield my_rawgetfield = nullptr;
static fn_xmove my_xmove = nullptr;
static fn_gc my_gc = nullptr;
static fn_insert my_insert = nullptr;
static fn_error my_error = nullptr;
static fn_getfenv my_getfenv = nullptr;
static fn_setfenv my_setfenv = nullptr;
static fn_clonefunction my_clonefunction = nullptr;
static fn_isLfunction my_isLfunction = nullptr;
static fn_iscfunction my_iscfunction = nullptr;
static fn_namecallatom my_namecallatom = nullptr;
static fn_getreadonly my_getreadonly = nullptr;
static fn_getupvalue my_getupvalue = nullptr;
static fn_tocfunction my_tocfunction = nullptr;
static fn_tolstringatom my_tolstringatom = nullptr;
static fn_topointer my_topointer = nullptr;
static void* g_execThread = nullptr;         // thread that runs our scripts (checkcaller)
static thread_local std::string t_namecallMethod; // current __namecall atom (getnamecallmethod)
static volatile LONG g_hookSeq = 0;
#define LUA_MULTRET (-1)
#define LUA_GCSTOP 0
#define LUA_GCRESTART 1
static luau_compile_fn luau_compile = nullptr;
static HMODULE compiler_dll = nullptr;
static std::wstring g_appDir; // dir of the Polysploit C# app (via SetAppDir), searched for Luau.Compiler.dll
static std::string workspace_path;

// ---- Passive script logger (luau_load hook) ----
static fn_load o_load = nullptr;      // MinHook trampoline to the original luau_load
static LONG g_loadHookState = 0;      // 0=none, 1=installing, 2=installed, 3=failed
static LONG g_logCount = 0;
static const int kMaxLoggedScripts = 300;
static const size_t kMaxLoggedBytes = 2 * 1024 * 1024;
static uint64_t g_seenHashes[1024];   // FNV-1a set, lock-free single-probe
static thread_local bool t_inOurLoad = false;

// ---- Main-thread job pump (safe scene-tree access) ----
// Tree reads from the injected remote thread race the engine and fail-fast
// (0xC0000409). Marshaling Lua onto the game's message thread via a
// subclassed window proc makes the same reads as safe as game scripts.
#define WM_POLY_JOB (WM_APP + 77)
#define WM_POLY_JOB_MAGIC ((WPARAM)0x504F4C59u) // "POLY"
enum MainJobKind { JOB_ENUM_SCRIPTS, JOB_INSTANCE_SOURCE };
struct MainJob {
    MainJobKind kind = JOB_ENUM_SCRIPTS;
    std::string bytecode;   // JOB_ENUM_SCRIPTS: compiled traversal chunk
    void* srcT = nullptr;   // JOB_INSTANCE_SOURCE: calling thread (arg dup'd on its top)
    HANDLE done = nullptr;
    std::string result;
    bool ok = false;
    bool consumed = false;  // main thread took the dup'd arg (caller skips pop)
};
static HWND MainCallBegin(void* L);
static MainJob* MainCallRun(void* L, HWND hwnd, MainJobKind kind, bool dupArg, const char* bc, size_t bcSize);
static bool init_compiler(); // defined below
static std::atomic<MainJob*> g_mainJob{ nullptr };
static std::atomic<bool> g_mainBusy{ false };
static HWND g_subclassHwnd = nullptr;
static WNDPROC g_oldGameProc = nullptr;
static SRWLOCK g_luaLock = SRWLOCK_INIT;

struct LuaGuard {
    LuaGuard() { AcquireSRWLockExclusive(&g_luaLock); }
    ~LuaGuard() { ReleaseSRWLockExclusive(&g_luaLock); }
};

// Keeps our thread object rooted on L_game for a whole run. Without this,
// the thread (popped right after creation) is unanchored GC garbage: small
// scripts never trip the collector, but a heavy job (100k-node traversal)
// triggers it mid-run and the running stack is freed under us. Silent death.
struct LGameTopGuard {
    int saved;
    LGameTopGuard() : saved(-1) { if (my_gettop && L_game) saved = my_gettop(L_game); }
    ~LGameTopGuard() { if (saved >= 0 && my_settop && L_game) my_settop(L_game, saved); }
};

// Append-only forensic log (workspace\joblog.txt): tells whether a main-
// thread job started/finished even if the game dies right after.
static void PolyLog(const char* line) {
    if (workspace_path.empty()) return;
    std::string p = workspace_path;
    if (p.back() != '\\') p += '\\';
    p += "joblog.txt";
    FILE* f = nullptr;
    if (fopen_s(&f, p.c_str(), "a") == 0 && f) {
        SYSTEMTIME st;
        GetLocalTime(&st);
        fprintf(f, "[%02u:%02u:%02u.%03u] %s\n",
            st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, line);
        fclose(f);
    }
}

// ---- FPS cap system (D3D12 Present hook) ----
struct FpsHook {
    void* target = nullptr, *detour = nullptr, *trampoline = nullptr;
    uint8_t saved[14]{};
};
static FpsHook g_fpsHook;
static int g_fpsCap = 0;
static double g_fpsLastFrame = 0;
static double g_fpsFreq = 0;

static void* AllocNearFps(void* target, size_t size) {
    SYSTEM_INFO si; GetSystemInfo(&si);
    uint64_t min = (uint64_t)target - 0x7FFFFFFF, max = (uint64_t)target + 0x7FFFFFFF;
    uint64_t page = (uint64_t)si.lpMinimumApplicationAddress;
    MEMORY_BASIC_INFORMATION mbi;
    while (page < max) {
        if (VirtualQuery((void*)page, &mbi, sizeof(mbi)) && mbi.State == MEM_FREE && mbi.RegionSize >= size) {
            uint64_t addr = (uint64_t)mbi.BaseAddress;
            if (addr >= min && addr + size <= max) {
                void* a = VirtualAlloc(mbi.BaseAddress, size, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
                if (a) return a;
            }
        }
        page = (uint64_t)mbi.BaseAddress + mbi.RegionSize;
    }
    return VirtualAlloc(nullptr, size, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
}

static bool InstallFpsHook(FpsHook* h, void* target, void* detour) {
    h->target = target; h->detour = detour;
    memcpy(h->saved, target, 14);
    h->trampoline = AllocNearFps(target, 32);
    if (!h->trampoline) return false;
    uint8_t* t = (uint8_t*)h->trampoline;
    memcpy(t, h->saved, 14); t += 14;
    t[0] = 0xFF; t[1] = 0x25; *(uint32_t*)(t + 2) = 0;
    *(uintptr_t*)(t + 6) = (uintptr_t)target + 14;
    DWORD old; VirtualProtect(target, 14, PAGE_EXECUTE_READWRITE, &old);
    uint8_t* d = (uint8_t*)target;
    d[0] = 0xFF; d[1] = 0x25; *(uint32_t*)(d + 2) = 0;
    *(uintptr_t*)(d + 6) = (uintptr_t)detour;
    VirtualProtect(target, 14, old, &old);
    return true;
}

static void UninstallFpsHook(FpsHook* h) {
    if (h->target) {
        DWORD old; VirtualProtect(h->target, 14, PAGE_EXECUTE_READWRITE, &old);
        memcpy(h->target, h->saved, 14);
        VirtualProtect(h->target, 14, old, &old);
    }
    if (h->trampoline) { VirtualFree(h->trampoline, 0, MEM_RELEASE); h->trampoline = nullptr; }
    memset(h, 0, sizeof(*h));
}

static HRESULT STDMETHODCALLTYPE FpsPresentHook(IDXGISwapChain* swap, UINT sync, UINT flags) {
    LARGE_INTEGER now; QueryPerformanceCounter(&now);
    if (g_fpsCap > 0 && g_fpsFreq > 0) {
        double frameTime = (now.QuadPart - g_fpsLastFrame) / g_fpsFreq;
        double targetTime = 1.0 / g_fpsCap;
        if (frameTime < targetTime) {
            double ms = (targetTime - frameTime) * 1000.0;
            if (ms > 0.5) Sleep((DWORD)ms);
        }
    }
    g_fpsLastFrame = (double)now.QuadPart;
    auto real = (HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT))g_fpsHook.trampoline;
    return real(swap, sync, flags);
}

static bool InitFpsCap() {
    LARGE_INTEGER freq; QueryPerformanceFrequency(&freq);
    g_fpsFreq = (double)freq.QuadPart;
    LARGE_INTEGER now; QueryPerformanceCounter(&now);
    g_fpsLastFrame = (double)now.QuadPart;

    HWND wnd = FindWindowW(L"Polytoria", nullptr);
    if (!wnd) wnd = FindWindowW(L"Roblox", nullptr);
    if (!wnd) wnd = GetDesktopWindow();

    IDXGIFactory4* factory = nullptr;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return false;
    ID3D12Device* device = nullptr;
    HRESULT hr = D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device));
    if (FAILED(hr)) { factory->Release(); return false; }
    ID3D12CommandQueue* queue = nullptr;
    D3D12_COMMAND_QUEUE_DESC qdesc = {};
    qdesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    if (FAILED(device->CreateCommandQueue(&qdesc, IID_PPV_ARGS(&queue)))) { device->Release(); factory->Release(); return false; }
    IDXGISwapChain1* sc = nullptr;
    DXGI_SWAP_CHAIN_DESC1 scdesc = {};
    scdesc.BufferCount = 2;
    scdesc.Width = 1;
    scdesc.Height = 1;
    scdesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    scdesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    scdesc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    scdesc.SampleDesc.Count = 1;
    if (FAILED(factory->CreateSwapChainForHwnd(queue, wnd, &scdesc, nullptr, nullptr, &sc))) {
        queue->Release(); device->Release(); factory->Release(); return false;
    }
    IDXGISwapChain* swap3 = nullptr;
    sc->QueryInterface(IID_PPV_ARGS(&swap3));
    sc->Release();
    if (!swap3) { queue->Release(); device->Release(); factory->Release(); return false; }

    void* vtab = *(void**)swap3;
    void* present = ((void**)vtab)[8];

    bool ok = InstallFpsHook(&g_fpsHook, present, FpsPresentHook);

    swap3->Release(); queue->Release(); device->Release(); factory->Release();
    return ok;
}

static void ShutdownFpsCap() {
    UninstallFpsHook(&g_fpsHook);
}

static int __fastcall setfpscap_func(void* L) {
    g_fpsCap = (int)my_tonumber(L, 1);
    return 0;
}
static int __fastcall getfpscap_func(void* L) {
    my_pushnumber(L, (double)g_fpsCap);
    return 1;
}

// ----- Workspace init & path validation -----
static void init_workspace() {
    wchar_t dll_path[MAX_PATH];
    HMODULE mod;
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, (LPCSTR)&init_workspace, &mod)) {
        GetModuleFileNameW(mod, dll_path, MAX_PATH);
        std::filesystem::path p(dll_path);
        workspace_path = p.parent_path().string() + "\\workspace";
        CreateDirectoryA(workspace_path.c_str(), NULL);
    }
}

static bool path_in_workspace(const std::string& sub) {
    namespace fs = std::filesystem;
    if (workspace_path.empty()) return false;
    fs::path base(fs::absolute(workspace_path));
    fs::path target(fs::absolute(base / sub));
    std::string t = target.lexically_normal().string();
    std::string b = base.lexically_normal().string();
    return t.compare(0, b.size(), b) == 0 && (t.size() == b.size() || t[b.size()] == '\\');
}

// ----- Workspace file/folder Lua functions -----
static int __fastcall readfile_func(void* L) {
    size_t len;
    const char* path = my_tolstring(L, 1, &len);
    if (!path) { my_pushnil(L); my_pushstring(L, "bad argument #1 (path expected)"); return 2; }
    std::string full = workspace_path + "\\" + std::string(path, len);
    if (!path_in_workspace(std::string(path, len))) { my_pushnil(L); my_pushstring(L, "path traversal blocked"); return 2; }
    HANDLE f = CreateFileA(full.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) { my_pushnil(L); my_pushstring(L, "file not found"); return 2; }
    DWORD sz = GetFileSize(f, NULL);
    std::vector<char> buf(sz + 1);
    DWORD rd;
    ReadFile(f, buf.data(), sz, &rd, NULL);
    CloseHandle(f);
    my_pushlstring(L, buf.data(), rd);
    return 1;
}

static int __fastcall writefile_func(void* L) {
    size_t plen, clen;
    const char* path = my_tolstring(L, 1, &plen);
    const char* content = my_tolstring(L, 2, &clen);
    if (!path || !content) { my_pushnil(L); my_pushstring(L, "bad arguments"); return 2; }
    if (!path_in_workspace(std::string(path, plen))) { my_pushnil(L); my_pushstring(L, "path traversal blocked"); return 2; }
    std::string full = workspace_path + "\\" + std::string(path, plen);
    std::filesystem::path p(full);
    CreateDirectoryA(p.parent_path().string().c_str(), NULL);
    HANDLE f = CreateFileA(full.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) { my_pushnil(L); my_pushstring(L, "write failed"); return 2; }
    DWORD wr;
    WriteFile(f, content, (DWORD)clen, &wr, NULL);
    CloseHandle(f);
    my_pushboolean ? my_pushboolean(L, 1) : (void)0;
    return 1;
}

static int __fastcall appendfile_func(void* L) {
    size_t plen, clen;
    const char* path = my_tolstring(L, 1, &plen);
    const char* content = my_tolstring(L, 2, &clen);
    if (!path || !content) { my_pushnil(L); my_pushstring(L, "bad arguments"); return 2; }
    if (!path_in_workspace(std::string(path, plen))) { my_pushnil(L); my_pushstring(L, "path traversal blocked"); return 2; }
    std::string full = workspace_path + "\\" + std::string(path, plen);
    std::filesystem::path p(full);
    CreateDirectoryA(p.parent_path().string().c_str(), NULL);
    HANDLE f = CreateFileA(full.c_str(), FILE_APPEND_DATA, 0, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) { my_pushnil(L); my_pushstring(L, "append failed"); return 2; }
    DWORD wr;
    WriteFile(f, content, (DWORD)clen, &wr, NULL);
    CloseHandle(f);
    my_pushboolean ? my_pushboolean(L, 1) : (void)0;
    return 1;
}

static int __fastcall isfile_func(void* L) {
    size_t len;
    const char* path = my_tolstring(L, 1, &len);
    if (!path || !path_in_workspace(std::string(path, len))) { my_pushboolean ? my_pushboolean(L, 0) : (void)0; return 1; }
    std::string full = workspace_path + "\\" + std::string(path, len);
    DWORD attr = GetFileAttributesA(full.c_str());
    my_pushboolean ? my_pushboolean(L, (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY))) : (void)0;
    return 1;
}

static int __fastcall isfolder_func(void* L) {
    size_t len;
    const char* path = my_tolstring(L, 1, &len);
    if (!path || !path_in_workspace(std::string(path, len))) { my_pushboolean ? my_pushboolean(L, 0) : (void)0; return 1; }
    std::string full = workspace_path + "\\" + std::string(path, len);
    DWORD attr = GetFileAttributesA(full.c_str());
    my_pushboolean ? my_pushboolean(L, (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY))) : (void)0;
    return 1;
}

static int __fastcall makefolder_func(void* L) {
    size_t len;
    const char* path = my_tolstring(L, 1, &len);
    if (!path) { my_pushboolean ? my_pushboolean(L, 0) : (void)0; return 1; }
    if (!path_in_workspace(std::string(path, len))) { my_pushboolean ? my_pushboolean(L, 0) : (void)0; return 1; }
    std::string full = workspace_path + "\\" + std::string(path, len);
    BOOL ok = CreateDirectoryA(full.c_str(), NULL);
    if (!ok && GetLastError() == ERROR_ALREADY_EXISTS) ok = TRUE;
    my_pushboolean ? my_pushboolean(L, ok) : (void)0;
    return 1;
}

static int __fastcall delfile_func(void* L) {
    size_t len;
    const char* path = my_tolstring(L, 1, &len);
    if (!path || !path_in_workspace(std::string(path, len))) { my_pushboolean ? my_pushboolean(L, 0) : (void)0; return 1; }
    std::string full = workspace_path + "\\" + std::string(path, len);
    BOOL ok = DeleteFileA(full.c_str());
    my_pushboolean ? my_pushboolean(L, ok) : (void)0;
    return 1;
}

static int __fastcall delfolder_func(void* L) {
    size_t len;
    const char* path = my_tolstring(L, 1, &len);
    if (!path || !path_in_workspace(std::string(path, len))) { my_pushboolean ? my_pushboolean(L, 0) : (void)0; return 1; }
    std::string full = workspace_path + "\\" + std::string(path, len);
    BOOL ok = RemoveDirectoryA(full.c_str());
    my_pushboolean ? my_pushboolean(L, ok) : (void)0;
    return 1;
}

static int __fastcall listfiles_func(void* L) {
    size_t len;
    const char* path = my_tolstring(L, 1, &len);
    std::string spath = (path && len > 0) ? std::string(path, len) : "";
    if (!path_in_workspace(spath)) { my_pushnil(L); my_pushstring(L, "path traversal blocked"); return 2; }
    std::string full = workspace_path + "\\" + spath;
    if (full.back() != '\\') full += '\\';
    full += "*";
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(full.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) { my_createtable(L, 0, 0); return 1; }
    my_createtable(L, 0, 8);
    int idx = 1;
    do {
        if (strcmp(fd.cFileName, ".") == 0 || strcmp(fd.cFileName, "..") == 0) continue;
        my_pushstring(L, fd.cFileName);
        my_rawseti(L, -2, idx++);
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    return 1;
}

// ----- Clipboard -----
static int __fastcall setclipboard_func(void* L) {
    size_t len;
    const char* text = my_tolstring(L, 1, &len);
    if (!text) { my_pushboolean ? my_pushboolean(L, 0) : (void)0; return 1; }
    if (!OpenClipboard(NULL)) { my_pushboolean ? my_pushboolean(L, 0) : (void)0; return 1; }
    EmptyClipboard();
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, len + 1);
    if (h) {
        memcpy(GlobalLock(h), text, len + 1);
        GlobalUnlock(h);
        SetClipboardData(CF_TEXT, h);
    }
    CloseClipboard();
    my_pushboolean ? my_pushboolean(L, h != NULL) : (void)0;
    return 1;
}

static int __fastcall toclipboard_func(void* L) {
    if (!OpenClipboard(NULL)) { my_pushstring(L, ""); return 1; }
    HANDLE h = GetClipboardData(CF_TEXT);
    if (!h) { CloseClipboard(); my_pushstring(L, ""); return 1; }
    const char* text = (const char*)GlobalLock(h);
    if (text) my_pushstring(L, text);
    else my_pushstring(L, "");
    GlobalUnlock(h);
    CloseClipboard();
    return 1;
}
static int __fastcall BytecodeWriter(int64_t, const void* p, size_t sz, void* ud) {
    std::string* out = (std::string*)ud;
    out->append((const char*)p, sz);
    return 0;
}

static std::string random_filename() {
    static const char alpha[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
    std::string r;
    r.reserve(10);
    for (int i = 0; i < 10; i++) r += alpha[rand() % (sizeof(alpha) - 1)];
    return r + ".luau";
}

// ----- lua_State field offsets (dynamically discovered) -----
// Luau 0.640 lua_State: top at +8, base at +16 (verified against lua_gettop).
static int LUA_STATE_TOP_OFFSET = 8;
static int LUA_STATE_BASE_OFFSET = 16;

static TValue* lua_index2addr(void* L, int idx) {
    TValue* result = NULL;
    __try {
        if (idx == 0) { result = NULL; }
        else {
            TValue* top = *(TValue**)((uintptr_t)L + LUA_STATE_TOP_OFFSET);
            TValue* base = *(TValue**)((uintptr_t)L + LUA_STATE_BASE_OFFSET);
            if (idx > 0) {
                TValue* o = base + (idx - 1);
                result = (o >= top) ? NULL : o;
            } else if (idx > -10002) {
                result = top + idx;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return result;
}

// Dynamically discover lua_State top/base offsets using lua_gettop
static void find_state_offsets(void* L) {
    if (!L || !my_gettop) return;
    int n = my_gettop(L);
    if (n < 0) return;
    // Known layout first; fall back to a scan if the build differs.
    {
        uintptr_t t = *(uintptr_t*)((uint8_t*)L + LUA_STATE_TOP_OFFSET);
        uintptr_t b = *(uintptr_t*)((uint8_t*)L + LUA_STATE_BASE_OFFSET);
        if (t >= b && (int)((t - b) / sizeof(TValue)) == n) return;
    }
    int sizes[] = {12, 16, 20, 24, 32};
    for (int si = 0; si < 5; si++) {
        int tsz = sizes[si];
        for (int off = 8; off < 80; off += 8) {
            uintptr_t a = *(uintptr_t*)((uint8_t*)L + off);
            for (int off2 = 8; off2 < 80; off2 += 8) {
                if (off == off2) continue;
                uintptr_t b = *(uintptr_t*)((uint8_t*)L + off2);
                if (a > b && (int)((a - b) / tsz) == n) {
                    LUA_STATE_TOP_OFFSET = off;
                    LUA_STATE_BASE_OFFSET = off2;
                    return;
                }
            }
        }
    }
}

static TValue* luaA_toobject(void* L, int idx) {
    TValue* p = lua_index2addr(L, idx);
    if (p == NULL) return NULL;
    if (p->tt == 0 && p->value.gc == NULL) return NULL;
    return p;
}

// ----- SEH-safe helpers (no C++ objects) -----
static Proto* __fastcall get_closure_proto(TValue* tv, bool* errOut, bool* isCOut) {
    Proto* result = nullptr;
    __try {
        // Closure: isC at +4, l.p at +24 in this Luau version.
        uintptr_t cl = (uintptr_t)tv->value.gc;
        *isCOut = (*(uint8_t*)(cl + 4)) != 0;
        if (!*isCOut) result = *(Proto**)(cl + 24);
    } __except (EXCEPTION_EXECUTE_HANDLER) { *errOut = true; }
    return result;
}

static int __fastcall call_luau_dump(const Proto* proto, lua_Writer writer, void* data) {
    int result = -1;
    __try {
        result = luau_dump(0, proto, writer, data, 1); // strip debug info
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return result;
}

// True for a Luau (non-C) function. Do not compare TValue tags by number:
// the vendored tag enum in LuauTypes.h is older than the shipped VM.
static bool IsLuaFnArg(void* L, int idx) {
    if (my_isLfunction) return my_isLfunction(L, idx) != 0;
    TValue* tv = luaA_toobject(L, idx);
    return tv && tv->tt == LUA_TFUNCTION;
}

static void DecompileImpl(const Proto* proto, std::string* out) { *out = PolyDecomp::Decompile(proto); }
static int __fastcall call_internal_decompile(const Proto* proto, std::string* out) {
    int result = -1;
    __try {
        DecompileImpl(proto, out);
        result = 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return result;
}

// ----- getscriptbytecode(func | Script) -> raw Luau bytecode string -----
static int __fastcall getscriptbytecode_func(void* L) {
    int nargs = my_gettop ? my_gettop(L) : 0;
    if (nargs < 1) { my_pushnil(L); my_pushstring(L, "usage: getscriptbytecode(func)"); return 2; }

    TValue* tv = luaA_toobject(L, 1);
    if (!tv) { my_pushnil(L); my_pushstring(L, "cannot read value"); return 2; }

    if (!IsLuaFnArg(L, 1)) {
        // Script instance: read .Source on the main thread, recompile.
        if (tv->tt == LUA_TNIL) { my_pushnil(L); my_pushstring(L, "expected function or Script"); return 2; }
        HWND hwnd = MainCallBegin(L);
        if (!hwnd) return 2;
        MainJob* job = MainCallRun(L, hwnd, JOB_INSTANCE_SOURCE, true, nullptr, 0);
        if (!job) return 2;
        bool ok = job->ok;
        std::string src = job->result;
        delete job;
        g_mainBusy = false;
        if (!ok) {
            my_pushnil(L);
            if (src.empty()) my_pushstring(L, "Source not accessible");
            else my_pushlstring(L, src.data(), src.size());
            return 2;
        }
        if (!init_compiler()) { my_pushnil(L); my_pushstring(L, "compiler not found (Luau.Compiler.dll)"); return 2; }
        size_t bc_size = 0;
        char* bc = (char*)luau_compile(src.c_str(), src.size(), nullptr, &bc_size);
        if (!bc || bc_size == 0) { my_pushnil(L); my_pushstring(L, "recompilation failed"); return 2; }
        my_pushlstring(L, bc, bc_size);
        free(bc);
        return 1;
    }

    bool err = false, isC = false;
    Proto* proto = get_closure_proto(tv, &err, &isC);
    if (err) { my_pushnil(L); my_pushstring(L, "exception reading closure"); return 2; }
    if (isC) { my_pushnil(L); my_pushstring(L, "cannot dump C function"); return 2; }
    if (!proto) { my_pushnil(L); my_pushstring(L, "function has no proto"); return 2; }

    std::string bytecode;
    int dump_ok = call_luau_dump(proto, BytecodeWriter, &bytecode);
    if (dump_ok < 0) { my_pushnil(L); my_pushstring(L, "exception in luau_dump"); return 2; }
    if (dump_ok != 0) { my_pushnil(L); my_pushstring(L, "luau_dump failed"); return 2; }

    my_pushlstring(L, bytecode.data(), bytecode.size());
    return 1;
}

// ----- decompile(func | Script [, filename]) -----
// v2: built-in LuauDecompiler, no external Unluau.CLI.exe required.
// Saves bytecode (.luau) + decompiled source (.lua) to workspace, returns source string.
static int __fastcall decompile_func(void* L) {
    if (workspace_path.empty()) { my_pushnil(L); my_pushstring(L, "workspace not initialized"); return 2; }
    if (workspace_path.back() != '\\') workspace_path += '\\';

    int nargs = my_gettop ? my_gettop(L) : 0;
    if (nargs < 1) { my_pushnil(L); my_pushstring(L, "usage: decompile(func[, filename])"); return 2; }

    TValue* tv = luaA_toobject(L, 1);
    if (!tv) { my_pushnil(L); my_pushstring(L, "cannot read value"); return 2; }

    if (!IsLuaFnArg(L, 1)) {
        // Script instance: .Source read on the main thread is already source.
        if (tv->tt == LUA_TNIL) { my_pushnil(L); my_pushstring(L, "expected function or Script"); return 2; }
        HWND hwnd = MainCallBegin(L);
        if (!hwnd) return 2;
        MainJob* job = MainCallRun(L, hwnd, JOB_INSTANCE_SOURCE, true, nullptr, 0);
        if (!job) return 2;
        bool ok = job->ok;
        std::string src = job->result;
        delete job;
        g_mainBusy = false;
        if (!ok) {
            my_pushnil(L);
            if (src.empty()) my_pushstring(L, "Source not accessible");
            else my_pushlstring(L, src.data(), src.size());
            return 2;
        }
        if (src.empty()) { my_pushnil(L); my_pushstring(L, "empty source"); return 2; }
        my_pushlstring(L, src.data(), src.size());
        return 1;
    }

    bool err = false, isC = false;
    Proto* proto = get_closure_proto(tv, &err, &isC);
    if (err) { my_pushnil(L); my_pushstring(L, "exception reading closure"); return 2; }
    if (isC) { my_pushnil(L); my_pushstring(L, "cannot decompile C function"); return 2; }
    if (!proto) { my_pushnil(L); my_pushstring(L, "function has no proto"); return 2; }

    // 1. Built-in decompiler (primary result).
    std::string source;
    if (call_internal_decompile(proto, &source) != 0 || source.empty()) {
        my_pushnil(L); my_pushstring(L, "internal decompiler failed"); return 2;
    }

    // 2. Dump bytecode (best-effort, for compat/analysis).
    std::string bytecode;
    int dump_ok = call_luau_dump(proto, BytecodeWriter, &bytecode);

    // 3. Resolve filenames.
    std::string fname;
    if (nargs >= 2) {
        size_t fnamelen;
        const char* fn = my_tolstring(L, 2, &fnamelen);
        if (fn && fnamelen > 0) fname.assign(fn, fnamelen);
    }
    if (fname.empty()) fname = random_filename();
    if (fname.find('/') != std::string::npos || fname.find('\\') != std::string::npos)
        fname = random_filename();

    std::string fullpath = workspace_path + fname;
    if (dump_ok == 0 && !bytecode.empty()) {
        std::ofstream f(fullpath.c_str(), std::ios::binary);
        if (f.is_open()) { f.write(bytecode.data(), bytecode.size()); f.close(); }
    }

    std::string source_path = fullpath;
    size_t dot = source_path.rfind('.');
    source_path = (dot != std::string::npos) ? source_path.substr(0, dot) + ".lua" : source_path + ".lua";
    {
        std::ofstream f(source_path.c_str(), std::ios::binary);
        if (f.is_open()) { f.write(source.data(), source.size()); f.close(); }
    }

    // 4. Legacy external decompiler (optional): if Unluau.CLI.exe exists and
    // produced a .lua, prefer its output when ours is trivially small.
    std::string unluau_path = workspace_path + "Unluau.CLI.exe";
    DWORD attrs = GetFileAttributesA(unluau_path.c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY)) {
        std::string cmd = "\"" + unluau_path + "\" \"" + fullpath + "\" \"" + source_path + "\"";
        STARTUPINFOA si = { sizeof(si) };
        PROCESS_INFORMATION pi;
        if (CreateProcessA(NULL, &cmd[0], NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
            WaitForSingleObject(pi.hProcess, 5000);
            CloseHandle(pi.hProcess);
            CloseHandle(pi.hThread);
            HANDLE h = CreateFileA(source_path.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
            if (h != INVALID_HANDLE_VALUE) {
                DWORD sz = GetFileSize(h, NULL);
                if (sz > source.size() && sz < 8000000) {
                    std::vector<char> buf(sz);
                    DWORD rd = 0;
                    if (ReadFile(h, buf.data(), sz, &rd, NULL) && rd > 0)
                        source.assign(buf.data(), rd);
                }
                CloseHandle(h);
            }
        }
    }

    my_pushlstring(L, source.data(), source.size());
    return 1;
}

// ----- Passive script logger: intercepts game's own luau_load calls -----
// Runs on the game's own threads (no foreign-thread scene access), so it
// is safe where tree-walking from ExecuteLua is not. Saves bytecode (.luau)
// plus decompiled source (.lua) into workspace\autoload\.

static uint64_t fnv1a64(const char* d, size_t n) {
    uint64_t h = 1469598103934665603ULL;
    for (size_t i = 0; i < n; i++) { h ^= (uint8_t)d[i]; h *= 1099511628211ULL; }
    return h ? h : 1;
}

static bool ClaimHash(uint64_t h) {
    volatile LONG64* slot = (volatile LONG64*)&g_seenHashes[h & 1023];
    LONG64 prev = InterlockedCompareExchange64(slot, (LONG64)h, 0);
    if (prev == 0) return true;          // fresh claim
    return prev != (LONG64)h;            // hash collision (not a dup) -> allow
}

static size_t __fastcall ChunkNameLen(const char* s) {
    size_t n = 0;
    __try { while (n < 256 && s[n]) n++; }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
    return n;
}

static std::string SanitizeChunk(const char* s, size_t n) {
    std::string o;
    o.reserve(48);
    size_t m = n > 64 ? 64 : n;
    for (size_t i = 0; i < m; i++) {
        char c = s[i];
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.')
            o.push_back(c);
        else
            o.push_back('_');
    }
    if (o.empty()) o = "chunk";
    return o;
}

static void CaptureLoad(void* L, const char* chunkname, const char* data, size_t size) {
    size_t cnLen = ChunkNameLen(chunkname);
    if (cnLen == 0) return;
    // Skip our own executor loads.
    if ((cnLen == 2 && chunkname[0] == '=' && chunkname[1] == 's') ||
        (cnLen == 5 && memcmp(chunkname, "=menu", 5) == 0))
        return;
    LONG idx = InterlockedIncrement(&g_logCount);
    if (idx > kMaxLoggedScripts) return;
    if (!ClaimHash(fnv1a64(data, size))) return; // duplicate content
    if (workspace_path.empty()) return;

    std::string dir = workspace_path;
    if (dir.back() != '\\') dir += '\\';
    dir += "autoload\\";
    CreateDirectoryA(dir.c_str(), NULL);

    char num[16];
    snprintf(num, sizeof(num), "%03ld_", idx);
    std::string base = dir + num + SanitizeChunk(chunkname, cnLen);

    {
        std::string p = base + ".luau";
        std::ofstream f(p.c_str(), std::ios::binary);
        if (f.is_open()) { f.write(data, size); f.close(); }
    }
    // Decompile the just-loaded closure sitting on top of L.
    // Same-thread read of a rooted value: safe (unlike foreign-thread walks).
    TValue* tv = luaA_toobject(L, -1);
    if (tv && tv->tt == 8) {
        bool err = false, isC = false;
        Proto* proto = get_closure_proto(tv, &err, &isC);
        if (!err && !isC && proto) {
            std::string src;
            if (call_internal_decompile(proto, &src) == 0 && !src.empty()) {
                std::string p = base + ".lua";
                std::ofstream f(p.c_str(), std::ios::binary);
                if (f.is_open()) { f.write(src.data(), src.size()); f.close(); }
            }
        }
    }
}

static int __fastcall hook_luau_load(void* L, const char* chunkname, const char* data, size_t size, int env) {
    fn_load orig = o_load ? o_load : my_load;
    int r = orig ? orig(L, chunkname, data, size, env) : -1;
    if (r == 0 && !t_inOurLoad && L && chunkname && data &&
        size > 0 && size < kMaxLoggedBytes) {
        CaptureLoad(L, chunkname, data, size);
    }
    return r;
}

static void InstallLoadHook() {
    if (InterlockedCompareExchange(&g_loadHookState, 1, 0) != 0) return;
    bool ok = false;
    if (my_load) {
        MH_STATUS st = MH_Initialize();
        if (st == MH_OK || st == MH_ERROR_ALREADY_INITIALIZED) {
            if (MH_CreateHook((LPVOID)my_load, (LPVOID)hook_luau_load, (LPVOID*)&o_load) == MH_OK) {
                if (MH_EnableHook((LPVOID)my_load) == MH_OK)
                    ok = true;
                else
                    MH_RemoveHook((LPVOID)my_load);
            }
        }
    }
    InterlockedExchange(&g_loadHookState, ok ? 2 : 3);
}

// Our own loads bypass the detour via the trampoline (plus guards).
static int call_load(void* L, const char* name, const char* data, size_t size, int env) {
    t_inOurLoad = true;
    int r = (o_load ? o_load : my_load)(L, name, data, size, env);
    t_inOurLoad = false;
    return r;
}

// Fixed chunks executed ON the main thread (never touch the tree remotely).
static const char* kEnumChunk =
    "local function addRoots(list) "
    "  local okg, g = pcall(function() return game end) "
    "  if not okg then g = nil end "
    "  local okw, w = pcall(function() return world end) "
    "  if not okw then w = nil end "
    "  if g ~= nil then list[#list + 1] = g end "
    "  if w ~= nil and w ~= g then list[#list + 1] = w end "
    "  if g ~= nil then "
    "    local okc, ch = pcall(function() return g:GetChildren() end) "
    "    if okc and type(ch) == \"table\" then for i = 1, #ch do list[#list + 1] = ch[i] end end "
    "  end "
    "  local names = { \"Workspace\", \"ReplicatedStorage\", \"Players\" } "
    "  for _, n in ipairs(names) do "
    "    local okf, s = pcall(function() return g:FindChild(n) end) "
    "    if okf and s ~= nil then list[#list + 1] = s end "
    "  end "
    "end "
    "local roots = {} "
    "addRoots(roots) "
    "local found, visited, stack, count = {}, {}, {}, 0 "
    "for _, r in ipairs(roots) do if r ~= nil then stack[#stack + 1] = { obj = r, depth = 0 } end end "
    "while #stack > 0 and count < 100000 do "
    "  local top = table.remove(stack) "
    "  local obj = top.obj "
    "  if not visited[obj] then "
    "    visited[obj] = true "
    "    count = count + 1 "
    "    local okIs, isScript = pcall(function() return obj:IsA(\"Script\") end) "
    "    if okIs and isScript then found[#found + 1] = obj end "
    "    if top.depth < 128 then "
    "      local ok, children = pcall(function() return obj:GetChildren() end) "
    "      if ok and type(children) == \"table\" then "
    "        for i = #children, 1, -1 do stack[#stack + 1] = { obj = children[i], depth = top.depth + 1 } end "
    "      end "
    "    end "
    "  end "
    "end "
    "return found";
static const char* kSourceChunk = "return (...).Source";

// luau_load wants bytecode, so compile the fixed source chunk once.
static std::string g_sourceChunkBc;
static const std::string& SourceChunkBc() {
    if (g_sourceChunkBc.empty() && init_compiler() && luau_compile) {
        size_t n = 0;
        char* bc = (char*)luau_compile(kSourceChunk, strlen(kSourceChunk), nullptr, &n);
        if (bc && n > 0) g_sourceChunkBc.assign(bc, n);
        if (bc) free(bc);
    }
    return g_sourceChunkBc;
}
// Runs a main-thread job. Remote side holds the entry-point lock across the
// wait, so the runner takes no lock itself (taking it here deadlocks: the
// waiter holds it). Lock-free by protocol, SEH-guarded.
static void RunMainJobImpl(MainJob* job) {
    LGameTopGuard topGuard; // root the job thread for its lifetime (see above)
    void* T = my_newthread(L_game);
    if (!T) { job->ok = false; job->result = "FAIL newthread"; return; }
    if (job->kind == JOB_ENUM_SCRIPTS) {
        int r = call_load(T, "=enum", job->bytecode.data(), job->bytecode.size(), 0);
        if (r != 0) {
            const char* err = my_tolstring ? my_tolstring(T, -1, NULL) : NULL;
            job->ok = false;
            job->result = std::string("FAIL load ") + (err && err[0] ? err : "");
            return;
        }
        int rr = my_resume(T, NULL, 0);
        if (rr != 0) {
            job->ok = false;
            job->result = (rr == 1) ? "FAIL yield in enum" : "FAIL resume";
            return;
        }
        if (!my_xmove) { job->ok = false; job->result = "FAIL xmove unavailable"; return; }
        my_xmove(T, job->srcT, 1); // table of instances -> caller thread
        job->ok = true;
        return;
    }
    // JOB_INSTANCE_SOURCE: arg dup'd on srcT top -> move here, read .Source.
    if (!my_xmove || !my_pcall) { job->ok = false; job->result = "FAIL executor not initialized"; return; }
    my_xmove(job->srcT, T, 1);
    job->consumed = true;
    const std::string& srcBc = SourceChunkBc();
    if (srcBc.empty()) { job->ok = false; job->result = "FAIL compile src chunk"; return; }
    int r = call_load(T, "=src", srcBc.data(), srcBc.size(), 0);
    if (r != 0) {
        const char* err = my_tolstring ? my_tolstring(T, -1, NULL) : NULL;
        job->ok = false;
        job->result = std::string("FAIL load ") + (err && err[0] ? err : "");
        return;
    }
    int pr = my_pcall(T, 1, 1, 0);
    if (pr != 0) {
        size_t len = 0;
        const char* err = my_tolstring ? my_tolstring(T, -1, &len) : NULL;
        job->ok = false;
        job->result = (err && len > 0) ? std::string(err, len) : "Source not accessible";
        return;
    }
    size_t len = 0;
    const char* s = my_tolstring ? my_tolstring(T, -1, &len) : NULL;
    if (!s) { job->ok = false; job->result = "Source not accessible"; return; }
    job->result.assign(s, len);
    job->ok = true;
}

static int __fastcall RunMainJobSEH(MainJob* job) {
    // The job thread object is unanchored (popped off L_game, pre-existing
    // pattern) and the traversal allocates heavily -> GC would free the very
    // thread/stack under us mid-run. Pause collection for the job window.
    int r = -1;
    if (my_gc && L_game) my_gc(L_game, LUA_GCSTOP, 0);
    __try { RunMainJobImpl(job); r = 0; }
    __except (EXCEPTION_EXECUTE_HANDLER) { r = -2; }
    if (my_gc && L_game) my_gc(L_game, LUA_GCRESTART, 0);
    return r;
}

struct FindWinCtx { DWORD pid; HWND found; };
static BOOL CALLBACK FindWinCb(HWND hwnd, LPARAM lp) {
    FindWinCtx* c = (FindWinCtx*)lp;
    DWORD wpid = 0;
    GetWindowThreadProcessId(hwnd, &wpid);
    if (wpid != c->pid || !IsWindowVisible(hwnd)) return TRUE;
    if (GetWindowTextLengthW(hwnd) == 0) return TRUE; // prefer titled windows
    c->found = hwnd;
    return FALSE;
}

static HWND FindGameWindow() {
    FindWinCtx c{};
    c.pid = GetCurrentProcessId();
    c.found = nullptr;
    EnumWindows(FindWinCb, (LPARAM)&c); // titled windows first
    if (!c.found) {
        // Fallback: first visible window of this process regardless of title.
        for (HWND h = GetTopWindow(nullptr); h; h = GetWindow(h, GW_HWNDNEXT)) {
            DWORD wpid = 0;
            GetWindowThreadProcessId(h, &wpid);
            if (wpid == c.pid && IsWindowVisible(h)) { c.found = h; break; }
        }
    }
    return c.found;
}

static LRESULT PolyWndProcBody(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_POLY_JOB && wp == WM_POLY_JOB_MAGIC) {
        MainJob* job = g_mainJob.exchange(nullptr);
        if (job) {
            char b[64];
            snprintf(b, sizeof(b), "main: job start kind=%d", (int)job->kind);
            PolyLog(b);
            int rr = RunMainJobSEH(job);
            if (rr == -2 && job->result.empty()) {
                job->ok = false;
                job->result = "FAIL exception in main-thread run";
            }
            snprintf(b, sizeof(b), "main: job end ok=%d rr=%d", job->ok ? 1 : 0, rr);
            PolyLog(b);
            std::string rs = job->result.substr(0, 200);
            for (char& c : rs) if (c == '\r' || c == '\n') c = ' ';
            PolyLog(("main: job msg: " + rs).c_str());
            SetEvent(job->done);
        }
        return 0;
    }
    if (msg == WM_NCDESTROY && hwnd == g_subclassHwnd) {
        g_subclassHwnd = nullptr;
        g_oldGameProc = nullptr;
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    if (g_oldGameProc) return CallWindowProcW(g_oldGameProc, hwnd, msg, wp, lp);
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// An exception that leaves a window proc kills the process with
// STATUS_FATAL_USER_CALLBACK_EXCEPTION (0xC000041D), so never let one out.
static LRESULT CALLBACK PolyWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    try {
        return PolyWndProcBody(hwnd, msg, wp, lp);
    } catch (...) {
        if (g_oldGameProc) return CallWindowProcW(g_oldGameProc, hwnd, msg, wp, lp);
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

static LONG g_subclassErr = 0;
static bool EnsureSubclass(HWND hwnd) {
    if (g_subclassHwnd == hwnd && g_oldGameProc) {
        if (!IsWindow(hwnd)) return false;
        // The engine may have unsubclassed us (or the handle was recycled):
        // verify our proc is still installed, else reinstall below.
        if (GetWindowLongPtrW(hwnd, GWLP_WNDPROC) == (LONG_PTR)PolyWndProc) return true;
        g_subclassHwnd = nullptr;
        g_oldGameProc = nullptr;
    }
    if (g_subclassHwnd && g_oldGameProc && IsWindow(g_subclassHwnd))
        SetWindowLongPtrW(g_subclassHwnd, GWLP_WNDPROC, (LONG_PTR)g_oldGameProc);
    g_subclassHwnd = nullptr;
    g_oldGameProc = nullptr;
    SetLastError(0);
    WNDPROC old = (WNDPROC)SetWindowLongPtrW(hwnd, GWLP_WNDPROC, (LONG_PTR)PolyWndProc);
    if (!old) { g_subclassErr = GetLastError(); return false; }
    g_subclassHwnd = hwnd;
    g_oldGameProc = old;
    char b[64];
    snprintf(b, sizeof(b), "subclass ok hwnd=0x%p", hwnd);
    PolyLog(b);
    return true;
}

// Main-thread call protocol. Caller must hold no VM lock (entry-point guards
// provide serialization); the remote side keeps its guard across the wait,
// the main side takes none (taking it deadlocks against the waiter).
static HWND MainCallBegin(void* L) {
    if (!L_game || !my_newthread || !my_resume || !my_xmove || !my_pcall ||
        !my_pushvalue || !my_settop || !my_tolstring) {
        my_pushnil(L); my_pushstring(L, "executor not initialized"); return nullptr;
    }
    if (g_mainBusy.exchange(true)) {
        my_pushnil(L); my_pushstring(L, "main thread busy"); return nullptr;
    }
    HWND hwnd = FindGameWindow();
    if (!hwnd) {
        g_mainBusy = false;
        my_pushnil(L); my_pushstring(L, "main thread unavailable (no game window)");
        return nullptr;
    }
    if (!EnsureSubclass(hwnd)) {
        g_mainBusy = false;
        char msg[128];
        snprintf(msg, sizeof(msg), "main thread unavailable (subclass failed GLE=%ld)", g_subclassErr);
        my_pushnil(L); my_pushstring(L, msg);
        return nullptr;
    }
    return hwnd;
}

// Posts the job and waits. On failure pushes nil+msg, clears busy, returns
// nullptr. On success returns the completed job (busy still set; caller
// copies result, deletes job, clears busy).
static MainJob* MainCallRun(void* L, HWND hwnd, MainJobKind kind, bool dupArg, const char* bc, size_t bcSize) {
    auto fail = [&](const char* msg) -> MainJob* {
        g_mainBusy = false;
        my_pushnil(L); my_pushstring(L, msg);
        return nullptr;
    };
    MainJob* job = new MainJob();
    job->kind = kind;
    job->srcT = L;
    if (bc && bcSize) job->bytecode.assign(bc, bcSize);
    job->done = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (!job->done) { delete job; return fail("CreateEvent failed"); }
    if (dupArg) {
        my_pushvalue(L, 1); // dup arg for handoff (main side xmove's it)
    }
    g_mainJob.store(job);
    if (!PostMessageW(hwnd, WM_POLY_JOB, WM_POLY_JOB_MAGIC, 0)) {
        CloseHandle(job->done);
        if (dupArg) my_settop(L, -2);
        delete job;
        return fail("PostMessage failed");
    }
    PolyLog("remote: posted, waiting");
    DWORD wr = WaitForSingleObject(job->done, 30000);
    if (wr != WAIT_OBJECT_0) {
        // Never free the job here: main may still complete it later (heap
        // write + signal of the still-open event are both harmless then).
        // Just detach and report. This also releases the entry-point lock
        // via the normal return path, so a stuck wait can't wedge Executes.
        char b[64];
        snprintf(b, sizeof(b), "remote: wait TIMEOUT wr=%lu, abandoning", wr);
        PolyLog(b);
        return fail("main thread timeout (no response in 30s)");
    }
    CloseHandle(job->done);
    if (dupArg && !job->consumed) my_settop(L, -2); // main never took it
    {
        char b[64];
        snprintf(b, sizeof(b), "remote: wait done ok=%d", job->ok ? 1 : 0);
        PolyLog(b);
    }
    return job;
}

// getscripts(): UNC-standard enumeration, collected on the main thread.
// Returns an array of Script/LocalScript/ModuleScript instances.
static int __fastcall getscripts_func(void* L) {
    HWND hwnd = MainCallBegin(L);
    if (!hwnd) return 2;
    if (!init_compiler()) {
        g_mainBusy = false;
        my_pushnil(L); my_pushstring(L, "compiler not found (Luau.Compiler.dll)"); return 2;
    }
    size_t bc_size = 0;
    char* bc = (char*)luau_compile(kEnumChunk, strlen(kEnumChunk), nullptr, &bc_size);
    if (!bc || bc_size == 0) {
        g_mainBusy = false;
        my_pushnil(L); my_pushstring(L, "compilation failed"); return 2;
    }
    MainJob* job = MainCallRun(L, hwnd, JOB_ENUM_SCRIPTS, false, bc, bc_size);
    free(bc);
    if (!job) return 2;
    bool ok = job->ok;
    std::string err = job->result;
    delete job;
    g_mainBusy = false;
    if (!ok) { my_pushnil(L); my_pushlstring(L, err.data(), err.size()); return 2; }
    return 1; // instance table xmove'd onto L by the main thread
}

static void* __fastcall my_alloc(void* ud, void* ptr, size_t osize, size_t nsize) {
    (void)ud; (void)osize;
    if (nsize == 0) { free(ptr); return NULL; }
    void* p = realloc(ptr, nsize);
    if (p) return p;
    p = VirtualAlloc(NULL, nsize, MEM_COMMIT, PAGE_READWRITE);
    if (ptr && p) { memcpy(p, ptr, osize < nsize ? osize : nsize); free(ptr); }
    return p;
}

// ----- HTTP helper (shared by httpget/httpupload) -----
static int http_request(void* L, const char* method, int method_len) {
    size_t urllen, datalen = 0;
    const char* url_str = my_tolstring(L, 1, &urllen);
    if (!url_str) { my_pushnil(L); my_pushstring(L, "bad argument #1 (url expected)"); return 2; }

    const char* data = NULL;
    if (my_gettop(L) >= 2) {
        data = my_tolstring(L, 2, &datalen);
        if (!data) datalen = 0;
    }

    std::string s(url_str, urllen);
    bool https = s.compare(0, 8, "https://") == 0;
    bool http = !https && s.compare(0, 7, "http://") == 0;
    if (!https && !http) { my_pushnil(L); my_pushstring(L, "invalid URL"); return 2; }

    size_t start = https ? 8 : 7;
    size_t slash = s.find('/', start);
    std::string host = s.substr(start, slash == std::string::npos ? std::string::npos : slash - start);
    std::string path = slash == std::string::npos ? "/" : s.substr(slash);

    auto to_w = [](const std::string& s) -> std::wstring {
        int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), NULL, 0);
        if (n <= 0) return {};
        std::wstring r(n, 0);
        MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &r[0], n);
        return r;
    };

    std::wstring wh = to_w(host), wp = to_w(path);
    if (wh.empty()) { my_pushnil(L); my_pushstring(L, "invalid host"); return 2; }

    std::wstring ua = L"Polysploit/" VERSION;
    std::wstring wmeth(method, method + method_len);

    HINTERNET hSession = WinHttpOpen(ua.c_str(), WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, NULL, NULL, 0);
    if (!hSession) { my_pushnil(L); my_pushstring(L, "WinHttpOpen failed"); return 2; }

    INTERNET_PORT port = https ? INTERNET_DEFAULT_HTTPS_PORT : INTERNET_DEFAULT_HTTP_PORT;
    HINTERNET hConnect = WinHttpConnect(hSession, wh.c_str(), port, 0);
    if (!hConnect) { WinHttpCloseHandle(hSession); my_pushnil(L); my_pushstring(L, "WinHttpConnect failed"); return 2; }

    DWORD flags = https ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET hRequest = WinHttpOpenRequest(hConnect, wmeth.c_str(), wp.c_str(), NULL, NULL, NULL, flags);
    if (!hRequest) { WinHttpCloseHandle(hConnect); WinHttpCloseHandle(hSession); my_pushnil(L); my_pushstring(L, "WinHttpOpenRequest failed"); return 2; }

    if (data && datalen > 0) {
        std::wstring ct = std::wstring(L"Content-Type: ") + L"application/octet-stream";
        WinHttpAddRequestHeaders(hRequest, ct.c_str(), (ULONG)-1, WINHTTP_ADDREQ_FLAG_ADD);
    }

    std::string response;
    void* body = data ? (void*)data : NULL;
    DWORD bodylen = data ? (DWORD)datalen : 0;
    if (WinHttpSendRequest(hRequest, NULL, 0, body, bodylen, bodylen, NULL) && WinHttpReceiveResponse(hRequest, NULL)) {
        char buf[4096]; DWORD read;
        while (WinHttpReadData(hRequest, buf, sizeof(buf), &read) && read > 0)
            response.append(buf, read);
    }

    WinHttpCloseHandle(hRequest); WinHttpCloseHandle(hConnect); WinHttpCloseHandle(hSession);
    my_pushlstring(L, response.data(), response.size());
    return 1;
}

// ----- Custom Lua functions -----
static int __fastcall httpget_func(void* L) { return http_request(L, "GET", 3); }
static int __fastcall httpupload_func(void* L) { return http_request(L, "POST", 4); }

// ----- ENet traffic capture (Godot/ENet talks UDP via ws2_32 sendto/recvfrom) -----
struct EnetPkt {
    int dir;          // 0 = out, 1 = in
    std::string addr; // "ip:port"
    std::string data;
    unsigned long long tick;
};

static std::mutex g_enetMtx;
static std::deque<EnetPkt> g_enetQueue;
static std::atomic<bool> g_enetOn{ false };
static const size_t kEnetMax = 2000;

static void EnetRememberSocket(uintptr_t s, const void* sa);
static std::string EnetSocketAddr(uintptr_t s);

static void EnetFormatAddr(const void* sa, std::string* out) {
    if (!sa || !out) return;
    const unsigned char* b = (const unsigned char*)sa;
    unsigned short fam = *(const unsigned short*)b;
    unsigned short port = (unsigned short)((b[2] << 8) | b[3]);
    char buf[96];
    if (fam == 2) { // AF_INET
        snprintf(buf, sizeof(buf), "%u.%u.%u.%u:%u", b[4], b[5], b[6], b[7], port);
        *out = buf;
    } else if (fam == 23) { // AF_INET6: port at +2, 16 address bytes at +8
        const unsigned char* a = b + 8;
        bool v4 = true;
        for (int i = 0; i < 10; i++) if (a[i]) { v4 = false; break; }
        if (v4 && a[10] == 0xff && a[11] == 0xff && (a[12] | a[13] | a[14] | a[15])) {
            snprintf(buf, sizeof(buf), "%u.%u.%u.%u:%u", a[12], a[13], a[14], a[15], port);
        } else {
            snprintf(buf, sizeof(buf), "[%02x%02x:%02x%02x:%02x%02x:%02x%02x:%02x%02x:%02x%02x:%02x%02x:%02x%02x]:%u",
                a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7],
                a[8], a[9], a[10], a[11], a[12], a[13], a[14], a[15], port);
        }
        *out = buf;
    } else {
        snprintf(buf, sizeof(buf), "family%u:%u", fam, port);
        *out = buf;
    }
}

static void EnetPushStr(int dir, const char* data, int len, const char* addr) {
    try {
        if (!data || len <= 0) return;
        EnetPkt pkt;
        pkt.dir = dir;
        pkt.data.assign(data, len > 2048 ? 2048 : (size_t)len);
        pkt.tick = GetTickCount64();
        if (addr) pkt.addr = addr;
        std::lock_guard<std::mutex> lock(g_enetMtx);
        g_enetQueue.push_back(std::move(pkt));
        while (g_enetQueue.size() > kEnetMax) g_enetQueue.pop_front();
    } catch (...) {}
}

// __try lives here: this frame holds no C++ objects.
static void EnetPushAddr(int dir, const char* data, int len, const char* addr) {
    __try { EnetPushStr(dir, data, len, addr); } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

static void EnetPush(int dir, const char* data, int len, const void* sa) {
    if (!data || len <= 0) return;
    try {
        EnetPkt pkt;
        pkt.dir = dir;
        pkt.data.assign(data, len > 2048 ? 2048 : (size_t)len);
        pkt.tick = GetTickCount64();
        EnetFormatAddr(sa, &pkt.addr);
        std::lock_guard<std::mutex> lock(g_enetMtx);
        g_enetQueue.push_back(std::move(pkt));
        while (g_enetQueue.size() > kEnetMax) g_enetQueue.pop_front();
    } catch (...) {}
}

typedef int(__stdcall* fn_sendto_t)(uintptr_t, const char*, int, int, const void*, int);
typedef int(__stdcall* fn_recvfrom_t)(uintptr_t, char*, int, int, void*, int*);
typedef int(__stdcall* fn_recv_t)(uintptr_t, char*, int, int);
typedef int(__stdcall* fn_send_t)(uintptr_t, const char*, int, int);
static fn_sendto_t o_sendto = nullptr;
static fn_recvfrom_t o_recvfrom = nullptr;
static fn_recv_t o_recv = nullptr;
static fn_send_t o_send = nullptr;
// socket -> last remote address seen by sendto, so plain recv()/send() can be labelled
static std::mutex g_enetSockMtx;
static std::unordered_map<uintptr_t, std::string> g_enetSockAddr;

static int __stdcall Hook_sendto(uintptr_t s, const char* buf, int len, int flags, const void* to, int tolen) {
    if (g_enetOn.load()) {
        __try { EnetPush(0, buf, len, to); EnetRememberSocket(s, to); } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    return o_sendto(s, buf, len, flags, to, tolen);
}

static int __stdcall Hook_recvfrom(uintptr_t s, char* buf, int len, int flags, void* from, int* fromlen) {
    int r = o_recvfrom(s, buf, len, flags, from, fromlen);
    if (r > 0 && g_enetOn.load()) {
        __try { EnetPush(1, buf, r, from); } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    return r;
}

static void EnetRememberSocket(uintptr_t s, const void* sa) {
    try {
        std::string a;
        EnetFormatAddr(sa, &a);
        std::lock_guard<std::mutex> lock(g_enetSockMtx);
        g_enetSockAddr[s] = a;
    } catch (...) {}
}

static std::string EnetSocketAddr(uintptr_t s) {
    try {
        std::lock_guard<std::mutex> lock(g_enetSockMtx);
        auto it = g_enetSockAddr.find(s);
        if (it != g_enetSockAddr.end()) return it->second;
    } catch (...) {}
    return std::string("peer");
}

static int __stdcall Hook_recv(uintptr_t s, char* buf, int len, int flags) {
    int r = o_recv(s, buf, len, flags);
    if (r > 0 && g_enetOn.load()) {
        std::string a = EnetSocketAddr(s);
        EnetPushAddr(1, buf, r, a.c_str());
    }
    return r;
}

static int __stdcall Hook_send(uintptr_t s, const char* buf, int len, int flags) {
    if (g_enetOn.load()) {
        std::string a = EnetSocketAddr(s);
        EnetPushAddr(0, buf, len, a.c_str());
    }
    return o_send(s, buf, len, flags);
}

static bool EnetStartCapture() {
    if (g_enetOn.load()) return true;
    HMODULE ws = GetModuleHandleW(L"ws2_32.dll");
    if (!ws) ws = LoadLibraryW(L"ws2_32.dll");
    if (!ws) return false;
    void* pSend = (void*)GetProcAddress(ws, "sendto");
    void* pRecv = (void*)GetProcAddress(ws, "recvfrom");
    if (!pSend || !pRecv) return false;
    MH_STATUS st = MH_Initialize();
    if (st != MH_OK && st != MH_ERROR_ALREADY_INITIALIZED) return false;
    if (!o_sendto) {
        if (MH_CreateHook(pSend, (void*)&Hook_sendto, (void**)&o_sendto) != MH_OK) return false;
        if (MH_EnableHook(pSend) != MH_OK) { MH_RemoveHook(pSend); o_sendto = nullptr; return false; }
    }
    if (!o_recvfrom) {
        if (MH_CreateHook(pRecv, (void*)&Hook_recvfrom, (void**)&o_recvfrom) != MH_OK) return false;
        if (MH_EnableHook(pRecv) != MH_OK) { MH_RemoveHook(pRecv); o_recvfrom = nullptr; return false; }
    }
    void* pRecv2 = (void*)GetProcAddress(ws, "recv");
    void* pSend2 = (void*)GetProcAddress(ws, "send");
    if (pRecv2 && !o_recv) {
        if (MH_CreateHook(pRecv2, (void*)&Hook_recv, (void**)&o_recv) == MH_OK)
            MH_EnableHook(pRecv2);
    }
    if (pSend2 && !o_send) {
        if (MH_CreateHook(pSend2, (void*)&Hook_send, (void**)&o_send) == MH_OK)
            MH_EnableHook(pSend2);
    }
    g_enetOn.store(true);
    return true;
}

static void EnetStopCapture() {
    g_enetOn.store(false);
}

// enetsendraw(data, "1.2.3.4", 5003) -> bytes sent (or -1)
static int __fastcall enetsendraw_func(void* L) {
    size_t len = 0;
    const char* data = my_tolstring ? my_tolstring(L, 1, &len) : nullptr;
    const char* addr = my_tolstring ? my_tolstring(L, 2, nullptr) : nullptr;
    int port = (my_gettop && my_gettop(L) >= 3 && my_tonumber) ? (int)my_tonumber(L, 3) : 0;
    if (!data || !len || !addr || port <= 0) { my_pushnumber(L, -1); return 1; }
    typedef uintptr_t(__stdcall* fn_sock_t)(int, int, int);
    typedef int(__stdcall* fn_bind_t)(uintptr_t, const void*, int);
    typedef int(__stdcall* fn_sendto2_t)(uintptr_t, const char*, int, int, const void*, int);
    typedef int(__stdcall* fn_close_t)(uintptr_t);
    HMODULE ws = GetModuleHandleW(L"ws2_32.dll");
    if (!ws) ws = LoadLibraryW(L"ws2_32.dll");
    if (!ws) { my_pushnumber(L, -1); return 1; }
    auto pSock = (fn_sock_t)GetProcAddress(ws, "socket");
    auto pSend = (fn_sendto2_t)GetProcAddress(ws, "sendto");
    auto pClose = (fn_close_t)GetProcAddress(ws, "closesocket");
    if (!pSock || !pSend || !pClose) { my_pushnumber(L, -1); return 1; }
    uintptr_t s = pSock(2, 2, 0); // AF_INET, SOCK_DGRAM
    if (s == (uintptr_t)-1) { my_pushnumber(L, -1); return 1; }

    unsigned char sa[16] = {};
    *(unsigned short*)(sa + 0) = 2;                       // AF_INET
    *(unsigned short*)(sa + 2) = (unsigned short)((port << 8) | (port >> 8));
    unsigned a = 0, b = 0, c = 0, d = 0;
    if (sscanf_s(addr, "%u.%u.%u.%u", &a, &b, &c, &d) == 4) {
        sa[4] = (unsigned char)a; sa[5] = (unsigned char)b;
        sa[6] = (unsigned char)c; sa[7] = (unsigned char)d;
    }
    int sent = pSend(s, data, (int)len, 0, sa, 16);
    pClose(s);
    my_pushnumber(L, (double)sent);
    return 1;
}

static int __fastcall enetstart_func(void* L) {
    my_pushboolean(L, EnetStartCapture() ? 1 : 0);
    return 1;
}

static int __fastcall enetstop_func(void* L) {
    EnetStopCapture();
    my_pushboolean(L, 1);
    return 1;
}

static int __fastcall enetclear_func(void* L) {
    std::lock_guard<std::mutex> lock(g_enetMtx);
    g_enetQueue.clear();
    my_pushboolean(L, 1);
    return 1;
}

// enetget([max]) -> array of {dir, addr, size, time, data, hex}
static int __fastcall enetget_func(void* L) {
    int max = 50;
    if (my_gettop && my_gettop(L) >= 1 && my_tonumber) {
        double v = my_tonumber(L, 1);
        if (v > 0) max = (int)v;
        if (max > 500) max = 500;
    }
    std::vector<EnetPkt> copy;
    {
        std::lock_guard<std::mutex> lock(g_enetMtx);
        int total = (int)g_enetQueue.size();
        int start = total > max ? total - max : 0;
        copy.assign(g_enetQueue.begin() + start, g_enetQueue.end());
    }
    my_createtable(L, (int)copy.size(), 0);
    for (size_t i = 0; i < copy.size(); i++) {
        const EnetPkt& p = copy[i];
        my_createtable(L, 0, 6);
        my_pushstring(L, p.dir == 0 ? "out" : "in");
        my_setfield(L, -2, "dir");
        my_pushstring(L, p.addr.c_str());
        my_setfield(L, -2, "addr");
        my_pushnumber(L, (double)p.data.size());
        my_setfield(L, -2, "size");
        my_pushnumber(L, (double)p.tick);
        my_setfield(L, -2, "time");
        my_pushlstring(L, p.data.data(), p.data.size());
        my_setfield(L, -2, "data");
        std::string hex;
        for (size_t k = 0; k < p.data.size() && k < 48; k++) {
            char b[4];
            snprintf(b, sizeof(b), "%02x", (unsigned char)p.data[k]);
            hex += b;
        }
        my_pushstring(L, hex.c_str());
        my_setfield(L, -2, "hex");
        // ENet header: 2 bytes peer id + flags (0x8000 reliable, 0x4000 unsequenced, 0x2000 fragment)
        unsigned hdr = 0;
        if (p.data.size() >= 2) hdr = (unsigned char)p.data[0] | ((unsigned)(unsigned char)p.data[1] << 8);
        my_pushnumber(L, (double)(hdr & 0x0fff));
        my_setfield(L, -2, "peer");
        my_pushnumber(L, (double)(hdr & 0xf000));
        my_setfield(L, -2, "flags");
        const char* cmdName = "";
        if ((hdr & 0x8000) && p.data.size() >= 5) {
            switch ((unsigned char)p.data[4]) {
                case 0: cmdName = "ack"; break;
                case 1: cmdName = "connect"; break;
                case 2: cmdName = "verify"; break;
                case 3: cmdName = "disconnect"; break;
                case 4: cmdName = "ping"; break;
                case 6: cmdName = "send_reliable"; break;
                case 7: cmdName = "send_unreliable"; break;
                case 8: cmdName = "send_fragment"; break;
                case 9: cmdName = "send_unsequenced"; break;
                default: cmdName = "other"; break;
            }
        } else if (hdr & 0x4000) {
            cmdName = p.data.size() >= 5 ? "send_unsequenced" : "raw";
        } else {
            cmdName = "ack_or_raw";
        }
        my_pushstring(L, cmdName);
        my_setfield(L, -2, "cmd");
        my_rawseti(L, -2, (int)i + 1);
    }
    return 1;
}

static int __fastcall identifyexecutor_func(void* L) {
    my_pushstring(L, "Polysploit");
    return 1;
}

// ----- Polycheat-style environment functions -----

static int __fastcall getgenv_func(void* L) {
    if (my_pushvalue) my_pushvalue(L, LUA_GLOBALSINDEX);
    else my_pushnil(L);
    return 1;
}

static int __fastcall getrenv_func(void* L) {
    if (my_pushvalue) my_pushvalue(L, LUA_GLOBALSINDEX);
    else my_pushnil(L);
    return 1;
}

static int __fastcall getreg_func(void* L) {
    my_pushnil(L);
    return 1;
}

static int __fastcall getsenv_func(void* L) {
    my_pushnil(L);
    return 1;
}

static int __fastcall setreadonly_func(void* L) {
    int nargs = my_gettop ? my_gettop(L) : 0;
    if (nargs < 2 || !my_setreadonly) return 0;

    int t = my_type(L, 1);
    if (t == 7 || t == 9) {
        int ro = my_toboolean ? my_toboolean(L, 2) : 0;
        my_setreadonly(L, 1, ro);
    }
    my_pushvalue ? my_pushvalue(L, 1) : my_pushnil(L);
    return 1;
}

static int __fastcall make_writeable_func(void* L) {
    if (!my_setreadonly) { my_pushnil(L); return 1; }
    int t = my_type(L, 1);
    if (t != 7 && t != 9) { my_pushnil(L); return 1; }
    my_setreadonly(L, 1, 0);
    my_pushvalue ? my_pushvalue(L, 1) : my_pushnil(L);
    return 1;
}

static int __fastcall make_readonly_func(void* L) {
    if (!my_setreadonly) { my_pushnil(L); return 1; }
    int t = my_type(L, 1);
    if (t != 7 && t != 9) { my_pushnil(L); return 1; }
    my_setreadonly(L, 1, 1);
    my_pushvalue ? my_pushvalue(L, 1) : my_pushnil(L);
    return 1;
}

// ----- Hook helpers -----
// Keeps a Lua value alive for the process lifetime by storing it in _SHARED.
static void hook_keep_alive(void* L, int idx) {
    if (!my_getfield || !my_rawsetfield || !my_settop || idx <= 0) return;
    char key[32];
    snprintf(key, sizeof(key), "hook_%ld", (long)InterlockedIncrement(&g_hookSeq));
    int top = my_gettop(L);
    my_getfield(L, LUA_GLOBALSINDEX, "_SHARED");
    if (my_type(L, -1) != LUA_TTABLE) { my_settop(L, top); return; }
    my_pushvalue(L, idx);
    my_rawsetfield(L, -2, key);
    my_settop(L, top);
}

// Builds a Lua wrapper: function(...) return __polysploit_hook(...) end
// Its env is a fresh table holding the hook, so the wrapper needs no
// upvalues: it can run inside the hooked closure, whose upvalue slots we
// never touch. Leaves the wrapper on top of the stack.
static bool make_hook_wrapper(void* L, int hookIdx) {
    static const char kSrc[] = "return function(...) return __polysploit_hook(...) end";
    if (!my_load || !my_pcall || !my_createtable || !my_setfenv || !my_pushvalue) return false;
    if (!init_compiler() || !luau_compile) return false;
    int base = my_gettop(L);
    // luau_load expects bytecode, so compile the wrapper source first.
    size_t bc_size = 0;
    char* bc = (char*)luau_compile(kSrc, sizeof(kSrc) - 1, nullptr, &bc_size);
    if (!bc || bc_size == 0) { if (bc) free(bc); return false; }
    int lr = call_load(L, "=hook", bc, (int)bc_size, 0);
    free(bc);
    if (lr != 0) { my_settop(L, base); return false; }
    if (my_pcall(L, 0, 1, 0) != 0) { my_settop(L, base); return false; }
    my_createtable(L, 0, 1);
    my_pushvalue(L, hookIdx);
    my_rawsetfield(L, -2, "__polysploit_hook");
    if (!my_setfenv(L, base + 1)) { my_settop(L, base); return false; }
    return true;
}

// hookfunction(old, hook) -> old
// Replaces the prototype of a Luau closure, so every existing reference to
// the function runs the hook. The returned clone still runs the original
// body. C closures are rejected (their call slot is not a prototype).
static int __fastcall hookfunction_func(void* L) {
    int n = my_gettop ? my_gettop(L) : 0;
    if (n < 2) { my_pushnil(L); my_pushstring(L, "usage: hookfunction(old, hook)"); return 2; }
    if (my_type(L, 1) != LUA_TFUNCTION || my_type(L, 2) != LUA_TFUNCTION) {
        my_pushnil(L); my_pushstring(L, "expected functions"); return 2;
    }
    if (!my_clonefunction) { my_pushnil(L); my_pushstring(L, "clonefunction unavailable"); return 2; }
    if (my_iscfunction && my_iscfunction(L, 1)) {
        my_pushnil(L); my_pushstring(L, "cannot hook a C function"); return 2;
    }

    my_clonefunction(L, 1);           // clone: runs the original proto
    int cloneIdx = n + 1;
    // The clone gets the globals env by default; give it the original env.
    if (my_getfenv && my_setfenv) { my_getfenv(L, 1); my_setfenv(L, cloneIdx); }

    if (!make_hook_wrapper(L, 2)) {
        my_pushnil(L); my_pushstring(L, "hook wrapper compile failed"); return 2;
    }
    int wrapIdx = my_gettop(L);

    // lua_topointer returns the Closure* for Lua closures directly, so we do
    // not depend on lua_State stack offsets here.
    Closure* oc = nullptr;
    Closure* wc = nullptr;
    if (my_topointer) {
        oc = (Closure*)my_topointer(L, 1);
        wc = (Closure*)my_topointer(L, wrapIdx);
    } else {
        TValue* otv = luaA_toobject(L, 1);
        TValue* wtv = luaA_toobject(L, wrapIdx);
        if (otv && wtv && otv->tt == LUA_TFUNCTION && wtv->tt == LUA_TFUNCTION) {
            oc = (Closure*)otv->value.gc;
            wc = (Closure*)wtv->value.gc;
        }
    }
    if (!oc || !wc) {
        my_pushnil(L); my_pushstring(L, "cannot read functions"); return 2;
    }
    bool ok = false;
    __try {
        if (wc->l.p) { oc->l.p = wc->l.p; ok = true; }
    } __except (EXCEPTION_EXECUTE_HANDLER) { ok = false; }
    if (!ok) { my_pushnil(L); my_pushstring(L, "hook failed"); return 2; }

    // The hooked closure now runs the wrapper; its globals must resolve to
    // the wrapper env (which holds __polysploit_hook).
    if (my_getfenv && my_setfenv) { my_getfenv(L, wrapIdx); my_setfenv(L, 1); }

    hook_keep_alive(L, wrapIdx);
    my_pushvalue(L, cloneIdx);
    return 1;
}

// Shared dispatch for metamethod wrappers. Upvalue 1 is the hook.
static int run_hook_upvalue(void* L, int nargs) {
    my_pushvalue(L, LUA_GLOBALSINDEX - 1);
    if (!my_insert || !my_pcall) return 0;
    my_insert(L, 1);
    int r = my_pcall(L, nargs, LUA_MULTRET, 0);
    if (r != 0) {
        if (my_error) my_error(L);
        return 0;
    }
    return my_gettop(L);
}

static int __fastcall metamethod_dispatch(void* L) {
    return run_hook_upvalue(L, my_gettop(L));
}

// Same, but records the namecall method first so getnamecallmethod works
// from inside the hook.
static int __fastcall namecall_dispatch(void* L) {
    t_namecallMethod.clear();
    if (my_namecallatom) {
        int atom = 0;
        const char* m = my_namecallatom(L, &atom);
        if (m) t_namecallMethod = m;
    }
    return run_hook_upvalue(L, my_gettop(L));
}

// hookmetamethod(obj, name, hook) -> old metamethod
static int __fastcall hookmetamethod_func(void* L) {
    int n = my_gettop ? my_gettop(L) : 0;
    size_t nlen = 0;
    const char* name = n >= 2 && my_tolstring ? my_tolstring(L, 2, &nlen) : nullptr;
    if (n < 3 || !name) { my_pushnil(L); my_pushstring(L, "usage: hookmetamethod(obj, name, hook)"); return 2; }
    if (my_type(L, 3) != LUA_TFUNCTION) { my_pushnil(L); my_pushstring(L, "hook must be a function"); return 2; }
    if (!my_getmetatable || !my_pushcclosurek) { my_pushnil(L); my_pushstring(L, "api missing"); return 2; }

    if (!my_getmetatable(L, 1)) { my_pushnil(L); my_pushstring(L, "no metatable"); return 2; }
    int mtIdx = my_gettop(L);
    if (my_rawgetfield) my_rawgetfield(L, mtIdx, name);
    else my_getfield(L, mtIdx, name);
    int oldIdx = my_gettop(L);
    if (my_type(L, oldIdx) != LUA_TFUNCTION) {
        my_pushnil(L); my_pushstring(L, "metamethod not found"); return 2;
    }

    my_pushvalue(L, 3);
    my_pushcclosurek(L, (void*)(strcmp(name, "__namecall") == 0 ? namecall_dispatch : metamethod_dispatch), name, 1, nullptr);
    int wrapIdx = my_gettop(L);

    int ro = my_getreadonly ? my_getreadonly(L, mtIdx) : 0;
    if (ro && my_setreadonly) my_setreadonly(L, mtIdx, 0);
    my_pushvalue(L, wrapIdx);
    if (my_rawsetfield) my_rawsetfield(L, mtIdx, name);
    else my_setfield(L, mtIdx, name);
    if (ro && my_setreadonly) my_setreadonly(L, mtIdx, 1);

    hook_keep_alive(L, wrapIdx);
    my_pushvalue(L, oldIdx);
    return 1;
}

// getnamecallmethod() -> string | nil
static int __fastcall getnamecallmethod_func(void* L) {
    if (!t_namecallMethod.empty()) { my_pushstring(L, t_namecallMethod.c_str()); return 1; }
    if (my_namecallatom) {
        int atom = 0;
        const char* m = my_namecallatom(L, &atom);
        if (m) { my_pushstring(L, m); return 1; }
    }
    my_pushnil(L);
    return 1;
}

// checkcaller() -> true when the running code is our own script thread
static int __fastcall checkcaller_func(void* L) {
    my_pushboolean(L, L == g_execThread ? 1 : 0);
    return 1;
}

// clonefunction(f) -> copy of f
static int __fastcall clonefunction_func(void* L) {
    if (my_type(L, 1) != LUA_TFUNCTION) { my_pushnil(L); return 1; }
    if (my_isLfunction && my_isLfunction(L, 1) && my_clonefunction) {
        my_clonefunction(L, 1);
        return 1;
    }
    if (my_iscfunction && my_iscfunction(L, 1) && my_tocfunction && my_pushcclosurek) {
        int nup = 0;
        if (my_getupvalue) while (my_getupvalue(L, 1, nup + 1)) nup++;
        void* f = my_tocfunction(L, 1);
        my_pushcclosurek(L, f, "", nup, nullptr);
        return 1;
    }
    my_pushnil(L);
    return 1;
}

static int __fastcall islclosure_func(void* L) {
    my_pushboolean(L, (my_isLfunction && my_isLfunction(L, 1)) ? 1 : 0);
    return 1;
}

static int __fastcall iscclosure_func(void* L) {
    my_pushboolean(L, (my_iscfunction && my_iscfunction(L, 1)) ? 1 : 0);
    return 1;
}

// pcall(f, ...) -> ok, results...
// The client exposes a fastcall pcall stub in its globals; a normal (non
// FASTCALL) call to it pushes no results, which broke every script that used
// pcall. Our C version gives the standard Lua behaviour.
static int __fastcall pcall_func(void* L) {
    int n = my_gettop ? my_gettop(L) : 0;
    if (n < 1) { my_pushboolean(L, 0); my_pushstring(L, "missing argument #1"); return 2; }
    if (!my_pcall) { my_pushboolean(L, 0); my_pushstring(L, "pcall unavailable"); return 2; }
    int r = my_pcall(L, n - 1, LUA_MULTRET, 0);
    my_pushboolean(L, r == 0 ? 1 : 0);
    if (my_insert) my_insert(L, 1);
    return my_gettop ? my_gettop(L) : 0;
}

static int __fastcall setrawmetatable_func(void* L) {
    if (!my_setmetatable) { my_pushboolean(L, 0); return 1; }
    int t = my_type(L, 2);
    if (t != 0 && t != 7) { my_pushboolean(L, 0); return 1; }
    int ok = my_setmetatable(L, 1);
    my_pushboolean(L, ok);
    return 1;
}

static int __fastcall getrawmetatable_func(void* L) {
    if (!my_getmetatable) { my_pushnil(L); return 1; }
    if (!my_getmetatable(L, 1)) { my_pushnil(L); }
    return 1;
}

static int __fastcall mouse_move_func(void* L) {
    if (!my_tonumber) return 0;
    int x = (int)my_tonumber(L, 1);
    int y = (int)my_tonumber(L, 2);
    SetCursorPos(x, y);
    return 0;
}

static int __fastcall mouse_get_position_func(void* L) {
    POINT pt;
    GetCursorPos(&pt);
    char buf[64];
    snprintf(buf, sizeof(buf), "%d,%d", pt.x, pt.y);
    my_pushstring(L, buf);
    return 1;
}

static int __fastcall mouse_click_func(void* L) {
    if (!my_tonumber) return 0;
    int button = (int)my_tonumber(L, 1);
    INPUT in[2] = {};
    in[0].type = INPUT_MOUSE;
    in[1].type = INPUT_MOUSE;
    switch (button) {
    case 0:
        in[0].mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
        in[1].mi.dwFlags = MOUSEEVENTF_LEFTUP;
        break;
    case 1:
        in[0].mi.dwFlags = MOUSEEVENTF_RIGHTDOWN;
        in[1].mi.dwFlags = MOUSEEVENTF_RIGHTUP;
        break;
    case 2:
        in[0].mi.dwFlags = MOUSEEVENTF_MIDDLEDOWN;
        in[1].mi.dwFlags = MOUSEEVENTF_MIDDLEUP;
        break;
    }
    SendInput(2, in, sizeof(INPUT));
    return 0;
}

static int __fastcall mouse_scroll_func(void* L) {
    if (!my_tonumber) return 0;
    int amount = (int)my_tonumber(L, 1);
    INPUT in = {};
    in.type = INPUT_MOUSE;
    in.mi.dwFlags = MOUSEEVENTF_WHEEL;
    in.mi.mouseData = amount * WHEEL_DELTA;
    SendInput(1, &in, sizeof(INPUT));
    return 0;
}

static int __fastcall mouse_lock_func(void* L) {
    int locked = my_toboolean ? my_toboolean(L, 1) : 0;
    HWND hwnd = FindWindowA("RobloxWindow", NULL);
    if (locked && hwnd) {
        RECT rc;
        GetClientRect(hwnd, &rc);
        MapWindowPoints(hwnd, NULL, (POINT*)&rc, 2);
        ClipCursor(&rc);
    } else {
        ClipCursor(NULL);
    }
    return 0;
}

static int __fastcall mouse_visible_func(void* L) {
    int visible = my_toboolean ? my_toboolean(L, 1) : 0;
    if (visible) {
        while (ShowCursor(TRUE) < 0) {}
    } else {
        while (ShowCursor(FALSE) >= 0) {}
    }
    return 0;
}

// ----- Init -----
static void init_exports() {
    HMODULE vm = GetModuleHandleA("Luau.VM.dll");
    if (!vm) return;
    my_newthread = (fn_newthread)GetProcAddress(vm, "lua_newthread");
    my_load = (fn_load)GetProcAddress(vm, "luau_load");
    my_pcall = (fn_pcall)GetProcAddress(vm, "lua_pcall");
    my_resume = (fn_resume)GetProcAddress(vm, "lua_resume");
    my_tolstring = (fn_tolstring)GetProcAddress(vm, "lua_tolstring");
    my_gettop = (fn_gettop)GetProcAddress(vm, "lua_gettop");
    my_settop = (fn_settop)GetProcAddress(vm, "lua_settop");
    my_getfield = (fn_getfield)GetProcAddress(vm, "lua_getfield");
    my_rawsetfield = (fn_rawsetfield)GetProcAddress(vm, "lua_rawsetfield");
    my_type = (fn_type)GetProcAddress(vm, "lua_type");
    my_pushcclosurek = (fn_pushcclosurek)GetProcAddress(vm, "lua_pushcclosurek");
    my_pushstring = (fn_pushstring)GetProcAddress(vm, "lua_pushstring");
    my_pushnil = (fn_pushnil)GetProcAddress(vm, "lua_pushnil");
    my_pushlstring = (fn_pushlstring)GetProcAddress(vm, "lua_pushlstring");
    my_pushboolean = (fn_pushboolean)GetProcAddress(vm, "lua_pushboolean");
    my_pushinteger = (fn_pushinteger)GetProcAddress(vm, "lua_pushinteger");
    my_createtable = (fn_createtable)GetProcAddress(vm, "lua_createtable");
    my_rawseti = (fn_rawseti)GetProcAddress(vm, "lua_rawseti");
    my_pushvalue = (fn_pushvalue)GetProcAddress(vm, "lua_pushvalue");
    my_toboolean = (fn_toboolean)GetProcAddress(vm, "lua_toboolean");
    my_setreadonly = (fn_setreadonly)GetProcAddress(vm, "lua_setreadonly");
    my_getmetatable = (fn_getmetatable)GetProcAddress(vm, "lua_getmetatable");
    my_setmetatable = (fn_setmetatable)GetProcAddress(vm, "lua_setmetatable");
    my_tonumber = (fn_tonumber)GetProcAddress(vm, "lua_tonumber");
my_setfield = (fn_setfield)GetProcAddress(vm, "lua_setfield");
my_pushnumber = (fn_pushnumber)GetProcAddress(vm, "lua_pushnumber");
    my_pop = (fn_pop)GetProcAddress(vm, "lua_settop");
    my_newuserdata = (fn_newuserdata)GetProcAddress(vm, "lua_newuserdata");
    my_touserdata = (fn_touserdata)GetProcAddress(vm, "lua_touserdata");
    my_pushlightuserdata = (fn_pushlightuserdata)GetProcAddress(vm, "lua_pushlightuserdata");
    my_rawgetfield = (fn_rawgetfield)GetProcAddress(vm, "lua_rawgetfield");
    my_xmove = (fn_xmove)GetProcAddress(vm, "lua_xmove");
    my_gc = (fn_gc)GetProcAddress(vm, "lua_gc");
    my_insert = (fn_insert)GetProcAddress(vm, "lua_insert");
    my_error = (fn_error)GetProcAddress(vm, "lua_error");
    my_getfenv = (fn_getfenv)GetProcAddress(vm, "lua_getfenv");
    my_setfenv = (fn_setfenv)GetProcAddress(vm, "lua_setfenv");
    my_clonefunction = (fn_clonefunction)GetProcAddress(vm, "lua_clonefunction");
    my_isLfunction = (fn_isLfunction)GetProcAddress(vm, "lua_isLfunction");
    my_iscfunction = (fn_iscfunction)GetProcAddress(vm, "lua_iscfunction");
    my_namecallatom = (fn_namecallatom)GetProcAddress(vm, "lua_namecallatom");
    my_getreadonly = (fn_getreadonly)GetProcAddress(vm, "lua_getreadonly");
    my_getupvalue = (fn_getupvalue)GetProcAddress(vm, "lua_getupvalue");
    my_tocfunction = (fn_tocfunction)GetProcAddress(vm, "lua_tocfunction");
    my_tolstringatom = (fn_tolstringatom)GetProcAddress(vm, "lua_tolstringatom");
    my_topointer = (fn_topointer)GetProcAddress(vm, "lua_topointer");
}

// Find the lua_State -> global_State offset and the global_State fields by
// analysing our own throw-away lua_State. No struct layout is hard-coded:
// lua_getallocf gives us the allocator pointer + user data, which we search
// for inside each candidate global_State. This survives Luau layout changes
// (2.0.29 dropped the GC header from lua_State, for example).
static int find_l_G_offset() {
    HMODULE vm = GetModuleHandleA("Luau.VM.dll");
    if (!vm) return 0;

    auto newstate = (void*(__fastcall*)())GetProcAddress(vm, "luaL_newstate");
    auto getallocf = (void*(__fastcall*)(void*, void**))GetProcAddress(vm, "lua_getallocf");
    if (!newstate || !getallocf) return 0;
    void* L = newstate();
    if (!L) return 0;

    void* ud = nullptr;
    void* alloc = getallocf(L, &ud);
    if (!alloc) return 0;
    l_default_alloc = alloc;

    int found = 0;
    __try {
        for (int off = 8; off < 256 && !found; off += 8) {
            void* gl = *(void**)((unsigned char*)L + off);
            if (!gl || (uintptr_t)gl < 0x10000 || ((uintptr_t)gl & 7)) continue;
            for (int foff = 0; foff < 0x200; foff += 8) {
                if (*(void**)((unsigned char*)gl + foff) == alloc &&
                    *(void**)((unsigned char*)gl + foff + 8) == ud) {
                    l_G_off = off;
                    l_frealloc_off = foff;
                    found = 1;
                    break;
                }
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) { found = 0; }
    if (!found) return 0;

    // global_State -> mainthread backlink. Used to validate candidates
    // without calling into Lua (no tag/header assumption). Each candidate
    // is guarded on its own: one bad pointer must not abort the scan.
    __try {
        void* gl = *(void**)((unsigned char*)L + l_G_off);
        for (int mo = 0; mo < 0x800; mo += 8) {
            void* q = *(void**)((unsigned char*)gl + mo);
            if (!q || (uintptr_t)q < 0x10000 || ((uintptr_t)q & 7)) continue;
            __try {
                if (*(void**)((unsigned char*)q + l_G_off) == gl) {
                    l_mainthread_off = mo;
                    break;
                }
            } __except (EXCEPTION_EXECUTE_HANDLER) {}
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return 1;
}

// Cheap pre-check: return p's global_State if p looks like a live lua_State.
static void* probe_state(void* p) {
    if (!p || ((uintptr_t)p & 7) || (uintptr_t)p < 0x10000) return nullptr;
    void* gl = nullptr;
    __try {
        gl = *(void**)((unsigned char*)p + l_G_off);
        if (!gl || (uintptr_t)gl < 0x10000 || ((uintptr_t)gl & 7)) return nullptr;
        void* fa = *(void**)((unsigned char*)gl + l_frealloc_off);
        if (!fa || (uintptr_t)fa < 0x10000) return nullptr;
        if (l_mainthread_off >= 0) {
            void* mt = *(void**)((unsigned char*)gl + l_mainthread_off);
            if (!mt || (uintptr_t)mt < 0x10000 || ((uintptr_t)mt & 7)) return nullptr;
            if (*(void**)((unsigned char*)mt + l_G_off) != gl) return nullptr;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
    return gl;
}

static bool state_has_global(void* L, const char* name) {
    if (!my_getfield || !my_type || !my_settop) return false;
    int ok = 0;
    __try {
        my_getfield(L, LUA_GLOBALSINDEX, name);
        ok = my_type(L, -1) != 0;
        my_settop(L, -2);
    } __except (EXCEPTION_EXECUTE_HANDLER) { ok = 0; }
    return ok != 0;
}

// Scan memory for the game's lua_State (has 'game' global).
static void* find_game_state() {
    if (!l_G_off || !my_type || !my_getfield || !my_settop) return nullptr;

    SYSTEM_INFO si;
    GetSystemInfo(&si);
    uintptr_t addr = (uintptr_t)si.lpMinimumApplicationAddress;
    uintptr_t top = (uintptr_t)si.lpMaximumApplicationAddress;

    while (addr < top) {
        MEMORY_BASIC_INFORMATION mbi;
        if (!VirtualQuery((LPCVOID)addr, &mbi, sizeof(mbi))) break;
        addr += mbi.RegionSize;
        if (mbi.State != MEM_COMMIT) continue;
        DWORD prot = mbi.Protect & 0xFF;
        if (prot == PAGE_NOACCESS || prot == PAGE_EXECUTE || (mbi.Protect & PAGE_GUARD)) continue;

        unsigned char* base = (unsigned char*)mbi.BaseAddress;
        SIZE_T size = mbi.RegionSize;
        for (SIZE_T off = 0; off + 16 < size; off += 8) {
            void* maybe = *(void**)(base + off);
            void* gl = probe_state(maybe);
            if (!gl) continue;
            if (!state_has_global(maybe, "game")) continue;

            gl_game = gl;
            void* fa = *(void**)((unsigned char*)gl + l_frealloc_off);
            // Only swap the allocator when the game uses Luau's default one.
            // A custom engine allocator must stay in place (its memory is
            // allocated/freed by the engine).
            if (!l_alloc_replaced && fa == l_default_alloc) {
                saved_frealloc = fa;
                *(void**)((unsigned char*)gl + l_frealloc_off) = my_alloc;
                l_alloc_replaced = true;
            }
            return maybe;
        }
    }
    return nullptr;
}

// ----- Drawing API (Drawing.new / remove / clear) -----
static bool set_prop(DrawObj* o, const char* k, void* L) {
    if (!strcmp(k, "Color")) {
        unsigned c = (unsigned)my_tonumber(L, 3);
        o->R = ((c >> 16) & 255) / 255.f;
        o->G = ((c >> 8) & 255) / 255.f;
        o->B = (c & 255) / 255.f;
        return true;
    }
    if (!strcmp(k, "Visible")) { o->Visible = my_toboolean(L, 3) != 0; return true; }
    if (!strcmp(k, "Filled")) { o->Filled = my_toboolean(L, 3) != 0; return true; }
    if (!strcmp(k, "Center")) { o->Center = my_toboolean(L, 3) != 0; return true; }
    if (!strcmp(k, "Text")) { const char* t = my_tolstring(L, 3, NULL); o->Text = t ? t : ""; return true; }
    float f = (float)my_tonumber(L, 3);
    if (!strcmp(k, "X1") || !strcmp(k, "FromX") || !strcmp(k, "PositionX") || !strcmp(k, "P1X")) o->X1 = f;
    else if (!strcmp(k, "Y1") || !strcmp(k, "FromY") || !strcmp(k, "PositionY") || !strcmp(k, "P1Y")) o->Y1 = f;
    else if (!strcmp(k, "X2") || !strcmp(k, "ToX") || !strcmp(k, "P2X")) o->X2 = f;
    else if (!strcmp(k, "Y2") || !strcmp(k, "ToY") || !strcmp(k, "P2Y")) o->Y2 = f;
    else if (!strcmp(k, "X3") || !strcmp(k, "P3X")) o->X3 = f;
    else if (!strcmp(k, "Y3") || !strcmp(k, "P3Y")) o->Y3 = f;
    else if (!strcmp(k, "SizeX") || !strcmp(k, "Size")) o->SizeX = f;
    else if (!strcmp(k, "SizeY")) o->SizeY = f;
    else if (!strcmp(k, "Radius")) o->Radius = f;
    else if (!strcmp(k, "Thickness")) o->Thickness = f;
    else if (!strcmp(k, "NumSides")) o->NumSides = f;
    else if (!strcmp(k, "TextSize") || !strcmp(k, "FontSize")) o->TextSize = f;
    else if (!strcmp(k, "Transparency")) o->Transparency = f;
    else return false;
    return true;
}

static bool get_prop(DrawObj* o, const char* k, void* L) {
    if (!strcmp(k, "Color")) {
        unsigned c = ((unsigned)(o->R * 255) << 16) | ((unsigned)(o->G * 255) << 8) | (unsigned)(o->B * 255);
        my_pushinteger(L, (long long)c);
        return true;
    }
    if (!strcmp(k, "Visible")) { my_pushboolean(L, o->Visible); return true; }
    if (!strcmp(k, "Filled")) { my_pushboolean(L, o->Filled); return true; }
    if (!strcmp(k, "Center")) { my_pushboolean(L, o->Center); return true; }
    if (!strcmp(k, "Text")) { my_pushstring(L, o->Text.c_str()); return true; }
    float f = 0; bool found = true;
    if (!strcmp(k, "X1") || !strcmp(k, "FromX") || !strcmp(k, "PositionX") || !strcmp(k, "P1X")) f = o->X1;
    else if (!strcmp(k, "Y1") || !strcmp(k, "FromY") || !strcmp(k, "PositionY") || !strcmp(k, "P1Y")) f = o->Y1;
    else if (!strcmp(k, "X2") || !strcmp(k, "ToX") || !strcmp(k, "P2X")) f = o->X2;
    else if (!strcmp(k, "Y2") || !strcmp(k, "ToY") || !strcmp(k, "P2Y")) f = o->Y2;
    else if (!strcmp(k, "X3") || !strcmp(k, "P3X")) f = o->X3;
    else if (!strcmp(k, "Y3") || !strcmp(k, "P3Y")) f = o->Y3;
    else if (!strcmp(k, "SizeX") || !strcmp(k, "Size")) f = o->SizeX;
    else if (!strcmp(k, "SizeY")) f = o->SizeY;
    else if (!strcmp(k, "Radius")) f = o->Radius;
    else if (!strcmp(k, "Thickness")) f = o->Thickness;
    else if (!strcmp(k, "NumSides")) f = o->NumSides;
    else if (!strcmp(k, "TextSize") || !strcmp(k, "FontSize")) f = o->TextSize;
    else if (!strcmp(k, "Transparency")) f = o->Transparency;
    else found = false;
    if (found) my_pushnumber(L, f);
    return found;
}

static DrawObj* obj_from_table(void* L, int idx) {
    if (!my_rawgetfield || !my_touserdata) return nullptr;
    my_rawgetfield(L, idx, "\x01ptr");
    DrawObj* o = (DrawObj*)my_touserdata(L, -1);
    my_settop(L, -2);
    return o;
}

static int __fastcall drawing_index(void* L) {
    DrawObj* o = obj_from_table(L, 1);
    const char* k = my_tolstring(L, 2, NULL);
    if (!o || !k || !get_prop(o, k, L)) my_pushnil(L);
    return 1;
}

static int __fastcall drawing_newindex(void* L) {
    DrawObj* o = obj_from_table(L, 1);
    const char* k = my_tolstring(L, 2, NULL);
    if (o && k) set_prop(o, k, L);
    return 0;
}

static int __fastcall drawing_new(void* L) {
    const char* t = my_tolstring(L, 1, NULL);
    if (!t) { my_pushnil(L); my_pushstring(L, "Drawing.new: type string expected"); return 2; }
    DrawObj* o = new DrawObj();
    if (!_stricmp(t, "Line")) o->kind = 0;
    else if (!_stricmp(t, "Square") || !_stricmp(t, "Rect")) o->kind = 1;
    else if (!_stricmp(t, "Circle")) o->kind = 2;
    else if (!_stricmp(t, "Triangle")) o->kind = 3;
    else if (!_stricmp(t, "Text")) o->kind = 4;
    else { delete o; my_pushnil(L); my_pushstring(L, "Drawing.new: unknown type"); return 2; }
    {
        std::lock_guard<std::mutex> lock(DrawStorage::Mtx);
        DrawStorage::Objects.push_back(o);
    }
    my_createtable(L, 0, 0);
    my_pushlightuserdata(L, o);
    my_rawsetfield(L, -2, "\x01ptr");
    my_createtable(L, 0, 0);
    my_pushcclosurek(L, (void*)drawing_index, "__index", 0, NULL);
    my_setfield(L, -2, "__index");
    my_pushcclosurek(L, (void*)drawing_newindex, "__newindex", 0, NULL);
    my_setfield(L, -2, "__newindex");
    my_setmetatable(L, -2);
    return 1;
}

static int __fastcall drawing_remove(void* L) {
    DrawObj* o = obj_from_table(L, 1);
    if (o) {
        std::lock_guard<std::mutex> lock(DrawStorage::Mtx);
        auto& v = DrawStorage::Objects;
        v.erase(std::remove(v.begin(), v.end(), o), v.end());
        delete o;
    }
    return 0;
}

static int __fastcall drawing_clear(void* L) {
    std::lock_guard<std::mutex> lock(DrawStorage::Mtx);
    for (DrawObj* p : DrawStorage::Objects) delete p;
    DrawStorage::Objects.clear();
    return 0;
}

// Real loadstring: compiles the source with Luau.Compiler and loads the
// resulting bytecode onto the calling state. No source rewriting.
static int __fastcall loadstring_func(void* L) {
    size_t len = 0;
    const char* src = my_tolstring ? my_tolstring(L, 1, &len) : nullptr;
    if (!src) {
        my_pushnil(L);
        my_pushstring(L, "bad argument #1 (string expected)");
        return 2;
    }
    const char* chunkname = my_tolstring ? my_tolstring(L, 2, NULL) : nullptr;
    if (!chunkname || !chunkname[0]) chunkname = "=loadstring";

    if (!init_compiler()) {
        my_pushnil(L);
        my_pushstring(L, "compiler not found (Luau.Compiler.dll)");
        return 2;
    }

    size_t bc_size = 0;
    char* bc = (char*)luau_compile(src, len, nullptr, &bc_size);
    if (!bc || bc_size == 0) {
        if (bc) free(bc);
        my_pushnil(L);
        my_pushstring(L, "failed to compile");
        return 2;
    }

    int r = my_load(L, chunkname, bc, bc_size, 0);
    free(bc);
    if (r != 0) {
        // luau_load pushed the compile error; return nil, error
        my_pushnil(L);
        if (my_insert) my_insert(L, -2);
        return 2;
    }
    return 1;
}

// Register our custom functions in the shared globals table
static void register_custom_fns(void* L) {
    auto reg = [&](const char* name, void* fn) {
        my_pushcclosurek(L, fn, name, 0, NULL);
        my_rawsetfield(L, LUA_GLOBALSINDEX, name);
    };
    reg("httpget", (void*)httpget_func);
    reg("httpupload", (void*)httpupload_func);
    reg("identifyexecutor", (void*)identifyexecutor_func);
    reg("setclipboard", (void*)setclipboard_func);
    reg("toclipboard", (void*)toclipboard_func);
    reg("readfile", (void*)readfile_func);
    reg("writefile", (void*)writefile_func);
    reg("appendfile", (void*)appendfile_func);
    reg("isfile", (void*)isfile_func);
    reg("isfolder", (void*)isfolder_func);
    reg("makefolder", (void*)makefolder_func);
    reg("delfile", (void*)delfile_func);
    reg("delfolder", (void*)delfolder_func);
    reg("listfiles", (void*)listfiles_func);
    reg("decompile", (void*)decompile_func);
    reg("getscriptbytecode", (void*)getscriptbytecode_func);
    reg("getscripts", (void*)getscripts_func);
    reg("getgenv", (void*)getgenv_func);
    reg("getrenv", (void*)getrenv_func);
    reg("getreg", (void*)getreg_func);
    reg("getsenv", (void*)getsenv_func);
    reg("setreadonly", (void*)setreadonly_func);
    reg("make_writeable", (void*)make_writeable_func);
    reg("make_readonly", (void*)make_readonly_func);
    reg("hookfunction", (void*)hookfunction_func);
    reg("hookmetamethod", (void*)hookmetamethod_func);
    reg("getnamecallmethod", (void*)getnamecallmethod_func);
    reg("checkcaller", (void*)checkcaller_func);
    reg("clonefunction", (void*)clonefunction_func);
    reg("islclosure", (void*)islclosure_func);
    reg("iscclosure", (void*)iscclosure_func);
    reg("setrawmetatable", (void*)setrawmetatable_func);
    reg("getrawmetatable", (void*)getrawmetatable_func);
    reg("mouse_move", (void*)mouse_move_func);
    reg("mouse_get_position", (void*)mouse_get_position_func);
    reg("mouse_click", (void*)mouse_click_func);
    reg("mouse_scroll", (void*)mouse_scroll_func);
    reg("mouse_lock", (void*)mouse_lock_func);
    reg("mouse_visible", (void*)mouse_visible_func);
    reg("setfpscap", (void*)setfpscap_func);
    reg("getfpscap", (void*)getfpscap_func);
    reg("loadstring", (void*)loadstring_func);
    reg("pcall", (void*)pcall_func);
    reg("enetstart", (void*)enetstart_func);
    reg("enetstop", (void*)enetstop_func);
    reg("enetget", (void*)enetget_func);
    reg("enetclear", (void*)enetclear_func);
    reg("enetsendraw", (void*)enetsendraw_func);

    // Drawing library
    my_createtable(L, 0, 0);
    auto regd = [&](const char* n, void* f) {
        my_pushcclosurek(L, f, n, 0, NULL);
        my_setfield(L, -2, n);
    };
    regd("new", (void*)drawing_new);
    regd("remove", (void*)drawing_remove);
    regd("clear", (void*)drawing_clear);
    my_rawsetfield(L, LUA_GLOBALSINDEX, "Drawing");

    // Create executor-global table _SHARED
    my_createtable(L, 0, 0);
    my_rawsetfield(L, LUA_GLOBALSINDEX, "_SHARED");
    my_pushstring(L, "Polysploit v" VERSION);
    my_rawsetfield(L, LUA_GLOBALSINDEX, "_VERSION");
}

// Stop the D3D12 overlay. No C++ objects here: __try needs a plain frame.
static void ShutdownOverlaySafe() {
    __try { DrawingAPI::Shutdown(); } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

// Safe unload: restore original allocator + nil our globals
static void cleanup() {
    static std::atomic<bool> s_done{ false };
    if (s_done.exchange(true)) return;
    // Stop the overlay first: its hooks run inside this DLL, and unmapping
    // the module under them was the crash on Detach.
    ShutdownOverlaySafe();
    // Remove only our luau_load hook (never MH_ALL_HOOKS/MH_Uninitialize:
    // the overlay owns its own hooks).
    if (o_load && my_load) {
        MH_DisableHook((LPVOID)my_load);
        MH_RemoveHook((LPVOID)my_load);
        o_load = nullptr;
    }
    InterlockedExchange(&g_loadHookState, 0);
    if (g_subclassHwnd && g_oldGameProc && IsWindow(g_subclassHwnd))
        SetWindowLongPtrW(g_subclassHwnd, GWLP_WNDPROC, (LONG_PTR)g_oldGameProc);
    g_subclassHwnd = nullptr;
    g_oldGameProc = nullptr;
    {
        std::lock_guard<std::mutex> lock(DrawStorage::Mtx);
        for (DrawObj* p : DrawStorage::Objects) delete p;
        DrawStorage::Objects.clear();
    }
    if (gl_game && l_alloc_replaced && saved_frealloc && l_frealloc_off >= 0) {
        *(void**)((unsigned char*)gl_game + l_frealloc_off) = saved_frealloc;
        l_alloc_replaced = false;
    }
    ShutdownFpsCap();
    // The injector no longer unmaps the module, so our functions stay valid.
    // Do not nil pcall/loadstring: the running game scripts need them.
    if (false && L_game && my_pushnil && my_rawsetfield) {
        for (auto name : { "httpget", "httpupload", "identifyexecutor", "setclipboard", "toclipboard",
            "readfile", "writefile", "appendfile", "isfile", "isfolder",
            "makefolder", "delfile", "delfolder", "listfiles", "decompile",
            "getscriptbytecode", "getscripts",
            "getgenv", "getrenv", "getreg", "getsenv",
            "setreadonly", "make_writeable", "make_readonly",
            "hookfunction", "hookmetamethod", "getnamecallmethod", "checkcaller",
            "clonefunction", "islclosure", "iscclosure",
            "setrawmetatable", "getrawmetatable",
            "mouse_move", "mouse_get_position", "mouse_click", "mouse_scroll",
            "mouse_lock", "mouse_visible",
            "setfpscap", "getfpscap",
            "_SHARED", "_VERSION",
            }) {
            my_pushnil(L_game);
            my_rawsetfield(L_game, LUA_GLOBALSINDEX, name);
        }
    }
}

// ----- Exported interface -----
struct LuaParams {
    const char* bytecode;
    int bytecode_len;
    char* result_buf;
    int result_max;
};

// Shared init for ExecuteLua and the in-game menu
static bool ensure_lua_init(char* errbuf, int errmax) {
    if (L_game) return true;
    init_exports();
    if (!my_load || !my_resume) { snprintf(errbuf, errmax, "FAIL exports"); return false; }
    if (!find_l_G_offset()) { snprintf(errbuf, errmax, "FAIL offsets"); return false; }
    L_game = find_game_state();
    if (!L_game) { snprintf(errbuf, errmax, "FAIL no state"); return false; }
    find_state_offsets(L_game);
    init_workspace();
    register_custom_fns(L_game);
    InstallLoadHook();
    return true;
}

// Resume the thread to completion, write result/error to result_buf
static void run_loaded_thread(void* T, char* result_buf, int result_max) {
    int r = my_resume(T, NULL, 0);
    if (r == 0) {
        int nret = my_gettop ? my_gettop(T) : 0;
        if (nret > 0) {
            size_t result_len;
            const char* result_str = my_tolstring ? my_tolstring(T, -1, &result_len) : NULL;
            if (result_str && result_len > 0) {
                int max = result_max - 1;
                if ((int)result_len > max) result_len = max;
                memcpy(result_buf, result_str, result_len);
                result_buf[result_len] = 0;
            } else snprintf(result_buf, result_max, "OK");
        } else snprintf(result_buf, result_max, "OK");
    } else if (r == 1) {
        // Code yielded - resume until done
        while (r == 1) r = my_resume(T, NULL, 0);
        if (r == 0) snprintf(result_buf, result_max, "OK");
        else {
            const char* err = my_tolstring ? my_tolstring(T, -1, NULL) : NULL;
            if (err && err[0]) snprintf(result_buf, result_max, "FAIL %s", err);
            else snprintf(result_buf, result_max, "FAIL resume %d", r);
        }
    } else {
        const char* err = my_tolstring ? my_tolstring(T, -1, NULL) : NULL;
        if (err && err[0]) snprintf(result_buf, result_max, "FAIL %s", err);
        else snprintf(result_buf, result_max, "FAIL resume %d", r);
    }
}

// Load Luau.Compiler.dll: game dir first (it matches the game's Luau version),
// then the app dir (set by injector), then default search
static std::wstring get_process_dir() {
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    std::wstring s(path);
    size_t pos = s.find_last_of(L"\\/");
    if (pos == std::wstring::npos) return L"";
    return s.substr(0, pos + 1);
}

static bool init_compiler() {
    if (luau_compile) return true;
    std::wstring dirs[3] = { get_process_dir(), g_appDir, L"" };
    for (auto& d : dirs) {
        if (d.empty() && &d != &dirs[2]) continue;
        std::wstring dll_path = d + L"Luau.Compiler.dll";
        HMODULE h = LoadLibraryW(dll_path.c_str());
        if (h) {
            luau_compile = (luau_compile_fn)GetProcAddress(h, "luau_compile");
            if (luau_compile) { compiler_dll = h; return true; }
            FreeLibrary(h);
        }
    }
    return false;
}

// Run Lua source from the in-game menu. Never blocks the render thread:
// init + execution happen on a worker thread, result is written into out when done.
static std::atomic<bool> g_scriptBusy{ false };

struct RunCtx {
    std::string bytecode;
    char* out;
    int outmax;
};

static DWORD WINAPI run_script_thread(LPVOID param) {
    RunCtx* ctx = (RunCtx*)param;
    LuaGuard luaGuard; // serialize L_game use with main-thread jobs
    if (!ensure_lua_init(ctx->out, ctx->outmax)) { delete ctx; g_scriptBusy = false; return 0; }

    LGameTopGuard topGuard; // keep T rooted (GC safety, see above)
    void* T = my_newthread(L_game);
    if (!T) { snprintf(ctx->out, ctx->outmax, "FAIL newthread"); delete ctx; g_scriptBusy = false; return 0; }

    g_execThread = T;
    int r = call_load(T, "=menu", ctx->bytecode.data(), (int)ctx->bytecode.size(), 0);
    if (r != 0) {
        const char* err = my_tolstring ? my_tolstring(T, -1, NULL) : NULL;
        snprintf(ctx->out, ctx->outmax, "FAIL load %s", err && err[0] ? err : "");
    } else {
        run_loaded_thread(T, ctx->out, ctx->outmax);
    }
    g_execThread = nullptr;
    delete ctx;
    g_scriptBusy = false;
    return 0;
}

void RunLuaSource(const char* src, char* out, int outmax) {
    if (!out || outmax <= 0) return;
    out[0] = 0;
    if (!src || !src[0]) { snprintf(out, outmax, "empty script"); return; }
    if (g_scriptBusy.exchange(true)) { snprintf(out, outmax, "A script is already running..."); return; }

    if (!init_compiler()) { g_scriptBusy = false; snprintf(out, outmax, "Compiler not found (Luau.Compiler.dll)"); return; }

    size_t bc_size = 0;
    char* bytecode = (char*)luau_compile(src, strlen(src), nullptr, &bc_size);
    if (!bytecode || bc_size == 0) { g_scriptBusy = false; snprintf(out, outmax, "Compilation failed"); return; }

    RunCtx* ctx = new RunCtx{ std::string(bytecode, bc_size), out, outmax };
    free(bytecode);

    HANDLE h = CreateThread(NULL, 0, run_script_thread, ctx, 0, NULL);
    if (!h) { delete ctx; g_scriptBusy = false; snprintf(out, outmax, "CreateThread failed"); return; }
    CloseHandle(h);
    snprintf(out, outmax, "Executing...");
}

extern "C" __declspec(dllexport) int SetAppDir(const wchar_t* path) {
    g_appDir = path ? path : L"";
    if (!g_appDir.empty() && g_appDir.back() != L'\\') g_appDir += L'\\';
    return 0;
}

extern "C" __declspec(dllexport) int ExecuteLua(LuaParams* p) {
    if (!p) return -1;
    LuaGuard luaGuard; // serialize L_game use with main-thread jobs
    if (!ensure_lua_init(p->result_buf, p->result_max)) return -1;

    LGameTopGuard topGuard; // keep T rooted on L_game for the whole run (GC safety)
    void* T = my_newthread(L_game);
    if (!T) { snprintf(p->result_buf, p->result_max, "FAIL newthread"); return -1; }

    g_execThread = T;
    int r = call_load(T, "=s", p->bytecode, p->bytecode_len, 0);
    if (r != 0) {
        const char* err = my_tolstring ? my_tolstring(T, -1, NULL) : NULL;
        if (err && err[0]) snprintf(p->result_buf, p->result_max, "FAIL load %s", err);
        else snprintf(p->result_buf, p->result_max, "FAIL load %d", r);
        return -1;
    }

    run_loaded_thread(T, p->result_buf, p->result_max);
    g_execThread = nullptr;
    return 0;
}

// Called by injector via CreateRemoteThread to trigger safe unload.
// Never FreeLibrary from here: the return address lives in this DLL, so the
// process would jump into unmapped memory. The injector drops the module.
extern "C" __declspec(dllexport) int Unload() {
    cleanup();
    return 0;
}

// True only inside the game process. InjectorClient.GetExportAddress()
// briefly LoadLibrary()es this DLL inside Polysploit.exe to resolve
// export RVAs — running overlay threads there both hooks the wrong
// process and strands code that outlives FreeLibrary (DEP crash).
static bool HostIsGameProcess() {
    wchar_t path[MAX_PATH] = {};
    DWORD n = GetModuleFileNameW(nullptr, path, MAX_PATH);
    if (!n || n >= MAX_PATH) return false;
    for (DWORD i = 0; i < n; i++) {
        if (path[i] >= L'A' && path[i] <= L'Z') path[i] = (wchar_t)(path[i] + 32);
    }
    return wcsstr(path, L"polytoria") != nullptr;
}

BOOL APIENTRY DllMain(HMODULE m, DWORD r, LPVOID) {
    if (r == DLL_PROCESS_DETACH) cleanup();
    if (r == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(m);
        if (!HostIsGameProcess()) return TRUE;
        // Hold a module ref for the worker thread so a transient
        // LoadLibrary/FreeLibrary pair cannot unmap code under it.
        HMODULE self = nullptr;
        if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, (LPCSTR)&Unload, &self))
            self = nullptr;
        // Set up the D3D12/ImGui overlay from a worker thread.
        // Delay first: hooking dxgi while the game (Godot) is still creating its
        // own renderer races with its startup and can crash the loader thread.
        CreateThread(NULL, 0, [](LPVOID p) -> DWORD {
            HMODULE mod = (HMODULE)p;
            Sleep(10000);
            for (int i = 0; i < 120; i++) {
                if (DrawingAPI::Init()) {
                    DrawingAPI::NotifyInjected(); // "Polysploit Injected!" toast
                    if (mod) FreeLibrary(mod);
                    return 0;
                }
                Sleep(1000);
            }
            if (mod) FreeLibrary(mod);
            return 0;
        }, self, 0, NULL);
    }
    return TRUE;
}
