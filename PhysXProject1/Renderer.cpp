#include "framework.h"
#include "Renderer.h"

#include <d3dcompiler.h>
#include <dxgi.h>
#include <dxgi1_3.h> // Testing whether It makes sense to move to dxgil_5.h, better be cautious (-P.K.)
#include <vector>
#include <algorithm>
#include <cmath>
#include <cstring>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "d3dcompiler.lib")

using namespace DirectX;

namespace
{
    template <typename T>
    void SafeRelease(T*& p)
    {
        if (p)
        {
            p->Release();
            p = nullptr;
        }
    }

    struct MeshVertex
    {
        XMFLOAT3 pos;
        XMFLOAT3 nrm;
    };

    struct FrameConstants
    {
        XMFLOAT4X4 viewProj;
        XMFLOAT3 camPos;   float _pad0;
        XMFLOAT3 lightDir; float _pad1;
    };

    struct BrushConstants
    {
        XMFLOAT2 center;
        float radius;
        float active;
        XMFLOAT2 viewport;
        XMFLOAT2 _pad;
    };

    const char* kBoxShaderSrc = R"HLSL(
cbuffer FrameCB : register(b0)
{
    float4x4 gViewProj;
    float3   gCamPos;   float _p0;
    float3   gLightDir; float _p1;
};

struct VSIn
{
    float3 pos  : POSITION;
    float3 nrm  : NORMAL;
    float3 ipos : IPOS;
    float3 iext : IEXT;
    float4 irot : IROT;
    float3 icol : ICOL;
    float  ihi  : IHI;
};

struct VSOut
{
    float4 svpos : SV_POSITION;
    float3 wpos  : WPOS;
    float3 nrm   : NRM;
    float3 col   : COL;
    float  hi    : HI;
};

float3 qrot(float4 q, float3 v)
{
    return v + 2.0f * cross(q.xyz, cross(q.xyz, v) + q.w * v);
}

VSOut VSMain(VSIn i)
{
    VSOut o;
    float3 wp = qrot(i.irot, i.pos * i.iext) + i.ipos;
    o.svpos = mul(float4(wp, 1.0f), gViewProj);
    o.wpos  = wp;
    o.nrm   = normalize(qrot(i.irot, i.nrm));
    o.col   = i.icol;
    o.hi    = i.ihi;
    return o;
}

float4 PSMain(VSOut i) : SV_TARGET
{
    float3 n = normalize(i.nrm);
    float3 l = normalize(-gLightDir);
    float  ndl = saturate(dot(n, l));

    float3 amb  = i.col * (0.26f + 0.14f * saturate(n.y));
    float3 diff = i.col * ndl * 0.85f;

    float3 v = normalize(gCamPos - i.wpos);
    float3 h = normalize(v + l);
    float  spec = pow(saturate(dot(n, h)), 40.0f) * 0.16f;

    float3 c = amb + diff + spec;
    c = lerp(c, float3(0.30f, 0.95f, 1.00f) * (0.45f + 0.65f * ndl), i.hi * 0.7f);
    return float4(saturate(c), 1.0f);
}
)HLSL";

    const char* kBrushShaderSrc = R"HLSL(
cbuffer BrushCB : register(b0)
{
    float2 gCenter;
    float  gRadius;
    float  gActive;
    float2 gViewport;
    float2 _pad;
};

float4 VSMain(float2 unit : POSITION) : SV_POSITION
{
    float2 px  = gCenter + unit * gRadius;
    float2 ndc = float2(px.x / gViewport.x * 2.0f - 1.0f,
                        1.0f - px.y / gViewport.y * 2.0f);
    return float4(ndc, 0.0f, 1.0f);
}

