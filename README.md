# DX12_GeometryShader

DirectX 12 で **ジオメトリシェーダー (Geometry Shader, GS)** を使うサンプルプログラムです。

粒子 1 個を「点」1 つとして GPU に送り、ジオメトリシェーダーで **カメラの方を向いた四角形（ビルボード）** に展開して描画します。
虹色の噴水のようなパーティクルが、地面のグリッドの上で噴き上がります。

![ジオメトリシェーダーで描画したパーティクル](docs/images/gs_on.png)

| ワイヤーフレーム表示（粒子 64 個） | ジオメトリシェーダーを OFF にした場合 |
| --- | --- |
| ![GS が作った四角形（三角形 2 枚）](docs/images/wireframe.png) | ![GS なしでは 1 ピクセルの点になる](docs/images/gs_off.png) |
| 点 1 個ごとに、カメラを向いた四角形（三角形 2 枚）が作られている | GS がないと、点はそのまま 1 ピクセルで描かれるだけ |

## ジオメトリシェーダーとは

ジオメトリシェーダーは、頂点シェーダーの後・ラスタライザーの前で動くシェーダーです。

```
入力アセンブラー → 頂点シェーダー → (ハル / ドメインシェーダー) → ★ジオメトリシェーダー → ラスタライザー → ピクセルシェーダー → 出力マージャー
```

- 頂点 1 個ずつではなく、**点・線・三角形といったプリミティブ（図形）単位** で入力を受け取ります。
- 入力をもとに、**新しいプリミティブを 0 個以上出力** できます（増やす・形を変える・捨てる）。

このサンプルでは次のように使っています。

```
CPU から GPU へ            頂点シェーダー               ジオメトリシェーダー             ピクセルシェーダー
粒子 1 個 = 頂点 1 個  →  時刻から位置・色・大きさ  →  点 1 個から、カメラを    →  UV から丸くぼかした
（点リストで描画）         を計算（まだ「点」のまま）     向いた四角形（4 頂点）を出力    光の粒を描く
```

## 動作環境

- Windows 10 / 11（64 ビット）
- DirectX 12 対応の GPU（使えない場合は、ソフトウェア実装の WARP で動作します）
- Visual Studio 2026
  - ワークロード「C++ によるデスクトップ開発」
  - プラットフォーム ツールセット **v145**
  - Windows SDK（10.0.26100.0 で動作確認）

外部ライブラリは使っていません（`d3dx12.h` なども不要です）。

## ビルドと実行

1. `DX12_GeometryShader.sln` を Visual Studio 2026 で開きます。
2. ソリューション構成 `Debug` または `Release`、プラットフォーム `x64` を選びます。
3. `F5`（デバッグ実行）または `Ctrl+F5`（デバッグなしで実行）で起動します。

コマンドラインでビルドする場合は、スタートメニューの「Developer PowerShell for VS」（Visual Studio 2026）で、このフォルダーに移動してから次を実行します。

```powershell
msbuild DX12_GeometryShader.sln -p:Configuration=Release -p:Platform=x64
```

実行ファイルは `bin\x64\<構成>\DX12_GeometryShader.exe` に出力されます。
HLSL はビルド時に fxc（シェーダーモデル 5.1）でコンパイルされて exe に埋め込まれるので、実行時に `.hlsl` ファイルは必要ありません。

GPU の代わりに WARP（ソフトウェアラスタライザー）で動かすときは、`--warp` を付けて起動します。

```powershell
.\bin\x64\Release\DX12_GeometryShader.exe --warp
```

> Visual Studio 2022 で開く場合は、プロジェクトのプロパティで「プラットフォーム ツールセット」を v143 に変更してください。

## 操作方法

| 操作 | 内容 |
| --- | --- |
| マウス左ドラッグ | カメラを回す |
| マウスホイール | ズーム |
| `G` | ジオメトリシェーダーの ON / OFF（OFF だと 1 ピクセルの点になる） |
| `W` | ワイヤーフレーム表示（GS が作った三角形の輪郭を重ねて表示） |
| `↑` / `↓` | 粒子の数を 2 倍 / 半分にする（1 〜 262,144 個） |
| `←` / `→` | 粒子のサイズを変える |
| `Space` | 一時停止 / 再開 |
| `A` | カメラの自動回転 ON / OFF |
| `R` | カメラと粒子サイズをリセット |
| `F1` | 操作方法を表示 |
| `Esc` | 終了 |

タイトルバーに、粒子の数・GS の ON / OFF・FPS などの状態が表示されます。

`↓` で粒子を数十個まで減らしてから `W` を押すと、1 つの点が「カメラの方を向いた四角形 = 三角形 2 枚」になっている様子がよく分かります。
カメラを回しても、四角形は常にこちらを向き続けます。

## コードの見どころ

### 1. ジオメトリシェーダー本体 — [`shaders/ParticleGS.hlsl`](shaders/ParticleGS.hlsl)

```hlsl
[maxvertexcount(4)]                                    // 1 回の呼び出しで出力する頂点数の上限
void main(point ParticleGSInput input[1],               // 入力 : 点 1 個
          inout TriangleStream<ParticlePSInput> stream) // 出力 : 三角形ストリップ
{
    ParticleGSInput p = input[0];

    // 見えない粒子は何も出力しない（0 個出力 = カリング）
    if (p.color.a < 1.0f / 255.0f)
    {
        return;
    }

    // カメラの「右」と「上」の方向に広げると、四角形は常にカメラの正面を向く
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
    stream.RestartStrip();
}
```

