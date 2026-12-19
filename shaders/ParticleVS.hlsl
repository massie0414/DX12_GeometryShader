// =============================================================================
// ParticleVS.hlsl : 頂点シェーダー（GS を使う描画用）
//   粒子 1 個 = 頂点 1 個。位置を計算して、点のままジオメトリシェーダーへ渡す。
// =============================================================================
#include "Common.hlsli"

ParticleGSInput main(ParticleVSInput input)
{
    ParticleState s = SimulateParticle(input);

    ParticleGSInput output;
    output.position = s.position; // ワールド座標のまま渡す（射影変換は GS で行う）
    output.color    = s.color;
    output.size     = s.size;
    return output;
}
