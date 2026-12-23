# Linux 6.18 カーネル

Linux 6.18 カーネルの、ソースの構成とビルド方法を説明します。6.18 は、2026-12-24 までの標準のカーネルです。現在の標準は [Linux 7.3 カーネル](kernel_7.3.md)です。ベースは kernel.org の安定版（現在は 6.18.70）です。これに、AX630C 用の変更、このボードのデバイスツリー、Wi-Fi のドライバーを追加します。カメラや NPU のドライバーは、Axera のドライバーを[再リンクして](axera_osal.md)使用し、カーネルのソースツリーには含めません。

このページの説明（ソースの構成、`build.sh` のステージ、デバイスツリー、カーネルの設定）は、バージョンを明記した箇所を除いて、6.18 と 7.3 に共通です。

6.18 を使用するには、Axera の SDK のアーカイブを `kernel/6.18/dl/` に置いて `kernel/6.18/build.sh` を実行し、`./install.sh kernel 6.18` でカーネルだけを入れ替えます。7.3 に戻すには、`./install.sh kernel 7.3` を実行します（[カーネルだけを入れ替える](../setup/getting_started.md#カーネルだけを入れ替える)）。

## ソースの構成

```mermaid
flowchart LR
  ST["kernel.org の安定版<br>v6.18.70"] --> SRC["カーネルのソース"]
  OK["onekvm 独自の変更<br>AX620E のクロック、ピンなど"] --> SRC
  ESP["ESP-Hosted-NG<br>Wi-Fi、Bluetooth のドライバー"] --> SRC
  OWN["このリポジトリ<br>デバイスツリー、設定、パッチ、init"] --> SRC
  SRC -- "kernel" --> OUT["Image、モジュール、DTB"]
  OUT -- "sign" --> SIGN["kernel_signed.img<br>dtb_signed.img"]
  SDK["Axera の SDK<br>axera_osal/（独自実装の OSAL）"] -- "axera" --> AX["ax_osal、ax_*.ko"]
  SRC --> AX
```

左の 4 つの入力を 1 つのソースツリーにまとめるのが、`prepare` ステージです。矢印のラベルは、[`build.sh` のステージ](#buildsh-のステージ)の名前です。入力のバージョンは、すべて [`versions.env`](https://github.com/owhinata/llm630/blob/e7a4198d385b34144b6fc811310a651d066b744d/kernel/6.18/versions.env) で固定しています。

| 入力 | バージョン | 役割 |
|---|---|---|
| kernel.org の安定版 | `v6.18.70` | ベース |
| [onekvm/linux-6.18-ax620e](https://github.com/onekvm/linux-6.18-ax620e) | 6.18.57 に独自のコミットを追加したもの | AX620E ファミリーのクロック、ピン、リセットなど。NanoKVM Pro（AX630C）用 |
| [ESP-Hosted-NG](https://github.com/espressif/esp-hosted) | `7fdc45a`（NG-1.0.3.0.2） | ESP32-C6 の Wi-Fi、Bluetooth |
| Arm GNU Toolchain | 14.2.Rel1（GCC 14.2） | コンパイラー |
| [dianjixz/module_kit_linux](https://github.com/dianjixz/module_kit_linux) のツール | `3c041ab` | イメージの圧縮と署名 |
| Axera の SDK | V3.0.0 | ドライバーのオブジェクトファイルと、アプリ用のライブラリ。ユーザーが自分で入手する |

### kernel.org の安定版をベースにする理由

onekvm のツリーは 6.18.57 のままですが、kernel.org の 6.18 は更新が続いています（2026-12-21 に確認）。そのため、kernel.org の安定版をベースにし、onekvm 独自の変更だけをその上に適用しています。

- onekvm のツリーは、kernel.org の `v6.18.57` に独自のコミット（マージコミットを除いて 49 個）を追加したものです。独自の変更は、136 個のファイル、約 3 万行です（2026-12-21 に調査）。
- `build.sh` は、`v6.18.57` と onekvm のコミットの差分を作成し、`git apply --3way` で安定版に適用します。履歴は取得しないため、取得するコミットは 3 つだけです。
- 差分は、6.18.70 にコンフリクトなしで適用できました。適用後のソースは、onekvm の 6.18.57 に kernel.org の差分（6.18.58 から 6.18.70 まで）を適用したものと、このリポジトリのパッチが変更する 2 つのファイルを除いて一致しました（2026-12-21）。

新しい安定版に更新するときは、`versions.env` の `LINUX_STABLE_TAG` と `LINUX_STABLE_COMMIT` を変更します。安定版の変更が onekvm の変更と重なると、`build.sh prepare` はコンフリクトを報告して停止します。`prepare` は `patches/` のパッチを適用する前に停止するので、その場合は、コンフリクトを手作業で解決し、`build.sh` の処理も合わせて変更する必要があります。6.18.70 まではコンフリクトが発生していないので、6.18 の安定版の更新では、この手順は未確認です。7.3.10 では 8 ファイルがコンフリクトしました。[`kernel/7.3/build.sh`](https://github.com/owhinata/llm630/blob/2bfb7a3863956a01fd91e05948cdd1ffc53fb735/kernel/7.3/build.sh#L26-L30) は、その 8 ファイルを除いて差分を適用し、7.3 用の変更をパッチで追加しています。

## build.sh のステージ

`kernel/6.18/build.sh` を引数なしで実行すると、次のステージを順に実行します。ステージの名前を引数に指定すると、そのステージだけを実行します。ビルドは、Docker コンテナ（Ubuntu 22.04）の中で実行します。

| ステージ | 内容 |
|---|---|
| `fetch` | コンパイラー、カーネル、Wi-Fi のドライバー、署名ツールを取得する |
| `prepare` | 安定版をチェックアウトし、onekvm の差分、Wi-Fi のドライバー、パッチ、デバイスツリー、initramfs をソースツリーに追加する。ソースツリーへのローカルの変更は破棄される |
| `config` | `ax630c_nanokvm_pro_defconfig` に `llm630.config` を追加して `.config` を生成し、すべての設定が反映されたことを検証する |
| `kernel` | `init`、`Image`、モジュール、DTB をビルドする |
| `sdk` | Axera の SDK から、アプリ用のヘッダーとライブラリを抽出する |
| `axera` | SDK のオブジェクトファイルから、Axera のドライバーをこのカーネル用にビルドする |
| `install` | ビルド成果物を `build/kernel-6.18` に集める |
| `sign` | `Image` と DTB を圧縮し、署名する（[イメージの形式](boot_flow.md)） |

- デバイスツリーは、`prepare` がカーネルのソースツリーへコピーします。`m5stack-llm630-compute-kit.dts` を変更したときは、`prepare` から実行し直します。`kernel` だけを実行しても、DTB は更新されません（2026-12-21 に確認）。
- カーネルのバージョン文字列は `6.18.70+` です。モジュールは `/lib/modules/6.18.70+` にインストールされます。
- カーネルとモジュールは、同じビルドのものを使用してください。ビルドが異なっていても、カーネルは検出しません。

出典: [`build.sh`](https://github.com/owhinata/llm630/blob/2310fe161fab111f058e3df9bdacf9067b7ccb1d/kernel/6.18/build.sh#L59-L184)

## デバイスツリー

[`m5stack-llm630-compute-kit.dts`](https://github.com/owhinata/llm630/blob/8b2795d66809b3dc0b058c967ea32aa6ebb40f31/kernel/6.18/m5stack-llm630-compute-kit.dts) は、onekvm の `ax620e.dtsi` をインクルードし、このボード固有の部分を記述したものです。アドレスとチューニングの値は、出荷時の 4.19 のデバイスツリーに合わせています。

onekvm のボード（NanoKVM Pro）との主な違いは、次のとおりです。

| 項目 | NanoKVM Pro | LLM630 Compute Kit |
|---|---|---|
| Linux のメモリー | 1 GiB | 1536 MiB。残りは Axera のドライバーが使用する（[ボードの構成](board.md)） |
| eMMC | — | クロックの遅延の値が違う |
| Wi-Fi | AIC8800 | ESP32-C6（ESP-Hosted-NG） |
| LED | — | `boot`、`running` |
| 有線 LAN | JL2xxx、RGMII | 同じ |

このボード用に追加した内容は、次のとおりです。

- **メモリーと `ramoops`**: `ramoops` を出荷時のカーネルと同じメモリー領域に配置し、どちらのカーネルからもログを読めるようにしました。
- **再起動**: このボードの ATF は PSCI の `SYSTEM_RESET` を実装していないため、レジスターへの書き込みで再起動します（`syscon-reboot`）。
- **eMMC、microSD、SDIO**: タイミングの値は、出荷時のデバイスツリーと同じです。
- **ESP32-C6**: イネーブル信号を `mmc-pwrseq-simple` で制御し、1.5 秒待ってから SDIO のデバイスを検出します。
- **Axera のドライバー用のノード**: NPU、ISP、VPP、エンコーダーなどのノードと、周波数テーブルです（[Axera のドライバーを Linux 6.18 で使う（OSAL）](axera_osal.md)）。
- **温度による制限**: [温度による周波数制限（サーマルスロットリング）](thermal.md)で説明します。

### U-Boot によるデバイスツリー末尾の破損

U-Boot は、カーネルのコマンドライン（`bootargs`）などをデバイスツリーに追加します。このとき、プロパティ名の領域の末尾の約 25 バイトが破損します（2026-12-19 に、ボードの `/sys/firmware/fdt` とビルド成果物を比較して確認）。

最初の起動では、この破損でプロパティ `post-power-on-delay-ms` が失われました。そのため、カーネルが ESP32-C6 の起動を待たなくなり、Wi-Fi が動作しませんでした。対策として、デバイスツリーの最後に、破損しても影響のないプロパティ名だけを持つノード [`zz-uboot-padding`](https://github.com/owhinata/llm630/blob/8b2795d66809b3dc0b058c967ea32aa6ebb40f31/kernel/6.18/m5stack-llm630-compute-kit.dts#L318-L327) を追加しました。この対策の後、Wi-Fi は動作しました。U-Boot 側の原因は調査していません。

## カーネルの設定

[`llm630.config`](https://github.com/owhinata/llm630/blob/c6b692969975f65ac203866cc8c4742c37f9e3ae/kernel/6.18/llm630.config) は、onekvm の `ax630c_nanokvm_pro_defconfig` に追加する設定です。

| 設定 | 理由 |
|---|---|
| コマンドラインを組み込む（`CMDLINE_FORCE`） | U-Boot が保存しているコマンドラインでは、コンソールへの出力が抑止されるため |
| `blkdevparts` | eMMC にパーティションテーブルがないため（[ボードの構成](board.md)） |
| initramfs を組み込む | `init` がルートファイルシステムを選択するため（[起動の流れ](boot_flow.md)） |
| ウォッチドッグ、`panic=10`、Oops でパニック | 起動に失敗したときに、リセットして出荷時のシステムに切り替えるため |
| `pstore`（`ramoops`） | 失敗した起動のログを保存するため |
| 仮想化を無効にする | このボードの ATF が、新しい SMCCC の呼び出しでハングするため |
| `/dev/mem` を無効にする | 下の「出荷時のカーネルとの違い」を参照 |
| Wi-Fi、Bluetooth、USB ガジェット | ESP32-C6 と adb のため |
| cpufreq、devfreq、サーマル | [温度による周波数制限（サーマルスロットリング）](thermal.md)のため |
| `AXERA_VPU` を無効にする | エンコーダーには Axera のドライバーを使用するため |

## ツリー外のコンポーネント

| コンポーネント | 内容 |
|---|---|
| ESP-Hosted-NG | ESP32-C6 のドライバー。カーネルに組み込む。このドライバーは、バージョンが異なるファームウェアを受け付けない。ボードのファームウェアは NG-1.0.3.0.2 なので、同じバージョンのソースを使用する |
| [`0001`](https://github.com/owhinata/llm630/blob/4a4cd6aedd84af0d25cd3805dbcff18f94894e75/kernel/6.18/patches/0001-esp-hosted-ng-build-with-linux-6.18.patch) | ESP-Hosted-NG を 6.18 でビルドするための修正（cfg80211 の引数、タイマー関数の名前） |
| [`0002`](https://github.com/owhinata/llm630/blob/6ddaaaf91fe8084f0524c80a062f23f69ec20342/kernel/6.18/patches/0002-sdhci-cadence-count-sd-tuning-timeouts-separately.patch) | microSD のチューニングの修正 |
| `axera_osal/` | Axera のドライバーとカーネルの間の OS 抽象化層（OSAL）。カーネルとは別に、モジュールとしてビルドする（[Axera のドライバーを Linux 6.18 で使う（OSAL）](axera_osal.md)） |

### microSD のチューニングの修正

microSD の SDR104 のチューニングには、40 ステップあります。ステップがタイムアウトすると、チューニングは次のステップに進まず、同じステップを再実行します。元のドライバーは、タイムアウトした回も 40 回に含めて数えていました。そのため、チューニングが途中で打ち切られ、カードを使用できませんでした。パッチ `0002` は、成功した回とタイムアウトした回を別々に数えます。

2026-12-20 に測定しました。テスト用のモジュールでは、チューニングは 7 回中 7 回成功しました。タイムアウトは、1 回のチューニングで 1〜43 回発生しました。パッチを適用したカーネルでは、4 回の起動すべてでカードを認識しました。

## 出荷時のカーネルとの違い

- **コマンドライン**は、カーネルに組み込んでいます。U-Boot のコマンドラインは使用しません。
- **ルートファイルシステム**は、カーネルに組み込んだ initramfs の `init` が選択します。`/debian13/usr/lib/systemd/systemd` があれば、パーティションを読み書き可能で再マウントして Debian を起動します。なければ、読み取り専用のまま出荷時のシステムを起動します。
- **ウォッチドッグ**は、起動から約 5 分たってもどのプロセスも `/dev/watchdog` を開かない場合、ボードをリセットします（`watchdog.open_timeout=300`）。Debian では、`systemd` が `/dev/watchdog` を開きます。
- **`/dev/mem`** は、`ax_osal` を読み込むまで存在しません。出荷時のシステムの起動スクリプトは、`devmem` で NPU などのレジスターに書き込みます。6.18 では、それらのブロックのクロックが停止していることがあり、その状態で書き込むと、バスがハングするおそれがあります。そのため、カーネルの `/dev/mem` を無効にしています。
- **ログ**は、出荷時のカーネルと同じ `ramoops` に保存されます。もう一方のカーネルが起動した後に、`/sys/fs/pstore` や `/var/lib/systemd/pstore` で読めます。
- **出荷時のドライバー**（`/soc/ko/` の `.ko`）は 4.19 専用で、読み込めません。

## テスト結果

| 日付 | 内容 | 結果 |
|---|---|---|
| 2026-12-19 | 最初の起動（スロット B から） | CPU 2 コア、eMMC（HS200、175 MB/s）、adb、I2C、温度センサー、`ramoops` が動作した。Wi-Fi は動作しなかった |
| 2026-12-19 | デバイスツリーを修正した後の 2 回目の起動 | Wi-Fi が自動で接続した。カーネルのエラー（Oops など）はなかった |
| 2026-12-20 | microSD | 600 MB を書き込んで読み戻し、一致。読み出し 83 MB/s、書き込み 58 MB/s |
| 2026-12-20 | GCC 14.2 でビルドし、スロット A から起動 | Wi-Fi、microSD、4K の H.264、camera_detect、npu_llm が動作した。npu_llm が生成した 270 トークンは、出荷時のカーネルでの結果と一致した |
| 2026-12-22 | 6.18.70 に更新 | Wi-Fi、microSD の `/home`、ドライバーのモジュール 14 個（`ax_osal` と Axera の 13 個）、温度による周波数制限が動作した。起動時の警告は 6.18.57 から増えていない。camera_detect と webrtc_detect のテストは、各 3 個すべて成功した |

6.18.70 では、YOLO26s（640 × 640）の前処理を含む検出処理時間は 25.0〜25.1 ms、フレームレートは 29.6〜29.7 fps で、フレームドロップはありませんでした（6.18.57 では 25.3 ms）。

## 検討した選択肢

カーネルの更新先として、次のバージョンを調査しました（2026 年 12 月、公開されているリポジトリの情報による）。

| バージョン | ベース | 備考 |
|---|---|---|
| 5.15.73 | dianjixz/module_kit_linux のブランチ、OpenIPC | Axera のドライバーが動作した例がある |
| **6.18 LTS** | kernel.org の安定版と onekvm/linux-6.18-ax620e | AX630C のボード（NanoKVM Pro）で使われている |
| 7.1 | [GoogleBot42/open-nanokvm-pro](https://github.com/GoogleBot42/open-nanokvm-pro) | 移植の記録が詳しい |
| 7.3 | [cocoa-xu/linux-ax620e](https://github.com/cocoa-xu/linux-ax620e) | AX620QE だけに対応。このリポジトリの `kernel/7.3` は、このツリーを使用しない |

最初の更新先として 6.18 を選定した理由（2026 年 12 月の時点）は、長期サポート版（LTS）であることと、AX630C での動作例があることです。どのバージョンでも、Axera のドライバーのソースが公開されていないことが課題になります。この課題は、SDK のオブジェクトファイルを再リンクする方法で解決しました（[Axera のドライバーを Linux 6.18 で使う（OSAL）](axera_osal.md)）。

Linux 7.3 は、このリポジトリの `kernel/7.3` でビルドします（[Linux 7.3 カーネル](kernel_7.3.md)）。`kernel/6.18` と同じ構成を、kernel.org の安定版 `v7.3.10` に適用したものです。2026-12-23 に、ボードのスロット A で起動を確認しました。onekvm の変更 136 ファイルのうち、8 ファイルが 7.3.10 とコンフリクトしました。`kernel/7.3/build.sh` は、その 8 ファイルを除いて差分を適用します。そのうち 7 ファイルの 7.3 用の変更は、パッチ [`0003`](https://github.com/owhinata/llm630/blob/21890a3e09e7d752f15c908a0597d554f41cb2b5/kernel/7.3/patches/0003-onekvm-changes-that-conflict-with-linux-7.3.patch) で追加します。残りの 1 ファイル（`drivers/usb/dwc3/drd.c`）は、7.3.10 のままです。

2026-12-24 に、標準のカーネルを 7.3 に変更しました。`install.sh install`、`rootfs/build.sh`、アプリのビルドは、`kernel/7.3` のファイルを使用します。`kernel/6.18` は残していて、`./install.sh kernel 6.18` で使用できます。保守期間の終了予定は、6.18 が 2028 年 12 月、7.3 が 2028 年 10 月です（2026-12-23 に kernel.org で確認）。

## 未確認事項

- 有線 LAN は、PHY が認識されることまで確認しました。ケーブルを接続した通信は試していません。
- Bluetooth は、`hci0` が作成されることまで確認しました。
- U-Boot がデバイスツリーの末尾を破損させる原因。
- 起動に失敗したときの自動の切り替えは、6.18.57 で測定しました。6.18.70 では再測定していません（[起動の流れ](boot_flow.md)）。
- kernel.org の新しい安定版に更新したときに、onekvm の変更とコンフリクトするかどうか。6.18.70 まででは、コンフリクトは発生していません。
