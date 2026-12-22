# webrtc_detect

カメラ（SC850SL）の映像から NPU で物体を見つけ、枠を映像に描き、WebRTC でブラウザーに配信するアプリです。[GStreamer の要素](gstreamer.md)（`axcamerasrc`、`axh264enc`）で組み立ててあります。

```mermaid
flowchart LR
  CAM["axcamerasrc<br>ISP、3840x2160"] --> S["縮小<br>VPP、1280x720"]
  S --> D["検出<br>TDP で縮小、NPU"]
  D --> DR["描画<br>CPU（OpenCV）"]
  DR --> E["axh264enc<br>H.264"]
  E --> T["tee"]
  T --> W1["rtph264pay、webrtcbin<br>ブラウザー 1"]
  T --> W2["rtph264pay、webrtcbin<br>ブラウザー 2"]
```

画像はハードウェアのメモリーに置いたまま処理し、コピーしません。ブラウザーが 1 つもつながっていないときは、描画もエンコードもしません。

## 性能

2026-12-20 に、YOLO26n（480x480）と Chrome で確かめました。1280x720 でも 1920x1080 でも 29〜30 枚/秒でした。ブラウザー 2 つに同時に送ると、1 つの CPU の約 80 % を使いました。

| 段階 | 行う部品 | 1 枚あたりの時間 |
|---|---|---|
| 画像（3840x2160） | ISP（`axcamerasrc`） | |
| 1280x720 に縮小 | VPP。専用のスレッド | 20 ms |
| モデルの入力へ縮小、検出 | TDP、NPU。枠の取り出しは CPU | 7.6 ms |
| 枠と名前の描画 | CPU（OpenCV） | 約 1 ms |
| H.264 | H.264 エンコーダー（`axh264enc`） | 並行して動く |
| 送信（ブラウザーごと） | CPU（`rtph264pay`、`webrtcbin`） | |

1280x720 での検出の時間は、モデルで変わります。どれも 28〜30 枚/秒を保ちました。

| モデル | 検出 |
|---|---|
| YOLO26n 480x480 | 7.6 ms |
| YOLO26s 480x480 | 14 ms |
| YOLO26s 640x640 | 25 ms |

モデルごとの検出の精度は[モデルの変換](model_conversion.md#結果)にあります。

## ビルドと実行

先にモデルを作ります（[モデルの変換](model_conversion.md)）。

```bash
models/build.sh fetch                            # 1 回だけ
models/build.sh yolo models/dl/yolo26n.pt 480    # models/out/yolo26n-480-npu2.axmodel

source apps/llm630.sh
llm630 cmake -G Ninja -S apps/webrtc_detect -B build/webrtc_detect
llm630 cmake --build build/webrtc_detect --target run
```

動いている間に、PC で <http://127.0.0.1:8080/> を開きます。Ctrl-C で終わります。

使うモデルは、最初の `cmake` で決まります。

| 状態 | 使うモデル |
|---|---|
| `-DMODEL=models/out/名前.axmodel` を付けた | そのモデル |
| 付けず、`models/out/yolo26n-480-npu2.axmodel` がある | その YOLO26n |
| 付けず、それもない | 純正のシステムの YOLO11n |

## ネットワーク

!!! warning "ページは USB を通りますが、映像は通りません"
    映像は、ボードのネットワークのアドレスからブラウザーへ UDP で届きます。ボードと PC は、同じネットワーク（同じ Wi-Fi など）につながっている必要があります。

```mermaid
flowchart LR
  subgraph BOARD["ボード"]
    APP["webrtc_detect"]
  end
  subgraph PCN["PC"]
    BR["ブラウザー"]
  end
  BR -- "ページと接続の交渉（HTTP）<br>USB: adb forward" --> APP
  APP -- "映像（UDP）<br>Wi-Fi などのネットワーク" --> BR
```

- 映像を見られるのは、ページを開ける人だけです。最初は、USB でつないだ PC だけです。
- `--address 0.0.0.0` を付けると、ネットワークの中の**誰でも**、パスワードなしで見られます。
- 同時に見られるブラウザーは 4 つまでです。
- STUN や TURN のサーバーは使いません。インターネット越しには見られません。
- ブラウザーは `POST /whep` で接続の申し込みを送り、返事を受け取ります（WHEP と同じ形）。

Wi-Fi の状態が悪いと、映像が一瞬止まります。パケットは時間をずらして送り、失われたものは送り直しますが、接続が 1 秒切れると、次のキーフレームまで映像は進みません。`--bitrate 2000` で軽くなることがあります。電波が弱いときの対策は [Wi-Fi の設定](../setup/wifi_sd.md#電波が弱いと映像が途切れるとき)にあります。

## 頭に顔のイラストを重ねる

頭だけを見つけるモデル（クラスが `head` の 1 つだけ）を使うと、枠の代わりに、頭の上に顔のイラストを重ねます。

```bash
llm630 cmake -DMODEL=models/out/yolo26n-head-480-npu2.axmodel -S apps/webrtc_detect -B build/webrtc_detect
llm630 cmake --build build/webrtc_detect --target run
```

- 追跡が頭を追うので、同じ人には同じ顔が付きます。
- 頭は、最後に見つかってから 5 枚の間、隠れたままになります。
- 描画は、試験では 1 枚 4.4 ms でした。
- `--boxes` を付けると、代わりに枠を描きます。`--faces` を付けると、どのモデルでも物体に顔を重ねますが、大きな顔が多いと 30 枚/秒に間に合いません。

頭の検出モデルの作り方は[頭の検出モデル](head_detector.md)にあります。

!!! warning "人を確実に隠せるわけではありません"
    モデルが見逃した頭は、そのまま映ります。

## オプション

ボードの上で `./webrtc_detect` を引数なしで実行すると、すべてのオプションを表示します。

| オプション | 意味 |
|---|---|
| `--port N` | ページのポート（既定は 8080） |
| `--address A` | ほかの PC からも、ボードのこのアドレスで開けるようにする（`0.0.0.0` はすべて）。パスワードはない |
| `--size WxH` | 映像の大きさ。`1280x720`（既定）か `1920x1080` |
| `--bitrate N` | 映像のビットレート、kbit/s（既定は 4000） |
| `--threshold T` | 点数の下限、0〜1（既定は 0.45、顔のときは 0.25） |
| `--faces` | 物体に顔のイラストを重ねる。頭だけのモデルでは既定 |
| `--boxes` | 名前つきの枠を描く |
| `--frames N` | N 枚で終わる |
| `--print` | 画像ごとに、物体の名前、点数、`[左 上 右 下]`（画像に対する割合）を表示する |

`run` で動かすコマンドを変えるには、`cmake` に `-DRUN_COMMAND` を付けます。

```bash
llm630 cmake -S apps/webrtc_detect -B build/webrtc_detect \
    -DRUN_COMMAND='./webrtc_detect --size 1920x1080 @MODEL@'
```
