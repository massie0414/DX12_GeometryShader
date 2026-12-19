// =============================================================================
// ParticleApp.cpp
//   Direct3D 12 の初期化と、ジオメトリシェーダーを使ったパーティクル描画
// =============================================================================
#include "ParticleApp.h"
#include "D3D12Util.h"

#include <DirectXMath.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <cwchar>
#include <random>
#include <vector>

// ビルド時に fxc が shaders/*.hlsl をコンパイルして生成するヘッダー。
// （プロジェクト設定で $(IntDir)CompiledShaders\ に出力し、インクルードパスに追加している）
// 中身は「const BYTE g_ファイル名[] = { ... };」というバイトコードの配列。
#include "ColorPS.h"
#include "GridVS.h"
#include "ParticleGS.h"
#include "ParticlePS.h"
#include "ParticleVS.h"
#include "PointVS.h"
#include "WireframePS.h"

using Microsoft::WRL::ComPtr;
using namespace DirectX;
using dxutil::ThrowIfFailed;

namespace
{
    // -------------------------------------------------------------------------
    // 定数バッファ（shaders/Common.hlsli の SceneConstants と同じレイアウト）
    // -------------------------------------------------------------------------
    struct SceneConstants
    {
        XMFLOAT4X4 viewProj; // 転置して格納する（HLSL は既定で column_major として読むため）
        XMFLOAT3   cameraRight;
        float      time;
        XMFLOAT3   cameraUp;
        float      particleScale;
        XMFLOAT3   gravity;
        float      padding0;
    };
    static_assert(sizeof(SceneConstants) == 112, "HLSL の cbuffer SceneConstants とサイズを合わせること");

    // 定数バッファビューのアドレスは 256 バイト境界にそろえる必要がある
    constexpr UINT64 kConstantBufferStride =
        dxutil::AlignUp(sizeof(SceneConstants), D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT);

    // -------------------------------------------------------------------------
    // 粒子 1 個 = 頂点 1 個（shaders/Common.hlsli の ParticleVSInput に対応）
    // -------------------------------------------------------------------------
    struct ParticleVertex
    {
        XMFLOAT3 position; // 発射位置
        XMFLOAT3 velocity; // 初速度
        XMFLOAT4 color;    // 基本色
        float    phase;    // 寿命サイクルの開始位置（0〜1）
        float    lifetime; // 寿命（秒）
        float    size;     // 大きさ（ワールド単位）
    };

    struct GridVertex
    {
        XMFLOAT3 position;
        XMFLOAT4 color;
    };

    constexpr UINT  kMaxParticles     = 1u << 18; // 262,144 個
    constexpr UINT  kDefaultParticles = 1u << 14; // 16,384 個
    constexpr float kGravity          = 9.8f;

    constexpr float kDefaultYaw      = 0.6f;
    constexpr float kDefaultPitch    = 0.25f;
    constexpr float kDefaultDistance = 12.0f;
    const XMFLOAT3  kCameraTarget    = { 0.0f, 2.8f, 0.0f };

    // 色相（0〜1）から鮮やかな RGB を作る
    XMFLOAT3 HueToRgb(float hue)
    {
        const float r = std::abs(hue * 6.0f - 3.0f) - 1.0f;
        const float g = 2.0f - std::abs(hue * 6.0f - 2.0f);
        const float b = 2.0f - std::abs(hue * 6.0f - 4.0f);
        return { std::clamp(r, 0.0f, 1.0f), std::clamp(g, 0.0f, 1.0f), std::clamp(b, 0.0f, 1.0f) };
    }

    // 噴水のように噴き上がる粒子の初期値を作る
    std::vector<ParticleVertex> GenerateParticles(UINT count)
    {
        std::mt19937                          rng(20261219); // 固定シードで毎回同じ見た目にする
        std::uniform_real_distribution<float> random01(0.0f, 1.0f);

        std::vector<ParticleVertex> particles(count);
        for (ParticleVertex& p : particles)
        {
            // 発射位置 : 原点付近の小さな円盤の中
            const float r0 = 0.2f * std::sqrt(random01(rng));
            const float a0 = XM_2PI * random01(rng);
            p.position     = { r0 * std::cos(a0), 0.0f, r0 * std::sin(a0) };

            // 初速度 : 真上から少し傾いた、円錐状の方向へ噴き出す
            const float azimuth = XM_2PI * random01(rng);
            const float tilt    = XMConvertToRadians(2.0f + 16.0f * random01(rng));
            const float speed   = 8.0f + 3.0f * random01(rng);
            p.velocity          = {
                speed * std::sin(tilt) * std::cos(azimuth),
                speed * std::cos(tilt),
                speed * std::sin(tilt) * std::sin(azimuth),
            };

            // 寿命 : 地面 (y = 0) に落ちてくるまでの時間 t = 2 * vy / g
            p.lifetime = 2.0f * p.velocity.y / kGravity;
            p.phase    = random01(rng);

            // 色 : 噴き出す方向（方位角）で色相を変えて虹色にする
            const XMFLOAT3 rgb = HueToRgb(azimuth / XM_2PI);
            p.color            = { rgb.x, rgb.y, rgb.z, 0.5f };

            p.size = 0.12f + 0.12f * random01(rng);
        }
        return particles;
    }

