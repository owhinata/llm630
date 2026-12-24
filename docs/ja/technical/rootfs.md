# Debian のルートファイルシステム

スロット A のカーネル（標準は Linux 7.3）が起動するシステムは、このリポジトリでビルドする、必要なパッケージだけで構成した Debian 13 です。出荷時のシステム（Ubuntu 22.04）と同じパーティションの、ディレクトリ `/debian13` に配置します。出荷時のシステムを削除しないので、スロット A のカーネルが起動できないときは、出荷時のシステムをそのまま起動できます。このページでは、Debian を選定した経緯、配置、ビルド方法、構成を説明します。

インストールの手順は [ビルドとインストール](../setup/getting_started.md) にあります。

## 候補の比較と選定

方針は 2 つです。必要なライブラリだけをインストールすること。アプリを GStreamer のパイプラインで構成すること。

2026-12-20 に、各配布元のパッケージの一覧で、候補のバージョンを比較しました。

| 候補 | GStreamer | glibc | GCC | Python |
|---|---|---|---|---|
| Debian 13（trixie） | 1.26.2 | 2.41 | 14.2 | 3.13 |
| Ubuntu 26.04 LTS | 1.28.2 | 2.43 | 15.2 | 3.14 |
| Buildroot 2026.11 | 未確認 | 選択できる | 選択できる | 未確認 |

この中から Debian 13 を選定しました。選定の前後に、次のことを確認しています。

- Axera の SDK のライブラリ 74 個が要求する glibc のバージョンは、最大でも 2.29 です。これらのライブラリは、Debian 13 の glibc 2.41 で動作します（2026-12-20 に、カメラ、NPU、H.264、JPEG で確認）。
- GCC 14 でビルドしたアプリは、SDK のライブラリを使って動作します。
- 必要なディスク容量は、`apt` の計算で次のとおりです（arm64、推奨パッケージなし）。

| インストールするもの | 合計 |
|---|---|
| 基本のシステム | 176 MB |
| + GStreamer（base、good） | 295 MB |
| + GStreamer（bad） | 774 MB |
| + Python | 839 MB |

## 配置と起動

```mermaid
flowchart LR
  KA["スロット A<br>Linux 7.3 と、その中の<br>init プログラム"]
  KB["スロット B<br>出荷時の Linux 4.19"]
  subgraph P16["eMMC のルートファイルシステムのパーティション mmcblk0p16"]
    direction TB
    DEB["/debian13<br>Debian 13"]
    OLD["/debian13.old<br>更新前の Debian"]
    STOCK["出荷時のシステム<br>Ubuntu 22.04、パーティションのルート"]
  end
  SD["microSD<br>ラベルが home の ext4"]
  KA -- "/debian13 に systemd があるとき" --> DEB
  KA -- "ないとき、読み取り専用で" --> STOCK
  KB --> STOCK
  DEB -- "/home としてマウント" --> SD
```

