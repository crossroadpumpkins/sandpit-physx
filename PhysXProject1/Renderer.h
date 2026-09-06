#pragma once
#include <windows.h>
#include <d3d11.h>
#include <DirectXMath.h>
#include <cstddef>

// One box for the instanced renderer: grains, walls and floor share this path.
struct InstanceData
{
    DirectX::XMFLOAT3 pos;
    DirectX::XMFLOAT3 halfExtents;
    DirectX::XMFLOAT4 rot;
    DirectX::XMFLOAT3 color;
    float highlight;
};
static_assert(sizeof(InstanceData) == 56, "InstanceData must match the vertex layout stride");

class Renderer
{
public:
    static constexpr int kBrushSegments = 96;

    bool Init(HWND hwnd);
    void Shutdown();
    void Resize(UINT width, UINT height);

    UINT Width() const { return m_width; }
    UINT Height() const { return m_height; }

    // Blocks until the swap chain can accept a new frame; call at the top of the loop.
    void WaitForNextFrame();

    void BeginFrame(DirectX::FXMMATRIX viewProj, const DirectX::XMFLOAT3& camPos);
    void DrawBoxes(const InstanceData* data, size_t count);
    void DrawBrushCircle(float centerXPx, float centerYPx, float radiusPx, bool active);
    void Present();

private:
    bool CreateBackbufferViews();
    void ReleaseBackbufferViews();
    bool EnsureInstanceCapacity(size_t count);

    HWND m_hwnd = nullptr;
    UINT m_width = 1;
    UINT m_height = 1;

    ID3D11Device* m_device = nullptr;
    ID3D11DeviceContext* m_ctx = nullptr;
    IDXGISwapChain* m_swapChain = nullptr;

    // DXGI queues 3 frames by default; a waitable swap chain holds that at 1.
    HANDLE m_frameLatencyWaitable = nullptr;
    UINT m_swapChainFlags = 0;

    ID3D11RenderTargetView* m_rtv = nullptr;
    ID3D11DepthStencilView* m_dsv = nullptr;
    ID3D11Texture2D* m_depthTex = nullptr;

    ID3D11VertexShader* m_boxVS = nullptr;
    ID3D11PixelShader* m_boxPS = nullptr;
    ID3D11InputLayout* m_boxLayout = nullptr;
    ID3D11Buffer* m_cubeVB = nullptr;
    ID3D11Buffer* m_instanceVB = nullptr;
    size_t m_instanceCapacity = 0;
    ID3D11Buffer* m_frameCB = nullptr;

    ID3D11VertexShader* m_brushVS = nullptr;
    ID3D11PixelShader* m_brushPS = nullptr;
    ID3D11InputLayout* m_brushLayout = nullptr;
    ID3D11Buffer* m_brushVB = nullptr;
    ID3D11Buffer* m_brushCB = nullptr;

    ID3D11RasterizerState* m_rasterizer = nullptr;
    ID3D11DepthStencilState* m_depthOn = nullptr;
    ID3D11DepthStencilState* m_depthOff = nullptr;
};
