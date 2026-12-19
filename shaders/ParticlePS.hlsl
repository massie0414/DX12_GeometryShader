// =============================================================================
// ParticlePS.hlsl : ピクセルシェーダー（粒子の見た目）
//   テクスチャを使わず、GS が渡す UV（-1〜1）から丸くぼやけた光の粒を作る。
// =============================================================================
#include "Common.hlsli"

float4 main(ParticlePSInput input) : SV_Target
{
    float r2      = dot(input.uv, input.uv); // 中心からの距離の 2 乗
    float falloff = saturate(1.0f - r2);     // 円の外側（四角形の角）は 0
    falloff *= falloff;                      // 中心ほど明るく、ふちは柔らかく

    // 加算合成（SrcBlend = SRC_ALPHA, DestBlend = ONE）で重ねる
    return float4(input.color.rgb, input.color.a * falloff);
}
