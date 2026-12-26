// d3dprobe: reports which Direct3D versions can create a device in the current
// environment (used to check what works on the invisible test desktop).
// Build (x86): cl /nologo /O2 /EHsc d3dprobe.cpp user32.lib d3d9.lib d3d11.lib dxgi.lib
#include <windows.h>
#include <d3d9.h>
#include <d3d11.h>
#include <dxgi.h>
#include <cstdio>

typedef void*(WINAPI* Direct3DCreate8Fn)(UINT);

static HWND MakeWindow()
{
    WNDCLASSA wc = {};
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(nullptr);
    wc.lpszClassName = "d3dprobe";
    RegisterClassA(&wc);
    return CreateWindowExA(0, "d3dprobe", "d3dprobe", WS_OVERLAPPEDWINDOW, 0, 0, 640, 480, nullptr, nullptr, wc.hInstance, nullptr);
}

int main(int argc, char** argv)
{
    if (argc > 1) freopen(argv[1], "w", stdout);
    setvbuf(stdout, nullptr, _IONBF, 0);
    HWND hwnd = MakeWindow();
    printf("window: %p\n", (void*)hwnd);

    // D3D8 via the system d3d8.dll. Its interface layout is not in the SDK headers, so only
    // the vtable slots needed here are used: GetAdapterCount (4), GetAdapterDisplayMode (8).
    if (HMODULE d8 = LoadLibraryA("d3d8.dll"))
    {
        auto create = (Direct3DCreate8Fn)GetProcAddress(d8, "Direct3DCreate8");
        void* d3d8 = create ? create(220) : nullptr;
        printf("d3d8: Direct3DCreate8 -> %p\n", d3d8);
        if (d3d8)
        {
            void** vt = *(void***)d3d8;
            UINT count = ((UINT(__stdcall*)(void*))vt[4])(d3d8);
            D3DDISPLAYMODE mode = {};
            HRESULT hr = ((HRESULT(__stdcall*)(void*, UINT, D3DDISPLAYMODE*))vt[8])(d3d8, 0, &mode);
            printf("d3d8: adapters %u, display mode hr=%08lx %ux%u fmt %d\n", count, hr, mode.Width, mode.Height, mode.Format);
            // CheckDeviceType (slot 9), CreateDevice (slot 15)
            auto checkType = (HRESULT(__stdcall*)(void*, UINT, D3DDEVTYPE, D3DFORMAT, D3DFORMAT, BOOL))vt[9];
            printf("d3d8: CheckDeviceType windowed desktop fmt hr=%08lx\n", checkType(d3d8, 0, D3DDEVTYPE_HAL, mode.Format, mode.Format, TRUE));
            printf("d3d8: CheckDeviceType fullscreen R5G6B5 hr=%08lx\n", checkType(d3d8, 0, D3DDEVTYPE_HAL, D3DFMT_R5G6B5, D3DFMT_R5G6B5, FALSE));
            printf("d3d8: CheckDeviceType fullscreen X8R8G8B8 hr=%08lx\n", checkType(d3d8, 0, D3DDEVTYPE_HAL, D3DFMT_X8R8G8B8, D3DFMT_X8R8G8B8, FALSE));
            // D3DPRESENT_PARAMETERS (D3D8 layout): w, h, fmt, count, ms, swap, hwnd, windowed, autods, dsfmt, flags, refresh, interval
            UINT pp8[13] = {640, 480, (UINT)mode.Format, 1, 0, 1, (UINT)(UINT_PTR)hwnd, TRUE, TRUE, (UINT)D3DFMT_D16, 0, 0, 0};
            void* dev8 = nullptr;
            hr = ((HRESULT(__stdcall*)(void*, UINT, D3DDEVTYPE, HWND, DWORD, void*, void**))vt[15])(
                d3d8, 0, D3DDEVTYPE_HAL, hwnd, D3DCREATE_SOFTWARE_VERTEXPROCESSING, pp8, &dev8);
            printf("d3d8: CreateDevice windowed hr=%08lx\n", hr);
        }
    }

    if (IDirect3D9* plain = Direct3DCreate9(D3D_SDK_VERSION))
    {
        D3DPRESENT_PARAMETERS pp = {};
        pp.Windowed = TRUE;
        pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
        pp.BackBufferWidth = 640;
        pp.BackBufferHeight = 480;
        pp.BackBufferFormat = D3DFMT_X8R8G8B8;
        pp.EnableAutoDepthStencil = TRUE;
        pp.AutoDepthStencilFormat = D3DFMT_D24S8;
        pp.hDeviceWindow = hwnd;
        IDirect3DDevice9* dev = nullptr;
        HRESULT h = plain->CreateDevice(0, D3DDEVTYPE_HAL, hwnd, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, &dev);
        printf("d3d9: windowed device hr=%08lx\n", h);
        if (dev)
        {
            IDirect3DTexture9* tex = nullptr;
            printf("d3d9: managed texture hr=%08lx\n", dev->CreateTexture(256, 256, 0, 0, D3DFMT_R5G6B5, D3DPOOL_MANAGED, &tex, nullptr));
            if (tex) tex->Release();
            dev->Clear(0, nullptr, D3DCLEAR_TARGET, 0, 1.0f, 0);
            printf("d3d9: present hr=%08lx, cooperative hr=%08lx\n", dev->Present(nullptr, nullptr, nullptr, nullptr), dev->TestCooperativeLevel());
            dev->Release();
        }
        plain->Release();
    }

    IDirect3D9Ex* d3d9 = nullptr;
    HRESULT hr = Direct3DCreate9Ex(D3D_SDK_VERSION, &d3d9);
    printf("d3d9ex: create hr=%08lx\n", hr);
    if (d3d9)
    {
        D3DDISPLAYMODE mode = {};
        hr = d3d9->GetAdapterDisplayMode(0, &mode);
        printf("d3d9ex: display mode hr=%08lx %ux%u\n", hr, mode.Width, mode.Height);
        D3DPRESENT_PARAMETERS pp = {};
        pp.Windowed = TRUE;
        pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
        pp.BackBufferFormat = D3DFMT_X8R8G8B8;
        pp.BackBufferWidth = 640;
        pp.BackBufferHeight = 480;
        pp.EnableAutoDepthStencil = TRUE;
        pp.AutoDepthStencilFormat = D3DFMT_D24S8;
        pp.hDeviceWindow = hwnd;
        IDirect3DDevice9Ex* dev = nullptr;
        hr = d3d9->CreateDeviceEx(0, D3DDEVTYPE_HAL, hwnd, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, nullptr, &dev);
        printf("d3d9ex: windowed device hr=%08lx\n", hr);
        if (dev)
        {
            dev->Clear(0, nullptr, D3DCLEAR_TARGET, 0, 1.0f, 0);
            printf("d3d9ex: present hr=%08lx\n", dev->PresentEx(nullptr, nullptr, nullptr, nullptr, 0));
            dev->Release();
        }
        d3d9->Release();
    }

    ID3D11Device* dev11 = nullptr;
    D3D_FEATURE_LEVEL fl = {};
    hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &dev11, &fl, nullptr);
    printf("d3d11: hardware device hr=%08lx level %x\n", hr, fl);
    if (dev11) dev11->Release();
    return 0;
}
