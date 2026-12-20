# llm630

[M5Stack LLM630 Compute Kit](https://docs.m5stack.com/en/core/LLM630%20Compute%20Kit)（Axera AX630C）で
Linux 6.18 と Debian 13 を動かすための開発環境です。カメラ、NPU、動画エンコーダーが使えます。

[English](README.md)

出荷時のボードは Linux 4.19 と Ubuntu 22.04 で動き、Axera のドライバーもそのカーネル用しかありません。
このリポジトリでは、そのドライバーを 6.18 向けにつなぎ直し、それを使うアプリと GStreamer の要素を用意しています。

## 動くもの

2026年12月に実機で確認しました。

| | |
|---|---|
| カメラ（SC850SL） | ハードウェア ISP を通した 3840x2160、最大 30 枚/秒 |
| H.264 | カメラの 4K 映像を GStreamer で 30 枚/秒、画像のコピーなし |
| 物体検出 | NPU 上の YOLO11n、1枚 3 ms。結果はブラウザーに表示 |
| 言語モデル | NPU 上の Qwen2.5 0.5B、11 トークン/秒 |
| システム | eMMC、microSD、Wi-Fi、USB（adb）、SSH。約20秒で起動 |

有線LAN、Bluetooth、音声、動画デコーダーは未確認です。画面出力にはまだ対応していません。M5Stack の StackFlow は動きません。

## 構成

| ディレクトリ | 内容 |
|---|---|
| [`kernel/6.18/`](kernel/6.18/README.md) | カーネル、デバイスツリー、Axera のドライバー |
| [`rootfs/`](rootfs/README.md) | Debian 13。ログイン、起動スロット、インストール |
| [`rootfs/gst_axera/`](rootfs/gst_axera/README.md) | カメラと H.264 エンコーダーの GStreamer 要素 |
| [`apps/camera_detect/`](apps/camera_detect/README.md) | カメラ映像から物体を検出し、ブラウザーに表示する |
| [`apps/npu_llm/`](apps/npu_llm/README.md) | NPU で言語モデルを動かす |
| [`models/`](models/README.md) | PyTorch のモデルを NPU 用に変換する |
| [`kernel/4.19/`](kernel/4.19/README.md) | 純正カーネルの再現ビルド。ほかの作業には不要 |

各ディレクトリの README は英語です。

## ビルド

Linux 6.7 以降の x86-64 の PC と、Docker、Git、curl、patch、Python 3 が必要です。コンパイラーはコンテナに入っているか、自動で取得します。

1. Axera の [AX620E-Community-Hub](https://huggingface.co/AXERA-TECH/AX620E-Community-Hub) から
   `AX620E_SDK_V3.0.0_C3_20260731124903_NO37.tgz` を入手し、`kernel/6.18/dl/` に置きます。
2. 次の順にビルドします。

```bash
kernel/6.18/build.sh   # カーネル、ドライバー、SDK のライブラリ
rootfs/build.sh        # ドライバーと GStreamer の要素を含む Debian
apps/build.sh          # アプリ
```

結果は `build/` にできます。

## インストール

**eMMC のカーネルを書き換えます。先に各区画をバックアップしてください。** 純正のカーネルは、もう一方のスロットに
残しておきます。新しいシステムが起動しないときに、純正へ自動で戻るためです。インストール用のスクリプトはまだありません。
書き込む前に、[起動スロット](rootfs/README.md#boot-slots)と[インストール](rootfs/README.md#installation)の説明を読んでください。

## アプリの実行

Debian が動いているボードを USB でつなぎ、次を実行します。

```bash
adb shell mkdir -p /home/debian/work/camera_detect
adb push build/camera_detect/board/. /home/debian/work/camera_detect/
adb shell
```

必要なモデルと起動方法は、各アプリの README にあります。

## ライセンス

このリポジトリのファイルは [MIT ライセンス](LICENSE)です。ただし、カーネル用のコードなど、別の表示があるものはそれに従います
（カーネル用は GPL-2.0）。Axera の SDK、ドライバー、ライブラリはリポジトリに含まれておらず、再配布できません。
`rootfs.tar` やドライバーのモジュールなど、それらから作ったものも同じです。
