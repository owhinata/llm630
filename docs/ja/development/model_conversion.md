# モデルの変換

PyTorch のモデル（YOLO26、YOLO11）と ONNX のモデルを、NPU 用の `.axmodel` に変換する手順を説明します。ONNX のモデルの手順は、[ONNX のモデルを変換する（ONNX Runtime 用）](#onnx-のモデルを変換するonnx-runtime-用)にあります。変換には、Axera のコンパイラー Pulsar2 を使います。エクスポートと変換は Docker コンテナの中で実行するので、PC に PyTorch や Pulsar2 をインストールする必要はありません。`models/build.sh` は、PC の Docker、`curl`、`sha256sum` を使います。

```mermaid
flowchart LR
  PT["PyTorch のモデル<br>（.pt）"] --> EX["export_yolo.py<br>ONNX にエクスポート"]
  EX --> P2["Pulsar2<br>8 ビットに量子化し、NPU 用にコンパイル"]
  IMG["キャリブレーション用画像<br>（COCO128 の 64 枚、または自分の画像）"] --> P2
  P2 --> AX["models/out/名前.axmodel<br>名前.axmodel.names"]
  AX --> APP["camera_detect、webrtc_detect<br>（-DMODEL=...）"]
```

## 変換する

Ultralytics が公開している学習済みの YOLO26n を、480 × 480 で変換する例です。`fetch` は、最初に 1 回だけ実行します。

```bash
models/build.sh fetch     # 1 回だけ: コンパイラー（1.1 GB）、YOLO26n、YOLO11n、キャリブレーション用画像、エクスポート用のコンテナ
models/build.sh yolo models/dl/yolo26n.pt 480    # models/out/yolo26n-480-npu2.axmodel
```

自分で学習した YOLO26 または YOLO11 のモデルを変換するときは、モデルのファイルと入力サイズを指定します。次の例は、`my.pt` を 320 × 320 で変換します。

```bash
models/build.sh yolo my.pt 320    # models/out/my-320-npu2.axmodel
```

測定では、1 回の変換に約 1 分かかりました。変換には 2 つのステージがあります。どちらのステージも、ネットワークを無効にしたコンテナの中で実行します。

1. `export_yolo.py` が、PyTorch のモデル（`.pt`）を ONNX にエクスポートします。検出枠（バウンディングボックス）をデコードする後処理は、ONNX に含めません。このコンテナには、PyTorch、Ultralytics、OpenCV がインストールされています。
2. Pulsar2 が、モデルを 8 ビットに量子化し、NPU 用にコンパイルします。キャリブレーション（量子化の数値範囲を決める処理）には、キャリブレーション用画像を使います。

変換後のモデルと同じディレクトリに、クラス名を書いた `.axmodel.names` も生成されます。アプリは、このファイルからクラス名を読み込みます。

### 引数と環境変数

```
models/build.sh yolo [モデル.pt] [入力サイズ] [NPU1|NPU2]
```

| 引数、環境変数 | 既定値 | 意味 |
|---|---|---|
| モデル | 公式の YOLO26n | YOLO26 または YOLO11 の物体検出モデル |
| 入力サイズ | 640 | 入力の 1 辺の画素数。32 の倍数 |
| `NPU2` / `NPU1` | `NPU2` | NPU の全体を使うか（`NPU2`）、半分を使うか（`NPU1`）。このリポジトリのアプリは `NPU2` を使う |
| `IMAGES=画像.zip` | COCO128 の 64 枚 | キャリブレーション用画像 |
| `CALIBRATION=KL` など | `MinMax` | [キャリブレーション方式](#キャリブレーション方式)。`KL`、`MSE`、`Percentile` も指定できる |

## アプリで使う

変換したモデルは、アプリの `cmake` に `-DMODEL` を付けて指定します。`MODEL` は CMake のキャッシュ変数です。ビルドディレクトリがすでにある場合も、次のコマンドでモデルを変更できます。`-DMODEL` の説明は、[アプリのビルドと実行](app_basics.md)にあります。

```bash
source apps/llm630.sh
llm630 cmake -G Ninja -S apps/webrtc_detect -B build/webrtc_detect -DMODEL=models/out/yolo26n-480-npu2.axmodel
llm630 cmake --build build/webrtc_detect --target run
```

`camera_detect` と `webrtc_detect` は、YOLO26 と YOLO11 の物体検出モデルであれば、クラスの数や名前が違うモデルも使えます。

## ONNX のモデルを変換する（ONNX Runtime 用）

`models/build.sh onnx` は、画像 1 枚を入力とする ONNX のモデルを Pulsar2 でコンパイルし、次の 2 つのファイルを出力します。先に `models/build.sh fetch` を実行しておきます。

- `models/out/MODEL-npu2.axmodel`: NPU 用にコンパイルしたモデル
- `models/out/MODEL-npu2.onnx`: `EPContext` ノードで上の `.axmodel` を参照する ONNX。ONNX Runtime は、[onnxruntime_benchmark](onnxruntime_benchmark.md) の execution provider を使って、このファイルを NPU で実行します。`.axmodel` は、このファイルと同じディレクトリに置きます。

コンパイル後のモデルの入力は、uint8、高さ × 幅 × 3、RGB です。元のモデルが期待する正規化と色の順は、オプションで指定します。

変換できるのは、入力が次の表のどちらかの形式のモデルです。どちらの形式でも、バッチサイズは 1 です（バッチサイズが動的なモデルは、1 に固定します）。入力の高さと幅が動的なモデルでは、`--size` で入力サイズを指定します。これ以外の入力のモデルは、エラーになります。

| 元のモデルの入力 | NPU で実行する範囲 | 指定方法 |
|---|---|---|
| float、1 × 3 × 高さ × 幅（NCHW）。`--mean` と `--std` で正規化した画像 | モデルの全体 | `--start` と `--end` を指定しない |
| uint8、1 × 高さ × 幅 × 3（NHWC）。正規化する前の画像 | `--start` から `--end` までの範囲 | `--start` と `--end` を指定する |

```
models/build.sh onnx MODEL.onnx [NPU1|NPU2] [オプション]
```

| オプション、環境変数 | 既定値 | 意味 |
|---|---|---|
| `NPU2` / `NPU1` | `NPU2` | NPU の全体を使うか（`NPU2`）、半分を使うか（`NPU1`） |
| `--format RGB` / `--format BGR` | `RGB` | 元のモデルが期待する色の順 |
| `--mean R G B` | `0 0 0` | 元のモデルが期待する平均値（0〜255 の画素値から引く値） |
| `--std R G B` | `255 255 255` | 元のモデルが期待する標準偏差（平均値を引いた結果を割る値） |
| `--start TENSOR` | なし | このテンソルから `--end` までの範囲だけを NPU で実行する。`--end` と一緒に指定する |
| `--end TENSOR...` | なし | これらのテンソルより後の部分を、CPU で実行する部分として残す |
| `--size 高さ 幅` | なし | 入力サイズ。元のモデルの入力の高さと幅が動的なときに指定する。入力サイズが固定のモデルに、異なる値を指定するとエラーになる |
| `IMAGES=画像.zip` | COCO128 の 64 枚 | キャリブレーション用画像 |
| `CALIBRATION=KL` など | `MinMax` | [キャリブレーション方式](#キャリブレーション方式) |

次の 3 つは、正規化だけを指定する例、BGR を期待するモデルの例、範囲を指定する検出モデルの例です。

```bash
# float、1 × 3 × 224 × 224、(画像 - mean) / std: モデルの全体を NPU で実行する
models/build.sh onnx mobilenetv2_100_Opset17.onnx --mean 123.675 116.28 103.53 --std 58.395 57.12 57.375
# BGR を期待し、平均値だけを引くモデル（Caffe のモデル）
models/build.sh onnx inception-v1-12.onnx --format BGR --mean 123 117 104 --std 1 1 1
# 画像そのものを入力とする検出モデル: 2 つのテンソルの間のネットワークだけを NPU で実行する
models/build.sh onnx ssd_mobilenet_v1_12.onnx --mean 127.5 127.5 127.5 --std 127.5 127.5 127.5 \
    --size 300 300 --start Preprocessor/sub:0 --end concat:0 concat_1:0
```

`--start` と `--end` を指定すると、`--end` より後の部分は、出力する ONNX にそのまま残り、CPU で実行されます。`--start` より前の部分（画像を正規化する処理）は ONNX から除かれ、コンパイル後のモデルが同じ処理を行います。スクリプトは、次の 3 点を検証します。

- `--start` より前の部分の処理が、`--mean`、`--std`、`--format` の指定と一致すること
- CPU に残す部分の出力が、元のモデルの出力と一致すること
- CPU に残す部分が参照するテンソルのうち、分割後に供給元がなくなるもの（`--start` より前の部分のテンソルと、NPU で実行する部分の内部のテンソル）は、その値が画像の値に依存しないこと。検査するのは、これらのテンソルだけです。`--end` で指定したテンソルは、推論のたびに execution provider から CPU に残す部分へ渡されるので、画像の値に依存していても問題ありません。スクリプトは、グラフの依存関係をたどって判定します（[changing](https://github.com/owhinata/llm630/blob/23e2af106d49d5d5d687ca41e7c3693aafe13ae1/models/convert_onnx.py#L443-L485)）。依存しない値（入力の形状だけで決まる値など）は、定数として ONNX に残します。依存する可能性がある値は、定数にせず、エラーで終了します

### スクリプトが行う書き換え

[`convert_onnx.py`](https://github.com/owhinata/llm630/blob/23e2af106d49d5d5d687ca41e7c3693aafe13ae1/models/convert_onnx.py) は、コンパイルの前に、モデルの次の 3 か所を、同じ結果になる形に書き換えます。

| 対象 | 書き換え | 理由 |
|---|---|---|
| `LRN` | `Mul`、`Conv`、2 個の `Sqrt`、`Mul`、`Div` に分解し、その範囲を 16 ビットに量子化する。`beta` が 0.75 のときだけ対応する | Pulsar2 は `LRN` に対応していない。測定では、この範囲を 8 ビットに量子化した Inception v1 は、誤った結果を出力した |
| パディングを平均に含めない `AveragePool` | パディングを含める `AveragePool` と定数の `Mul`、または `GlobalAveragePool` にする。`dilations`、`ceil_mode`、`auto_pad` を使うノードは、書き換えない | Pulsar2 は、元の形の `AveragePool` を CPU 用にコンパイルする |
| 最初の `Conv`（`--format BGR` のとき） | 重みのチャンネルの順を入れ替え、RGB を入力とするモデルにする | Pulsar2 は、コンパイル後のモデルの色の順を変更しない |

`models/build.sh test` は、テスト（[test_convert_onnx.py](https://github.com/owhinata/llm630/blob/23e2af106d49d5d5d687ca41e7c3693aafe13ae1/models/test_convert_onnx.py)）が生成する小さなモデルで、これらの書き換えと、`--start` と `--end` による分割を検証します。先に `models/build.sh fetch` を実行しておきます（テストは、`fetch` がビルドするコンテナの中で実行します）。Pulsar2 とボードは使いません。

### onnxruntime_benchmark のモデルを変換する

`models/build.sh benchmark` は、[onnxruntime_benchmark](onnxruntime_benchmark.md#モデル) が使う 6 個のモデルを変換します。float の ONNX のモデル 5 個（合計 259 MB）と、Coral の顔検出モデル（TensorFlow Lite）をダウンロードし、顔検出モデルを `tflite` で ONNX に変換した後、6 個のモデルを、それぞれのオプションを付けた `onnx` で変換します。

```bash
models/build.sh benchmark
```

### TensorFlow Lite から ONNX に変換する

`models/build.sh tflite` は、[tf2onnx](https://github.com/onnx/tensorflow-onnx) を使って、TensorFlow Lite のモデルを float の ONNX に変換します。8 ビットに量子化されたモデルも、float の ONNX になります。初回の実行時に、TensorFlow を含むコンテナ（1.7 GB）をビルドします。

```bash
models/build.sh tflite [MODEL.tflite]    # models/out/MODEL.onnx
```

モデルを指定しないときは、Coral の顔検出モデル（`ssd_mobilenet_v2_face_quant_postprocess.tflite`）をダウンロードして変換します。検出モデルの後処理は、ONNX の `NonMaxSuppression` になります。この処理は TensorFlow Lite の後処理と完全には同じではありません。変換後のモデルが元のモデルと同じ顔を検出するかは、未確認です。

## 測定結果

### YOLO26

2026-12-20 に、6.18 のカーネルで起動したボード上で、COCO val2017 の最初の 500 枚を使って測定しました。

| モデル | 検出処理時間 | mAP50-95（%） | 量子化前（浮動小数点）の mAP50-95（%） |
|---|---|---|---|
| `yolo26n-320-npu2` | 3.1 ms | 29.9 | 32.0 |
| `yolo26n-480-npu2` | 5.7 ms | 37.5 | 39.5 |
| `yolo26n-640-npu2` | 10.8 ms | 40.8 | 43.8 |
| `yolo26s-480-npu2` | 11.0 ms | 45.0 | 47.0 |
| `yolo26s-640-npu2` | 21.0 ms | 47.1 | 49.7 |

- 検出処理時間は、NPU の推論時間と、CPU での後処理（検出枠のデコード）の時間の合計です。
- 量子化によって、mAP50-95 は 2〜3 ポイント下がりました。
- この表の mAP50-95 は、アプリが[重複検出](../technical/yolo26_double_boxes.md)（同じ物体に 2 つの検出枠が出ること）を除く処理を入れる前に測定したものです。この処理を入れた後の `yolo26s-640-npu2` の mAP50-95 は、46.9 でした（2026-12-22）。
- `yolo26s.pt` は、`yolo26n.pt` と[同じ場所](https://github.com/ultralytics/assets/releases/tag/v8.4.0)で公開されています。`fetch` は `yolo26s.pt` をダウンロードしません。

### キャリブレーション方式

Pulsar2 は、キャリブレーション用画像を使って、テンソルごとに量子化の数値範囲を決めます。キャリブレーション方式（数値範囲の決め方）は、環境変数 `CALIBRATION` で選びます。

| 値 | 数値範囲の決め方 |
|---|---|
| `MinMax`（既定） | 観測した値の最小値から最大値までを範囲にする |
| `Percentile` | 出現頻度の低い外れ値を範囲から除く |
| `MSE` | 量子化による平均二乗誤差が最小になる範囲にする |
| `KL` | 量子化の前後で、値の分布の差（KL ダイバージェンス）が最小になる範囲にする |

2026-12-21 に、ボード上で mAP50-95 を測定して比較しました。評価用画像は、モデルごとに 500 枚です。公式のモデルには COCO の画像、[頭部検出モデル](head_detector.md)には頭部の画像を使いました。

| モデル | MinMax での mAP50-95（%） | KL での mAP50-95（%） |
|---|---|---|
| `yolo26n-480-npu2` | **37.5** | 34.6 |
| `yolo26n-640-npu2` | **40.8** | 38.7 |
| `yolo26s-480-npu2` | **45.0** | 42.1 |
| `yolo26s-640-npu2` | **47.1** | 41.9 |
| 頭部検出モデル（YOLO26n、480 × 480） | 42.3 | **43.8** |
| 頭部検出モデル（YOLO26s、480 × 480） | 40.3 | **43.7** |
| 頭部検出モデル（YOLO26s、640 × 640） | 41.8 | **44.6** |

太字は、2 つの方式のうち、mAP50-95 が高いほうの値です。KL では、頭部検出モデルの mAP50-95 は上がり、COCO の 80 クラスのモデルの mAP50-95 は下がりました。そのため、既定は MinMax にしています。キャリブレーション方式を変えても、検出処理時間は変わりません。自分で学習したモデルでは、両方の方式で変換して、精度を比べてください。

### YOLO11n

2026-12-20 に、公式のモデルで測定しました。

| モデル | NPU の推論時間 | mAP50（%） | 量子化前（浮動小数点）の mAP50（%） |
|---|---|---|---|
| 出荷時のシステムに含まれるモデル、320 × 320 | 1.53 ms | 50.3 | 51.7 |
| `yolo11n-320-npu2` | 1.56 ms | 51.6 | 51.7 |
| `yolo11n-640-npu2` | 7.06 ms | 61.2 | 65.2 |

NPU の推論時間は、NPU でモデルを実行する時間です。CPU での後処理の時間は含みません。

mAP50 は、COCO128 のうち、キャリブレーションに使わなかった 64 枚で測定した値です。枚数が少なく、YOLO11n の学習に使われた画像でもあるので、この表の中で比較するための参考値として扱ってください。

YOLO26 の表は COCO val2017 の 500 枚での mAP50-95、この表は COCO128 の 64 枚での mAP50 です。データと指標が違うので、2 つの表の値どうしは比べられません。

## 注意事項

- `NPU1` は NPU の半分を使います。`NPU1` で変換した YOLO11n の NPU の推論時間は、2.48 ms（320 × 320）と 11.7 ms（640 × 640）でした。
- YOLO26 には 2 つの検出ヘッドがあります。変換では、1 つの物体に 1 つの検出枠を出力するヘッド（one-to-one ヘッド）を使います。ただし、このヘッドも、同じ物体に 2 つの検出枠を出力することがあります。`camera_detect` と `webrtc_detect` は、同じクラスの検出枠どうしの重なり（IoU）が 0.6 を超えるとき、信頼度スコアの低いほうを除きます。変換したモデルの出力を自分のプログラムでデコードするときも、同じ処理を入れてください。
- [ONNX のモデルを変換する（ONNX Runtime 用）](#onnx-のモデルを変換するonnx-runtime-用)の表にある 2 つの形式の入力を持つ ONNX のモデルは、`models/build.sh onnx` で変換できます。Pulsar2 の設定は、スクリプトが生成します。それ以外の種類のモデルには、それぞれに合わせたエクスポートの処理と Pulsar2 の設定が必要です。Pulsar2 自体は、NPU が対応する演算だけで構成された ONNX であれば変換できます。AX630C では、`--target_hardware AX620E` を指定します。
- 2026-12-23 の測定では、Pulsar2 は、入力が 1 × 3 × 高さ × 幅（NCHW）のモデルでだけ、キャリブレーション用画像を読み込めました。入力が 1 × 高さ × 幅 × 3（NHWC）のモデルでは、読み込めませんでした。
- Pulsar2 は、コンテナの中で root として実行する必要があります。root 以外のユーザーで実行すると、Pulsar2 はライセンスを検出できません（`H0007`）。
- YOLO26、YOLO11 と、その重みのライセンスは AGPL-3.0 です。