float4 PSMain() : SV_TARGET
{
    float3 c = lerp(float3(0.85f, 0.86f, 0.90f), float3(0.30f, 1.00f, 1.00f), gActive);
    return float4(c, 1.0f);
}
)HLSL";

    ID3DBlob* CompileShader(const char* src, const char* entry, const char* target)
    {
        const UINT flags = D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3;
        ID3DBlob* code = nullptr;
        ID3DBlob* errors = nullptr;
        const HRESULT hr = D3DCompile(src, strlen(src), nullptr, nullptr, nullptr,
                                      entry, target, flags, 0, &code, &errors);
        if (FAILED(hr))
        {
            if (errors)
            {
                OutputDebugStringA(static_cast<const char*>(errors->GetBufferPointer()));
                MessageBoxA(nullptr, static_cast<const char*>(errors->GetBufferPointer()),
                            "Shader compile error", MB_OK | MB_ICONERROR);
                errors->Release();
            }
            SafeRelease(code);
            return nullptr;
        }
        SafeRelease(errors);
        return code;
    }

    // Unit cube on [-1, 1]: scaling by half-extents gives the box. 6 faces x 2 tris.
    void BuildCube(std::vector<MeshVertex>& out)
    {
        const XMFLOAT3 axes[6] = {
            {  1,  0,  0 }, { -1,  0,  0 },
            {  0,  1,  0 }, {  0, -1,  0 },
            {  0,  0,  1 }, {  0,  0, -1 },
        };

        out.clear();
        out.reserve(36);
        for (const XMFLOAT3& n : axes)
        {
            // Any basis orthogonal to n works; culling is disabled.
            const XMVECTOR nv = XMLoadFloat3(&n);
            const XMVECTOR helper = (std::fabs(n.y) > 0.5f) ? XMVectorSet(1, 0, 0, 0) : XMVectorSet(0, 1, 0, 0);
            const XMVECTOR u = XMVector3Normalize(XMVector3Cross(helper, nv));
            const XMVECTOR v = XMVector3Normalize(XMVector3Cross(nv, u));

            XMFLOAT3 corner[4];
            XMStoreFloat3(&corner[0], XMVectorSubtract(nv, XMVectorAdd(u, v)));
            XMStoreFloat3(&corner[1], XMVectorAdd(nv, XMVectorSubtract(u, v)));
            XMStoreFloat3(&corner[2], XMVectorAdd(nv, XMVectorAdd(u, v)));
            XMStoreFloat3(&corner[3], XMVectorAdd(nv, XMVectorSubtract(v, u)));

            const int order[6] = { 0, 1, 2, 0, 2, 3 };
            for (int idx : order)
                out.push_back(MeshVertex{ corner[idx], n });
        }
    }
}

bool Renderer::Init(HWND hwnd)
{
    m_hwnd = hwnd;

    RECT rc{};
    GetClientRect(hwnd, &rc);
    m_width = static_cast<UINT>(std::max(rc.right - rc.left, 1L));
    m_height = static_cast<UINT>(std::max(rc.bottom - rc.top, 1L));

    UINT deviceFlags = 0;
#if defined(_DEBUG)
    deviceFlags |= D3D11_CREATE_DEVICE_DEBUG;
#endif

    const D3D_FEATURE_LEVEL wanted[] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1 };
    D3D_FEATURE_LEVEL got{};

    // The swap chain needs IDXGIFactory2 to be waitable. (P.K.)
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                                   deviceFlags, wanted, ARRAYSIZE(wanted),
                                   D3D11_SDK_VERSION, &m_device, &got, &m_ctx);
#if defined(_DEBUG)
    if (FAILED(hr))
    {
        // The debug layer is not installed everywhere; I will retry without it. (P.K.) - Worked perfectly!
        deviceFlags &= ~D3D11_CREATE_DEVICE_DEBUG;
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                               deviceFlags, wanted, ARRAYSIZE(wanted),
                               D3D11_SDK_VERSION, &m_device, &got, &m_ctx);
    }
