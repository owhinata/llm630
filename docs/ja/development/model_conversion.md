# モデルの変換

PyTorch のモデルを、NPU 用の `.axmodel` に変換します。Axera のコンパイラー Pulsar2 を使います。PC に要るのは Docker だけです。

```mermaid
flowchart LR
  PT["PyTorch のモデル<br>（.pt）"] --> EX["export_yolo.py<br>ONNX に書き出す"]
  EX --> P2["Pulsar2<br>8 ビットにして、NPU 用にコンパイル"]
  IMG["見本の画像<br>（COCO128 の 64 枚、または自分の画像）"] --> P2
  P2 --> AX["models/out/名前.axmodel<br>名前.axmodel.names"]
  AX --> APP["camera_detect、webrtc_detect<br>（-DMODEL=...）"]
```

## 変換する

```bash
models/build.sh fetch     # 1 回だけ: コンパイラー（1.1 GB）、YOLO26n、YOLO11n、画像、書き出し用のコンテナ
models/build.sh yolo models/dl/yolo26n.pt 480    # models/out/yolo26n-480-npu2.axmodel
models/build.sh yolo my.pt 320    # 自分で学習した YOLO26 か YOLO11 を、320x320 で
```

変換は 1 回で約 1 分です。2 つの段階があり、それぞれネットワークのないコンテナの中で動きます。

1. `export_yolo.py` が、PyTorch のモデル（`.pt`）を ONNX に書き出します。枠を取り出す部分は含めません。コンテナには PyTorch、Ultralytics、OpenCV が入っています。
2. Pulsar2 が、数値を 8 ビットにして、NPU 用にコンパイルします。数値の範囲を決めるために、見本の画像を使います。

結果の隣に、クラスの名前を書いた `.axmodel.names` ができます。アプリはこれも読みます。

### 引数と環境変数

```
models/build.sh yolo [モデル.pt] [大きさ] [NPU1|NPU2]
```

| | 既定 | 意味 |
|---|---|---|
| モデル | 公式の YOLO26n | YOLO26 か YOLO11 の、検出のモデル |
| 大きさ | 640 | 入力の 1 辺の画素数 |
| `NPU2` / `NPU1` | `NPU2` | NPU の全体を使うか、半分を使うか。このリポジトリのアプリは `NPU2` |
| `IMAGES=画像.zip` | COCO128 の 64 枚 | 範囲を決めるための見本の画像 |
| `CALIBRATION=KL` など | `MinMax` | 範囲の決め方。`KL`、`MSE`、`Percentile` |

## アプリで使う

最初の `cmake` に `-DMODEL` を付けます。

```bash
source apps/llm630.sh
llm630 cmake -G Ninja -S apps/webrtc_detect -B build/webrtc_detect -DMODEL=models/out/yolo26n-640-npu2.axmodel
llm630 cmake --build build/webrtc_detect --target run
```

アプリは、どんなクラスの YOLO26 と YOLO11 の検出モデルでも読めます。

## 結果

### YOLO26

2026-12-20 に、6.18 のカーネルのボードで、COCO val2017 の最初の 500 枚を使って測りました。

| モデル | 検出 | mAP50-95 | 変換の前 |
|---|---|---|---|
| `yolo26n-320-npu2` | 3.1 ms | 29.9 | 32.0 |
| `yolo26n-480-npu2` | 5.7 ms | 37.5 | 39.5 |
| `yolo26n-640-npu2` | 10.8 ms | 40.8 | 43.8 |
| `yolo26s-480-npu2` | 11.0 ms | 45.0 | 47.0 |
| `yolo26s-640-npu2` | 21.0 ms | 47.1 | 49.7 |

- 「検出」には、CPU で枠を取り出す時間を含みます。
- 変換すると、mAP は 2〜3 下がります。
- `yolo26s.pt` は、`yolo26n.pt` と[同じ場所](https://github.com/ultralytics/assets/releases/tag/v8.4.0)にあります。`fetch` は取得しません。

### 範囲の決め方

Pulsar2 は、見本の画像から、テンソルごとに 8 ビットの数値の範囲を決めます。`CALIBRATION` で、その決め方を選びます。

| 値 | 決め方 |
|---|---|
| `MinMax`（既定） | 現れた値をすべて含める |
| `Percentile` | めったに現れない値を外す |
| `MSE` | 誤差が最も小さくなるようにする |
| `KL` | 分布の形を保つ |

2026-12-21 に、ボードで mAP50-95 を比べました。公式のモデルは COCO、頭の検出モデルは頭の画像の、それぞれ 500 枚です。

| モデル | MinMax | KL |
|---|---|---|
| `yolo26n-480-npu2` | **37.5** | 34.6 |
| `yolo26n-640-npu2` | **40.8** | 38.7 |
| `yolo26s-480-npu2` | **45.0** | 42.1 |
| `yolo26s-640-npu2` | **47.1** | 41.9 |
| 頭の検出、YOLO26n、480 | 42.3 | **43.8** |
| 頭の検出、YOLO26s、480 | 40.3 | **43.7** |
| 頭の検出、YOLO26s、640 | 41.8 | **44.6** |

KL は頭の検出モデルではよく、COCO の 80 クラスでは悪くなります。そのため、既定は MinMax のままです。速度は変わりません。自分のモデルでは、両方を試して比べてください。

### YOLO11n

2026-12-20 に、公式のモデルで測りました。

| モデル | NPU の時間 | mAP50 | 変換の前 |
|---|---|---|---|
| ボードに入っているもの、320x320 | 1.53 ms | 0.503 | 0.517 |
| `yolo11n-320-npu2` | 1.56 ms | 0.516 | 0.517 |
| `yolo11n-640-npu2` | 7.06 ms | 0.612 | 0.652 |

mAP は、COCO128 のうち変換に使わなかった 64 枚で測った値です。枚数が少なく、YOLO11n の学習に使われた画像でもあるので、比べるためだけに使ってください。

## 知っておくこと

- `NPU1` は NPU の半分を使います。YOLO11n では 2.48 ms（320）と 11.7 ms（640）でした。
- YOLO26 には 2 つのヘッドがあります。変換では、1 つの物体に 1 つの枠を出すほうを使います。ただし、このヘッドも、同じ物体に 2 つの枠を出すことがあります。`camera_detect` と `webrtc_detect` は、同じクラスで重なり（IoU）が 0.6 を超える枠のうち、点数の低いほうを除きます。変換したモデルの出力から自分で枠を取り出すときも、同じ処理を入れてください。
- ほかの種類のモデルには、それぞれの書き出しと設定が要ります。Pulsar2 そのものは、NPU が対応する演算だけでできた ONNX なら受け付けます。AX630C には `--target_hardware AX620E` を指定します。
- Pulsar2 は、コンテナの中で root で動かす必要があります。そうしないと、ライセンスを見つけられません（`H0007`）。
- YOLO26、YOLO11 と、その重みは AGPL-3.0 ライセンスです。
