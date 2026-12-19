// =============================================================================
// PointVS.hlsl : 頂点シェーダー（比較用 : GS を使わない描画）
//   GS がないと、点はそのままラスタライズされて「1 ピクセルの点」にしかならない。
// =============================================================================
#include "Common.hlsli"

ColorPSInput main(ParticleVSInput input)
{
    ParticleState s = SimulateParticle(input);

    ColorPSInput output;
    output.position = mul(float4(s.position, 1.0f), gViewProj);
    output.color    = s.color;
    return output;
}
