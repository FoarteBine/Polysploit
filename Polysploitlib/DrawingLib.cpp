#include "pch.h"
#include "DrawingLib.h"
#include "imgui/imgui.h"
#include "imgui/imgui_impl_win32.h"
#include "imgui/imgui_impl_dx12.h"
#include "MinHook/MinHook.h"
#include <d3dcompiler.h>

#define LUA_GLOBALSINDEX (-10002)
#define LUA_REGISTRYINDEX (-10000)

// ---- Shape storage ----
std::vector<DrawObj*> DrawStorage::Objects;
std::mutex DrawStorage::Mtx;
HWND DrawingAPI::GameWindow = nullptr;

// ---- Menu / toast state ----
bool g_menuOpen = false;
static char g_codeBuf[16384] = "";
static char g_result[512] = "";
static uint64_t g_toastUntil = 0;
static bool g_apiInited = false;

// Implemented in dllmain: compiles and runs Lua source on the game state.
void RunLuaSource(const char* src, char* out, int outmax);

// ---- D3D12 hook state (MinHook-based) ----
static void* g_presentTarget = nullptr, *g_execTarget = nullptr, *g_resizeTarget = nullptr;
static void* g_presentTramp = nullptr, *g_execTramp = nullptr, *g_resizeTramp = nullptr;
static ID3D12Device* g_device = nullptr;
static ID3D12CommandQueue* g_queue = nullptr;
static ID3D12DescriptorHeap* g_rtvHeap = nullptr, *g_srvHeap = nullptr;
static ID3D12GraphicsCommandList* g_cl = nullptr;
static ID3D12Fence* g_fence = nullptr;
static HANDLE g_fenceEvent = nullptr;
static UINT64 g_fenceVal = 0;
static UINT g_bufCount = 0, g_rtvSize = 0;
static bool g_ready = false;
static WNDPROC g_oldWndProc = nullptr;

struct FrameCtx {
    ID3D12CommandAllocator* Alloc = nullptr;
    ID3D12Resource* RT = nullptr;
    D3D12_CPU_DESCRIPTOR_HANDLE RTDesc{};
    INT64 FenceVal = 0;
};
static FrameCtx* g_frames = nullptr;

// ---- Forward declarations ----
static void RenderImGui();
static bool NeedRender();
static void InitImGui(IDXGISwapChain3* swap);
static void CleanupImGui();

// ---- D3D12 hook functions ----
static void __stdcall ExecHook(ID3D12CommandQueue* q, UINT cnt, ID3D12CommandList* const* lists) {
    if (!g_queue && q && q->GetDesc().Type == D3D12_COMMAND_LIST_TYPE_DIRECT) {
        g_queue = q; g_queue->AddRef();
    }
    ((void(__stdcall*)(ID3D12CommandQueue*, UINT, ID3D12CommandList* const*))g_execTramp)(q, cnt, lists);
}

static HRESULT __stdcall ResizeHook(IDXGISwapChain3* swap, UINT cnt, UINT w, UINT h, DXGI_FORMAT fmt, UINT flags) {
    CleanupImGui();
    HRESULT hr = ((HRESULT(__stdcall*)(IDXGISwapChain3*, UINT, UINT, UINT, DXGI_FORMAT, UINT))g_resizeTramp)(swap, cnt, w, h, fmt, flags);
    if (SUCCEEDED(hr)) InitImGui(swap);
    return hr;
}

// Only touch the game's D3D12 queue when we actually have something to draw.
// Submitting every frame (even empty) destabilizes Godot's D3D12 renderer.
static bool NeedRender() {
    if (g_menuOpen) return true;
    if (g_toastUntil > GetTickCount64()) return true;
    std::lock_guard<std::mutex> lock(DrawStorage::Mtx);
    return !DrawStorage::Objects.empty();
}

static void PresentBody(IDXGISwapChain3* swap);

// An exception that leaves this hook kills the process with
// STATUS_FATAL_USER_CALLBACK_EXCEPTION (0xC000041D).
static HRESULT __stdcall PresentHook(IDXGISwapChain3* swap, UINT sync, UINT flags) {
    try { PresentBody(swap); } catch (...) {}
    return ((HRESULT(__stdcall*)(IDXGISwapChain3*, UINT, UINT))g_presentTramp)(swap, sync, flags);
}