    // XZ 平面のグリッド線（線分リスト）
    std::vector<GridVertex> GenerateGrid()
    {
        constexpr int   kHalfLines = 10;
        constexpr float kExtent    = static_cast<float>(kHalfLines);
        const XMFLOAT4  lineColor  = { 0.20f, 0.22f, 0.28f, 1.0f };
        const XMFLOAT4  xAxisColor = { 0.60f, 0.22f, 0.22f, 1.0f };
        const XMFLOAT4  zAxisColor = { 0.22f, 0.32f, 0.70f, 1.0f };

        std::vector<GridVertex> vertices;
        vertices.reserve((2 * kHalfLines + 1) * 4);
        for (int i = -kHalfLines; i <= kHalfLines; ++i)
        {
            const float f = static_cast<float>(i);

            // Z 軸に平行な線（x = i）
            const XMFLOAT4& zColor = (i == 0) ? zAxisColor : lineColor;
            vertices.push_back({ { f, 0.0f, -kExtent }, zColor });
            vertices.push_back({ { f, 0.0f,  kExtent }, zColor });

            // X 軸に平行な線（z = i）
            const XMFLOAT4& xColor = (i == 0) ? xAxisColor : lineColor;
            vertices.push_back({ { -kExtent, 0.0f, f }, xColor });
            vertices.push_back({ {  kExtent, 0.0f, f }, xColor });
        }
        return vertices;
    }

    // DEFAULT ヒープ（GPU 専用メモリ）にバッファを作り、UPLOAD ヒープ経由でデータを転送する。
    // 転送はコマンドリストに記録するだけなので、実行が終わるまで uploadBuffer を解放しないこと。
    ComPtr<ID3D12Resource> CreateDefaultBuffer(ID3D12Device* device, ID3D12GraphicsCommandList* commandList,
                                               const void* data, UINT64 size,
                                               ComPtr<ID3D12Resource>& uploadBuffer)
    {
        const D3D12_RESOURCE_DESC desc = dxutil::BufferDesc(size);

        ComPtr<ID3D12Resource>      buffer;
        const D3D12_HEAP_PROPERTIES defaultHeap = dxutil::HeapProperties(D3D12_HEAP_TYPE_DEFAULT);
        ThrowIfFailed(device->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &desc,
                                                      D3D12_RESOURCE_STATE_COMMON, nullptr,
                                                      IID_PPV_ARGS(&buffer)));

        const D3D12_HEAP_PROPERTIES uploadHeap = dxutil::HeapProperties(D3D12_HEAP_TYPE_UPLOAD);
        ThrowIfFailed(device->CreateCommittedResource(&uploadHeap, D3D12_HEAP_FLAG_NONE, &desc,
                                                      D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                      IID_PPV_ARGS(&uploadBuffer)));

        void*             mapped = nullptr;
        const D3D12_RANGE noRead{ 0, 0 }; // CPU からは読み出さない
        ThrowIfFailed(uploadBuffer->Map(0, &noRead, &mapped));
        std::memcpy(mapped, data, static_cast<size_t>(size));
        uploadBuffer->Unmap(0, nullptr);

        // COMMON 状態のバッファは、コピー先に使うと暗黙的に COPY_DEST 状態へ昇格する
        commandList->CopyBufferRegion(buffer.Get(), 0, uploadBuffer.Get(), 0, size);

        const D3D12_RESOURCE_BARRIER barrier = dxutil::TransitionBarrier(
            buffer.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER);
        commandList->ResourceBarrier(1, &barrier);

        return buffer;
    }
} // namespace

// =============================================================================
// 初期化・終了
// =============================================================================
ParticleApp::~ParticleApp()
{
    // GPU がリソースを使い終わるのを待ってから解放する
    if (m_commandQueue && m_fence && m_fenceEvent)
    {
        try
        {
            WaitForGpu();
        }
        catch (...)
        {
            // デストラクターからは例外を投げない
        }
    }

    if (m_constantBuffer && m_constantBufferData)
    {
        m_constantBuffer->Unmap(0, nullptr);
        m_constantBufferData = nullptr;
    }

    if (m_fenceEvent)
    {
        CloseHandle(m_fenceEvent);
        m_fenceEvent = nullptr;
    }
}

void ParticleApp::Initialize(HWND hwnd, UINT width, UINT height, bool useWarp)
{
    m_hwnd          = hwnd;
    m_width         = std::max(width, 1u);
    m_height        = std::max(height, 1u);
    m_particleCount = kDefaultParticles;
    ResetView();

    CreateDevice(useWarp);
    CreateCommandObjects();
    CreateSwapChain();
    CreateDescriptorHeaps();
    CreateRenderTargets();
    CreateDepthBuffer();
    CreateRootSignature();
    CreatePipelineStates();
    CreateBuffers(); // 頂点データの GPU への転送もここで完了させる

    m_lastTime = std::chrono::steady_clock::now();
    UpdateWindowTitle();
}