- ルートファイルシステムのパーティションは 1 つで、2 つのスロットが共有します。Debian のためにパーティションを作り直す必要はありません。
- 起動するシステムは、7.3 のカーネルに組み込んだ initramfs のプログラム `init`（[init.c](https://github.com/owhinata/llm630/blob/2bfb7a3863956a01fd91e05948cdd1ffc53fb735/kernel/7.3/initramfs/init.c)）が選択します。6.18 のカーネルにも、同じ内容の `init` を組み込んでいます。`init` は、パーティションを読み取り専用でマウントします。`/debian13` に systemd があれば、パーティションを書き込み可能に再マウントし、`/debian13` をルートにします。なければ、出荷時のシステムを読み取り専用のまま起動します。
- `init` が失敗すると、カーネルパニックになり、ボードは[もう一方のスロット](../setup/boot_slots.md)から起動し直します。失敗の理由は、カーネルのログに記録されます。
- 出荷時のカーネル（スロット B）は、これまでどおり出荷時のシステムを起動します。出荷時のシステムからは、`/debian13` は通常のディレクトリとして見えます。

!!! warning "2 つのシステムは同じパーティションにあります"
    パーティションそのものが壊れると、Debian も出荷時のシステムも起動しません。起動スロットで復旧できるのは、カーネルとデバイスツリーの問題だけです。

## ビルド方法

```bash
kernel/7.3/build.sh    # 先に 1 回実行する: ドライバーと SDK のライブラリ
rootfs/build.sh        # 2 回目以降は約 5 分。ビルド成果物は build/rootfs/rootfs.tar
```

初回の `rootfs/build.sh` は、ONNX Runtime もビルドします。2026-12-23 の測定では、16 コアの PC（並列数 6）で、このビルドに約 14 分（837 秒。ソースの取得を除く）かかりました。同じ日の 2 回目以降の実行は、270 秒でした。

```mermaid
flowchart LR
  K["kernel/7.3/build.sh のビルド成果物<br>モジュール、SDK のライブラリ"] --> ADD["Debian のパッケージ以外のファイルを<br>1 つにまとめる"]
  F["rootfs/files/<br>設定ファイル"] --> ADD
  G["rootfs/gst_axera/<br>GStreamer エレメント"] --> ADD
  O["rootfs/onnxruntime/<br>ONNX Runtime、onnxruntime_perf_test"] --> ADD
  KEY["SSH の公開鍵"] --> ADD
  ADD --> MM["mmdebstrap<br>Docker コンテナの中で Debian を構築する"]
  PK["rootfs/packages<br>パッケージの一覧"] --> MM
  MM --> TAR["build/rootfs/rootfs.tar"]
  TAR --> INS["install.sh<br>ボードの /debian13 に展開"]
```

[rootfs/build.sh](https://github.com/owhinata/llm630/blob/d700a411a7aafb3cab60233731c6f47cc05adb9f/rootfs/build.sh) は、次の順に処理します。

1. Debian のパッケージに含まれないファイルを集めます。`rootfs/files/` の設定ファイル、7.3 のモジュール、SDK のライブラリ（`/opt/axera/lib` に配置）、ビルドした GStreamer エレメント（[GStreamer エレメントの実装](gstreamer_elements.md)）、ビルドした [ONNX Runtime](#onnx-runtime)、SSH の公開鍵です。
2. Docker コンテナの中で、`mmdebstrap` が arm64 の Debian を構築します。インストールするのは、[rootfs/packages](https://github.com/owhinata/llm630/blob/d56468ff96a8d10da010d755ca433b9620d23973/rootfs/packages) のパッケージと、その依存パッケージだけです。推奨パッケージはインストールしません。
3. 集めたファイルを展開し、モジュールの依存関係（`depmod`）とライブラリのキャッシュ（`ldconfig`）を再生成します。root をロックし、グループ `axera` とユーザー `debian` を作成します。SSH のホスト鍵は削除します。
4. ビルド成果物を `rootfs.tar` に、インストールされたパッケージの一覧を `packages.txt` に出力します。

- arm64 のプログラムは、コンテナの中の QEMU で実行します。QEMU の登録（binfmt_misc）はコンテナの中だけで行い、PC には何も登録しません。この方法は Linux 6.7 以降の機能を使うので、PC のカーネルは 6.7 以降である必要があります。
- このコンテナのイメージは、アプリのクロスコンパイルにも使います。ボードと同じバージョンのコンパイラーとライブラリでビルドするためです（[アプリのビルドと実行](../development/app_basics.md)）。
- `rootfs.tar` が含むモジュールは、1 つのカーネル（7.3）のものだけです。`install.sh install` は、書き込みの前に、`rootfs.tar` のモジュールが、書き込むカーネルのビルド（`build/kernel-7.3`）のモジュールと一致することを確認します。一致しない場合は、何も書き込まずに終了します。`kernel/7.3/build.sh` の後に、`rootfs/build.sh` を実行し直します。
- GStreamer エレメントは、ライブラリをコピーする SDK（`kernel/7.3/work/axera-sdk`）のヘッダーとライブラリでビルドします。`rootfs/build.sh` は、この SDK のパスを CMake に毎回指定します。
- `rootfs.tar` には Axera のファイルが含まれるので、再配布できません。

### インストールするパッケージ

| 分類 | パッケージ |
|---|---|
| システム | systemd、udev、dbus、kmod、e2fsprogs、sudo、login、Python 3 など |
| ネットワークと接続 | NetworkManager、wpa_supplicant、OpenSSH サーバー、adbd、`avahi-daemon` と `libnss-mdns`（mDNS 用） |
| 映像 | GStreamer（tools、base、good、bad）、`gstreamer1.0-nice` と libsoup（WebRTC 用） |
| 描画 | OpenCV の `core` と `imgproc` だけ |

2026-12-20 のビルドでは、パッケージは 457 個、`rootfs.tar` は約 1.0 GB でした。このサイズには、Axera のモジュールとライブラリも含まれます。`gstreamer1.0-nice`、`avahi-daemon`、`libnss-mdns` は、その後に追加しました。2026-12-24 のビルドでは、`avahi-daemon` と `libnss-mdns` の追加で、パッケージが依存パッケージを含めて 4 個増えました。

### ONNX Runtime

Debian のパッケージのほかに、ONNX Runtime 1.32.0 と、そのベンチマークツール `onnxruntime_perf_test` をインストールします。[rootfs/onnxruntime/CMakeLists.txt](https://github.com/owhinata/llm630/blob/a9c772659e4c113df61bfbc39e25de62a28db2bf/rootfs/onnxruntime/CMakeLists.txt) が、ONNX Runtime のソースを取得し（SHA-256 を固定）、ライブラリと `onnxruntime_perf_test` だけをクロスビルドします。

| 項目 | 内容 |
|---|---|
| ライブラリ | `/usr/local/lib/libonnxruntime.so.1.32.0`。シンボリックリンク `libonnxruntime.so.1` |
| ベンチマークツール | `/usr/local/bin/onnxruntime_perf_test` |
| 公開ヘッダー | `build/onnxruntime/include`（PC 上）。ルートファイルシステムにはインストールしない |

- ソースからビルドするのは、`onnxruntime_perf_test` が配布物に含まれないためです。Debian 13 のパッケージ（1.21）にも、公式の aarch64 用のアーカイブ（1.32.0）にも含まれていません（2026-12-23 に確認）。
- `rootfs/build.sh` は、GStreamer エレメントの次に ONNX Runtime をビルドします。ビルドするのは初回だけです。
- 公開ヘッダーは、[onnxruntime_benchmark](../development/onnxruntime_benchmark.md) の execution provider のビルドに使います。
- ビルド用のコンテナ（[rootfs/Dockerfile](https://github.com/owhinata/llm630/blob/e7b5bf4bd9951ac234f36db07919c06c3cdba448/rootfs/Dockerfile)）には、このビルドのために `patch` と `python3` を追加しています。
- 2026-12-23 のビルドでは、ONNX Runtime を含む `rootfs.tar` は 995 MB でした（2026-12-20 は 970 MB）。

## ユーザーと権限

| 項目 | 設定 |
|---|---|
| ユーザー | `debian` だけ。パスワードはない |
| root | ロックされており、ログインできない |
| `sudo` | パスワードを要求しない |
| `debian` が属するグループ | `sudo`、`axera`、`adm`、`video`、`audio` |
| SSH | 公開鍵認証だけ。公開鍵は `/etc/ssh/authorized_keys.d/debian` |
| ホスト名 | `llm630`。`adb devices` にもこの名前で表示される。ネットワークでは、`llm630.local`（mDNS）で参照できる |
| ロケール | `C.UTF-8` だけ。SSH のセッションも、PC の `LANG` と `LC_*` に関係なく `C.UTF-8` になる |

- グループ `axera` のユーザーは、カメラ、NPU、エンコーダーを root 権限なしで使えます。仕組みは [Axera のドライバーを Linux 6.18 で使う（OSAL）](axera_osal.md) にあります。Axera のライブラリは一部のスレッドにリアルタイム優先度を設定するので、このグループにはその設定も許可しています。
- 公開鍵を `/home` の外に置くのは、`/home` が microSD にあり、カードが交換されることがあるためです。
- パスワードがないので、USB かシリアルで接続できる人は、誰でも root 権限を取得できます（[ボードへの接続](../setup/connections.md)）。
- ロケールの設定は `/etc/locale.conf`（`LANG=C.UTF-8`）にあります。SSH のセッションでは、sshd が `LANG` と `LC_ALL` を `C.UTF-8` に設定します（[llm630.conf](https://github.com/owhinata/llm630/blob/d06613543c75baf37a771219c05afde6fceab72b/rootfs/files/etc/ssh/sshd_config.d/llm630.conf#L6-L10) の `SetEnv LANG=C.UTF-8 LC_ALL=C.UTF-8`）。PC が送る `LANG` と `LC_*` は、ボードにないロケールを指定することがあるためです。PC から受け取った `LC_TIME` などは環境変数に残りますが、`LC_ALL` が優先されます。ロケールを追加して SSH でも使うときは、この行を削除します。
- 2026-12-24 に、Linux 7.3.10 で、`LANG` が `ja_JP.UTF-8` の PC からの SSH のセッションを確認しました。`locale` と `perl` の警告は 0 行、ログイン時の `pam_env` のエラーは 0 行でした。

## 起動時に実行されるサービス

| 項目 | 内容 |
|---|---|
| モジュールの読み込み | ドライバーのモジュール 14 個（`ax_osal` と Axera の 13 個）を、決まった順に読み込む |
| `adbd` | USB だけで待ち受け、ユーザー `debian` で動作する。ネットワークの起動を待たずに開始する |
| シリアルコンソールのログイン | `ttyS0`、115200 bps。`debian` で自動的にログインする |
| SSH | 最初の起動でホスト鍵を生成する。パスワード認証と root でのログインは受け付けない |
| NetworkManager | ネットワーク接続の管理。Wi-Fi は、初期状態では設定されていない |
| `avahi-daemon` | mDNS で、`llm630.local` に応答する。サービスは公開しない |
| `boot-good.service` | 起動処理の最後に、起動成功フラグを設定する |
| ウォッチドッグ | systemd が、30 秒のタイムアウトで使う。systemd がハングすると、ボードがリセットされる |
| 時刻同期 | `systemd-timesyncd`。ネットワークに接続するまで、時刻は正しくない |

- `boot-good.service` は、モジュールの読み込み、SSH、adbd、NetworkManager の後に実行されます。起動成功フラグが設定される前にボードがリセットされると、次は出荷時のシステムが起動します（[起動スロットと復旧](../setup/boot_slots.md)）。
- スロット A のカーネルは、起動から約 5 分たってもどのプロセスもウォッチドッグを開かない場合、ボードをリセットします。Debian では systemd がウォッチドッグを開くので、このリセットは発生しません。
- Axera のライブラリのメッセージは、ジャーナルに記録されます（`journalctl _COMM=プログラム名`）。
- `llm630.local` は、ホスト名に `.local` を付けた名前です。`avahi-daemon` の設定ファイルは追加していません。PC からこの名前で接続するには、PC も mDNS の名前を解決できる必要があります（Linux では Avahi と `libnss-mdns`）。接続の手順は [ボードへの接続](../setup/connections.md#ssh) にあります。
- `libnss-mdns` により、ボードからも、ほかの `.local` の名前を解決できます。2026-12-24 の測定では、存在しない `.local` の名前の解決は、5.0 秒で失敗しました。
- 2026-12-24 に、Linux 7.3.10、Wi-Fi、Linux の PC（Avahi と `libnss-mdns`）で確認しました。PC は `llm630.local` を解決し（IPv4 と IPv6）、この名前での `ping` と SSH は成功しました。ボードは、PC の `.local` の名前を解決しました。

## /home と microSD

`/home` には、ラベルが `home` の ext4 ファイルシステムをマウントします（[fstab](https://github.com/owhinata/llm630/blob/6ddaaaf91fe8084f0524c80a062f23f69ec20342/rootfs/files/etc/fstab)）。

- マウントには、`nofail` と 10 秒のタイムアウトを指定しています。そのため、ラベルが `home` のファイルシステムが見つからなくても、ボードは起動する設計です。その場合の `/home` は、eMMC 上のディレクトリです。確認したのは、カードのラベルを変えた場合だけです。カードを抜いた状態での起動は未確認です。
- 新しいカードには `/home/debian` がありません。Debian が、起動時に自動で作成します。
- 2026-12-20 の試験では、4 回の起動のすべてで、カードがマウントされました。

カードの準備の手順は [Wi-Fi と microSD](../setup/wifi_sd.md) にあります。

## 更新時に引き継ぐデータ

`install.sh install` は、新しい `rootfs.tar` を展開し、既存の Debian と入れ替えます。

| 対象 | 更新後の状態 |
|---|---|
| SSH のホスト鍵 | 引き継ぐ |
| Wi-Fi の設定（NetworkManager の接続プロファイル） | 引き継ぐ |
| eMMC 上の `/home` | 引き継ぐ |
| microSD 上の `/home` | 変更しない |
| 更新前の Debian | `/debian13.old` に残す。それより前のものは削除する |
| そのほかの変更（`apt install` でインストールしたパッケージ、`/etc` の変更など） | 引き継がない |

パッケージを残すには、`rootfs/packages` に追加して、ルートファイルシステムをビルドし直します。

## 起動時間

測定日とカーネルのバージョンは、条件の列にあります。

| 測定区間 | 時間 | 条件 |
|---|---|---|
| 起動が完了するまで | 約 21 秒。失敗したサービスなし | 2026-12-20、Linux 6.18。`rootfs/build.sh` のビルド成果物だけを `/debian13` に展開した状態 |
| SSH で接続できるまで | 約 25 秒 | 2026-12-20、Linux 6.18。カーネルが `/debian13` を直接起動するようにした、最初の試験 |
| 起動が完了するまで（`systemd-analyze`） | 18.3 秒（カーネル 2.5 秒 + ユーザー空間 15.9 秒）。失敗したユニットなし。モジュール 14 個を読み込み、`/home` は microSD | 2026-12-24、Linux 7.3.10。7.3.10 のモジュールだけを含む `rootfs.tar` を `./install.sh install` でインストールした後。このシステムをインストール済みのボードの更新 |

## 実装で分かったこと

- Debian 13 では、`login` は必須パッケージではありません。インストールしないと、シリアルコンソールからログインできません。
- `adbd` は、既定では TCP の 5555 番ポートでも待ち受けます。ネットワークからの接続を受け付けないように、このポートでの待ち受けを無効にしています。
- 一般ユーザーの `ping` は、推奨パッケージの `linux-sysctl-defaults` がないと失敗します。そのため、このパッケージをパッケージの一覧に追加しています。
- 新しい C ライブラリ（glibc 2.41）の `memcpy` が、Axera のドライバーのメモリーへのアクセスで SIGBUS になる問題がありました。カーネル側（[OSAL](axera_osal.md)）で修正しました。
- Debian 13 は、起動のたびに、`/etc/default/locale` を `/etc/locale.conf` へのシンボリックリンクに置き換えます（`tmpfiles.d` の `debian.conf`）。`/etc/default/locale` に置いた設定ファイルはリンク切れになり、ログインのたびに `pam_env` のエラーがジャーナルに記録されました。そのため、設定を `/etc/locale.conf` に置いています。

## 未確認事項

- 有線 LAN は、ケーブルを接続しての動作確認をしていません。
- mDNS は、有線 LAN、同じホスト名のボードが 2 台ある場合、Windows と macOS の PC では未確認です。
- シリアルコンソールでのログインは、ロケールの設定を `/etc/locale.conf` に移した後、確認していません。
- microSD のラベルを変えた状態では、起動を確認しました。カードを抜いた状態での起動は未確認です。
- Buildroot の GStreamer と Python のバージョンは、調査していません。
