// =============================================================================
// Common.hlsli
//   各シェーダーで共有する定数バッファ・構造体・関数
// =============================================================================
#ifndef COMMON_HLSLI
#define COMMON_HLSLI

// -----------------------------------------------------------------------------
// 定数バッファ（C++ 側の SceneConstants 構造体と同じレイアウトにすること）
//   HLSL の定数バッファは 16 バイト単位でパッキングされるため、
//   float3 の直後に float を置いて 16 バイトにそろえている。
// -----------------------------------------------------------------------------
cbuffer SceneConstants : register(b0)
{
    float4x4 gViewProj;      // ビュー行列 × プロジェクション行列
    float3   gCameraRight;   // カメラの右方向（ワールド空間の単位ベクトル）
    float    gTime;          // 経過時間（秒）
    float3   gCameraUp;      // カメラの上方向（ワールド空間の単位ベクトル）
    float    gParticleScale; // 粒子サイズの倍率（キー操作で変更）
    float3   gGravity;       // 重力加速度
    float    gPadding0;
};

// -----------------------------------------------------------------------------
// 頂点バッファの 1 要素 = 粒子 1 個（= 点 1 個）
// -----------------------------------------------------------------------------
struct ParticleVSInput
{
    float3 position : POSITION; // 発射位置
    float3 velocity : VELOCITY; // 初速度
    float4 color    : COLOR;    // 基本色
    float  phase    : PHASE;    // 寿命サイクルの開始位置（0〜1）
    float  lifetime : LIFETIME; // 寿命（秒）
    float  size     : SIZE;     // 大きさ（ワールド単位）
};

// VS → GS : この時点ではまだ「点」。
// スクリーン上の位置 (SV_Position) は、GS が四角形の頂点ごとに計算する。
struct ParticleGSInput
{
    float3 position : POSITION; // ワールド座標
    float4 color    : COLOR;
    float  size     : SIZE;
};

// GS → PS : GS が作った四角形の各頂点
struct ParticlePSInput
{
    float4 position : SV_Position; // クリップ空間座標
    float4 color    : COLOR;
    float2 uv       : TEXCOORD0;   // 四角形の中での位置（-1〜1）
};

// GS を使わない描画（比較用の点・グリッド線）: VS → PS
struct ColorPSInput
{
    float4 position : SV_Position;
    float4 color    : COLOR;
};

// -----------------------------------------------------------------------------
// 時刻 gTime における粒子の状態を計算する。
// 粒子ごとの状態を GPU に保存せず、初期値と時刻だけから計算する
// 「ステートレス」なパーティクル。
// -----------------------------------------------------------------------------
struct ParticleState
{
    float3 position;
    float4 color;
    float  size;
};

ParticleState SimulateParticle(ParticleVSInput input)
{
    // 寿命の中での経過時間（寿命が尽きるたびに 0 に戻り、繰り返し噴き出す）
    float age = fmod(gTime + input.phase * input.lifetime, input.lifetime);
    float t   = age / input.lifetime; // 0〜1 に正規化した年齢

    ParticleState s;

    // 等加速度運動 : p = p0 + v0 * t + 1/2 * g * t^2
    s.position = input.position + input.velocity * age + 0.5f * gGravity * age * age;

    // 生まれた直後は白く光り、だんだん本来の色になり、最後はフェードアウトする
    float fadeIn  = saturate(t * 10.0f);
    float fadeOut = 1.0f - smoothstep(0.6f, 1.0f, t);
    s.color.rgb = lerp(float3(1.0f, 1.0f, 1.0f), input.color.rgb, saturate(t * 6.0f));
    s.color.a   = input.color.a * fadeIn * fadeOut;

    // 時間とともに少しずつ小さくなる
    s.size = input.size * lerp(1.0f, 0.4f, t);

    return s;
}

#endif // COMMON_HLSLI