void ParticleApp::CreateDevice(bool useWarp)
{
    UINT factoryFlags = 0;

#if defined(_DEBUG)
    // デバッグレイヤー : API の誤った使い方を検出し、Visual Studio の出力ウィンドウに表示する
    {
        ComPtr<ID3D12Debug> debug;
        if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))))
        {
            debug->EnableDebugLayer();
            factoryFlags |= DXGI_CREATE_FACTORY_DEBUG;
        }
    }
#endif

    ThrowIfFailed(CreateDXGIFactory2(factoryFlags, IID_PPV_ARGS(&m_factory)));

    ComPtr<IDXGIAdapter1> adapter;
    if (!useWarp)
    {
        // 高性能な GPU から順に、Direct3D 12 のデバイスを作れるものを探す
        for (UINT i = 0; SUCCEEDED(m_factory->EnumAdapterByGpuPreference(
                 i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&adapter)));
             ++i)
        {
            DXGI_ADAPTER_DESC1 desc{};
            ThrowIfFailed(adapter->GetDesc1(&desc));
            if (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)
            {
                continue; // ソフトウェアアダプターは後回し
            }
            if (SUCCEEDED(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&m_device))))
            {
                m_adapterName = desc.Description;
                break;
            }
        }
    }

    if (!m_device)
    {
        // GPU が使えない（または --warp 指定の）場合は、ソフトウェア実装の WARP を使う
        ThrowIfFailed(m_factory->EnumWarpAdapter(IID_PPV_ARGS(&adapter)));
        ThrowIfFailed(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&m_device)));

        DXGI_ADAPTER_DESC1 desc{};
        ThrowIfFailed(adapter->GetDesc1(&desc));
        m_adapterName = desc.Description;
    }

#if defined(_DEBUG)
    // デバッガーで実行しているときは、エラーが起きた場所で止める
    ComPtr<ID3D12InfoQueue> infoQueue;
    if (IsDebuggerPresent() && SUCCEEDED(m_device.As(&infoQueue)))
    {
        infoQueue->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_CORRUPTION, TRUE);
        infoQueue->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_ERROR, TRUE);
    }
#endif
}

void ParticleApp::CreateCommandObjects()
{
    D3D12_COMMAND_QUEUE_DESC queueDesc{};
    queueDesc.Type  = D3D12_COMMAND_LIST_TYPE_DIRECT;
    queueDesc.Flags = D3D12_COMMAND_QUEUE_FLAG_NONE;
    ThrowIfFailed(m_device->CreateCommandQueue(&queueDesc, IID_PPV_ARGS(&m_commandQueue)));

    // コマンドアロケーター（コマンドを記録するメモリ）は、GPU が使い終わるまで再利用できないので
    // フレームごとに用意する
    for (ComPtr<ID3D12CommandAllocator>& allocator : m_commandAllocators)
    {
        ThrowIfFailed(m_device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator)));
    }

    // コマンドリストは「記録中」の状態で作られる（初期化時のデータ転送にそのまま使う）
    ThrowIfFailed(m_device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, m_commandAllocators[0].Get(),
                                              nullptr, IID_PPV_ARGS(&m_commandList)));

    // CPU と GPU の同期に使うフェンス
    ThrowIfFailed(m_device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&m_fence)));
    m_fenceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!m_fenceEvent)
    {
        ThrowIfFailed(HRESULT_FROM_WIN32(GetLastError()));
    }
}

void ParticleApp::CreateSwapChain()
{
    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width            = m_width;
    desc.Height           = m_height;
    desc.Format           = kBackBufferFormat;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage      = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount      = kFrameCount;
    desc.Scaling          = DXGI_SCALING_STRETCH;
    desc.SwapEffect       = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    desc.AlphaMode        = DXGI_ALPHA_MODE_UNSPECIFIED;

    ComPtr<IDXGISwapChain1> swapChain;
    ThrowIfFailed(m_factory->CreateSwapChainForHwnd(m_commandQueue.Get(), m_hwnd, &desc, nullptr, nullptr,
                                                    &swapChain));

    // Alt+Enter による全画面切り替えは使わない
    ThrowIfFailed(m_factory->MakeWindowAssociation(m_hwnd, DXGI_MWA_NO_ALT_ENTER));

    ThrowIfFailed(swapChain.As(&m_swapChain));
    m_frameIndex = m_swapChain->GetCurrentBackBufferIndex();
}

void ParticleApp::CreateDescriptorHeaps()
{
    // レンダーターゲットビュー (RTV) 用 : バックバッファの数だけ
    D3D12_DESCRIPTOR_HEAP_DESC rtvHeapDesc{};
    rtvHeapDesc.Type           = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    rtvHeapDesc.NumDescriptors = kFrameCount;
    ThrowIfFailed(m_device->CreateDescriptorHeap(&rtvHeapDesc, IID_PPV_ARGS(&m_rtvHeap)));
    m_rtvDescriptorSize = m_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);

    // 深度ステンシルビュー (DSV) 用 : 1 つ
    D3D12_DESCRIPTOR_HEAP_DESC dsvHeapDesc{};
    dsvHeapDesc.Type           = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
    dsvHeapDesc.NumDescriptors = 1;
    ThrowIfFailed(m_device->CreateDescriptorHeap(&dsvHeapDesc, IID_PPV_ARGS(&m_dsvHeap)));
}

