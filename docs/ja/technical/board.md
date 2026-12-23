# ボードの構成

M5Stack LLM630 Compute Kit のハードウェア構成、メモリーと eMMC の構成、Linux 7.3 と 6.18 での各機能の動作状況を説明します。カメラ、NPU、エンコーダー、Wi-Fi、microSD、USB は、7.3 と 6.18 で動作します。有線 LAN、Bluetooth、音声、ビデオデコーダーは未確認です。画面出力には対応していません。

```mermaid
flowchart LR
  subgraph SOC["Axera AX630C"]
    direction TB
    CPU["CPU<br>Cortex-A53 x 2"]
    NPU["NPU"]
    ISP["ISP、VPP、TDP"]
    ENC["H.264 / H.265 / JPEG<br>エンコーダー"]
  end
  CAM["カメラ<br>SC850SL（MIPI CSI）"] --> SOC
  RAM["LPDDR4<br>4 GiB"] --- SOC
  EMMC["eMMC"] --- SOC
  SD["microSD"] --- SOC
  SOC --- WIFI["ESP32-C6（SDIO）<br>Wi-Fi、Bluetooth"]
  SOC --- ETH["有線 LAN<br>JL2101（RGMII）"]
  SOC --- OTG["USB-C（データ、OTG）<br>adb"]
  SOC --- UART["USB-C（USB シリアル変換）<br>シリアルコンソール"]
```

## ハードウェア

| 項目 | 内容 | 出典 |
|---|---|---|
| SoC | Axera AX630C（AX620E ファミリー）。Cortex-A53 が 2 コア、最高 1.2 GHz | 実測、デバイスツリー |
| メモリー | LPDDR4、4 GiB | デバイスツリー |
| eMMC | パーティションの合計で約 29 GiB | 実測 |
| microSD | スロットが 1 つ | 製品ページ、実測 |
| Wi-Fi、Bluetooth | ESP32-C6。SoC とは SDIO で接続する。2.4 GHz だけに対応する。外付けのアンテナ（SMA）が付属する | 製品ページ、実測 |
| 有線 LAN | PHY は JL2101、インターフェースは RGMII | 製品ページ、デバイスツリー |
| USB | USB-C が 2 つ。1 つはデータ用（OTG）、もう 1 つは USB シリアル変換（CH9102F）に接続されている | 製品ページ |
| カメラ | MIPI CSI のコネクター。このリポジトリで使用するセンサーは SC850SL | 製品ページ、実測 |
| LED | 2 個（`boot`、`running`） | デバイスツリー |
| 温度センサー | SoC の内部に 1 個 | 実測 |