static void PresentBody(IDXGISwapChain3* swap) {
    if (!g_ready) InitImGui(swap);
    if (g_ready && NeedRender()) {
        UINT idx = swap->GetCurrentBackBufferIndex();
        FrameCtx& f = g_frames[idx];
        if (f.FenceVal && g_fence->GetCompletedValue() < (UINT64)f.FenceVal) {
            g_fence->SetEventOnCompletion(f.FenceVal, g_fenceEvent);
            // Bounded wait: never hard-lock the game thread on our fence
            WaitForSingleObject(g_fenceEvent, 500);
        }
        f.Alloc->Reset();
        g_cl->Reset(f.Alloc, nullptr);
        D3D12_RESOURCE_BARRIER barrier = {};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource = f.RT;
        barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
        g_cl->ResourceBarrier(1, &barrier);
        g_cl->OMSetRenderTargets(1, &f.RTDesc, FALSE, nullptr);
        ID3D12DescriptorHeap* heaps[] = { g_srvHeap };
        g_cl->SetDescriptorHeaps(1, heaps);
        ImGui_ImplDX12_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();
        RenderImGui();
        ImGui::Render();
        ImGui_ImplDX12_RenderDrawData(ImGui::GetDrawData(), g_cl);
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
        g_cl->ResourceBarrier(1, &barrier);
        g_cl->Close();
        ID3D12CommandList* cmds[] = { g_cl };
        g_queue->ExecuteCommandLists(1, cmds);
        g_fenceVal++;
        g_queue->Signal(g_fence, g_fenceVal);
        f.FenceVal = g_fenceVal;
    }
}

static LRESULT IMGUI_IMPL_API WndProcHook(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    try {
        if (msg == WM_KEYDOWN && wp == VK_INSERT) g_menuOpen = !g_menuOpen;
        if (g_ready && ImGui::GetCurrentContext()) ImGui_ImplWin32_WndProcHandler(hwnd, msg, wp, lp);
    } catch (...) {}
    return CallWindowProc(g_oldWndProc, hwnd, msg, wp, lp);
}

// ---- Init ImGui ----
static void WaitGPU() {
    if (!g_queue || !g_fence || !g_fenceEvent) return;
    g_fenceVal++;
    if (SUCCEEDED(g_queue->Signal(g_fence, g_fenceVal)) && g_fence->GetCompletedValue() < g_fenceVal) {
        g_fence->SetEventOnCompletion(g_fenceVal, g_fenceEvent);
        WaitForSingleObject(g_fenceEvent, 500);
    }
}

static void CleanupImGui() {
    if (!g_ready) return;
    WaitGPU();
    ImGui_ImplDX12_Shutdown(); ImGui_ImplWin32_Shutdown();
    if (ImGui::GetCurrentContext()) ImGui::DestroyContext();
    if (g_cl) { g_cl->Release(); g_cl = nullptr; }
    if (g_frames) {
        for (UINT i = 0; i < g_bufCount; i++) {
            if (g_frames[i].RT) { g_frames[i].RT->Release(); g_frames[i].RT = nullptr; }
            if (g_frames[i].Alloc) { g_frames[i].Alloc->Release(); g_frames[i].Alloc = nullptr; }
            g_frames[i].FenceVal = 0;
        }
        delete[] g_frames; g_frames = nullptr;
    }
    if (g_rtvHeap) { g_rtvHeap->Release(); g_rtvHeap = nullptr; }
    if (g_srvHeap) { g_srvHeap->Release(); g_srvHeap = nullptr; }
    g_ready = false;
}

