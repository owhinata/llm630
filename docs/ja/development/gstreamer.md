# GStreamer の要素

Debian には、このボードのカメラと H.264 エンコーダーを GStreamer から使うための要素が入っています。ソースは `rootfs/gst_axera/` にあり、`rootfs/build.sh` がビルドして組み込みます。

| 要素 | 内容 |
|---|---|
| `axcamerasrc` | ISP を通した SC850SL の画像。NV12、3840x2160、最大 30 枚/秒 |
| `axh264enc` | ハードウェアの H.264 エンコーダー。入力は NV12 |

```mermaid
flowchart LR
  C["axcamerasrc<br>NV12、3840x2160"] --> E["axh264enc<br>H.264"]
  E --> P["h264parse"]
  P --> M["mp4mux"]
  M --> F["filesink"]
```

## 使ってみる

カメラの 4K の映像を 300 枚（10 秒）、MP4 に録画します。

```bash
gst-launch-1.0 -e axcamerasrc num-buffers=300 ! axh264enc bitrate=20000 ! h264parse ! mp4mux ! filesink location=camera.mp4
```

エンコーダーは、カメラの画像をその場所で読み、コピーしません。2026-12-20 の試験では、4K の 600 枚を、コピーも取りこぼしもなく処理しました。その前の試験では、プロセスは 1 つの CPU の 18 % を使いました。

ほかの要素とも組み合わせられます。ほかの要素からは普通のメモリーに見え、ほかの要素が作った画像は、エンコーダーの前でコピーされます。どの画像がコピーされたかは `GST_DEBUG=axh264enc:6` で分かります。

## プロパティ

### axcamerasrc

出力は `video/x-raw, format=NV12, width=3840, height=2160, framerate=30/1` です。

| プロパティ | 既定 | 意味 |
|---|---|---|
| `mains-frequency` | 50 | 電源の周波数（50 か 60）。照明による縞を避ける。0 は何もしない |
| `tuning` | 空 | ISP の設定のファイル。空なら、センサーのライブラリに入っている設定 |

### axh264enc

入力は NV12 で、幅 136〜3840、高さ 136〜2160（どちらも偶数）です。出力は H.264 のバイトストリーム（High プロファイル）です。

| プロパティ | 既定 | 意味 |
|---|---|---|
| `bitrate` | 8000 | ビットレート、kbit/s（64〜100000） |
| `gop-size` | 60 | キーフレームから次のキーフレームまでの枚数（1〜3600） |

## 照明による縞

点滅する照明は、画像に縞を作ります。カメラは、露光の時間を 10 ms の倍数にして縞を避けます。これは 50 Hz の電源に合わせた動きです。60 Hz の地域では `axcamerasrc mains-frequency=60` とします。

とても明るくて、10 ms の露光では 2.5 倍以上明るすぎる場合は、露光がそれより短くなり、縞が出ることがあります。

2026-12-20 に、1 秒に 298 回点滅する光で測りました。対策の前は、露光 8.4 ms で明るさの 1.9 % の縞がありました。対策の後は 0.05〜0.2 % です。

## アプリから使う

カメラとエンコーダーの間で、画像に描き込めます。OpenCV で 10 個の枠と文字を 4K の画像に描くと、6〜9 ms かかりました。CPU のキャッシュの処理に、さらに 2〜5 ms かかります。

画像をコピーせずに描く方法は 2 つあります。

- **パッドのプローブ**: `gst_buffer_make_writable()` の後、`gst_video_frame_map()` で読み書き用に開きます。
- **appsink と appsrc**: appsink は最後のバッファーへの参照を持ち続けるので、`gst_video_frame_map()` を書き込み用に呼ぶと、画像がコピーされます。代わりに、メモリーを直接開きます: `gst_memory_map(gst_buffer_peek_memory(buffer, 0), ...)`。これは、`tee` のもう一方の枝など、ほかの誰もその画像を使わないときだけにしてください。sink には `async=false` を付けます。付けないと、アプリがまだ送っていない画像をパイプラインが待ち続けます。

NPU 用の縮小など、Axera の SDK の関数を呼ぶときは、`libaxbuffer.so` をリンクします。[axbuffer.h](https://github.com/owhinata/llm630/blob/52791121671a307913e63f094900437e95404f70/rootfs/gst_axera/src/axbuffer.h) の `ax::GetPicture(buffer)` が、SDK での画像の記述を返します。`ax::GetSdk()` は、初期化の済んだ SDK を返します。

この方法で作ったアプリが [webrtc_detect](webrtc_detect.md) です。

## 単独でビルドする

```bash
source apps/llm630.sh
llm630 cmake -G Ninja -S rootfs/gst_axera -B build/gst_axera
llm630 cmake --build build/gst_axera
```

## 知っておくこと

- カメラを使えるプログラムは、同時に 1 つだけです。
- 暗い場所では、カメラが送る枚数は 30 枚/秒より少なくなります。
