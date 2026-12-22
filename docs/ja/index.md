# LLM630 Compute Kit Guide

[M5Stack LLM630 Compute Kit](https://docs.m5stack.com/en/core/LLM630%20Compute%20Kit)（Axera AX630C）で Linux 6.18 と Debian 13 を動かすための開発環境のガイドです。

出荷時のボードは Linux 4.19 と Ubuntu 22.04 で動き、Axera のドライバーもそのカーネル用しかありません。[このリポジトリ](https://github.com/owhinata/llm630)は、そのドライバーを 6.18 向けにつなぎ直し、それを使うアプリと GStreamer の要素を用意しています。

## 動くもの

2026年12月に実機で確認しました。

| | |
|---|---|
| カメラ（SC850SL） | ハードウェア ISP を通した 3840x2160、最大 30 枚/秒 |
| H.264 | カメラの 4K 映像を GStreamer で 30 枚/秒、画像のコピーなし |
| 物体検出 | NPU 上の YOLO26。YOLO26n（480x480）で 1 枚 5.7 ms。枠を描いた映像をブラウザーで見られる（WebRTC） |
| 言語モデル | NPU 上の Qwen2.5 0.5B、11 トークン/秒 |
| システム | Linux 6.18.70、Debian 13。eMMC、microSD、Wi-Fi（2.4 GHz）、USB（adb）、SSH。約 20 秒で起動 |

次のものは動きません。または確認していません。

- 有線 LAN、Bluetooth、音声、動画デコーダーは未確認です。
- 画面出力には対応していません。
- M5Stack の StackFlow は Debian では動きません。純正のシステムは残るので、[起動スロット](setup/boot_slots.md)を切り替えれば使えます。

## 全体の構成

PC でビルドしたものを、USB（adb）でボードに入れます。ボードは PC から見て `llm630` という名前の adb の機器になります。

```mermaid
flowchart LR
  subgraph PC["PC（x86-64、Docker）"]
    direction TB
    K["kernel/6.18/build.sh<br>カーネル、ドライバー、SDK のライブラリ"]
    R["rootfs/build.sh<br>Debian 13"]
    I["install.sh"]
    M["models/build.sh<br>NPU 用のモデル"]
    A["llm630 cmake<br>アプリ"]
    K --> I
    R --> I
    M --> A
  end
  subgraph B["LLM630 Compute Kit"]
    direction TB
    SA["スロット A<br>Linux 6.18 + Debian 13"]
    SB["スロット B<br>純正の Linux 4.19 + Ubuntu 22.04"]
  end
  I -- "USB（adb）" --> SA
  A -- "USB（adb）: deploy、run" --> SA
```

ボードの上では、次の層が重なって動きます。

```mermaid
flowchart TB
  APP["アプリ<br>webrtc_detect、camera_detect、npu_llm"]
  GST["GStreamer の要素<br>axcamerasrc、axh264enc"]
  SDK["Axera SDK のライブラリ（/opt/axera/lib）"]
  DRV["Axera のドライバー（ax_*.ko）と、6.18 につなぐ層（ax_osal）"]
  LNX["Linux 6.18"]
  HW["AX630C: ISP、NPU、エンコーダー、カメラ"]
  APP --> GST --> SDK
  APP --> SDK
  SDK --> DRV --> LNX --> HW
```

Axera の SDK、ドライバー、ライブラリはリポジトリに含まれていません。利用者が Axera の配布元から入手し、ビルドのときに組み込みます。

## 始め方

1. [セットアップ](setup/getting_started.md)に従って、カーネルと Debian をビルドし、ボードに入れます。
2. [ボードへの接続](setup/connections.md)と、[Wi-Fi と microSD](setup/wifi_sd.md) を設定します。
3. [アプリのビルドと実行](development/app_basics.md)の手順で、サンプルを動かします。

```bash
kernel/6.18/build.sh       # カーネル、ドライバー、SDK のライブラリ
rootfs/build.sh            # Debian 13
./install.sh install       # ボードに入れる（確認を求めます）

source apps/llm630.sh
llm630 cmake -G Ninja -S apps/camera_detect -B build/camera_detect
llm630 cmake --build build/camera_detect --target run
```

## ページの一覧

| | |
|---|---|
| **セットアップ** | [ビルドとインストール](setup/getting_started.md)、[ボードへの接続](setup/connections.md)、[Wi-Fi と microSD](setup/wifi_sd.md)、[起動スロットと復旧](setup/boot_slots.md) |
| **開発** | [アプリのビルドと実行](development/app_basics.md)、[camera_detect](development/camera_detect.md)、[webrtc_detect](development/webrtc_detect.md)、[npu_llm](development/npu_llm.md)、[GStreamer の要素](development/gstreamer.md)、[モデルの変換](development/model_conversion.md)、[頭の検出モデル](development/head_detector.md) |

## ライセンス

リポジトリのファイルは MIT ライセンスです。ただし、カーネル用のコードなど、別の表示があるものはそれに従います（カーネル用は GPL-2.0）。Axera の SDK、ドライバー、ライブラリは再配布できません。それらから作った `rootfs.tar` やドライバーのモジュールも同じです。