#endif
    if (FAILED(hr))
    {
        MessageBoxW(hwnd, L"Failed to create the Direct3D 11 device.", L"Renderer", MB_OK | MB_ICONERROR);
        return false;
    }

    // Walk device -> adapter -> factory to reach CreateSwapChainForHwnd. (P.K.)
    IDXGIDevice1* dxgiDevice = nullptr;
    IDXGIAdapter* adapter = nullptr;
    IDXGIFactory2* factory = nullptr;

    hr = m_device->QueryInterface(__uuidof(IDXGIDevice1), reinterpret_cast<void**>(&dxgiDevice));
    if (SUCCEEDED(hr))
        hr = dxgiDevice->GetAdapter(&adapter);
    if (SUCCEEDED(hr))
        hr = adapter->GetParent(__uuidof(IDXGIFactory2), reinterpret_cast<void**>(&factory));
    if (FAILED(hr))
    {
        SafeRelease(adapter);
        SafeRelease(dxgiDevice);
        MessageBoxW(hwnd, L"Failed to reach the DXGI factory.", L"Renderer", MB_OK | MB_ICONERROR);
        return false;
    }

    DXGI_SWAP_CHAIN_DESC1 scd{};
    scd.Width = m_width;
    scd.Height = m_height;
    scd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    scd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    scd.BufferCount = 2;
    scd.SampleDesc.Count = 1;       // flip model forbids MSAA on the back buffer
    scd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    scd.Flags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;

    IDXGISwapChain1* swapChain1 = nullptr;
    hr = factory->CreateSwapChainForHwnd(m_device, hwnd, &scd, nullptr, nullptr, &swapChain1);
    if (SUCCEEDED(hr))
    {
        m_swapChainFlags = scd.Flags;
    }
    else
    {
        // Waitable swap chains need Windows 8.1; fall back to a plain one.
        scd.Flags = 0;
        hr = factory->CreateSwapChainForHwnd(m_device, hwnd, &scd, nullptr, nullptr, &swapChain1);
        m_swapChainFlags = 0;
    }

    // Alt-Enter fullscreen would fight our own resize handling.
    factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);

    SafeRelease(factory);
    SafeRelease(adapter);

    if (FAILED(hr))
    {
        SafeRelease(dxgiDevice);
        MessageBoxW(hwnd, L"Failed to create the swap chain.", L"Renderer", MB_OK | MB_ICONERROR);
        return false;
    }

    m_swapChain = swapChain1;

    if (m_swapChainFlags & DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT)
    {
        IDXGISwapChain2* swapChain2 = nullptr;
        if (SUCCEEDED(swapChain1->QueryInterface(__uuidof(IDXGISwapChain2),
                                                 reinterpret_cast<void**>(&swapChain2))))
        {
            swapChain2->SetMaximumFrameLatency(1);
            m_frameLatencyWaitable = swapChain2->GetFrameLatencyWaitableObject();
            SafeRelease(swapChain2);
        }
    }
    else if (dxgiDevice)
    {
        // Blunt equivalent when there is no waitable object.
        dxgiDevice->SetMaximumFrameLatency(1);
    }

    SafeRelease(dxgiDevice);

    if (!CreateBackbufferViews())
        return false;

    // ---- box pipeline --------------------------------------------------
    ID3DBlob* vsCode = CompileShader(kBoxShaderSrc, "VSMain", "vs_5_0");
    ID3DBlob* psCode = CompileShader(kBoxShaderSrc, "PSMain", "ps_5_0");
    if (!vsCode || !psCode)
    {
        SafeRelease(vsCode);
        SafeRelease(psCode);
        return false;
    }

    m_device->CreateVertexShader(vsCode->GetBufferPointer(), vsCode->GetBufferSize(), nullptr, &m_boxVS);
    m_device->CreatePixelShader(psCode->GetBufferPointer(), psCode->GetBufferSize(), nullptr, &m_boxPS);

    const D3D11_INPUT_ELEMENT_DESC boxElems[] = {
        { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT,    0,  0, D3D11_INPUT_PER_VERTEX_DATA,   0 },
        { "NORMAL",   0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 12, D3D11_INPUT_PER_VERTEX_DATA,   0 },
        { "IPOS",     0, DXGI_FORMAT_R32G32B32_FLOAT,    1,  0, D3D11_INPUT_PER_INSTANCE_DATA, 1 },
        { "IEXT",     0, DXGI_FORMAT_R32G32B32_FLOAT,    1, 12, D3D11_INPUT_PER_INSTANCE_DATA, 1 },
        { "IROT",     0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 24, D3D11_INPUT_PER_INSTANCE_DATA, 1 },
        { "ICOL",     0, DXGI_FORMAT_R32G32B32_FLOAT,    1, 40, D3D11_INPUT_PER_INSTANCE_DATA, 1 },
        { "IHI",      0, DXGI_FORMAT_R32_FLOAT,          1, 52, D3D11_INPUT_PER_INSTANCE_DATA, 1 },
    };
    hr = m_device->CreateInputLayout(boxElems, ARRAYSIZE(boxElems),
                                     vsCode->GetBufferPointer(), vsCode->GetBufferSize(), &m_boxLayout);
    SafeRelease(vsCode);
    SafeRelease(psCode);
    if (FAILED(hr))
        return false;

    std::vector<MeshVertex> cube;
    BuildCube(cube);

    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = static_cast<UINT>(cube.size() * sizeof(MeshVertex));
    bd.Usage = D3D11_USAGE_IMMUTABLE;
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA init{};
    init.pSysMem = cube.data();
    if (FAILED(m_device->CreateBuffer(&bd, &init, &m_cubeVB)))
        return false;

    D3D11_BUFFER_DESC cbd{};
    cbd.ByteWidth = sizeof(FrameConstants);
    cbd.Usage = D3D11_USAGE_DYNAMIC;
    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(m_device->CreateBuffer(&cbd, nullptr, &m_frameCB)))
        return false;

    if (!EnsureInstanceCapacity(8192))
        return false;

    // ---- brush overlay pipeline ----------------------------------------
    ID3DBlob* bvs = CompileShader(kBrushShaderSrc, "VSMain", "vs_5_0");
    ID3DBlob* bps = CompileShader(kBrushShaderSrc, "PSMain", "ps_5_0");
    if (!bvs || !bps)
    {
        SafeRelease(bvs);
        SafeRelease(bps);
        return false;
    }
    m_device->CreateVertexShader(bvs->GetBufferPointer(), bvs->GetBufferSize(), nullptr, &m_brushVS);
    m_device->CreatePixelShader(bps->GetBufferPointer(), bps->GetBufferSize(), nullptr, &m_brushPS);

    const D3D11_INPUT_ELEMENT_DESC brushElems[] = {
        { "POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
    };
    hr = m_device->CreateInputLayout(brushElems, ARRAYSIZE(brushElems),
                                     bvs->GetBufferPointer(), bvs->GetBufferSize(), &m_brushLayout);
    SafeRelease(bvs);
    SafeRelease(bps);
    if (FAILED(hr))
        return false;

    std::vector<XMFLOAT2> circle;
    circle.reserve(kBrushSegments + 1);
    for (int i = 0; i <= kBrushSegments; ++i)
    {
        const float a = XM_2PI * static_cast<float>(i) / static_cast<float>(kBrushSegments);
        circle.push_back(XMFLOAT2{ std::cos(a), std::sin(a) });
    }
    D3D11_BUFFER_DESC cbv{};
    cbv.ByteWidth = static_cast<UINT>(circle.size() * sizeof(XMFLOAT2));
    cbv.Usage = D3D11_USAGE_IMMUTABLE;
    cbv.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA cinit{};
    cinit.pSysMem = circle.data();
    if (FAILED(m_device->CreateBuffer(&cbv, &cinit, &m_brushVB)))
        return false;

    D3D11_BUFFER_DESC bcb{};
    bcb.ByteWidth = sizeof(BrushConstants);
    bcb.Usage = D3D11_USAGE_DYNAMIC;
    bcb.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    bcb.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(m_device->CreateBuffer(&bcb, nullptr, &m_brushCB)))
        return false;

    // ---- fixed pipeline states -----------------------------------------
    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;   // closed opaque boxes; depth sorts them
    rd.DepthClipEnable = TRUE;
    if (FAILED(m_device->CreateRasterizerState(&rd, &m_rasterizer)))
        return false;

    D3D11_DEPTH_STENCIL_DESC dsOn{};
    dsOn.DepthEnable = TRUE;
    dsOn.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
    dsOn.DepthFunc = D3D11_COMPARISON_LESS;
    if (FAILED(m_device->CreateDepthStencilState(&dsOn, &m_depthOn)))
        return false;

    D3D11_DEPTH_STENCIL_DESC dsOff = dsOn;
    dsOff.DepthEnable = FALSE;
    dsOff.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    if (FAILED(m_device->CreateDepthStencilState(&dsOff, &m_depthOff)))
        return false;

    return true;
}

