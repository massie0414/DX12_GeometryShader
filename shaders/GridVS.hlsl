// =============================================================================
// GridVS.hlsl : 地面のグリッド線を描く頂点シェーダー
// =============================================================================
#include "Common.hlsli"

struct GridVSInput
{
    float3 position : POSITION;
    float4 color    : COLOR;
};

ColorPSInput main(GridVSInput input)
{
    ColorPSInput output;
    output.position = mul(float4(input.position, 1.0f), gViewProj);
    output.color    = input.color;
    return output;
}