void ParticleApp::CreateRenderTargets()
{
    D3D12_CPU_DESCRIPTOR_HANDLE rtvHandle = m_rtvHeap->GetCPUDescriptorHandleForHeapStart();
    for (UINT i = 0; i < kFrameCount; ++i)
    {
        ThrowIfFailed(m_swapChain->GetBuffer(i, IID_PPV_ARGS(&m_renderTargets[i])));
        m_device->CreateRenderTargetView(m_renderTargets[i].Get(), nullptr, rtvHandle);
        rtvHandle.ptr += m_rtvDescriptorSize;
    }
}

void ParticleApp::CreateDepthBuffer()
{
    const D3D12_HEAP_PROPERTIES heap = dxutil::HeapProperties(D3D12_HEAP_TYPE_DEFAULT);
    const D3D12_RESOURCE_DESC   desc = dxutil::Texture2DDesc(
        kDepthFormat, m_width, m_height,
        D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL | D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE);

    D3D12_CLEAR_VALUE clearValue{};
    clearValue.Format               = kDepthFormat;
    clearValue.DepthStencil.Depth   = 1.0f;
    clearValue.DepthStencil.Stencil = 0;

    ThrowIfFailed(m_device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                                    D3D12_RESOURCE_STATE_DEPTH_WRITE, &clearValue,
                                                    IID_PPV_ARGS(&m_depthBuffer)));

    D3D12_DEPTH_STENCIL_VIEW_DESC dsvDesc{};
    dsvDesc.Format        = kDepthFormat;
    dsvDesc.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
    dsvDesc.Flags         = D3D12_DSV_FLAG_NONE;
    m_device->CreateDepthStencilView(m_depthBuffer.Get(), &dsvDesc, m_dsvHeap->GetCPUDescriptorHandleForHeapStart());
}

void ParticleApp::CreateRootSignature()
{
    // ルートパラメーターは定数バッファ (b0) 1 つだけ。
    // ディスクリプタヒープを使わず、GPU アドレスを直接設定できる「ルート CBV」にする。
    D3D12_ROOT_PARAMETER parameter{};
    parameter.ParameterType             = D3D12_ROOT_PARAMETER_TYPE_CBV;
    parameter.Descriptor.ShaderRegister = 0;
    parameter.Descriptor.RegisterSpace  = 0;
    parameter.ShaderVisibility          = D3D12_SHADER_VISIBILITY_ALL; // VS・GS・PS のすべてから読む

    // 注意 : D3D12_ROOT_SIGNATURE_FLAG_DENY_GEOMETRY_SHADER_ROOT_ACCESS を付けると、
    //        GS から定数バッファが読めなくなる。
    D3D12_ROOT_SIGNATURE_DESC desc{};
    desc.NumParameters     = 1;
    desc.pParameters       = &parameter;
    desc.NumStaticSamplers = 0;
    desc.pStaticSamplers   = nullptr;
    desc.Flags             = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT |
                 D3D12_ROOT_SIGNATURE_FLAG_DENY_HULL_SHADER_ROOT_ACCESS |
                 D3D12_ROOT_SIGNATURE_FLAG_DENY_DOMAIN_SHADER_ROOT_ACCESS;

    ComPtr<ID3DBlob> signature;
    ComPtr<ID3DBlob> error;
    const HRESULT    hr = D3D12SerializeRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1, &signature, &error);
    if (FAILED(hr))
    {
        if (error)
        {
            OutputDebugStringA(static_cast<const char*>(error->GetBufferPointer()));
        }
        ThrowIfFailed(hr);
    }
    ThrowIfFailed(m_device->CreateRootSignature(0, signature->GetBufferPointer(), signature->GetBufferSize(),
                                                IID_PPV_ARGS(&m_rootSignature)));
}