「製品ページ」は [M5Stack の製品ページ](https://docs.m5stack.com/en/core/LLM630%20Compute%20Kit)、「デバイスツリー」は [`m5stack-llm630-compute-kit.dts`](https://github.com/owhinata/llm630/blob/8b2795d66809b3dc0b058c967ea32aa6ebb40f31/kernel/6.18/m5stack-llm630-compute-kit.dts) です。「実測」は、2026-12-19 から 2026-12-22 に、このボードで確認した内容です。

## メモリーマップ

4 GiB のメモリーは、Linux と Axera のドライバーが分けて使用します。この配分は、出荷時のカーネルと同じです。

| 範囲 | サイズ | 用途 |
|---|---|---|
| `0x40000000` から | 1536 MiB | Linux。このうち、ATF と OP-TEE が使う領域は除く |
| `0xA0000000` から | 2560 MiB | Axera のドライバー（CMM）。カメラの画像やモデルを格納する |

Linux が使用できるメモリーは 1.5 GiB です。カメラの画像、エンコーダーの入力、NPU のモデルは、CMM の領域に配置されます（[Axera のドライバーを Linux 6.18 で使う（OSAL）](axera_osal.md)）。

出典: [デバイスツリーの `memory` ノード](https://github.com/owhinata/llm630/blob/8b2795d66809b3dc0b058c967ea32aa6ebb40f31/kernel/6.18/m5stack-llm630-compute-kit.dts#L39-L50)

## eMMC のパーティション

eMMC には、パーティションテーブル（GPT など）がありません。パーティションは、カーネルのコマンドラインの `blkdevparts` で決まります。スロット A のカーネル（7.3 と 6.18）も、同じパーティションの定義を[コマンドラインに組み込んで](https://github.com/owhinata/llm630/blob/c6b692969975f65ac203866cc8c4742c37f9e3ae/kernel/6.18/llm630.config#L12)います。

!!! warning "パーティションを作り直さないでください"
    パーティションテーブルは、eMMC の先頭に書き込まれます。eMMC の先頭は `spl` のパーティションです。そのため、`/dev/mmcblk0` にパーティションテーブルを書き込むと、ボードが起動しなくなるおそれがあります。

| 番号 | 名前 | サイズ | 内容 |
|---|---|---|---|
| 1 | `spl` | 768 KiB | 最初のブートローダー（SPL） |
| 2 | `ddrinit` | 512 KiB | メモリーの初期化 |
| 3、4 | `atf`、`atf_b` | 各 256 KiB | Arm Trusted Firmware |
| 5、6 | `uboot`、`uboot_b` | 各 1536 KiB | U-Boot |
| 7 | `env` | 1 MiB | U-Boot の環境変数 |
| 8、9 | `logo`、`logo_b` | 各 6 MiB | 起動時のロゴ |
| 10、11 | `optee`、`optee_b` | 各 1 MiB | OP-TEE |
| 12、13 | `dtb`、`dtb_b` | 各 1 MiB | デバイスツリー（スロット A、B） |
| 14、15 | `kernel`、`kernel_b` | 各 256 MiB | カーネル（スロット A、B） |
| 16 | `rootfs` | 28.5 GiB | ルートファイルシステム（ext4） |

- `ddrinit` と `logo` の「内容」は、名前からの推測です。
- 出荷時の状態では、名前に `_b` が付くパーティションはすべて、`_b` が付かないパーティションと同じ内容でした（2026-12-19 に確認）。
- `spl`、`ddrinit`、`env`、`rootfs` には、予備のパーティションがありません。
- `rootfs` は、2 つのスロットで共通です。[インストール](../setup/getting_started.md)の後は、出荷時のシステムと、`/debian13` にインストールした Debian 13 の両方が入っています。

インストール後の内容は、次のとおりです。起動スロットの選択は、[起動の流れ](boot_flow.md)で説明します。

| パーティション | 内容 |
|---|---|
| `dtb`、`kernel`（スロット A） | Linux 7.3 |
| `dtb_b`、`kernel_b`（スロット B） | 出荷時の Linux 4.19 |
| `rootfs` | 出荷時の Ubuntu 22.04 と、`/debian13` の Debian 13 |

## Linux 6.18 での動作状況

標準のカーネルは Linux 7.3 です。この節の表は、6.18 での測定結果です。7.3.10 では、eMMC、microSD、adb、Wi-Fi、カメラ、NPU、H.264 と JPEG のエンコーダー、温度による周波数制限の動作を確認しました（2026-12-23、2026-12-24）。結果は、[Linux 7.3 カーネル](kernel_7.3.md#テスト結果)を参照してください。表の読み出しと書き込みの速度、Wi-Fi の転送速度は、7.3 では測定していません。H.265 のエンコードは、7.3 では確認していません。

### 動作確認済みの機能

| 機能 | 確認した内容 |
|---|---|
| CPU | 2 コアとも動作する |
| eMMC | HS200。読み出しは 175 MB/s（2026-12-19） |
| microSD | SDR104。読み出し 83 MB/s、書き込み 58 MB/s。600 MB を書き込んで読み戻し、一致（2026-12-20） |
| USB（データ用） | adb |
| シリアルコンソール | 115200 bps |
| Wi-Fi | 2.4 GHz。20 MB の転送で、ボードから PC へ約 1.6 MB/s、PC からボードへ約 2.4 MB/s（2026-12-19） |
| I2C、温度センサー、ウォッチドッグ | 動作する |
| カメラ、ISP | SC850SL の 3840 × 2160、30 fps |
| NPU | 出荷時のカーネルと同じ出力 |
| H.264、H.265、JPEG のエンコーダー | 4K の H.264 と H.265 を 30 fps でエンコード |
| 画像の縮小、色変換（VPP、TDP） | 動作する |

カメラ、NPU、エンコーダーは、Axera のドライバーを 6.18 用に[再リンクして](axera_osal.md)使用しています。microSD を使うには、ドライバーの[修正](kernel_6.18.md)が必要でした。

### 未確認の機能

| 機能 | 状態 |
|---|---|
| 有線 LAN | PHY は認識される。ケーブルを接続した通信は試していない |
| Bluetooth | `hci0` は作成される。通信は試していない |
| 音声 | ドライバー（`ax_audio`）は読み込める。使用していない |
| ビデオデコーダー | ドライバー（`ax_vdec`）は読み込める。使用していない |
| LED | デバイスツリーに設定がある。点灯するかどうかは記録していない |

### 未対応の機能

- **画面出力**: Axera の表示ドライバー（`ax_vo`）は読み込めますが、デバイスツリーに対応するノードがなく、`/dev/dri` も `/dev/fb*` も作成されません。Axera の DRM ドライバーが、4.19 のカーネルにしかないためです。
- **StackFlow**: M5Stack の LLM サービスは、Debian では動作しません。出荷時のシステムで使用します。

## 出荷時のソフトウェア

出荷時にインストールされているシステムです。2026-12-19 に、出荷時の状態のボードで調査しました。このシステムのインストール後も、スロット B とルートファイルシステムに残ります。

| 項目 | 内容 |
|---|---|
| カーネル | Linux 4.19.125（2025-03-26 のビルド、GCC 10.3） |
| OS | Ubuntu 22.04.5、glibc 2.35、Python 3.10.12 |
| ドライバー | `/soc/ko/` の `ax_*.ko`。4.19.125 専用で、ソースは公開されていない |
| Axera の SDK のライブラリ | `/opt/lib`。バージョンは V2.0.0_P7 で、Debian で使用する V3.0.0 より古い |
| アプリ | M5Stack の StackFlow。モデルは `/opt/m5stack/data` にある |

- 出荷時のシステムでは、`adb shell` も SSH も root でログインします（[ボードへの接続](../setup/connections.md)）。
- スロット A のカーネルは、`/debian13` に Debian（`/debian13/usr/lib/systemd/systemd`）がなければ、出荷時のシステムを読み取り専用で起動します。ただし、出荷時のドライバーは 7.3 と 6.18 では読み込めません。
- 出荷時のカーネルは、[ソースから再ビルドして再現できます](boot_flow.md)。

## 未確認事項

- `atf_b`、`uboot_b`、`logo_b`、`optee_b` が、スロット B からの起動で使われるかどうか。確認したのは、`dtb` と `kernel` がスロットごとに切り替わることだけです。
- 有線 LAN、Bluetooth、音声、ビデオデコーダー、LED の動作（上の表）。
- アクセスポイントがすぐ近くにあっても、Wi-Fi の受信信号強度が −55 dBm 前後と低い原因。
