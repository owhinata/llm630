# 頭部検出モデルの学習と変換

公式の YOLO のモデル（COCO の 80 クラス）には、人の頭部を検出するクラスがありません。このページでは、頭部だけを検出するモデルを学習し、NPU 用に変換する手順を説明します。[webrtc_detect](webrtc_detect.md#頭部に顔イラストを重ねる) は、このモデルで検出した頭部に、顔イラストを重ねて表示します。

```mermaid
flowchart LR
  F["fetch_heads.py<br>Open Images V7 の頭部の画像<br>49,308 枚、約 18 GB"] --> T["train_heads.sh<br>GPU を搭載した PC で学習"]
  T --> PT["yolo26s-head.pt<br>heads.zip"]
  PT --> B["models/build.sh yolo<br>CALIBRATION=KL"]
  B --> W["webrtc_detect<br>頭部に顔イラストを重ねる"]
```

## 学習する

学習は、GPU を搭載した PC で実行します。リポジトリの `models/train/` をその PC にコピーし、使用する GPU に対応した PyTorch と torchvision をインストールします。その後、コピーしたディレクトリの中で、次のコマンドを実行します。

```bash
cd models/train                                      # GPU を搭載した PC にコピーしたディレクトリ
pip install -r requirements.txt
python fetch_heads.py heads                          # 1 回だけ。約 18 GB
./train_heads.sh heads out yolo26s.pt 640            # out/yolo26s-head.pt、out/heads.zip
```

学習を中断しても、同じコマンドを実行すると、続きから再開します。学習が終わると、`out/` に 2 つのファイルができます。`yolo26s-head.pt` は学習したモデル、`heads.zip` はキャリブレーション用画像です。

学習時間と、学習したモデルの精度は、次のとおりでした（Ryzen AI Max+ 395、ROCm）。

| モデル | 学習 | 検証用画像での mAP50-95（%） |
|---|---|---|
| YOLO26n、480 × 480 | 30 エポック | 46.8（60 エポックでは 46.9） |
| YOLO26s、640 × 640 | 30 エポック、約 9 時間（1 エポックあたり約 18 分） | 49.3（15 エポックで到達し、その後はほぼ一定） |

## 変換する

学習で生成された 2 つのファイルを、変換に使う PC の `models/dl/` にコピーします。変換に使う PC では、先に `models/build.sh fetch` を実行しておきます（[モデルの変換](model_conversion.md#変換する)）。その後、次のコマンドで変換します。

```bash
CALIBRATION=KL IMAGES=models/dl/heads.zip models/build.sh yolo models/dl/yolo26s-head.pt 640
```

- `IMAGES` には、キャリブレーション用画像として、頭部の画像（`heads.zip`）を指定します。
- 頭部検出モデルでは、`CALIBRATION=KL` を指定したほうが、量子化による精度の低下が小さくなりました（[キャリブレーション方式](model_conversion.md#キャリブレーション方式)）。

変換後のモデルは、`models/out/yolo26s-head-640-npu2.axmodel` です。

## 測定結果

2026-12-21 に、ボード上で測定しました。評価には、Open Images のテスト用画像から選んだ 500 枚を使いました。

| モデル | 検出処理時間 | mAP50-95（%） | 量子化前（浮動小数点）の mAP50-95（%） |
|---|---|---|---|
| 頭部検出モデル（YOLO26n、480 × 480）、`CALIBRATION=KL` | 3.2 ms | 43.8 | 45.6 |
| 頭部検出モデル（YOLO26s、480 × 480）、`CALIBRATION=KL` | 8.6 ms | 43.7 | 46.6 |
| 頭部検出モデル（YOLO26s、640 × 640）、`CALIBRATION=KL` | 16.4 ms | 44.6 | 48.2 |

検出処理時間は、NPU の推論時間と、CPU での後処理（検出枠のデコード）の時間の合計です。

この表の mAP50-95 は、アプリが[重複検出](../technical/yolo26_double_boxes.md)（同じ物体に 2 つの検出枠が出ること）を除く処理を入れる前に測定したものです。この処理を入れた後の mAP50-95 は、頭部検出モデル（YOLO26s、640 × 640）が 44.5 でした（2026-12-22）。

webrtc_detect で、カメラの映像（1280 × 720）に顔イラストを重ねたときの時間は、次のとおりでした。この表の時間は、前処理を含む検出処理時間です。TDP でのリサイズ、NPU の推論、CPU での後処理、トラッキングの時間を含みます。どのモデルでも、フレームレートは 29.3 fps で、フレームドロップはありませんでした。描画の時間は、1 フレームあたり 1〜4 ms でした。

| モデル | 前処理を含む検出処理時間 |
|---|---|
| 頭部検出モデル（YOLO26s、640 × 640） | 20.6 ms |
| 頭部検出モデル（YOLO26s、480 × 480） | 11.5 ms |
| 頭部検出モデル（YOLO26n、480 × 480） | 5.3 ms |

## webrtc_detect で使う

```bash
source apps/llm630.sh
llm630 cmake -G Ninja -S apps/webrtc_detect -B build/webrtc_detect -DMODEL=models/out/yolo26s-head-640-npu2.axmodel
llm630 cmake --build build/webrtc_detect --target run
```

クラスが `head` の 1 つだけのモデルを指定すると、webrtc_detect は、検出した頭部に顔イラストを自動で重ねます。

!!! warning "匿名化を保証する機能ではありません"
    検出漏れやトラッキングの失敗があると、顔が映ることがあります。

## 量子化後の精度を改善する検討

YOLO26s の頭部検出モデル（640 × 640）を対象に、量子化後の mAP50-95 を上げる方法を検討しました。測定した手法の中では、KL だけを使う場合の mAP50-95（44.6）が最も高い値でした。AdaRound は未測定です。

MinMax、KL、MSE、Percentile は、Pulsar2 のキャリブレーション方式です。量子化対応学習（QAT）は、8 ビットの量子化を模擬しながら学習する方法です。

| 手法 | mAP50-95（%） | 結果 |
|---|---|---|
| MinMax | 41.8 | 基準 |
| KL | 44.6 | 最も高い |
| 量子化対応学習（QAT、2 エポック、1.5 時間）+ MinMax | 44.5 | KL だけの場合と同じ程度 |
| 量子化対応学習（QAT）+ KL | 41.2 | 下がった（基準より低い） |
| MSE | 42.6 | KL より低い |
| Percentile | 40.2 | KL より低い |
| Pulsar2 の AdaRound（`--quant.enable_adaround`） | 未測定 | CPU で 1 枚ずつ処理する。開始後の速度から、完了まで約 90 時間かかる見込みだったため、中止した |