static void InitImGui(IDXGISwapChain3* swap) {
    if (g_ready || !g_queue) return;
    DXGI_SWAP_CHAIN_DESC desc;
    if (FAILED(swap->GetDesc(&desc))) return;
    g_bufCount = desc.BufferCount;
    DrawingAPI::GameWindow = desc.OutputWindow;
    if (FAILED(swap->GetDevice(IID_PPV_ARGS(&g_device)))) return;
    g_frames = new FrameCtx[g_bufCount];
    D3D12_DESCRIPTOR_HEAP_DESC rtvDesc = {};
    rtvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    rtvDesc.NumDescriptors = g_bufCount;
    rtvDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
    if (FAILED(g_device->CreateDescriptorHeap(&rtvDesc, IID_PPV_ARGS(&g_rtvHeap)))) return;
    g_rtvSize = g_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    D3D12_DESCRIPTOR_HEAP_DESC srvDesc = {};
    srvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    srvDesc.NumDescriptors = g_bufCount + 1;
    srvDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    if (FAILED(g_device->CreateDescriptorHeap(&srvDesc, IID_PPV_ARGS(&g_srvHeap)))) return;
    D3D12_CPU_DESCRIPTOR_HANDLE rtvH = g_rtvHeap->GetCPUDescriptorHandleForHeapStart();
    for (UINT i = 0; i < g_bufCount; i++) {
        if (FAILED(g_device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&g_frames[i].Alloc)))) return;
        if (FAILED(swap->GetBuffer(i, IID_PPV_ARGS(&g_frames[i].RT)))) return;
        g_device->CreateRenderTargetView(g_frames[i].RT, nullptr, rtvH);
        g_frames[i].RTDesc = rtvH;
        rtvH.ptr += g_rtvSize;
    }
    if (FAILED(g_device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, g_frames[0].Alloc, nullptr, IID_PPV_ARGS(&g_cl)))) return;
    g_cl->Close();
    if (!g_fence && FAILED(g_device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&g_fence)))) return;
    if (!g_fenceEvent) { g_fenceEvent = CreateEvent(nullptr, FALSE, FALSE, nullptr); if (!g_fenceEvent) return; }
    ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr;
    ImGui::StyleColorsDark();
    ImGui_ImplWin32_Init(DrawingAPI::GameWindow);
    ImGui_ImplDX12_Init(g_device, g_bufCount, DXGI_FORMAT_R8G8B8A8_UNORM, g_srvHeap,
        g_srvHeap->GetCPUDescriptorHandleForHeapStart(), g_srvHeap->GetGPUDescriptorHandleForHeapStart());
    ImGui_ImplDX12_CreateDeviceObjects();
    g_oldWndProc = (WNDPROC)SetWindowLongPtrW(DrawingAPI::GameWindow, GWLP_WNDPROC, (LONG_PTR)WndProcHook);
    g_ready = true;
}

// ---- Get VMTs via temporary D3D12 objects ----
static bool GetD3D12Addrs(void** outPresent, void** outExec, void** outResize) {
    WNDCLASSEXW wc = { sizeof(WNDCLASSEXW), CS_CLASSDC, DefWindowProc, 0, 0, GetModuleHandleW(nullptr), 0,0,0,0, L"TMP_D3D12", nullptr };
    RegisterClassExW(&wc);
    HWND hw = CreateWindowW(L"TMP_D3D12", 0, WS_OVERLAPPEDWINDOW, 0, 0, 100, 100, 0, 0, wc.hInstance, 0);
    if (!hw) return false;
    HMODULE d3d12 = GetModuleHandleW(L"d3d12.dll"), dxgi = GetModuleHandleW(L"dxgi.dll");
    if (!d3d12 || !dxgi) { DestroyWindow(hw); return false; }
    auto createFactory = (decltype(&CreateDXGIFactory))GetProcAddress(dxgi, "CreateDXGIFactory");
    auto createDevice = (PFN_D3D12_CREATE_DEVICE)GetProcAddress(d3d12, "D3D12CreateDevice");
    if (!createFactory || !createDevice) { DestroyWindow(hw); return false; }
    IDXGIFactory* fac = nullptr;
    if (FAILED(createFactory(IID_PPV_ARGS(&fac)))) { DestroyWindow(hw); return false; }
    IDXGIAdapter* ada = nullptr; fac->EnumAdapters(0, &ada);
    if (!ada) { fac->Release(); DestroyWindow(hw); return false; }
    ID3D12Device* dev = nullptr;
    if (FAILED(createDevice(ada, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&dev)))) { ada->Release(); fac->Release(); DestroyWindow(hw); return false; }
    D3D12_COMMAND_QUEUE_DESC qd = {}; qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    ID3D12CommandQueue* q = nullptr;
    if (FAILED(dev->CreateCommandQueue(&qd, IID_PPV_ARGS(&q)))) { dev->Release(); ada->Release(); fac->Release(); DestroyWindow(hw); return false; }
    ID3D12CommandAllocator* alc = nullptr;
    ID3D12GraphicsCommandList* cl = nullptr;
    dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&alc));
    if (alc) dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, alc, nullptr, IID_PPV_ARGS(&cl));
    if (cl) cl->Close();
    DXGI_SWAP_CHAIN_DESC scd = {};
    scd.BufferCount = 2; scd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    scd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; scd.OutputWindow = hw;
    scd.SampleDesc.Count = 1; scd.Windowed = TRUE; scd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    IDXGISwapChain* sc = nullptr;
    if (FAILED(fac->CreateSwapChain(q, &scd, &sc))) {
        if (cl) cl->Release(); if (alc) alc->Release(); q->Release(); dev->Release(); ada->Release(); fac->Release(); DestroyWindow(hw); return false;
    }
    void** qvt = *(void***)q, **svt = *(void***)sc;
    *outExec = qvt[10]; *outPresent = svt[8]; *outResize = svt[13];
    sc->Release(); if (cl) cl->Release(); if (alc) alc->Release();
    q->Release(); dev->Release(); ada->Release(); fac->Release(); DestroyWindow(hw);
    return true;
}