void ParticleApp::CreatePipelineStates()
{
    // 頂点バッファの 1 要素（ParticleVertex）と、HLSL の ParticleVSInput の対応
    const D3D12_INPUT_ELEMENT_DESC particleLayout[] = {
        { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT,    0, offsetof(ParticleVertex, position), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
        { "VELOCITY", 0, DXGI_FORMAT_R32G32B32_FLOAT,    0, offsetof(ParticleVertex, velocity), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
        { "COLOR",    0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, offsetof(ParticleVertex, color),    D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
        { "PHASE",    0, DXGI_FORMAT_R32_FLOAT,          0, offsetof(ParticleVertex, phase),    D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
        { "LIFETIME", 0, DXGI_FORMAT_R32_FLOAT,          0, offsetof(ParticleVertex, lifetime), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
        { "SIZE",     0, DXGI_FORMAT_R32_FLOAT,          0, offsetof(ParticleVertex, size),     D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
    };

    const D3D12_INPUT_ELEMENT_DESC gridLayout[] = {
        { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT,    0, offsetof(GridVertex, position), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
        { "COLOR",    0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, offsetof(GridVertex, color),    D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
    };

    // ---- (1) 本題 : 頂点シェーダー → ジオメトリシェーダー → ピクセルシェーダー ----
    D3D12_GRAPHICS_PIPELINE_STATE_DESC desc{};
    desc.pRootSignature        = m_rootSignature.Get();
    desc.VS                    = dxutil::ShaderBytecode(g_ParticleVS);
    desc.GS                    = dxutil::ShaderBytecode(g_ParticleGS); // ★ ジオメトリシェーダーを設定する
    desc.PS                    = dxutil::ShaderBytecode(g_ParticlePS);
    desc.BlendState            = dxutil::BlendDesc(dxutil::BlendMode::Additive); // 光の粒なので加算合成
    desc.SampleMask            = UINT_MAX;
    desc.RasterizerState       = dxutil::RasterizerDesc(D3D12_FILL_MODE_SOLID, D3D12_CULL_MODE_NONE);
    desc.DepthStencilState     = dxutil::DepthStencilDesc(true, false); // 深度テストはするが書き込まない
    desc.InputLayout           = { particleLayout, _countof(particleLayout) };
    desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT; // ★ 入力アセンブラーに渡すのは「点」
    desc.NumRenderTargets      = 1;
    desc.RTVFormats[0]         = kBackBufferFormat;
    desc.DSVFormat             = kDepthFormat;
    desc.SampleDesc.Count      = 1;
    ThrowIfFailed(m_device->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&m_particlePSO)));

    // ---- (2) ワイヤーフレーム : GS が出力した三角形の辺だけを描く ----
    desc.PS              = dxutil::ShaderBytecode(g_WireframePS);
    desc.BlendState      = dxutil::BlendDesc(dxutil::BlendMode::Alpha);
    desc.RasterizerState = dxutil::RasterizerDesc(D3D12_FILL_MODE_WIREFRAME, D3D12_CULL_MODE_NONE);
    ThrowIfFailed(m_device->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&m_wireframePSO)));

    // ---- (3) 比較用 : GS なし。点がそのままラスタライズされて 1 ピクセルの点になる ----
    desc.VS              = dxutil::ShaderBytecode(g_PointVS);
    desc.GS              = {}; // ジオメトリシェーダーを使わない
    desc.PS              = dxutil::ShaderBytecode(g_ColorPS);
    desc.BlendState      = dxutil::BlendDesc(dxutil::BlendMode::Additive);
    desc.RasterizerState = dxutil::RasterizerDesc(D3D12_FILL_MODE_SOLID, D3D12_CULL_MODE_NONE);
    ThrowIfFailed(m_device->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&m_pointPSO)));

    // ---- (4) 地面のグリッド線 ----
    desc.VS                    = dxutil::ShaderBytecode(g_GridVS);
    desc.PS                    = dxutil::ShaderBytecode(g_ColorPS);
    desc.BlendState            = dxutil::BlendDesc(dxutil::BlendMode::Opaque);
    desc.DepthStencilState     = dxutil::DepthStencilDesc(true, true);
    desc.InputLayout           = { gridLayout, _countof(gridLayout) };
    desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE;
    ThrowIfFailed(m_device->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&m_gridPSO)));
}

void ParticleApp::CreateBuffers()
{
    // ---- 粒子の頂点バッファ（粒子 1 個 = 頂点 1 個） ----
    const std::vector<ParticleVertex> particles     = GenerateParticles(kMaxParticles);
    const UINT64                      particleBytes = sizeof(ParticleVertex) * particles.size();
    ComPtr<ID3D12Resource>            particleUpload;
    m_particleBuffer = CreateDefaultBuffer(m_device.Get(), m_commandList.Get(), particles.data(), particleBytes,
                                           particleUpload);

    m_particleVBV.BufferLocation = m_particleBuffer->GetGPUVirtualAddress();
    m_particleVBV.SizeInBytes    = static_cast<UINT>(particleBytes);
    m_particleVBV.StrideInBytes  = static_cast<UINT>(sizeof(ParticleVertex));

    // ---- 地面のグリッドの頂点バッファ ----
    const std::vector<GridVertex> grid      = GenerateGrid();
    const UINT64                  gridBytes = sizeof(GridVertex) * grid.size();
    ComPtr<ID3D12Resource>        gridUpload;
    m_gridBuffer = CreateDefaultBuffer(m_device.Get(), m_commandList.Get(), grid.data(), gridBytes, gridUpload);

    m_gridVBV.BufferLocation = m_gridBuffer->GetGPUVirtualAddress();
    m_gridVBV.SizeInBytes    = static_cast<UINT>(gridBytes);
    m_gridVBV.StrideInBytes  = static_cast<UINT>(sizeof(GridVertex));
    m_gridVertexCount        = static_cast<UINT>(grid.size());

    // ---- 定数バッファ : CPU から毎フレーム書き込むので UPLOAD ヒープに置く ----
    // GPU が前のフレームの値を読んでいる間に上書きしないよう、フレームごとに別の区画を使う。
    const D3D12_HEAP_PROPERTIES uploadHeap = dxutil::HeapProperties(D3D12_HEAP_TYPE_UPLOAD);
    const D3D12_RESOURCE_DESC   cbDesc     = dxutil::BufferDesc(kConstantBufferStride * kFrameCount);
    ThrowIfFailed(m_device->CreateCommittedResource(&uploadHeap, D3D12_HEAP_FLAG_NONE, &cbDesc,
                                                    D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                    IID_PPV_ARGS(&m_constantBuffer)));

    void*             mapped = nullptr;
    const D3D12_RANGE noRead{ 0, 0 };
    ThrowIfFailed(m_constantBuffer->Map(0, &noRead, &mapped)); // 終了するまでマップしたままにする
    m_constantBufferData = static_cast<std::uint8_t*>(mapped);

    // ---- 記録した転送コマンドを実行し、完了を待つ ----
    ThrowIfFailed(m_commandList->Close());
    ID3D12CommandList* lists[] = { m_commandList.Get() };
    m_commandQueue->ExecuteCommandLists(1, lists);
    WaitForGpu();
    // ここで関数を抜けると particleUpload / gridUpload が解放される（転送は完了済み）
}

