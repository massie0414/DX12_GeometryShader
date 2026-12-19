// =============================================================================
// ParticleGS.hlsl : ジオメトリシェーダー（このサンプルの主役）
//
//   入力 : 点 1 個（= 粒子 1 個）
//   出力 : カメラの方を向いた四角形 1 枚
//          （4 頂点の三角形ストリップ = 三角形 2 枚）
//
//   ジオメトリシェーダー (GS) は、頂点シェーダーの後・ラスタライザーの前で動き、
//   「点・線・三角形」といったプリミティブ単位で処理する。
//   入力されたプリミティブから、新しいプリミティブを 0 個以上出力できる。
// =============================================================================
#include "Common.hlsli"

// 四角形の四隅。三角形ストリップとして出力する順番に並べている。
//
//   1 ------ 3      三角形ストリップ 0,1,2,3 から
//   |  \     |        三角形 (0,1,2) と (1,3,2) の 2 枚ができる
//   |    \   |
//   |      \ |
//   0 ------ 2
static const float2 kCorners[4] =
{
    float2(-1.0f, -1.0f), // 0 : 左下
    float2(-1.0f,  1.0f), // 1 : 左上
    float2( 1.0f, -1.0f), // 2 : 右下
    float2( 1.0f,  1.0f), // 3 : 右上
};

// [maxvertexcount(N)] : 1 回の GS 呼び出しで出力する頂点数の上限
[maxvertexcount(4)]
void main(
    point ParticleGSInput input[1],               // 入力プリミティブ = 点（要素数 1）
    inout TriangleStream<ParticlePSInput> stream) // 出力ストリーム = 三角形ストリップ
{
    ParticleGSInput p = input[0];

    // GS は「何も出力しない」こともできる。
    // 画面に映らないほど透明な粒子（加算しても 1/255 未満）はここで捨てて、
    // 無駄なピクセル処理を省く（カリング）。
    if (p.color.a < 1.0f / 255.0f)
    {
        return;
    }

    // カメラの「右」と「上」の方向に広げると、四角形は常にカメラの正面を向く。
    // （ビルボード。粒子の位置を中心に、カメラの画面と平行な四角形を作る）
    float  halfSize = 0.5f * p.size * gParticleScale;
    float3 right    = gCameraRight * halfSize;
    float3 up       = gCameraUp    * halfSize;

    [unroll]
    for (uint i = 0; i < 4; ++i)
    {
        float3 worldPos = p.position + right * kCorners[i].x + up * kCorners[i].y;

        ParticlePSInput v;
        v.position = mul(float4(worldPos, 1.0f), gViewProj); // ワールド → クリップ空間
        v.color    = p.color;
        v.uv       = kCorners[i];
        stream.Append(v); // 頂点を 1 つ出力する
    }

    // ストリップを閉じる。この後に Append した頂点は新しいストリップになる。
    // （GS の終わりでは自動的に閉じられるので、ここでは説明のために書いている）
    stream.RestartStrip();
}