bool Renderer::CreateBackbufferViews()
{
    ID3D11Texture2D* backBuffer = nullptr;
    if (FAILED(m_swapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&backBuffer))))
        return false;

    const HRESULT hr = m_device->CreateRenderTargetView(backBuffer, nullptr, &m_rtv);
    SafeRelease(backBuffer);
    if (FAILED(hr))
        return false;

    D3D11_TEXTURE2D_DESC td{};
    td.Width = m_width;
    td.Height = m_height;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_DEPTH_STENCIL;
    if (FAILED(m_device->CreateTexture2D(&td, nullptr, &m_depthTex)))
        return false;

    return SUCCEEDED(m_device->CreateDepthStencilView(m_depthTex, nullptr, &m_dsv));
}

void Renderer::ReleaseBackbufferViews()
{
    if (m_ctx)
        m_ctx->OMSetRenderTargets(0, nullptr, nullptr);
    SafeRelease(m_dsv);
    SafeRelease(m_depthTex);
    SafeRelease(m_rtv);
}

void Renderer::Resize(UINT width, UINT height)
{
    if (!m_swapChain || width == 0 || height == 0)
        return;
    if (width == m_width && height == m_height)
        return;

    m_width = width;
    m_height = height;

    ReleaseBackbufferViews();
    // Flags must be repeated, or the waitable object is silently lost.
    m_swapChain->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN, m_swapChainFlags);
    CreateBackbufferViews();
}