// =============================================================================
// フレーム処理
// =============================================================================
void ParticleApp::Tick()
{
    const auto  now          = std::chrono::steady_clock::now();
    const float elapsed      = std::chrono::duration<float>(now - m_lastTime).count();
    m_lastTime               = now;

    if (m_minimized)
    {
        Sleep(16); // 最小化中は描画しない
        return;
    }

    // ウィンドウのドラッグなどで止まっていた後に、時間が大きく飛ばないようにする
    const float deltaSeconds = std::min(elapsed, 0.1f);

    Update(deltaSeconds);
    Render();

    // FPS を計測して、0.5 秒ごとにタイトルバーを更新する
    ++m_fpsFrames;
    m_fpsTimer += elapsed;
    if (m_fpsTimer >= 0.5f)
    {
        m_fps       = static_cast<float>(m_fpsFrames) / m_fpsTimer;
        m_fpsFrames = 0;
        m_fpsTimer  = 0.0f;
        UpdateWindowTitle();
    }
}

void ParticleApp::Update(float deltaSeconds)
{
    if (!m_paused)
    {
        m_simulationTime += deltaSeconds;
    }
    if (m_autoRotate && !m_dragging)
    {
        m_cameraYaw += 0.2f * deltaSeconds;
    }

    // ---- カメラ : 注視点のまわりを回る ----
    const XMVECTOR target   = XMLoadFloat3(&kCameraTarget);
    const float    cosPitch = std::cos(m_cameraPitch);
    const XMVECTOR offset   = XMVectorSet(cosPitch * std::sin(m_cameraYaw), std::sin(m_cameraPitch),
                                          -cosPitch * std::cos(m_cameraYaw), 0.0f);
    const XMVECTOR eye      = XMVectorAdd(target, XMVectorScale(offset, m_cameraDistance));
    const XMVECTOR worldUp  = XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);

    const float    aspect = static_cast<float>(m_width) / static_cast<float>(m_height);
    const XMMATRIX view   = XMMatrixLookAtLH(eye, target, worldUp);
    const XMMATRIX proj   = XMMatrixPerspectiveFovLH(XMConvertToRadians(60.0f), aspect, 0.1f, 200.0f);

    // ---- ビルボード用 : カメラの右方向と上方向（ワールド空間） ----
    // XMMatrixLookAtLH の内部と同じ求め方。GS はこの 2 つの方向に四角形を広げる。
    const XMVECTOR forward = XMVector3Normalize(XMVectorSubtract(target, eye));
    const XMVECTOR right   = XMVector3Normalize(XMVector3Cross(worldUp, forward));
    const XMVECTOR up      = XMVector3Cross(forward, right);

    SceneConstants constants{};
    XMStoreFloat4x4(&constants.viewProj, XMMatrixTranspose(XMMatrixMultiply(view, proj)));
    XMStoreFloat3(&constants.cameraRight, right);
    XMStoreFloat3(&constants.cameraUp, up);
    constants.time          = static_cast<float>(m_simulationTime);
    constants.particleScale = m_particleScale;
    constants.gravity       = { 0.0f, -kGravity, 0.0f };

    // このフレーム用の区画に書き込む（この区画を読む GPU 処理は MoveToNextFrame で完了済み）
    std::memcpy(m_constantBufferData + kConstantBufferStride * m_frameIndex, &constants, sizeof(constants));
}

