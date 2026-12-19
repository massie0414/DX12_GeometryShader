// =============================================================================
// ParticleApp.h
//   Direct3D 12 の初期化と、ジオメトリシェーダーを使ったパーティクル描画を行うクラス
// =============================================================================
#pragma once

#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include <chrono>
#include <cstdint>
#include <string>

class ParticleApp
{
public:
    ParticleApp() = default;
    ~ParticleApp();

    ParticleApp(const ParticleApp&)            = delete;
    ParticleApp& operator=(const ParticleApp&) = delete;

    void Initialize(HWND hwnd, UINT width, UINT height, bool useWarp);
    void Tick(); // 1 フレーム分の更新と描画

    // ウィンドウメッセージから呼ばれる
    void OnResize(UINT width, UINT height);
    void OnKeyDown(WPARAM key, bool isRepeat);
    void OnMouseDown(int x, int y);
    void OnMouseUp();
    void OnMouseMove(int x, int y);
    void OnMouseWheel(int wheelDelta);

private:
    static constexpr UINT        kFrameCount       = 2; // ダブルバッファリング
    static constexpr DXGI_FORMAT kBackBufferFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
    static constexpr DXGI_FORMAT kDepthFormat      = DXGI_FORMAT_D32_FLOAT;

    // 初期化
    void CreateDevice(bool useWarp);
    void CreateCommandObjects();
    void CreateSwapChain();
    void CreateDescriptorHeaps();
    void CreateRenderTargets();
    void CreateDepthBuffer();
    void CreateRootSignature();
    void CreatePipelineStates();
    void CreateBuffers();

    // フレーム処理
    void Update(float deltaSeconds);
    void Render();
    void UpdateWindowTitle();
    void ShowHelp();
    void ResetView();

    // CPU と GPU の同期
    void WaitForFenceValue(UINT64 value);
    void WaitForGpu();
    void MoveToNextFrame();

    // ---- Direct3D 12 オブジェクト -------------------------------------------
    HWND m_hwnd   = nullptr;
    UINT m_width  = 0;
    UINT m_height = 0;
    bool m_minimized = false;

    Microsoft::WRL::ComPtr<IDXGIFactory6>             m_factory;
    Microsoft::WRL::ComPtr<ID3D12Device>              m_device;
    Microsoft::WRL::ComPtr<ID3D12CommandQueue>        m_commandQueue;
    Microsoft::WRL::ComPtr<IDXGISwapChain3>           m_swapChain;
    Microsoft::WRL::ComPtr<ID3D12CommandAllocator>    m_commandAllocators[kFrameCount];
    Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> m_commandList;
    std::wstring                                      m_adapterName;

    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> m_rtvHeap;
    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> m_dsvHeap;
    UINT                                         m_rtvDescriptorSize = 0;
    Microsoft::WRL::ComPtr<ID3D12Resource>       m_renderTargets[kFrameCount];
    Microsoft::WRL::ComPtr<ID3D12Resource>       m_depthBuffer;

    Microsoft::WRL::ComPtr<ID3D12RootSignature> m_rootSignature;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> m_particlePSO;  // VS + GS + PS（本題）
    Microsoft::WRL::ComPtr<ID3D12PipelineState> m_wireframePSO; // VS + GS + PS（GS の出力を線で表示）
    Microsoft::WRL::ComPtr<ID3D12PipelineState> m_pointPSO;     // VS + PS（GS なし・比較用）
    Microsoft::WRL::ComPtr<ID3D12PipelineState> m_gridPSO;      // 地面のグリッド線

    Microsoft::WRL::ComPtr<ID3D12Resource> m_particleBuffer;
    D3D12_VERTEX_BUFFER_VIEW               m_particleVBV{};
    Microsoft::WRL::ComPtr<ID3D12Resource> m_gridBuffer;
    D3D12_VERTEX_BUFFER_VIEW               m_gridVBV{};
    UINT                                   m_gridVertexCount = 0;

    Microsoft::WRL::ComPtr<ID3D12Resource> m_constantBuffer; // フレームごとに 1 区画ずつ使う
    std::uint8_t*                          m_constantBufferData = nullptr;

    Microsoft::WRL::ComPtr<ID3D12Fence> m_fence;
    HANDLE                              m_fenceEvent = nullptr;
    UINT64                              m_fenceValue = 0;                 // 最後に Signal した値
    UINT64                              m_frameFenceValues[kFrameCount]{}; // 各フレームの完了を表す値
    UINT                                m_frameIndex = 0;                 // 現在のバックバッファ番号

    // ---- 表示の状態 -----------------------------------------------------------
    double m_simulationTime    = 0.0;
    bool   m_paused            = false;
    bool   m_useGeometryShader = true;
    bool   m_showWireframe     = false;
    bool   m_autoRotate        = true;
    UINT   m_particleCount     = 0;
    float  m_particleScale     = 1.0f;

    // ---- カメラ（注視点のまわりを回るオービットカメラ） ------------------------
    float m_cameraYaw      = 0.0f;
    float m_cameraPitch    = 0.0f;
    float m_cameraDistance = 0.0f;
    bool  m_dragging       = false;
    POINT m_lastMouse{};

    // ---- 時間計測 -------------------------------------------------------------
    std::chrono::steady_clock::time_point m_lastTime{};
    float                                 m_fpsTimer  = 0.0f;
    UINT                                  m_fpsFrames = 0;
    float                                 m_fps       = 0.0f;
};
