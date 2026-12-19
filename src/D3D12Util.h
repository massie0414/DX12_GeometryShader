// =============================================================================
// D3D12Util.h
//   Direct3D 12 の構造体を組み立てるための小さなヘルパー集。
//   （d3dx12.h の CD3DX12_* 相当を、このサンプルで必要な分だけ自前で用意）
// =============================================================================
#pragma once

#include <windows.h>
#include <d3d12.h>

#include <cstddef>
#include <cstdio>
#include <source_location>
#include <stdexcept>

namespace dxutil
{
    // HRESULT が失敗を表していたら、呼び出し位置つきの例外を投げる
    inline void ThrowIfFailed(HRESULT hr, const std::source_location& loc = std::source_location::current())
    {
        if (FAILED(hr))
        {
            char message[512];
            std::snprintf(message, sizeof(message), "HRESULT 0x%08X\n%s(%u)\n%s",
                          static_cast<unsigned>(hr), loc.file_name(), static_cast<unsigned>(loc.line()),
                          loc.function_name());
            throw std::runtime_error(message);
        }
    }

    constexpr UINT64 AlignUp(UINT64 value, UINT64 alignment)
    {
        return (value + alignment - 1) & ~(alignment - 1);
    }

    // fxc がビルド時に生成したヘッダー（const BYTE g_XXX[]）をシェーダーバイトコードとして扱う
    template <std::size_t N>
    D3D12_SHADER_BYTECODE ShaderBytecode(const BYTE (&code)[N])
    {
        return D3D12_SHADER_BYTECODE{ code, N };
    }

    inline D3D12_HEAP_PROPERTIES HeapProperties(D3D12_HEAP_TYPE type)
    {
        D3D12_HEAP_PROPERTIES props{};
        props.Type                 = type;
        props.CPUPageProperty      = D3D12_CPU_PAGE_PROPERTY_UNKNOWN;
        props.MemoryPoolPreference = D3D12_MEMORY_POOL_UNKNOWN;
        props.CreationNodeMask     = 1;
        props.VisibleNodeMask      = 1;
        return props;
    }

    inline D3D12_RESOURCE_DESC BufferDesc(UINT64 size)
    {
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension          = D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Alignment          = 0;
        desc.Width              = size;
        desc.Height             = 1;
        desc.DepthOrArraySize   = 1;
        desc.MipLevels          = 1;
        desc.Format             = DXGI_FORMAT_UNKNOWN;
        desc.SampleDesc.Count   = 1;
        desc.SampleDesc.Quality = 0;
        desc.Layout             = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        desc.Flags              = D3D12_RESOURCE_FLAG_NONE;
        return desc;
    }

    inline D3D12_RESOURCE_DESC Texture2DDesc(DXGI_FORMAT format, UINT64 width, UINT height,
                                             D3D12_RESOURCE_FLAGS flags)
    {
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension          = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Alignment          = 0;
        desc.Width              = width;
        desc.Height             = height;
        desc.DepthOrArraySize   = 1;
        desc.MipLevels          = 1;
        desc.Format             = format;
        desc.SampleDesc.Count   = 1;
        desc.SampleDesc.Quality = 0;
        desc.Layout             = D3D12_TEXTURE_LAYOUT_UNKNOWN;
        desc.Flags              = flags;
        return desc;
    }

    inline D3D12_RESOURCE_BARRIER TransitionBarrier(ID3D12Resource* resource,
                                                    D3D12_RESOURCE_STATES before,
                                                    D3D12_RESOURCE_STATES after)
    {
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Flags                  = D3D12_RESOURCE_BARRIER_FLAG_NONE;
        barrier.Transition.pResource   = resource;
        barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        barrier.Transition.StateBefore = before;
        barrier.Transition.StateAfter  = after;
        return barrier;
    }

    inline D3D12_RASTERIZER_DESC RasterizerDesc(D3D12_FILL_MODE fillMode, D3D12_CULL_MODE cullMode)
    {
        D3D12_RASTERIZER_DESC desc{};
        desc.FillMode              = fillMode;
        desc.CullMode              = cullMode;
        desc.FrontCounterClockwise = FALSE;
        desc.DepthBias             = D3D12_DEFAULT_DEPTH_BIAS;
        desc.DepthBiasClamp        = D3D12_DEFAULT_DEPTH_BIAS_CLAMP;
        desc.SlopeScaledDepthBias  = D3D12_DEFAULT_SLOPE_SCALED_DEPTH_BIAS;
        desc.DepthClipEnable       = TRUE;
        desc.MultisampleEnable     = FALSE;
        desc.AntialiasedLineEnable = FALSE;
        desc.ForcedSampleCount     = 0;
        desc.ConservativeRaster    = D3D12_CONSERVATIVE_RASTERIZATION_MODE_OFF;
        return desc;
    }

    enum class BlendMode
    {
        Opaque,   // 上書き
        Alpha,    // 半透明（src * a + dest * (1 - a)）
        Additive, // 加算（src * a + dest）: 光の表現に向く
    };

    inline D3D12_BLEND_DESC BlendDesc(BlendMode mode)
    {
        D3D12_BLEND_DESC desc{};
        desc.AlphaToCoverageEnable  = FALSE;
        desc.IndependentBlendEnable = FALSE;

        D3D12_RENDER_TARGET_BLEND_DESC& rt = desc.RenderTarget[0];
        rt.BlendEnable           = (mode != BlendMode::Opaque) ? TRUE : FALSE;
        rt.LogicOpEnable         = FALSE;
        rt.SrcBlend              = D3D12_BLEND_SRC_ALPHA;
        rt.DestBlend             = (mode == BlendMode::Additive) ? D3D12_BLEND_ONE : D3D12_BLEND_INV_SRC_ALPHA;
        rt.BlendOp               = D3D12_BLEND_OP_ADD;
        rt.SrcBlendAlpha         = D3D12_BLEND_ONE;
        rt.DestBlendAlpha        = D3D12_BLEND_INV_SRC_ALPHA;
        rt.BlendOpAlpha          = D3D12_BLEND_OP_ADD;
        rt.LogicOp               = D3D12_LOGIC_OP_NOOP;
        rt.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
        return desc;
    }

    inline D3D12_DEPTH_STENCIL_DESC DepthStencilDesc(bool depthTest, bool depthWrite)
    {
        D3D12_DEPTH_STENCIL_DESC desc{};
        desc.DepthEnable      = depthTest ? TRUE : FALSE;
        desc.DepthWriteMask   = depthWrite ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO;
        desc.DepthFunc        = D3D12_COMPARISON_FUNC_LESS_EQUAL;
        desc.StencilEnable    = FALSE;
        desc.StencilReadMask  = D3D12_DEFAULT_STENCIL_READ_MASK;
        desc.StencilWriteMask = D3D12_DEFAULT_STENCIL_WRITE_MASK;

        const D3D12_DEPTH_STENCILOP_DESC stencilOp = {
            D3D12_STENCIL_OP_KEEP, D3D12_STENCIL_OP_KEEP, D3D12_STENCIL_OP_KEEP, D3D12_COMPARISON_FUNC_ALWAYS
        };
        desc.FrontFace = stencilOp;
        desc.BackFace  = stencilOp;
        return desc;
    }
} // namespace dxutil
