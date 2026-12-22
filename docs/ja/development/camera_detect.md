# camera_detect

カメラ（SC850SL）の映像から NPU で物体を見つけ、ブラウザーに表示するアプリです。GStreamer を使わず、Axera の SDK だけで作ってあります。カメラ、ISP、NPU、エンコーダーが動くことを確かめるのに向いています。

```mermaid
flowchart LR
  CAM["カメラ<br>SC850SL"] --> ISP["ISP<br>3840x2160"]
  ISP --> VPP["VPP<br>1280x720 に縮小"]
  VPP --> TDP["TDP<br>モデルの入力へ縮小（RGB）"]
  TDP --> NPU["NPU<br>YOLO"]
  NPU --> DEC["CPU<br>枠を取り出す"]
  VPP --> ENC["H.264 エンコーダー<br>1280x720、4 Mbit/s"]
  ENC --> WEB["ブラウザー"]
  DEC -- "枠（JSON）" --> WEB
```

映像と枠は別々にブラウザーへ届き、ブラウザーが映像の上に枠を描きます。

## 性能

2026-12-20 に、純正のシステムに入っている YOLO11n（320x320）で確かめました。

| 段階 | 行う部品 | 1 枚あたりの時間 |
|---|---|---|
| 色、露出、ホワイトバランス（3840x2160） | ISP | |
| 1280x720 に縮小し、さらにモデルの入力の 320x180（RGB）へ | VPP、TDP | 21.9 ms |
| 検出 | NPU。枠の取り出しは CPU | 3.1 ms |
| ブラウザー用の H.264（1280x720、4 Mbit/s） | H.264 エンコーダー | 並行して動く |

- H.264 の表示つきで 30 枚/秒。62 秒間、取りこぼしなし。
- 表示なしでは、2 つの CPU の約 15〜20 % を使います。

## ビルドと実行

```bash
source apps/llm630.sh
llm630 cmake -G Ninja -S apps/camera_detect -B build/camera_detect
llm630 cmake --build build/camera_detect --target run
```

`run` は、アプリを `/home/debian/work/camera_detect` に送ります。モデルがなければ、純正のシステムのモデルを写します。その後、アプリを起動します。

動いている間に、PC で <http://127.0.0.1:8080/> を開きます。Ctrl-C で終わります。Chrome と Firefox で確かめました。映像は、届いてから 0.1〜0.2 秒後に表示されます。

コマンドの意味は[アプリのビルドと実行](app_basics.md)を見てください。

### ボードの上で直接動かす

```bash
cd /home/debian/work/camera_detect
./camera_detect --port 8080 yolo11n.axmodel
```

このときページを開けるのはボード自身だけです。PC から開くには、PC で `adb forward tcp:8080 tcp:8080` を実行します。

## オプション

引数なしで実行すると、すべてのオプションを表示します。

| オプション | 意味 |
|---|---|
| `--port N` | 映像を `http://127.0.0.1:N/` で見せる |
| `--address A` | ほかの PC からも、ボードのこのアドレスで見られるようにする（`0.0.0.0` はすべて） |
| `--frames N` | N 枚で終わる |
| `--threshold T` | 点数の下限、0〜1（既定は 0.45） |
| `--save ファイル` | 最後の 1 枚を、枠つきの JPEG で保存する |
| `--tuning ファイル` | このカメラ用の ISP の設定 |

!!! warning "`--address 0.0.0.0` にはパスワードがありません"
    ネットワークの中の**誰でも**カメラの映像を見られます。

## 出力

1 行に、画像の番号と見つけた物体を出します。`[左 上 右 下]` は、4K の画像の画素です。

```
486  person 0.58 [1537 17 2511 682]
```

## モデルを替える

既定のモデルは画像を 320x180 で見るので、小さい物体や遠い物体は見逃します。640x640 のモデルはそれらをよく見つけますが、30 枚/秒には少し足りません（検出 12.9 ms、縮小と合わせて 1 枚 35 ms）。

```bash
llm630 cmake -S apps/camera_detect -B build/camera_detect -DMODEL=models/out/yolo11n-640-npu2.axmodel
llm630 cmake --build build/camera_detect --target run
```

YOLO26 のモデルも使えます。モデルの作り方は[モデルの変換](model_conversion.md)にあります。

## 知っておくこと

- 暗い部屋では、自動露出が 1 枚の露光を長くするので、枚数が落ちます。夜に 11〜25 枚/秒になったことがあります。
- カメラと NPU を使えるプログラムは、同時に 1 つだけです。