void Renderer::WaitForNextFrame()
{
    if (!m_frameLatencyWaitable)
        return;

    // Blocking here rather than in Present() is what removes the queued lag:
    // the frame is started as late as possible.
    WaitForSingleObjectEx(m_frameLatencyWaitable, 1000, TRUE);
}

bool Renderer::EnsureInstanceCapacity(size_t count)
{
    if (m_instanceVB && count <= m_instanceCapacity)
        return true;

    size_t capacity = std::max<size_t>(m_instanceCapacity * 2, 1024);
    while (capacity < count)
        capacity *= 2;

    SafeRelease(m_instanceVB);

    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = static_cast<UINT>(capacity * sizeof(InstanceData));
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(m_device->CreateBuffer(&bd, nullptr, &m_instanceVB)))
        return false;

    m_instanceCapacity = capacity;
    return true;
}

void Renderer::BeginFrame(FXMMATRIX viewProj, const XMFLOAT3& camPos)
{
    const float clear[4] = { 0.09f, 0.10f, 0.13f, 1.0f };
    m_ctx->OMSetRenderTargets(1, &m_rtv, m_dsv);
    m_ctx->ClearRenderTargetView(m_rtv, clear);
    m_ctx->ClearDepthStencilView(m_dsv, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);

    D3D11_VIEWPORT vp{};
    vp.Width = static_cast<float>(m_width);
    vp.Height = static_cast<float>(m_height);
    vp.MaxDepth = 1.0f;
    m_ctx->RSSetViewports(1, &vp);
    m_ctx->RSSetState(m_rasterizer);

    FrameConstants fc{};
    // HLSL is column-major: upload the transpose, use mul(row, matrix).
    XMStoreFloat4x4(&fc.viewProj, XMMatrixTranspose(viewProj));
    fc.camPos = camPos;
    XMStoreFloat3(&fc.lightDir, XMVector3Normalize(XMVectorSet(-0.45f, -0.85f, -0.30f, 0.0f)));

    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (SUCCEEDED(m_ctx->Map(m_frameCB, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
    {
        memcpy(mapped.pData, &fc, sizeof(fc));
        m_ctx->Unmap(m_frameCB, 0);
    }
}

void Renderer::DrawBoxes(const InstanceData* data, size_t count)
{
    if (count == 0 || !EnsureInstanceCapacity(count))
        return;

    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(m_ctx->Map(m_instanceVB, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
        return;
    memcpy(mapped.pData, data, count * sizeof(InstanceData));
    m_ctx->Unmap(m_instanceVB, 0);

    ID3D11Buffer* buffers[2] = { m_cubeVB, m_instanceVB };
    const UINT strides[2] = { sizeof(MeshVertex), sizeof(InstanceData) };
    const UINT offsets[2] = { 0, 0 };

    m_ctx->IASetInputLayout(m_boxLayout);
    m_ctx->IASetVertexBuffers(0, 2, buffers, strides, offsets);
    m_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    m_ctx->VSSetShader(m_boxVS, nullptr, 0);
    m_ctx->PSSetShader(m_boxPS, nullptr, 0);
    m_ctx->VSSetConstantBuffers(0, 1, &m_frameCB);
    m_ctx->PSSetConstantBuffers(0, 1, &m_frameCB);
    m_ctx->OMSetDepthStencilState(m_depthOn, 0);

    m_ctx->DrawInstanced(36, static_cast<UINT>(count), 0, 0);
}

void Renderer::DrawBrushCircle(float centerXPx, float centerYPx, float radiusPx, bool active)
{
    BrushConstants bc{};
    bc.center = XMFLOAT2{ centerXPx, centerYPx };
    bc.radius = radiusPx;
    bc.active = active ? 1.0f : 0.0f;
    bc.viewport = XMFLOAT2{ static_cast<float>(m_width), static_cast<float>(m_height) };

    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(m_ctx->Map(m_brushCB, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
        return;
    memcpy(mapped.pData, &bc, sizeof(bc));
    m_ctx->Unmap(m_brushCB, 0);

    const UINT stride = sizeof(XMFLOAT2);
    const UINT offset = 0;
    m_ctx->IASetInputLayout(m_brushLayout);
    m_ctx->IASetVertexBuffers(0, 1, &m_brushVB, &stride, &offset);
    m_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_LINESTRIP);
    m_ctx->VSSetShader(m_brushVS, nullptr, 0);
    m_ctx->PSSetShader(m_brushPS, nullptr, 0);
    m_ctx->VSSetConstantBuffers(0, 1, &m_brushCB);
    m_ctx->PSSetConstantBuffers(0, 1, &m_brushCB);
    m_ctx->OMSetDepthStencilState(m_depthOff, 0);

    m_ctx->Draw(kBrushSegments + 1, 0);
}

void Renderer::Present()
{
    m_swapChain->Present(1, 0);
}

void Renderer::Shutdown()
{
    ReleaseBackbufferViews();

    SafeRelease(m_depthOff);
    SafeRelease(m_depthOn);
    SafeRelease(m_rasterizer);
    SafeRelease(m_brushCB);
    SafeRelease(m_brushVB);
    SafeRelease(m_brushLayout);
    SafeRelease(m_brushPS);
    SafeRelease(m_brushVS);
    SafeRelease(m_frameCB);
    SafeRelease(m_instanceVB);
    SafeRelease(m_cubeVB);
    SafeRelease(m_boxLayout);
    SafeRelease(m_boxPS);
    SafeRelease(m_boxVS);
    SafeRelease(m_swapChain);
    SafeRelease(m_ctx);
    SafeRelease(m_device);

    if (m_frameLatencyWaitable)
    {
        CloseHandle(m_frameLatencyWaitable);
        m_frameLatencyWaitable = nullptr;
    }

    m_instanceCapacity = 0;
}