void ParticleApp::Render()
{
    ID3D12CommandAllocator* allocator  = m_commandAllocators[m_frameIndex].Get();
    ID3D12Resource*         backBuffer = m_renderTargets[m_frameIndex].Get();

    // コマンドの記録を始める
    ThrowIfFailed(allocator->Reset());
    ThrowIfFailed(m_commandList->Reset(allocator, nullptr));

    // バックバッファを「表示用」から「描画先」の状態にする
    const D3D12_RESOURCE_BARRIER toRenderTarget =
        dxutil::TransitionBarrier(backBuffer, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET);
    m_commandList->ResourceBarrier(1, &toRenderTarget);

    D3D12_CPU_DESCRIPTOR_HANDLE rtv = m_rtvHeap->GetCPUDescriptorHandleForHeapStart();
    rtv.ptr += static_cast<SIZE_T>(m_frameIndex) * m_rtvDescriptorSize;
    const D3D12_CPU_DESCRIPTOR_HANDLE dsv = m_dsvHeap->GetCPUDescriptorHandleForHeapStart();

    const float clearColor[] = { 0.015f, 0.015f, 0.035f, 1.0f };
    m_commandList->ClearRenderTargetView(rtv, clearColor, 0, nullptr);
    m_commandList->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);
    m_commandList->OMSetRenderTargets(1, &rtv, FALSE, &dsv);

    const D3D12_VIEWPORT viewport = { 0.0f, 0.0f, static_cast<float>(m_width), static_cast<float>(m_height),
                                      0.0f, 1.0f };
    const D3D12_RECT     scissor  = { 0, 0, static_cast<LONG>(m_width), static_cast<LONG>(m_height) };
    m_commandList->RSSetViewports(1, &viewport);
    m_commandList->RSSetScissorRects(1, &scissor);

    m_commandList->SetGraphicsRootSignature(m_rootSignature.Get());
    m_commandList->SetGraphicsRootConstantBufferView(
        0, m_constantBuffer->GetGPUVirtualAddress() + kConstantBufferStride * m_frameIndex);

    // ---- 地面のグリッド（線分リスト） ----
    m_commandList->SetPipelineState(m_gridPSO.Get());
    m_commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_LINELIST);
    m_commandList->IASetVertexBuffers(0, 1, &m_gridVBV);
    m_commandList->DrawInstanced(m_gridVertexCount, 1, 0, 0);

    // ---- 粒子（点リスト） : CPU から送るのは 1 粒子につき 1 頂点だけ ----
    m_commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_POINTLIST);
    m_commandList->IASetVertexBuffers(0, 1, &m_particleVBV);
    if (m_useGeometryShader)
    {
        // GS が点 1 個ごとに、カメラを向いた四角形（三角形 2 枚）を作る
        m_commandList->SetPipelineState(m_particlePSO.Get());
        m_commandList->DrawInstanced(m_particleCount, 1, 0, 0);

        if (m_showWireframe)
        {
            // 同じ点をもう一度描いて、GS が作った三角形の辺を重ねて表示する
            m_commandList->SetPipelineState(m_wireframePSO.Get());
            m_commandList->DrawInstanced(m_particleCount, 1, 0, 0);
        }
    }
    else
    {
        // 比較用 : GS なし（1 ピクセルの点）
        m_commandList->SetPipelineState(m_pointPSO.Get());
        m_commandList->DrawInstanced(m_particleCount, 1, 0, 0);
    }

    // バックバッファを「表示用」の状態に戻す
    const D3D12_RESOURCE_BARRIER toPresent =
        dxutil::TransitionBarrier(backBuffer, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT);
    m_commandList->ResourceBarrier(1, &toPresent);

    ThrowIfFailed(m_commandList->Close());
    ID3D12CommandList* lists[] = { m_commandList.Get() };
    m_commandQueue->ExecuteCommandLists(1, lists);

    // 画面に表示する（垂直同期を待つ）
    const HRESULT hr = m_swapChain->Present(1, 0);
    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET)
    {
        ThrowIfFailed(m_device->GetDeviceRemovedReason()); // デバイスが失われた理由を表示する
    }
    ThrowIfFailed(hr);

    MoveToNextFrame();
}

void ParticleApp::UpdateWindowTitle()
{
    wchar_t title[256];
    swprintf_s(title, L"DX12 Geometry Shader | 粒子 %u 個 | GS: %ls | ワイヤーフレーム: %ls | サイズ x%.2f | %.0f FPS%ls | F1: ヘルプ",
               m_particleCount, m_useGeometryShader ? L"ON" : L"OFF (1px の点)", m_showWireframe ? L"ON" : L"OFF",
               m_particleScale, m_fps, m_paused ? L" | 一時停止中" : L"");
    SetWindowTextW(m_hwnd, title);
}

void ParticleApp::ShowHelp()
{
    const std::wstring text =
        L"ジオメトリシェーダーで、粒子（点）1 個からカメラの方を向いた四角形を作って描画しています。\n"
        L"\n"
        L"マウス左ドラッグ : カメラを回す\n"
        L"マウスホイール : ズーム\n"
        L"G : ジオメトリシェーダーの ON / OFF（OFF だと 1 ピクセルの点になる）\n"
        L"W : ワイヤーフレーム表示（GS が作った三角形 2 枚の輪郭を表示）\n"
        L"↑ / ↓ : 粒子の数を 2 倍 / 半分にする\n"
        L"← / → : 粒子のサイズを変える\n"
        L"Space : 一時停止 / 再開\n"
        L"A : カメラの自動回転 ON / OFF\n"
        L"R : カメラと粒子サイズをリセット\n"
        L"Esc : 終了\n"
        L"\n"
        L"GPU : " +
        m_adapterName;
    MessageBoxW(m_hwnd, text.c_str(), L"操作方法", MB_OK | MB_ICONINFORMATION);
}

