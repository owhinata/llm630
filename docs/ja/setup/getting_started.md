# ビルドとインストール

Linux 7.3 のカーネルと Debian 13 のルートファイルシステムを PC でビルドし、USB（adb）経由でボードにインストールします。出荷時のシステムは削除しません。

```mermaid
flowchart LR
  S["Axera の SDK を入手"] --> K["kernel/7.3/build.sh"]
  K --> R["rootfs/build.sh"]
  R --> C["install.sh check"]
  C --> I["install.sh install"]
  I --> D["Debian 13 が起動"]
```

## 必要なもの

- M5Stack LLM630 Compute Kit。この手順は、ほかのボードでは使えません。
- x86-64 の Linux PC（カーネル 6.7 以降）。Docker、Git、curl、patch、Python 3、adb がインストールされていること。コンパイラーは、コンテナに含まれているか、自動でダウンロードされます。
- USB-C のケーブル。ボードのデータ通信用の USB-C ポート（OTG）と PC を接続します。
- ボードの eMMC のルートファイルシステムに、4 GB 以上の空き容量があること。

## 1. リポジトリを取得する

```bash
git clone https://github.com/owhinata/llm630.git
cd llm630
```

以降の PC のコマンドは、このディレクトリ（リポジトリのルート）で実行します。

## 2. Axera の SDK を入手する

