# ビルドとインストール

カーネルと Debian 13 を PC でビルドし、USB でボードに入れます。純正のシステムは消さずに残します。

```mermaid
flowchart LR
  S["Axera の SDK を入手"] --> K["kernel/6.18/build.sh"]
  K --> R["rootfs/build.sh"]
  R --> C["install.sh check"]
  C --> I["install.sh install"]
  I --> D["Debian 13 が起動"]
```

## 必要なもの

- M5Stack LLM630 Compute Kit。ほかのボードでは使えません。
- x86-64 の PC。Linux 6.7 以降で、Docker、Git、curl、patch、Python 3、adb が入っていること。コンパイラーはコンテナに入っているか、自動で取得します。
- USB-C のケーブル。ボードのデータ用（OTG）の端子と PC をつなぎます。
- ボードの eMMC に 4 GB 以上の空き。

## 1. Axera の SDK を入手する

Axera の [AX620E-Community-Hub](https://huggingface.co/AXERA-TECH/AX620E-Community-Hub) から `AX620E_SDK_V3.0.0_C3_20260731124903_NO37.tgz` を入手し、リポジトリの `kernel/6.18/dl/` に置きます。

ドライバーとライブラリは、このファイルから取り出します。Axera のファイルは再配布できないので、リポジトリには入っていません。

## 2. ビルドする

```bash
kernel/6.18/build.sh   # カーネル、ドライバー、SDK のライブラリ
rootfs/build.sh        # ドライバーと GStreamer の要素を含む Debian（約 5 分）
```

どちらも Docker の中で動きます。結果は `build/` にできます。

| ファイル | 内容 |
|---|---|
| `build/kernel-6.18/kernel_signed.img` | カーネル |
| `build/kernel-6.18/dtb_signed.img` | デバイスツリー |
| `build/rootfs/rootfs.tar` | Debian 13 |

`rootfs/build.sh` は、SSH の鍵 `~/.ssh/llm630` がなければ作り、その公開鍵を Debian に入れます。別の鍵を使うときは `SSH_KEY=ファイル.pub rootfs/build.sh` とします。

## 3. インストールする

ボードのデータ用（OTG）の USB-C を PC につなぎます。`adb devices` に 1 台だけ表示される状態にしてください。

```bash
./install.sh check      # ボードの状態を表示する。何も変更しない
./install.sh install    # 約 3 分
```

!!! danger "eMMC のカーネルを書き換えます"
    LLM630 Compute Kit 以外では使わないでください。終わるまで電源を切らないでください。
    書き込む前に、行うことを表示して確認を求めます。`yes` と入力すると進みます。

`install` が行うことは次のとおりです。

1. 起動用の区画（15 個）を PC の `backups/日時/` に保存します。
2. 純正のカーネルとデバイスツリーを、スロット A からスロット B へ写します（純正のシステムから入れるとき）。
3. Debian を、純正のルートファイルシステムのディレクトリ `/debian13` に展開します。
4. 6.18 のカーネルとデバイスツリーをスロット A に書き、読み返して確かめます。
5. 再起動し、Debian が起動しきるのを待ちます。

| | インストール前（出荷時） | インストール後 |
|---|---|---|
| スロット A | 純正のカーネル 4.19 | Linux 6.18 |
| スロット B | A と同じ内容 | 純正のカーネル 4.19 |
| ルートファイルシステム | 純正（Ubuntu 22.04） | 純正 + `/debian13`（Debian 13） |

!!! warning "最初のバックアップを残してください"
    最初のバックアップには純正のカーネルが入っています。元に戻すときに使うので、消さないでください。

純正のシステムは残ります。純正のカーネルはスロット B に置かれ、新しいシステムが起動しないときに自動で起動します（[起動スロットと復旧](boot_slots.md)）。

## 4. 起動を確かめる

`install` が `installed` と表示して終われば、Debian が動いています。

```bash
adb shell          # ユーザー debian のシェル
uname -r           # 6.18.70+
sudo boot-slot     # running from A, ...
```

続けて、[ボードへの接続](connections.md)と [Wi-Fi と microSD](wifi_sd.md) を設定してください。

## 更新する

カーネルや Debian を作り直したときも、同じコマンドを使います。

```bash
kernel/6.18/build.sh
rootfs/build.sh
./install.sh install
```

- それまでの Debian は `/debian13.old` として 1 世代だけ残ります。
- `/home`、Wi-Fi の設定、SSH のホスト鍵は引き継がれます。microSD の `/home` には触れません。
- Debian に加えたそのほかの変更（`apt install` したパッケージなど）は引き継がれません。

## 元に戻す

```bash
./install.sh restore backups/日時
```

バックアップのカーネルとデバイスツリーをスロット A に書きます。再起動すると、`/debian13` が残る以外は元の状態に戻ります。

`./install.sh backup` は、何も書き換えずにバックアップだけを取ります。

## うまくいかないとき

| `install.sh` の表示 | 意味と対処 |
|---|---|
| `connect one board with adb` | `adb devices` に機器が 1 台だけ出るようにします。 |
| `this board has other partitions than the LLM630 Compute Kit` | 区画の構成が違います。このボードではないので、使えません。 |
| `less than 4 GB free` | eMMC のルートファイルシステムの区画に、空きが 4 GB 以上要ります。 |
| `slot A was changed since the start: restart the board first` | 書き込みの後、まだ再起動していません。再起動してからやり直します。 |
| `the stock system started instead` | 6.18 が起動できず、純正のシステムが起動しました。失敗した起動のログが `/sys/fs/pstore` にあります。 |
