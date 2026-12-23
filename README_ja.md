# llm630

[M5Stack LLM630 Compute Kit](https://docs.m5stack.com/en/core/LLM630%20Compute%20Kit)（Axera AX630C）で
Linux 7.3 と Debian 13 を動かすための開発環境です。カメラ、NPU、動画エンコーダーが使えます。

[English](README.md) | [ドキュメント](https://owhinata.github.io/llm630/)

出荷時のボードは Linux 4.19 と Ubuntu 22.04 で動き、Axera のドライバーもそのカーネル用しかありません。
このリポジトリでは、そのドライバーを 7.3 向けにつなぎ直し、それを使うアプリと GStreamer の要素を用意しています。

## 動くもの

2026年12月に実機で確認しました。

| | |
|---|---|
| カメラ（SC850SL） | ハードウェア ISP を通した 3840x2160、最大 30 枚/秒 |
| H.264 | カメラの 4K 映像を GStreamer で 30 枚/秒、画像のコピーなし |
| 物体検出 | NPU 上の YOLO26n、1枚 6 ms。枠を描いた映像をブラウザーで見られる（WebRTC） |
| 言語モデル | NPU 上の Qwen2.5 0.5B、11 トークン/秒 |
| システム | eMMC、microSD、Wi-Fi、USB（adb）、SSH。約20秒で起動 |

表の時間は、2026-12-24 までこのシステムのカーネルだった Linux 6.18 で測定したもので、7.3 では測定し直していません。
Linux 7.3.10 では、`./install.sh install` でインストールした後、18 秒で起動し、実機でのアプリのテストが成功し、
GStreamer でカメラの映像 18000 フレームを 22 分間続けて H.264 にエンコードできました（2026-12-24。暗い部屋ではカメラの
フレームレートが下がり、この測定の大部分は 12 枚/秒でした）。

有線LAN、Bluetooth、音声、動画デコーダーは未確認です。画面出力にはまだ対応していません。M5Stack の StackFlow は動きません。

## 構成

| ディレクトリ | 内容 |
|---|---|
| [`kernel/7.3/`](kernel/7.3/README.md) | カーネル、デバイスツリー、Axera のドライバー |
| [`kernel/6.18/`](kernel/6.18/README.md) | 同じ構成の Linux 6.18。このシステムをインストール済みのボードで使う。両方のカーネルに共通する説明もここにある |
| [`rootfs/`](rootfs/README.md) | Debian 13。ログイン、起動スロット、インストール |
| [`rootfs/gst_axera/`](rootfs/gst_axera/README.md) | カメラと H.264 エンコーダーの GStreamer 要素 |
| [`apps/webrtc_detect/`](apps/webrtc_detect/README.md) | カメラ映像から物体を見つけ、映像をブラウザーに配信する（GStreamer と WebRTC） |
| [`apps/camera_detect/`](apps/camera_detect/README.md) | 同じことを Axera の SDK だけで行う、動作確認用のアプリ |
| [`apps/npu_llm/`](apps/npu_llm/README.md) | NPU で言語モデルを動かす |
| [`apps/onnxruntime_benchmark/`](apps/onnxruntime_benchmark/README.md) | ONNX Runtime のベンチマークツールで、NPU でのモデルの推論時間を測定する。NPU 用の execution provider を含む |
| [`models/`](models/README.md) | PyTorch と ONNX のモデルを NPU 用に変換する |
| [`kernel/4.19/`](kernel/4.19/README.md) | 純正カーネルの再現ビルド。ほかの作業には不要 |
| `tests/` | `install.sh` と、OSAL (`kernel/6.18`、`kernel/7.3`) のクロックの処理のテスト。ボードを使わずに PC で実行する |

各ディレクトリの README は英語です。

## ビルド

Linux 6.7 以降の x86-64 の PC と、Docker、Git、curl、patch、Python 3 が必要です。コンパイラーはコンテナに入っているか、自動で取得します。

1. Axera の [AX620E-Community-Hub](https://huggingface.co/AXERA-TECH/AX620E-Community-Hub) から
   `AX620E_SDK_V3.0.0_C3_20260731124903_NO37.tgz` を入手し、`kernel/7.3/dl/` に置きます。
2. 次の順にビルドします。

```bash
kernel/7.3/build.sh    # カーネル、ドライバー、SDK のライブラリ
rootfs/build.sh        # ドライバーと GStreamer の要素を含む Debian
```

結果は `build/` にできます。

## インストール

ボードのデータ用（OTG）の USB-C を PC につなぎます。`adb devices` に1台だけ表示される状態にしてください。

```bash
./install.sh check      # ボードの状態を表示する。何も変更しない
./install.sh install    # 約3分
```

**eMMC のカーネルを書き換えます。LLM630 Compute Kit 以外では使わないでください。終わるまで電源を切らないでください。**
書き込む前に確認を求めます。行うことは次のとおりです。

- 起動用の区画を PC の `backups/` に保存します。最初のバックアップには純正のカーネルが入っているので、残しておいてください。
- 純正のシステムは残ります。純正のカーネルは2つ目の[起動スロット](rootfs/README.md#boot-slots)に置かれ、新しいシステムが起動しないときに
  自動で起動します。
- Debian は専用のディレクトリに入ります。更新するときも同じコマンドを使います。`/home`、Wi-Fi の設定、SSH のホスト鍵は引き継がれますが、
  Debian に加えたそのほかの変更は引き継がれません。

インストールが終わったら、[Wi-Fi と microSD カード](rootfs/README.md)を設定してください。

`./install.sh restore backups/日時` は、バックアップのカーネルとデバイスツリーをスロット A に書き戻します。バックアップにそのカーネルの
モジュールがあれば、モジュールも書き戻します。最初のバックアップを指定すると、再起動の後に純正のシステムが起動します。
スロット B と、ルートファイルシステムのそれ以外の部分は元に戻しません。`/debian13` と `/debian13.old` は残ります。

`./install.sh kernel 6.18` は、インストール済みの Debian のカーネルだけを [Linux 6.18](kernel/6.18/README.md) に入れ替えます
(先に `kernel/6.18/build.sh` を実行します。SDK は `kernel/6.18/dl/` にも置きます)。`./install.sh kernel 7.3` で戻せます。
スロット A のカーネルとデバイスツリー、そのカーネルのモジュールを `backups/` に保存し、書き込む前に確認を求めます。
両方のカーネルのモジュールがボードに残ります。

## アプリのビルドと実行

Debian が動いているボードを USB でつなぎ、次を実行します。

```bash
source apps/llm630.sh                                      # シェルごとに1回。bash と zsh で使える
llm630 cmake -G Ninja -S apps/camera_detect -B build/camera_detect
llm630 cmake --build build/camera_detect                  # ビルドだけ
llm630 cmake --build build/camera_detect --target deploy  # 変わったファイルを /home/debian/work/camera_detect へ送る
llm630 cmake --build build/camera_detect --target run     # deploy してから実行する。Ctrl-C で終わる
llm630 ctest --test-dir build/camera_detect               # 全テスト。-LE board でボードを使わないものだけ
```

`llm630` は、コンパイラーとボード用のライブラリが入ったコンテナの中でコマンドを実行します。このリポジトリのどのディレクトリでも使えます。
コンテナは PC のネットワークを共有し、PC の adb サーバーを通してボードに接続します。
`~/.bashrc` に `source` の行をフルパスで書いておくと、いつでも使えます。

最初の `cmake` では、次のオプションを指定できます。`-DRUN_COMMAND='./camera_detect --frames 100 @MODEL@'` は `run` で実行する
コマンドを変えます。`-DMODEL=ファイル` は、純正のモデルの代わりに PC にあるモデルを使います。
純正のモデルは、ボードのアプリのディレクトリに同じ名前のファイルがないときだけコピーされます。自分のモデルには `yolo11n.axmodel` 以外の名前を付けてください。

### アプリで OpenCV と GStreamer を使う

```cmake
find_package(OpenCV REQUIRED COMPONENTS core imgproc)
find_package(PkgConfig REQUIRED)
pkg_check_modules(GST REQUIRED IMPORTED_TARGET gstreamer-1.0 gstreamer-app-1.0 gstreamer-video-1.0)
target_link_libraries(myapp PRIVATE ${OpenCV_LIBS} PkgConfig::GST)
```

OpenCV は `core` と `imgproc` だけが入っています。`imgcodecs` などを使うには、パッケージを2か所に追加します。
ビルド用は `rootfs/Dockerfile` に `libopencv-imgcodecs-dev:arm64`、ボード用は `rootfs/packages` に `libopencv-imgcodecs410` です。
インストール済みのボードには `sudo apt install` で入れられます。

## ライセンス

このリポジトリのファイルは [MIT ライセンス](LICENSE)です。ただし、カーネル用のコードなど、別の表示があるものはそれに従います
（カーネル用は GPL-2.0）。Axera の SDK、ドライバー、ライブラリはリポジトリに含まれておらず、再配布できません。
`rootfs.tar` やドライバーのモジュールなど、それらから作ったものも同じです。