Axera の [AX620E-Community-Hub](https://huggingface.co/AXERA-TECH/AX620E-Community-Hub) から `AX620E_SDK_V3.0.0_C3_20260731124903_NO37.tgz` を入手し、リポジトリの `kernel/7.3/dl/` に置きます。このディレクトリはリポジトリに含まれていないので、先に作成します。

ドライバーとライブラリは、ビルドのときにこのアーカイブから抽出します。Axera のファイルは再配布できないので、リポジトリには含まれていません。

## 3. ビルドする

```bash
kernel/7.3/build.sh   # カーネル、ドライバー、SDK のライブラリ
rootfs/build.sh       # ドライバー、GStreamer エレメント、ONNX Runtime を含む Debian
```

どちらのスクリプトも、ビルドを Docker コンテナの中で実行します。ビルド成果物は `build/` に生成されます。

`rootfs/build.sh` の初回の実行は、ONNX Runtime のビルドで約 14 分長くかかり、2 回目以降は約 5 分です（2026-12-23、16 コアの PC での測定。2026-12-24 の、7.3 のモジュールを含む 2 回目以降のビルドは 5 分 34 秒でした）。

| ファイル | 内容 |
|---|---|
| `build/kernel-7.3/kernel_signed.img` | カーネル |
| `build/kernel-7.3/dtb_signed.img` | デバイスツリー |
| `build/rootfs/rootfs.tar` | Debian 13 |

`rootfs/build.sh` は、SSH の鍵ペア `~/.ssh/llm630` がなければ生成し、その公開鍵を Debian に登録します。別の鍵を使うときは、公開鍵のファイルを指定して `SSH_KEY=ファイル.pub rootfs/build.sh` を実行します。

## 4. インストールする

ボードのデータ通信用の USB-C ポート（OTG）を PC に接続します。`adb devices` に、デバイスが 1 台だけ表示される状態にしてください。

```bash
./install.sh check      # ボードの状態を表示する。何も変更しない
./install.sh install    # 約 3 分
```

!!! danger "eMMC のカーネルを書き換えます"
    LLM630 Compute Kit 以外では使わないでください。完了するまで電源を切らないでください。
    `install` は、書き込みの前に処理内容を表示し、確認を求めます。`yes` と入力すると続行します。

`install` は、ボードを探す前に、`build/rootfs/rootfs.tar` が、書き込むカーネルのビルド（`build/kernel-7.3`）のモジュールを含むことを確認します。確認するのは、`rootfs.tar` を最後まで読めること、カーネルのリリース名（`7.3.10+` など）のディレクトリに、ビルドのモジュール（`.ko`）がすべて同じ内容であること、`modules.dep` に `ax_osal.ko` があることです。満たさないときは、ボードに何も転送せずに終了します（[トラブルシューティング](#トラブルシューティング)）。

`install` は、次の順序で処理します。

1. 起動に関わる 15 個のパーティションを、PC の `backups/日時/` にバックアップします。Debian がスロット A で動作しているとき（更新）は、動作中のカーネルのモジュールもバックアップします。
2. Debian 13 を、出荷時のルートファイルシステムのディレクトリ `/debian13` に展開します。すでに `/debian13` があるときは、`/debian13.old` に名前を変更して残します。
3. 出荷時のシステムがスロット A から起動している場合（最初のインストール）だけ、出荷時のカーネルとデバイスツリーをスロット A からスロット B へコピーします。
4. スロット A に、デバイスツリー、7.3 のカーネルの順に書き込みます。それぞれ、書き込んだ内容を読み戻してハッシュを検証します。
5. ボードを再起動し、Debian の起動が完了するのを待ちます（`systemctl is-system-running --wait`）。

| 対象 | インストール前（出荷時） | インストール後 |
|---|---|---|
| スロット A | 出荷時のカーネル（Linux 4.19） | Linux 7.3 |
| スロット B | A と同じ内容 | 出荷時のカーネル（Linux 4.19） |
| ルートファイルシステム | 出荷時のシステム（Ubuntu 22.04） | 出荷時のシステム + `/debian13`（Debian 13） |

!!! warning "最初のバックアップを残してください"
    最初のバックアップには、出荷時のカーネルが含まれています。出荷時のカーネルに戻すときに使うので、削除しないでください。

インストールの後も、出荷時のシステムは残ります。出荷時のカーネルは、スロット B にあります。7.3 の起動が完了する前にボードがリセットされると、次はスロット B の出荷時のシステムが起動します（[起動スロットと復旧](boot_slots.md)）。

このシステムをインストール済みのボードでは、7.3.10 の `./install.sh install` が 117 秒で成功しました（2026-12-24 の測定、1 回）。出荷時のシステムからの `install` は、7.3 では未確認です（6.18 では実行済み）。

## 5. 起動を確認する

`install` が `installed` と表示して終了すれば、Debian の起動は完了しています。

```bash
adb shell          # PC で実行する。ユーザー debian のシェルにログインする
uname -r           # ボードのシェルで実行する。7.3.10+ と表示される
sudo boot-slot     # running from A, ... と表示される
```

続けて、[ボードへの接続](connections.md)の手順でボードに接続し、必要に応じて [Wi-Fi と microSD](wifi_sd.md) を設定してください。

## カーネルと Debian を更新する

カーネルまたは Debian をビルドし直したときも、同じコマンドでインストールします。

```bash
kernel/7.3/build.sh
rootfs/build.sh
./install.sh install
```

`rootfs.tar` が含むモジュールは、`rootfs/build.sh` を実行したときのカーネルのものだけです。6.18 が標準だったときのビルド成果物から更新するときは、SDK のアーカイブを `kernel/7.3/dl/` に置き、`kernel/7.3/build.sh` と `rootfs/build.sh` の両方を実行し直します。

- 更新前の Debian は、`/debian13.old` として 1 世代だけ残ります。
- `/home`、Wi-Fi の設定、SSH のホスト鍵は、新しい Debian に引き継がれます。microSD の `/home` は変更しません。
- Debian に加えたそのほかの変更（`apt install` でインストールしたパッケージなど）は、引き継がれません。

## カーネルだけを入れ替える

`./install.sh kernel VERSION` は、インストール済みの Debian を残したまま、スロット A のカーネルだけを入れ替えます。`VERSION` は `6.18` または `7.3` です。`install` の後のボードは、7.3 で動作しています。それぞれのカーネルの構成は、[Linux 6.18 カーネル](../technical/kernel_6.18.md)と [Linux 7.3 カーネル](../technical/kernel_7.3.md)を参照してください。

```bash
kernel/6.18/build.sh       # ビルド成果物は build/kernel-6.18 に生成される
./install.sh kernel 6.18   # Linux 6.18 に入れ替える
./install.sh kernel 7.3    # Linux 7.3 に戻す
```

!!! danger "eMMC のカーネルを書き換えます"
    LLM630 Compute Kit 以外では使わないでください。完了するまで電源を切らないでください。
    `kernel` は、書き込みの前に処理内容を表示し、確認を求めます。`yes` と入力すると続行します。

前提は、次の 2 つです。

- Debian がスロット A から動作していること。出荷時のシステムが動作しているときは、先に `./install.sh install` を実行します。
- `kernel/VERSION/build.sh` のビルド成果物（`build/kernel-VERSION` の `kernel_signed.img`、`dtb_signed.img`、モジュール）があること。`kernel/6.18/build.sh` は、Axera の SDK のアーカイブを `kernel/6.18/dl/` から読み込むので、`kernel/7.3/dl/` と同じアーカイブをここにも置きます。

`kernel` は、次の順序で処理します。

1. スロット B に、書き込むカーネルとは別のカーネルがあることを確認します。
2. スロット A のデバイスツリーとカーネルの 2 つのパーティションと、動作中のカーネルのモジュール（`/lib/modules/リリース`）を、PC の `backups/日時/` にバックアップします。
3. デバイスツリー、カーネル、`build/kernel-VERSION` のモジュールをボードに転送し、ハッシュを検証します。モジュールは、インストール済みのモジュールとは別のディレクトリに展開し、`depmod` を実行します。ここまでの処理が失敗したときは、インストール済みのモジュールとスロット A は変更されません。
4. モジュールを、Debian の `/lib/modules` に配置します。同じリリースのモジュールは入れ替え、ほかのカーネルのモジュールは残します。
5. スロット A に、デバイスツリー、カーネルの順に書き込みます。それぞれ、書き込んだ内容を読み戻してハッシュを検証します。
6. ボードを再起動し、Debian の起動が完了するのを待ちます。

完了すると、`runs バージョン; the kernel before is in バックアップ` と表示します。`./install.sh kernel 7.3` の実行は、45 秒と 43 秒でした（2026-12-23 の測定、2 回。7.3.10 から 7.3.10 への入れ替え）。7.3.10 から 6.18.70 への入れ替え（`./install.sh kernel 6.18`）は 43 秒、6.18.70 から 7.3.10 への入れ替えは 45 秒でした（同じ日の測定、各 1 回）。

`install` との違いは、次のとおりです。

- `kernel` は、スロット B を変更しません。Debian で変更するのは、`/lib/modules` だけです。
- `kernel` のバックアップに含まれるのは、`12-dtb.img`、`14-kernel.img`、`modules-リリース.tar`（書き込む前のカーネルのモジュール）です。カーネルとモジュールは、同じビルドの組み合わせで使用します。`restore` にこのバックアップを指定すると、3 つとも書き戻します。
- `install` は、常に `build/kernel-7.3` のカーネルを書き込み、Debian を `rootfs.tar` の内容と入れ替えます。`install` を実行すると、カーネルは 7.3 に戻り、`kernel` で追加したモジュール（6.18 のモジュールなど）は引き継がれません。

## 出荷時のカーネルに戻す

```bash
./install.sh restore backups/日時
```

`restore` は、指定したバックアップの `12-dtb.img` と `14-kernel.img`（スロット A のデバイスツリーとカーネル）を、スロット A に書き込みます。`install` と `backup` のバックアップには 15 個のパーティションが、`kernel` のバックアップにはこの 2 個のパーティションが保存されています。どちらの場合も、`restore` が使うパーティションはこの 2 つだけです。バックアップに `modules-リリース.tar`（Debian がスロット A で動作しているときに保存される、そのカーネルのモジュール）があるときは、Debian の `/lib/modules/リリース` も書き戻します。書き戻すファイルは、バックアップの `SHA256SUMS` の記録で決まります。記録されたファイルがない、またはハッシュが一致しないときは、何も書き込まずに終了します。

出荷時のカーネルが含まれているのは、最初のバックアップです。最初のバックアップを指定して `restore` を実行し、ボードを再起動すると、出荷時のシステムが起動します。

`restore` は、スロット B を復元しません。ルートファイルシステムも、上のモジュールを除いて復元しません。`/debian13` と `/debian13.old` は残ります。

`./install.sh backup` は、バックアップだけを作成します。起動に関わるパーティションは書き換えません。

## トラブルシューティング

| `install.sh` の表示 | 意味と対処 |
|---|---|
| `connect one board with adb` | `adb devices` に、デバイスが 1 台だけ表示される状態にします。 |
| `this board has other partitions than the LLM630 Compute Kit` | パーティションの構成が、LLM630 Compute Kit の構成と一致しません。このボードには使えません。 |
| `does not have the modules of build/kernel-7.3 (7.3.10+): run rootfs/build.sh after kernel/7.3/build.sh`（先頭に `rootfs.tar` のパスが付く。括弧の中は、ビルドしたカーネルのリリース名） | `build/rootfs/rootfs.tar` のモジュールが、`install` が書き込むカーネルのビルド（`build/kernel-7.3`）のモジュールと一致しません。6.18 が標準だったときにビルドした `rootfs.tar` や、カーネルをビルドし直す前の `rootfs.tar` で表示されます。ボードには何も転送されていません。`rootfs/build.sh` を実行し直します（カーネルが未ビルドなら、先に `kernel/7.3/build.sh`）。 |
| `is not a complete tar file: run rootfs/build.sh`（先頭に `rootfs.tar` のパスが付く） | `build/rootfs/rootfs.tar` を最後まで読めません。ビルドが途中で終了した、またはファイルが破損している可能性があります。ボードには何も転送されていません。`rootfs/build.sh` を実行し直します。 |
| `less than 4 GB free` | eMMC のルートファイルシステムのパーティションに、4 GB 以上の空き容量が必要です。 |
| `slot A was changed since the start: restart the board first` | スロット A に書き込んだ後、ボードを再起動していません。再起動してから、もう一度実行します。 |
| `the stock system started instead` | スロット A のカーネル（6.18 または 7.3）の起動に失敗し、出荷時のシステムが起動しました。失敗した起動のログは、出荷時のシステムの `/sys/fs/pstore` または `/var/lib/systemd/pstore` にあります。 |
| `this needs our Debian, running from slot A; see: ./install.sh install` | `kernel` の実行時に、Debian がスロット A から動作していません。先に `./install.sh install` を実行します。 |
| `usage: ./install.sh kernel VERSION, after kernel/VERSION/build.sh` | バージョンの指定がないか、`build/kernel-VERSION` に `kernel_signed.img` と `dtb_signed.img` がありません。`kernel/VERSION/build.sh` を実行します。 |
| `the modules of リリース are not complete; those on the board are as before` | モジュールの転送、展開、`depmod` のいずれかが失敗しました。インストール済みのモジュールとスロット A は変更されていません。もう一度実行します。 |
| `the backup has lost ファイル`、`SHA256SUMS of the backup does not name ファイル`、`the backup is damaged` | `restore` に指定したバックアップのファイルが、`SHA256SUMS` の記録と一致しません。ファイルがない、記録にないモジュールがある、内容が壊れている、のいずれかです。ボードには何も書き込まれていません。別のバックアップを指定します。 |
| `no modules in build/kernel-VERSION` | `build/kernel-VERSION` に、モジュールのビルド成果物がありません。`kernel/VERSION/build.sh` を実行します。 |