- `point ParticleGSInput input[1]` … 入力プリミティブの種類（`point` / `line` / `triangle` など）と、その頂点数を指定します。
- `TriangleStream<T>` … 出力の種類（`PointStream` / `LineStream` / `TriangleStream`）。`Append()` で頂点を 1 つずつ出力します。
- `[maxvertexcount(4)]` … 出力する頂点数の上限です。1 回の呼び出しで出力できるデータは、合計 1024 スカラーまでです。
- カメラの右方向・上方向のベクトル（`gCameraRight` / `gCameraUp`）は、C++ 側（`ParticleApp::Update`）でビュー行列と同じ求め方で計算し、定数バッファで渡しています。

### 2. パイプラインステートに GS を設定する — [`src/ParticleApp.cpp`](src/ParticleApp.cpp)（`CreatePipelineStates`）

```cpp
desc.VS                    = dxutil::ShaderBytecode(g_ParticleVS);
desc.GS                    = dxutil::ShaderBytecode(g_ParticleGS); // ★ ジオメトリシェーダーを設定する
desc.PS                    = dxutil::ShaderBytecode(g_ParticlePS);
desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT;   // ★ 入力アセンブラーに渡すのは「点」
```

`PrimitiveTopologyType` は、パイプラインに **入力** するプリミティブの種類（ここでは点）です。GS が **出力** する三角形とは別物です。

### 3. 点として描画する — [`src/ParticleApp.cpp`](src/ParticleApp.cpp)（`Render`）

```cpp
m_commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_POINTLIST);
m_commandList->IASetVertexBuffers(0, 1, &m_particleVBV);
m_commandList->SetPipelineState(m_particlePSO.Get());
m_commandList->DrawInstanced(m_particleCount, 1, 0, 0); // 粒子の数 = 頂点の数
```

CPU から送るのは、1 粒子につき 1 頂点だけです。四角形の 4 頂点は、GPU 上で GS が作ります。

### 4. ルートシグネチャ — [`src/ParticleApp.cpp`](src/ParticleApp.cpp)（`CreateRootSignature`）

GS でも定数バッファ（ビュー × プロジェクション行列やカメラの向き）を読むので、ルートパラメーターの `ShaderVisibility` を `D3D12_SHADER_VISIBILITY_ALL` にしています。
`D3D12_ROOT_SIGNATURE_FLAG_DENY_GEOMETRY_SHADER_ROOT_ACCESS` を付けると、GS から定数バッファが読めなくなるので注意してください。

## ファイル構成

```
DX12_GeometryShader.sln          ソリューション（Visual Studio 2026）
DX12_GeometryShader.vcxproj      プロジェクト（HLSL のビルド設定を含む）
src/
  main.cpp                       エントリーポイント、ウィンドウ、メッセージループ
  ParticleApp.h / .cpp           Direct3D 12 の初期化と描画（パイプライン、バッファ、同期、入力）
  D3D12Util.h                    D3D12 の構造体を作る小さなヘルパー
shaders/
  Common.hlsli                   定数バッファ・構造体・粒子のシミュレーション（共通）
  ParticleVS.hlsl                頂点シェーダー（点のまま GS へ渡す）
  ParticleGS.hlsl                ★ ジオメトリシェーダー（点 → カメラを向いた四角形）
  ParticlePS.hlsl                ピクセルシェーダー（丸くぼかした光の粒）
  WireframePS.hlsl               ワイヤーフレーム表示用のピクセルシェーダー
  PointVS.hlsl                   比較用 : GS を使わない頂点シェーダー
  GridVS.hlsl / ColorPS.hlsl     地面のグリッド線・単色の描画
docs/images/                     README 用のスクリーンショット
```

## 実装メモ

- **ステートレスなパーティクル** : 粒子の状態を GPU に保存せず、頂点シェーダーで「初速度・寿命・経過時間」から位置を計算します（`Common.hlsli` の `SimulateParticle`）。頂点バッファは起動時に一度だけ作り、DEFAULT ヒープ（GPU 専用メモリ）に転送します。
- **描画** : 粒子は加算合成です。深度テストは行いますが、深度は書き込みません（半透明の粒子どうしで隠し合わないようにするため）。
- **シェーダーのビルド** : `.vcxproj` の `FxCompile` で `.hlsl` を `obj\...\CompiledShaders\*.h`（バイト配列）に出力し、`ParticleApp.cpp` から `#include` しています。
- **CPU と GPU の同期** : バックバッファ 2 枚のダブルバッファリングです。コマンドアロケーターと定数バッファの区画をフレームごとに持ち、フェンスで GPU の完了を待ってから再利用します。
- **デバッグ** : Debug ビルドでは D3D12 デバッグレイヤーが有効になり、API の誤った使い方が Visual Studio の出力ウィンドウに表示されます（デバッガーで実行中は、エラーの場所で停止します）。

## ジオメトリシェーダーを使うときの注意

ジオメトリシェーダーは柔軟ですが、GPU によっては出力が増えるほど遅くなりやすい機能です。
大量の粒子を描く実用的な場面では、インスタンシング（頂点シェーダーで `SV_VertexID` から四隅を作る）やメッシュシェーダーの方が速いことも多いので、用途に合わせて使い分けてください。
このサンプルは、ジオメトリシェーダーの仕組みを理解するためのものです。