// ---- Rendering ----
static void DrawObjOnList(ImDrawList* dl, const DrawObj& o) {
    ImU32 col = IM_COL32((int)(o.R * 255), (int)(o.G * 255), (int)(o.B * 255), (int)(o.Transparency * 255));
    switch (o.kind) {
    case 0: // Line
        dl->AddLine({o.X1, o.Y1}, {o.X2, o.Y2}, col, o.Thickness);
        break;
    case 1: // Square
        if (o.Filled) dl->AddRectFilled({o.X1, o.Y1}, {o.X1 + o.SizeX, o.Y1 + o.SizeY}, col, 0);
        else dl->AddRect({o.X1, o.Y1}, {o.X1 + o.SizeX, o.Y1 + o.SizeY}, col, 0, 15, o.Thickness);
        break;
    case 2: // Circle
        if (o.Filled) dl->AddCircleFilled({o.X1, o.Y1}, o.Radius, col, (int)o.NumSides);
        else dl->AddCircle({o.X1, o.Y1}, o.Radius, col, (int)o.NumSides, o.Thickness);
        break;
    case 3: // Triangle
        if (o.Filled) dl->AddTriangleFilled({o.X1, o.Y1}, {o.X2, o.Y2}, {o.X3, o.Y3}, col);
        else dl->AddTriangle({o.X1, o.Y1}, {o.X2, o.Y2}, {o.X3, o.Y3}, col, o.Thickness);
        break;
    case 4: { // Text
        ImVec2 p = {o.X1, o.Y1};
        if (o.Center) {
            ImVec2 sz = ImGui::CalcTextSize(o.Text.c_str());
            p = {o.X1 - sz.x * 0.5f, o.Y1 - sz.y * 0.5f};
        }
        dl->AddText(nullptr, o.TextSize, p, col, o.Text.c_str(), o.Text.c_str() + o.Text.size());
        break;
    }
    }
}

static void RenderShapes() {
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    std::lock_guard<std::mutex> lock(DrawStorage::Mtx);
    for (DrawObj* o : DrawStorage::Objects) {
        if (!o || !o->Visible) continue;
        DrawObjOnList(dl, *o);
    }
}

