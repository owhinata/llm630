# LLM630 Compute Kit 開発ガイド

[M5Stack LLM630 Compute Kit](https://docs.m5stack.com/en/core/LLM630%20Compute%20Kit)（Axera AX630C）で Linux 7.3 と Debian 13 を動作させる、開発環境のガイドです。カーネルと Debian をビルドしてボードにインストールする手順と、アプリをビルドして実行する手順を説明します。

出荷時のボードは、Linux 4.19 と Ubuntu 22.04 で動作します。Axera が提供するドライバーは、Linux 4.19 向けだけです。[このリポジトリ](https://github.com/owhinata/llm630)では、ドライバーとカーネルの間の [OS 抽象化層（OSAL）](technical/axera_osal.md)を Linux 7.3 向けに実装し、Axera のドライバーを再リンクして、Linux 7.3 で使えるようにしています。同じ構成の Linux 6.18（`kernel/6.18`）も含み、`./install.sh kernel 6.18` で、インストール済みの Debian のカーネルだけを入れ替えて使用できます。このドライバーを使うサンプルアプリと GStreamer エレメントも含みます。

## 動作確認済みの機能

2026年12月に実機で確認しました。性能の数値は、そのときの測定値です。このガイドのボード上の測定値は、カーネルのバージョンを書いていなければ、Linux 6.18 での測定値です。

| 機能 | 確認した内容 |
|---|---|
| カメラ（SC850SL） | ハードウェア ISP を通した 3840 × 2160、最大 30 fps |
| H.264 | カメラの 4K、30 fps の映像を、GStreamer でエンコード。フレームのコピーなし（ゼロコピー） |
| 物体検出 | NPU 上の YOLO26。YOLO26n（480 × 480）の検出処理時間は、1 フレームあたり 5.7 ms（NPU の推論 + CPU での後処理）。検出枠（バウンディングボックス）を描画した映像を、ブラウザーで表示できる（WebRTC） |
| 大規模言語モデル（LLM） | NPU 上の Qwen2.5 0.5B、11 トークン/秒 |
| ONNX Runtime | [onnxruntime_benchmark](development/onnxruntime_benchmark.md)。NPU 用の execution provider を使い、ONNX Runtime のベンチマークツール `onnxruntime_perf_test` で、NPU 用に変換したモデルを実行。1 回の推論の平均時間は、MobileNet v2（224 × 224）が 1.14 ms、Inception v4（299 × 299）が 15.57 ms（2026-12-23、Linux 6.18.70、50 回の平均、入力はベンチマークツールが生成） |
| システム | Linux 7.3.10、Debian 13。eMMC、microSD、Wi-Fi（2.4 GHz）、USB（adb）、SSH。起動時間は約 18 秒（2026-12-24、Linux 7.3.10、`systemd-analyze`） |

標準のカーネルは Linux 7.3 です（2026-12-24 から。それまでは 6.18。[Linux 7.3 カーネル](technical/kernel_7.3.md)）。上の表の性能の数値（検出処理時間、トークンの生成速度、ONNX Runtime の推論時間）は 6.18 での測定値で、7.3 では測定し直していません。Linux 7.3.10 では、`./install.sh install` でインストールした後に、次を確認しました（2026-12-24）。

- 起動と、アプリ 4 個（camera_detect、webrtc_detect、npu_llm、onnxruntime_benchmark）のテストの成功。
- GStreamer での、カメラの映像 18000 フレームの H.264 へのエンコード（22 分 18 秒）。暗い部屋での自動露出のため、大部分の時間は、カメラのフレームレートが 12 fps でした。

SSH での接続も、7.3.10 で確認しました（2026-12-24。インストールの前と同じホスト鍵で接続できました）。Linux 6.18 は、`./install.sh kernel 6.18` で使用できます。

次の機能は、未対応または未確認です。

- 有線 LAN、Bluetooth、音声、動画デコーダーは未確認です。
- 画面出力には対応していません。
- M5Stack の StackFlow は、Debian では動作しません。出荷時のシステムは残るので、[起動スロット](setup/boot_slots.md)を切り替えると StackFlow を使えます。

## 全体の構成

PC でビルドした成果物を、USB（adb）経由でボードにインストールします。PC は、ボードを `llm630` という名前の adb デバイスとして認識します。

```mermaid
flowchart LR
  subgraph PC["PC（x86-64、Docker）"]
    direction TB
    K["kernel/7.3/build.sh<br>カーネル、ドライバー、SDK のライブラリ"]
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
    SA["スロット A<br>Linux 7.3 + Debian 13"]
    SB["スロット B<br>出荷時の Linux 4.19 + Ubuntu 22.04"]
  end
  I -- "USB（adb）" --> SA
  A -- "USB（adb）: deploy、run" --> SA
```

ボード上のソフトウェアは、次の層で構成されます。

```mermaid
flowchart TB
  APP["アプリ<br>webrtc_detect、camera_detect、npu_llm、onnxruntime_benchmark"]
  GST["GStreamer エレメント<br>axcamerasrc、axh264enc"]
  SDK["Axera SDK のライブラリ（/opt/axera/lib）"]
  DRV["Axera のドライバー（ax_*.ko）と、Linux 7.3 向けの OS 抽象化層（OSAL、ax_osal）"]
  LNX["Linux 7.3"]
  HW["AX630C: ISP、NPU、エンコーダー、カメラ"]
  APP --> GST --> SDK
  APP --> SDK
  SDK --> DRV --> LNX --> HW
```

Axera の SDK、ドライバー、ライブラリは、リポジトリに含まれていません。利用者が Axera の配布元から入手し、ビルドのときに組み込みます。

## 始め方

1. [ビルドとインストール](setup/getting_started.md)の手順で、カーネルと Debian をビルドし、ボードにインストールします。
2. [ボードへの接続](setup/connections.md)の手順で、ボードに接続します。必要に応じて、[Wi-Fi と microSD](setup/wifi_sd.md) の手順で Wi-Fi と microSD を設定します。
3. [アプリのビルドと実行](development/app_basics.md)の手順で、サンプルアプリを実行します。

```bash
# 先に、Axera の SDK を kernel/7.3/dl/ に置く
kernel/7.3/build.sh        # カーネル、ドライバー、SDK のライブラリ
rootfs/build.sh            # Debian 13
./install.sh check         # ボードの状態を表示する（何も変更しない）
./install.sh install       # ボードにインストールする（確認を求める）

source apps/llm630.sh
llm630 cmake -G Ninja -S apps/camera_detect -B build/camera_detect
llm630 cmake --build build/camera_detect --target run
```

## ページの一覧

| 分類 | ページ |
|---|---|
| **セットアップ** | [ビルドとインストール](setup/getting_started.md)、[ボードへの接続](setup/connections.md)、[Wi-Fi と microSD](setup/wifi_sd.md)、[起動スロットと復旧](setup/boot_slots.md) |
| **開発** | [アプリのビルドと実行](development/app_basics.md)、[camera_detect](development/camera_detect.md)、[webrtc_detect](development/webrtc_detect.md)、[npu_llm](development/npu_llm.md)、[onnxruntime_benchmark](development/onnxruntime_benchmark.md)、[GStreamer エレメント](development/gstreamer.md)、[モデルの変換](development/model_conversion.md)、[頭部検出モデルの学習と変換](development/head_detector.md) |
| **技術情報** | [ボードの構成](technical/board.md)、[起動の流れ](technical/boot_flow.md)、[Linux 6.18 カーネル](technical/kernel_6.18.md)、[Linux 7.3 カーネル](technical/kernel_7.3.md)、[Axera のドライバーを Linux 6.18 で使う（OSAL）](technical/axera_osal.md)、[温度による周波数制限（サーマルスロットリング）](technical/thermal.md)、[Debian のルートファイルシステム](technical/rootfs.md)、[GStreamer エレメントの実装](technical/gstreamer_elements.md)、[量子化と精度](technical/quantization.md)、[YOLO26 の重複検出](technical/yolo26_double_boxes.md)、[超解像の検討](technical/super_resolution.md) |

## ライセンス

リポジトリのファイルには、MIT ライセンスを適用します。ただし、カーネル用のコードなど、別のライセンス表示があるファイルは、その表示に従います（カーネル用のコードは GPL-2.0）。Axera の SDK、ドライバー、ライブラリは再配布できません。それらからビルドした `rootfs.tar` とドライバーのモジュールも、再配布できません。