void ParticleApp::ResetView()
{
    m_cameraYaw      = kDefaultYaw;
    m_cameraPitch    = kDefaultPitch;
    m_cameraDistance = kDefaultDistance;
    m_particleScale  = 1.0f;
}

// =============================================================================
// CPU と GPU の同期
// =============================================================================
void ParticleApp::WaitForFenceValue(UINT64 value)
{
    if (m_fence->GetCompletedValue() < value)
    {
        ThrowIfFailed(m_fence->SetEventOnCompletion(value, m_fenceEvent));
        WaitForSingleObjectEx(m_fenceEvent, INFINITE, FALSE);
    }
}

void ParticleApp::WaitForGpu()
{
    // 「ここまでのコマンドが終わったらフェンスを m_fenceValue にする」と GPU に依頼して待つ
    ++m_fenceValue;
    ThrowIfFailed(m_commandQueue->Signal(m_fence.Get(), m_fenceValue));
    WaitForFenceValue(m_fenceValue);
}

void ParticleApp::MoveToNextFrame()
{
    // 今のフレームのコマンドが終わったことを表すフェンス値を記録しておく
    ++m_fenceValue;
    ThrowIfFailed(m_commandQueue->Signal(m_fence.Get(), m_fenceValue));
    m_frameFenceValues[m_frameIndex] = m_fenceValue;

    // 次に使うバックバッファ（とコマンドアロケーター・定数バッファの区画）を
    // 前回使ったときの GPU 処理が終わるまで待つ。
    // こうすると CPU は GPU より最大 1 フレーム先まで進める。
    m_frameIndex = m_swapChain->GetCurrentBackBufferIndex();
    WaitForFenceValue(m_frameFenceValues[m_frameIndex]);
}

// =============================================================================
// 入力
// =============================================================================
void ParticleApp::OnResize(UINT width, UINT height)
{
    if (!m_swapChain)
    {
        return; // まだ初期化されていない
    }
    if (width == 0 || height == 0)
    {
        m_minimized = true;
        return;
    }
    m_minimized = false;
    if (width == m_width && height == m_height)
    {
        return;
    }

    // GPU がバックバッファを使い終わるまで待ってから作り直す
    WaitForGpu();
    for (ComPtr<ID3D12Resource>& renderTarget : m_renderTargets)
    {
        renderTarget.Reset();
    }
    m_depthBuffer.Reset();

    DXGI_SWAP_CHAIN_DESC1 desc{};
    ThrowIfFailed(m_swapChain->GetDesc1(&desc));
    ThrowIfFailed(m_swapChain->ResizeBuffers(kFrameCount, width, height, desc.Format, desc.Flags));

    m_width      = width;
    m_height     = height;
    m_frameIndex = m_swapChain->GetCurrentBackBufferIndex();
    CreateRenderTargets();
    CreateDepthBuffer();
}

void ParticleApp::OnKeyDown(WPARAM key, bool isRepeat)
{
    switch (key)
    {
    // 押しっぱなし（キーリピート）で続けて変えられるキー
    case VK_UP:    m_particleCount = std::min(m_particleCount * 2, kMaxParticles); break;
    case VK_DOWN:  m_particleCount = std::max(m_particleCount / 2, 1u);           break;
    case VK_RIGHT: m_particleScale = std::min(m_particleScale * 1.25f, 8.0f);     break;
    case VK_LEFT:  m_particleScale = std::max(m_particleScale / 1.25f, 0.125f);   break;

    // ON / OFF を切り替えるキー（キーリピートは無視する）
    case VK_SPACE: if (!isRepeat) { m_paused = !m_paused; }                       break;
    case 'G':      if (!isRepeat) { m_useGeometryShader = !m_useGeometryShader; } break;
    case 'W':      if (!isRepeat) { m_showWireframe = !m_showWireframe; }         break;
    case 'A':      if (!isRepeat) { m_autoRotate = !m_autoRotate; }               break;
    case 'R':      if (!isRepeat) { ResetView(); }                                break;
    case VK_F1:    if (!isRepeat) { ShowHelp(); }                                 break;
    default:       return;
    }
    UpdateWindowTitle();
}

void ParticleApp::OnMouseDown(int x, int y)
{
    m_dragging  = true;
    m_lastMouse = { x, y };
}

void ParticleApp::OnMouseUp()
{
    m_dragging = false;
}

void ParticleApp::OnMouseMove(int x, int y)
{
    if (!m_dragging)
    {
        return;
    }
    const int dx = x - m_lastMouse.x;
    const int dy = y - m_lastMouse.y;
    m_lastMouse  = { x, y };

    m_cameraYaw -= static_cast<float>(dx) * 0.005f;
    m_cameraPitch = std::clamp(m_cameraPitch + static_cast<float>(dy) * 0.005f, -1.45f, 1.45f);
}

void ParticleApp::OnMouseWheel(int wheelDelta)
{
    const float notches = static_cast<float>(wheelDelta) / static_cast<float>(WHEEL_DELTA);
    m_cameraDistance    = std::clamp(m_cameraDistance * std::pow(0.9f, notches), 3.0f, 80.0f);
}
