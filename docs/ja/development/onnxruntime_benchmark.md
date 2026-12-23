# onnxruntime_benchmark

[ONNX Runtime](https://onnxruntime.ai/) のベンチマークツール `onnxruntime_perf_test` で、NPU 用に変換したモデルの推論時間を測定するアプリです。ONNX Runtime と `onnxruntime_perf_test` は、[ルートファイルシステム](../technical/rootfs.md#onnx-runtime)に含まれます。このアプリは、ONNX Runtime から Axera の NPU を使うための execution provider（EP）と、モデルを順に実行するスクリプトで構成されます。

```mermaid
flowchart LR
  subgraph PC["PC"]
    SRC["ONNX のモデル"] --> CONV["models/build.sh onnx<br>Pulsar2 でコンパイル"]
    CONV --> WRAP["NAME-npu2.onnx<br>EPContext ノードと、CPU で実行する部分"]
    CONV --> AX["NAME-npu2.axmodel<br>NPU 用にコンパイルした部分"]
  end
  subgraph BOARD["ボード"]
    PERF["onnxruntime_perf_test<br>ONNX Runtime"] --> EP["libaxera_ep.so<br>EPContext ノードを実行"]
    PERF --> CPU["CPU 用の EP<br>ほかのノードを実行"]
    EP --> NPU["NPU<br>AX_ENGINE"]
  end
  WRAP --> PERF
  AX --> EP
```

NPU が実行できるのは、Axera のコンパイラー Pulsar2 が PC 上でコンパイルしたモデル（`.axmodel`）だけです。そのため、EP はボード上でコンパイルを行いません。[`models/build.sh onnx`](model_conversion.md#onnx-のモデルを変換するonnx-runtime-用) が、ONNX のモデルから次の 2 つのファイルを生成します。

- `NAME-npu2.axmodel`: モデルの全体、または NPU で実行できる部分を、コンパイルしたファイル
- `NAME-npu2.onnx`: ONNX Runtime が読み込むファイル。コンパイルした部分は、1 個の `EPContext` ノードに置き換えてあります。`EPContext` は、コンパイル済みのモデルを表す ONNX Runtime の標準のノードで、同じディレクトリにある `.axmodel` をファイル名で参照します。

EP（`libaxera_ep.so`）は、`EPContext` ノードを Axera の SDK の推論エンジン（`AX_ENGINE`）で実行します。ほかのノードは、ONNX Runtime の CPU 用の EP が実行します。

## モデル

6 個のモデルを使います。コンパイル後のモデルの入力は、どれも uint8、高さ × 幅 × 3、RGB の画像 1 枚です。元のモデルが期待する前処理（float への変換、色の順、平均値と標準偏差による正規化）は、コンパイル後のモデルに含まれます。

| モデル | ファイル名 | 入手先 | 入力サイズ | NPU で実行する範囲 |
|---|---|---|---|---|
| Inception v1 | `inception-v1-12` | [ONNX Model Zoo](https://huggingface.co/onnxmodelzoo) | 224 × 224 | モデルの全体 |
| Inception v4 | `inception_v4_Opset17` | ONNX Model Zoo | 299 × 299 | モデルの全体 |
| MobileNet v1 1.0 | `mobilenet_v1_1.0_224` | [MLCommons](https://github.com/mlcommons/inference/blob/master/vision/classification_and_detection/README.md)（Zenodo） | 224 × 224 | モデルの全体 |
| MobileNet v2 1.0 | `mobilenetv2_100_Opset17` | ONNX Model Zoo | 224 × 224 | モデルの全体 |
| SSD MobileNet v1（COCO） | `ssd_mobilenet_v1_12` | ONNX Model Zoo | 300 × 300 | 畳み込みネットワーク。検出結果を作る後処理は CPU |
| SSD MobileNet v2（顔検出） | `ssd_mobilenet_v2_face_quant_postprocess` | [Coral](https://github.com/google-coral/test_data)（TensorFlow Lite から変換） | 320 × 320 | 畳み込みネットワーク。検出結果を作る後処理は CPU |

- 検出モデルの 2 個では、畳み込みネットワークが出力する検出枠（バウンディングボックス）とスコアから検出結果を作る後処理（ループと `NonMaxSuppression`）を、NPU 用にコンパイルできません。この部分は `NAME-npu2.onnx` に残り、CPU で実行されます。そのため、この 2 個の推論時間は、CPU での後処理を含みます。
- 顔検出モデルは、8 ビットに量子化された TensorFlow Lite のモデルとして公開されています。`models/build.sh` が、float の ONNX に変換してからコンパイルします。

## 性能

2026-12-23 に、ボード（Linux 6.18.70）上で `./onnxruntime_benchmark.sh --runs 50` を 2 回実行して測定しました。入力は、`onnxruntime_perf_test` が生成したデータです。値は、2 回の平均です。

| モデル | セッションの作成時間（ms） | 推論時間の平均（ms） |
|---|---|---|
| Inception v1 | 182 | 5.64 |
| Inception v4 | 1015 | 15.57 |
| MobileNet v1 1.0 | 125 | 1.16 |
| MobileNet v2 1.0 | 108 | 1.14 |
| SSD MobileNet v1（COCO） | 6392 | 79.7 |
| SSD MobileNet v2（顔検出） | 179 | 4.07 |

- 推論時間は、ONNX Runtime の 1 回の推論にかかる時間です。NPU の推論時間のほかに、EP での入力と出力のコピーを含みます。検出モデルの 2 個は、CPU での後処理も含みます。
- 検出モデルの `EPContext` ノードの実行時間は、SSD MobileNet v1 が約 3.0 ms、SSD MobileNet v2（顔検出）が約 2.3 ms でした（`onnxruntime_perf_test` のプロファイル、`-p`）。残りは CPU での後処理です。SSD MobileNet v1 の後処理は、90 クラスのそれぞれについて、ループで検出結果を作ります。

### 出力の検証

2026-12-23 に、キャリブレーションに使っていない画像（COCO128）を入力して、出力を比較しました。

- 分類の 4 個のモデルでは、ボード上の出力が、Pulsar2 のシミュレーター（`pulsar2 run`）の出力とビット単位で一致しました。
- 次の表は、量子化前のモデル（ONNX Runtime、CPU で実行）の出力との比較です。COCO128 の画像は、ImageNet のクラスに該当しないものが多いので、top-1 は、1 位と 2 位のスコアが近い画像で入れ替わります。

| モデル | 画像の枚数 | 出力のコサイン類似度（平均 / 最小） | top-1 が一致した枚数 |
|---|---|---|---|
| Inception v1 | 10 | 0.9988 / 0.9945 | 10 |
| Inception v4 | 4 | 0.9931 / 0.9872 | 3 |
| MobileNet v1 1.0 | 10 | 0.9597 / 0.8719 | 8 |
| MobileNet v2 1.0 | 10 | 0.9921 / 0.9818 | 8 |

- 検出モデルの 2 個は、スコアが 0.5 以上の検出結果を、量子化前のモデルの検出結果と比較しました（10 枚）。同じクラスで IoU が 0.5 以上のものを、同じ検出とみなします。SSD MobileNet v1 は、量子化前の 15 個に対して 13 個を検出し、13 個とも量子化前の検出と一致しました（IoU の平均は 0.966）。SSD MobileNet v2（顔検出）は、量子化前の 2 個に対して 2 個を検出し、2 個とも一致しました（IoU の平均は 0.984）。

## ビルドと実行

ビルドと実行には、次の 2 つが必要です。

- `rootfs/build.sh` が `build/onnxruntime` に生成する、ONNX Runtime のヘッダー
- ONNX Runtime を含むルートファイルシステムをインストールしたボード（[はじめに](../setup/getting_started.md)）

モデルは、先に PC 上で変換します。`models/build.sh benchmark` は、265 MB をダウンロードして、6 個のモデルを変換します。2026-12-23 の測定では、16 コアの PC で約 7 分かかりました。初回の実行は、TensorFlow を含むコンテナをビルドするので、これより長くかかります。

```bash
models/build.sh fetch           # 初回だけ: Pulsar2 とキャリブレーション用画像
models/build.sh benchmark       # models/out/NAME-npu2.onnx と .axmodel（6 個のモデル）
source apps/llm630.sh
llm630 cmake -G Ninja -S apps/onnxruntime_benchmark -B build/onnxruntime_benchmark
llm630 cmake --build build/onnxruntime_benchmark --target run
```

`run` は、EP、スクリプト（`onnxruntime_benchmark.sh` と `epcontext.py`）、モデルをボードの `/home/debian/work/onnxruntime_benchmark` に転送し、6 個のモデルを順に実行します。スクリプトは、モデルごとに 1 行を出力します。値は、セッションの作成時間、最初の推論時間、2 回目以降の推論時間の平均です（単位は ms）。3 つの値のどれかを `onnxruntime_perf_test` の出力から取得できないときは、その行に `NO RESULT` を出力し、0 以外の終了コードで終了します。

### ボード上で直接実行する

```bash
cd /home/debian/work/onnxruntime_benchmark
./onnxruntime_benchmark.sh                                             # すべてのモデル、10 回
./onnxruntime_benchmark.sh --runs 50 mobilenetv2_100_Opset17-npu2.onnx
```

スクリプトにないオプションを使うときは、`onnxruntime_perf_test` を直接実行します。オプションの一覧は、`onnxruntime_perf_test -h` で表示できます。直接実行するときは、スクリプトが行うモデルの検査（[注意事項](#注意事項)）がありません。

```bash
onnxruntime_perf_test -I -m times -r 50 --plugin_ep_libs "axera|$PWD/libaxera_ep.so" \
    --plugin_eps AxeraExecutionProvider mobilenetv2_100_Opset17-npu2.onnx
```

### CPU で実行する

比較のために、変換前のモデルを CPU で実行できます。`-DCPU=ON` を指定すると、変換前のモデル（280 MB）もボードに転送します。

```bash
llm630 cmake -DCPU=ON build/onnxruntime_benchmark
llm630 cmake --build build/onnxruntime_benchmark --target deploy
./onnxruntime_benchmark.sh --device cpu --threads 2             # ボード上で実行する
```

MobileNet v2 の変換前のモデルは、ボード上の CPU で、推論時間の平均が 156 ms でした（2026-12-23、2 スレッド、10 回の平均、`onnxruntime_perf_test` が生成する入力）。同じ条件で、NPU 用に変換したモデルは 1.15 ms でした。

### テスト

```bash
llm630 ctest --test-dir build/onnxruntime_benchmark             # -LE board を付けると、PC 上のテストだけ
```

| テスト | 実行する場所 | 内容 |
|---|---|---|
| `deploy` | ボード | アプリをボードに転送する |
| `mobilenetv2` | ボード | MobileNet v2 を NPU で実行し、スクリプトの出力の形式を検証する |
| `ep` | PC（QEMU） | ONNX Runtime が EP を読み込み、テスト用のモデルの `EPContext` ノードを実行した結果を検証する |
| `benchmark` | PC（QEMU） | スクリプトが、EP を指定した `onnxruntime_perf_test` を実行できることを検証する |
| `cpu` | PC（QEMU） | 変換前の形式のテスト用のモデルが、CPU だけで実行できることを検証する |
| `not_compiled` | PC（QEMU） | スクリプトが、変換前の形式のモデルを `--device npu` で実行せず、エラーで終了することを検証する |
| `script` | PC | `onnxruntime_perf_test` のスタブを使い、デバイスに合わないモデル（説明文にだけ `EPContext` と EP の名前を含むモデル、別の EP 用に変換したモデルを含む）と、値が欠けた出力に対するスクリプトの動作を検証する |

PC（QEMU）のテストは、Axera のライブラリの代わりにスタブ（[test/](https://github.com/owhinata/llm630/tree/589e0ea190daf42d6fcac5c28898291c5e8070c7/apps/onnxruntime_benchmark/test)）を使うので、NPU を必要としません。2026-12-23 に、7 個のテスト（ボード上の 2 個、PC 上の 5 個）がすべて成功することを確認しました。

## オプション

`onnxruntime_benchmark.sh`（[ソース](https://github.com/owhinata/llm630/blob/589e0ea190daf42d6fcac5c28898291c5e8070c7/apps/onnxruntime_benchmark/src/onnxruntime_benchmark.sh)）のオプションです。

| オプション | 既定値 | 意味 |
|---|---|---|
| `--device npu` / `--device cpu` | `npu` | `npu`: `models/build.sh` で変換したモデル（`NAME-npu2.onnx`）を、EP を使って実行する。`cpu`: 変換前のモデルを CPU で実行する。デバイスに合わないモデルを指定すると、測定の前にエラーで終了する |
| `--threads N` | 2 | CPU で実行する部分のスレッド数 |
| `--runs N` | 10 | 測定する推論の回数。その前に、測定しない推論を 1 回実行する |
| `MODEL.onnx...` | スクリプトと同じディレクトリにある、指定したデバイス用のすべてのモデル | 実行するモデル |

## EP の実装

EP は、ONNX Runtime のプラグイン EP の API を使う共有ライブラリです。ONNX Runtime のライブラリにはリンクしません。`onnxruntime_perf_test` の `--plugin_ep_libs` で読み込みます。

| ファイル | 内容 |
|---|---|
| [factory.cc](https://github.com/owhinata/llm630/blob/aa4008f9afbc5388a7151c5153e16f72f4191376/apps/onnxruntime_benchmark/src/factory.cc) | ONNX Runtime が呼び出すエントリーポイント（`CreateEpFactories`、`ReleaseEpFactory`）と、EP のファクトリー |
| [ep.cc](https://github.com/owhinata/llm630/blob/aa4008f9afbc5388a7151c5153e16f72f4191376/apps/onnxruntime_benchmark/src/ep.cc) | 実行するノードの選択（`GetCapability`）、モデルの読み込み（`Compile`）、推論（`Compute`） |
| [npu.cc](https://github.com/owhinata/llm630/blob/aa4008f9afbc5388a7151c5153e16f72f4191376/apps/onnxruntime_benchmark/src/npu.cc) | Axera の SDK（`AX_SYS`、`AX_ENGINE`）の呼び出し |

- `GetCapability` は、`source` 属性が `AxeraExecutionProvider` の `EPContext` ノードだけを選択します。`models/build.sh onnx` が、この属性を付けます。
- `Compile` は、ノードが参照する `.axmodel` を読み込み、入力と出力のそれぞれに、NPU が使うメモリー（CMM）のバッファーを割り当てます。
- `Compute` は、入力をバッファーにコピーし、`AX_ENGINE_RunSync` で推論を実行して、出力を ONNX Runtime のテンソルにコピーします。
- ノードの入出力と `.axmodel` の入出力は、名前で対応付けます。名前が一致しないものは、型とサイズが同じものを対応付けます。

## 注意事項

- `--plugin_ep_libs` の相対パスは、カレントディレクトリではなく、`onnxruntime_perf_test` の実行ファイルのディレクトリを基準に解決されます。EP のライブラリは絶対パスで指定します。スクリプトは絶対パスを渡します。
- ボードの起動直後は、セッションの作成時間が不正な値になることがあります。`onnxruntime_perf_test` は、セッションの作成時間をシステムの時刻で測定します。ネットワークに接続したボードは、起動後に時刻を同期するので、その間に作成したセッションの作成時間は不正な値になります。推論時間の平均は影響を受けませんでした。
- EP を指定せずに `NAME-npu2.onnx` を実行すると、ONNX Runtime は、`EPContext` ノードを実行できる EP がないというエラーを返します。
- EP は、`EPContext` ノード以外のノードを実行しません。そのため、変換前のモデルは、EP を指定しても CPU だけで実行されます。スクリプトは、測定の前にすべてのモデルを検査し、デバイスに合わないモデルがあると、エラーで終了します。`onnxruntime_perf_test` を直接実行するときは、この検査がないので、変換前のモデルを指定すると、CPU での推論時間が測定されます。
- モデルの検査は、[epcontext.py](https://github.com/owhinata/llm630/blob/589e0ea190daf42d6fcac5c28898291c5e8070c7/apps/onnxruntime_benchmark/src/epcontext.py) が、モデルのグラフのノードを読んで行います。ファイルのほかの部分（モデルの説明文など）に同じ文字列があっても、判定に影響しません。Python の標準ライブラリだけを使います。ボード上での検査時間は、1 個のモデルにつき 0.12〜0.17 s でした（2026-12-23。0.17 s は、170 MB の Inception v4 の変換前のモデル）。

    | デバイス | 受け付けるモデル |
    |---|---|
    | `--device npu` | 演算子が `EPContext`、ドメインが `com.microsoft`、`source` 属性が `AxeraExecutionProvider` のノードを持つモデル。EP がノードを選択する条件と同じ |
    | `--device cpu` | ドメインが `com.microsoft` の `EPContext` ノードを持たないモデル。`source` 属性の値は問わない |
- 入力は、`onnxruntime_perf_test` が生成したデータです。画像ではありません。
- EP は、推論のたびに、入力と出力を ONNX Runtime のメモリーと NPU のメモリーの間でコピーします。
- 1 回の推論で処理する画像は 1 枚です。実行できるのは、`models/build.sh onnx` で変換したモデルだけです。

## 未確認事項

- CPU（`--device cpu`）での推論時間は、MobileNet v2 以外の 5 個が未測定です。
- 分類モデルの推論時間のうち、NPU の推論時間と、入出力のコピーなどの時間の内訳は、未測定です。
- 顔検出モデルを TensorFlow Lite から変換した ONNX が、元のモデルと同じ顔を検出するかは、未確認です。比較したのは、変換後の float の ONNX と、それを NPU 用に変換したモデルです。
