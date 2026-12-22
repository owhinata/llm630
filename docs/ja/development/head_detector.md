# 頭の検出モデル

公式の YOLO のモデルは、人の「頭」を知りません。ここでは、頭だけを見つけるモデルを学習し、NPU 用に変換します。[webrtc_detect](webrtc_detect.md#頭に顔のイラストを重ねる) は、このモデルを使って頭に顔のイラストを重ねます。

```mermaid
flowchart LR
  F["fetch_heads.py<br>Open Images V7 の頭の画像<br>49,308 枚、約 18 GB"] --> T["train_heads.sh<br>GPU のある PC で学習"]
  T --> PT["yolo26s-head.pt<br>heads.zip"]
  PT --> B["models/build.sh yolo<br>CALIBRATION=KL"]
  B --> W["webrtc_detect<br>頭に顔のイラスト"]
```

## 学習する

学習は、GPU のある PC で行います。`models/train/` をその PC に写し、GPU 用の PyTorch を入れてから、次を実行します。

```bash
pip install -r requirements.txt
python fetch_heads.py heads                          # 1 回だけ。約 18 GB
./train_heads.sh heads out yolo26s.pt 640            # out/yolo26s-head.pt、out/heads.zip
```

途中で止めても、同じコマンドで続きから再開します。

学習にかかった時間と結果（Ryzen AI Max+ 395、ROCm）:

| モデル | 学習 | 検証用の画像での mAP50-95 |
|---|---|---|
| YOLO26n、480x480 | 30 エポック | 46.8（60 エポックでも 46.9） |
| YOLO26s、640x640 | 30 エポック、約 9 時間（1 エポック約 18 分） | 49.3（15 エポックで届き、その後は横ばい） |

## 変換する

できた 2 つのファイルを、変換をする PC の `models/dl/` に写して、変換します。

```bash
CALIBRATION=KL IMAGES=models/dl/heads.zip models/build.sh yolo models/dl/yolo26s-head.pt 640
```

- `IMAGES` には、頭の画像（`heads.zip`）を指定します。
- 頭の検出モデルでは、`CALIBRATION=KL` のほうが精度が落ちません（[範囲の決め方](model_conversion.md#範囲の決め方)）。

## 結果

2026-12-21 に、ボードで測りました。Open Images の試験用の画像から選んだ 500 枚を使っています。

| モデル | 検出 | mAP50-95 | 変換の前 |
|---|---|---|---|
| 頭の検出（YOLO26n）、480、`CALIBRATION=KL` | 3.2 ms | 43.8 | 45.6 |
| 頭の検出（YOLO26s）、480、`CALIBRATION=KL` | 8.6 ms | 43.7 | 46.6 |
| 頭の検出（YOLO26s）、640、`CALIBRATION=KL` | 16.4 ms | 44.6 | 48.2 |

カメラの映像（1280x720）に顔のイラストを重ねたとき（webrtc_detect）の時間は、次のとおりです。どれも 29.3 枚/秒を保ち、取りこぼしはありませんでした。描画は 1〜4 ms です。

| モデル | 検出 |
|---|---|
| 頭の検出（YOLO26s）、640 | 20.6 ms |
| 頭の検出（YOLO26s）、480 | 11.5 ms |
| 頭の検出（YOLO26n）、480 | 5.3 ms |

## 使う

```bash
source apps/llm630.sh
llm630 cmake -G Ninja -S apps/webrtc_detect -B build/webrtc_detect -DMODEL=models/out/yolo26s-head-640-npu2.axmodel
llm630 cmake --build build/webrtc_detect --target run
```

クラスが `head` の 1 つだけのモデルを渡すと、webrtc_detect は自動で顔のイラストを重ねます。

!!! warning "人を確実に隠せるわけではありません"
    モデルが見逃した頭は、そのまま映ります。

## 試して、効果がなかったこと

YOLO26s の頭の検出モデル（640）の、8 ビットでの精度を上げようとして、次の 2 つを試しました。どちらも KL だけの場合（44.6）を上回りませんでした。

- **8 ビットを模擬した学習**（quantization-aware training、2 エポック、1.5 時間）: MinMax での値は 41.8 から 44.5 に上がりましたが、KL だけの 44.6 と同じ程度です。この学習の後に KL を使うと 41.2 でした。
- **Pulsar2 の `--quant.enable_adaround`**: CPU で 1 枚ずつ処理するので、約 90 時間かかる見込みでした。実行していません。

MSE は 42.6、Percentile は 40.2 でした。