static void RenderMenu() {
    if (!g_menuOpen) return;
    ImGui::SetNextWindowSize({620, 440}, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos({ImGui::GetIO().DisplaySize.x * 0.5f - 310, ImGui::GetIO().DisplaySize.y * 0.5f - 220}, ImGuiCond_FirstUseEver);
    ImGui::Begin("Polysploit", &g_menuOpen, ImGuiWindowFlags_NoCollapse);
    ImGui::InputTextMultiline("##code", g_codeBuf, sizeof(g_codeBuf), ImVec2(-1, -ImGui::GetFrameHeightWithSpacing() * 3 - 8));
    if (ImGui::Button("Execute", ImVec2(100, 28))) {
        if (g_codeBuf[0]) RunLuaSource(g_codeBuf, g_result, sizeof(g_result));
    }
    ImGui::SameLine();
    if (ImGui::Button("Clear", ImVec2(100, 28))) {
        g_codeBuf[0] = 0;
        g_result[0] = 0;
    }
    if (g_result[0]) ImGui::TextWrapped("%s", g_result);
    ImGui::End();
}

static void RenderToast() {
    uint64_t now = GetTickCount64();
    if (now >= g_toastUntil) return;
    float remain = (float)(g_toastUntil - now);
    float alpha = remain < 500.f ? remain / 500.f : 1.0f;

    const char* msg = "Polysploit Injected!";
    ImVec2 ts = ImGui::CalcTextSize(msg);
    float padX = 18, padY = 10;
    float w = ts.x + padX * 2, h = ts.y + padY * 2;
    ImVec2 disp = ImGui::GetIO().DisplaySize;
    ImVec2 mn = {disp.x - w - 24, disp.y - h - 24};
    ImVec2 mx = {disp.x - 24, disp.y - 24};

    ImDrawList* fdl = ImGui::GetForegroundDrawList();
    ImU32 bg = IM_COL32(20, 20, 25, (int)(230 * alpha));
    ImU32 border = IM_COL32(124, 58, 237, (int)(255 * alpha));
    ImU32 text = IM_COL32(235, 235, 245, (int)(255 * alpha));
    fdl->AddRectFilled(mn, mx, bg, 6.0f);
    fdl->AddRect(mn, mx, border, 6.0f, 0, 1.5f);
    fdl->AddText({mn.x + padX, mn.y + padY}, text, msg);
}

static void RenderImGui() {
    RenderShapes();
    RenderMenu();
    RenderToast();
}

// ---- Public API ----
bool DrawingAPI::Init() {
    if (g_apiInited) return true;
    void *pa, *ea, *ra;
    if (!GetD3D12Addrs(&pa, &ea, &ra)) return false;
    { MH_STATUS mhs_ = MH_Initialize(); if (mhs_ != MH_OK && mhs_ != MH_ERROR_ALREADY_INITIALIZED) return false; }
    if (MH_CreateHook(pa, &PresentHook, &g_presentTramp) != MH_OK ||
        MH_CreateHook(ea, &ExecHook, &g_execTramp) != MH_OK ||
        MH_CreateHook(ra, &ResizeHook, &g_resizeTramp) != MH_OK) {
        MH_Uninitialize();
        return false;
    }
    if (MH_EnableHook(MH_ALL_HOOKS) != MH_OK) {
        MH_Uninitialize();
        return false;
    }
    g_presentTarget = pa; g_execTarget = ea; g_resizeTarget = ra;
    g_apiInited = true;
    return true;
}

void DrawingAPI::NotifyInjected() {
    g_toastUntil = GetTickCount64() + 5000;
}

static void UninitializeHooks() {
    if (!g_apiInited) return;
    MH_DisableHook(MH_ALL_HOOKS);
    if (g_presentTarget) { MH_RemoveHook(g_presentTarget); g_presentTarget = nullptr; }
    if (g_execTarget) { MH_RemoveHook(g_execTarget); g_execTarget = nullptr; }
    if (g_resizeTarget) { MH_RemoveHook(g_resizeTarget); g_resizeTarget = nullptr; }
    MH_Uninitialize();
    g_presentTramp = g_execTramp = g_resizeTramp = nullptr;
}

bool DrawingAPI::Shutdown() {
    // Clear shapes
    std::lock_guard<std::mutex> lock(DrawStorage::Mtx);
    for (auto* p : DrawStorage::Objects) delete p;
    DrawStorage::Objects.clear();

    CleanupImGui();
    if (g_oldWndProc && GameWindow) {
        SetWindowLongPtrW(GameWindow, GWLP_WNDPROC, (LONG_PTR)g_oldWndProc);
        g_oldWndProc = nullptr;
    }
    UninitializeHooks();
    if (g_queue) { g_queue->Release(); g_queue = nullptr; }
    if (g_device) { g_device->Release(); g_device = nullptr; }
    if (g_fence) { g_fence->Release(); g_fence = nullptr; }
    if (g_fenceEvent) { CloseHandle(g_fenceEvent); g_fenceEvent = nullptr; }
    g_fenceVal = 0; g_bufCount = 0; g_rtvSize = 0; GameWindow = nullptr;
    g_apiInited = false;
    return true;
}
