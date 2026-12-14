#pragma once
#include <string>
#include <vector>
#include <mutex>
#include <d3d12.h>
#include <dxgi1_4.h>

#pragma comment(lib, "d3d12.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "D3Dcompiler.lib")

// Universal drawing object shared by the Lua Drawing API and the ImGui renderer.
struct DrawObj {
    int kind = 0; // 0=Line 1=Square 2=Circle 3=Triangle 4=Text
    bool Visible = true;
    bool Filled = false;
    bool Center = false;
    float X1 = 0, Y1 = 0;         // line from / position / p1
    float X2 = 100, Y2 = 100;     // line to / p2
    float X3 = 200, Y3 = 200;     // p3
    float SizeX = 100, SizeY = 100; // square size
    float Radius = 20;
    float Thickness = 1;
    float NumSides = 128;
    float TextSize = 14;
    float R = 1, G = 1, B = 1;
    float Transparency = 1;
    std::string Text;
};

namespace DrawStorage {
    extern std::vector<DrawObj*> Objects;
    extern std::mutex Mtx;
}

class DrawingAPI {
public:
    static bool Init();
    static bool Shutdown();
    static void NotifyInjected();   // shows the "Polysploit Injected!" toast
    static HWND GameWindow;
};
