# ボードへの接続

Debian には、adb、シリアル、SSH の 3 種類の方法でログインできます。ログインに使うユーザーは `debian` です。

| 方法 | 使い方 | 主な用途 |
|---|---|---|
| adb（USB） | `adb shell` | 通常の開発作業。アプリの転送と実行にも使います |
| シリアル | 115200 bps | 起動ログの確認。カーネルを変更したときの動作確認 |
| SSH（ネットワーク） | `ssh -i ~/.ssh/llm630 debian@llm630.local` | USB を接続せずに使う |

## ログインと認証方式

- ログインできるユーザーは `debian` だけです。root ではログインできません。
- **パスワードは設定されていません。** adb とシリアルでは、認証なしでシェルが起動します。`sudo` もパスワードの入力は不要です。
- SSH は公開鍵認証だけを許可します。ビルド時に登録した公開鍵でログインします。パスワードではログインできません。

!!! warning "ボードに物理的にアクセスできる人は、root 権限を取得できます"
    USB かシリアルを接続すれば、誰でもパスワードなしでシェルにログインでき、`sudo` を使えます。ほかの人が触れられる場所にボードを置くときは、注意してください。

## adb（USB）

ボードのデータ用（OTG）の USB-C ポートを PC に接続します。どちらのポートか分からないときは、接続して `adb devices` を実行します。デバイスが表示されるほうが OTG ポートです。

次のコマンドは、PC で実行します。

```bash
adb devices                 # llm630  device
adb push ファイル /home/debian/work/
adb pull /home/debian/work/ファイル .
```

`adb devices` に表示される名前 `llm630` は、ボードのホスト名です。

ボードのシェルにログインするには、PC で `adb shell` を実行します。これ以降に入力するコマンドは、ボード上で実行されます。

```bash
adb shell                   # ユーザー debian のシェル
```

ボード上で動作するサーバーに PC からアクセスするには、`adb forward` でボードのポートを PC に転送します（ポートフォワーディング）。このコマンドも PC で実行します。アプリの `run` ターゲットは、アプリの `CMakeLists.txt` で指定したポートを自動で転送します（[アプリのビルドと実行](../development/app_basics.md)）。

```bash
adb forward tcp:8080 tcp:8080   # PC の 127.0.0.1:8080 → ボードの 8080
```

## シリアル

ボードには USB-C ポートが 2 つあります。adb に使うデータ用（OTG）ではないほうのポートは、USB シリアル変換 IC に接続されています。このポートを PC に接続すると、PC にシリアルデバイス（`/dev/ttyACM0` など）が現れます。通信速度は 115200 bps です。

```bash
picocom -b 115200 /dev/ttyACM0
```

電源を入れた直後からのログを確認できます。Debian が起動すると、ユーザー `debian` で自動ログインします。

ネットワークと adb の両方が使えなくなった場合でも、シリアルからはボードの状態を確認できます。カーネルやデバイスツリーを変更して動作を確認するときは、必ずシリアルを接続しておいてください。

## SSH

ボードをネットワークに接続してから使います（[Wi-Fi の設定](wifi_sd.md)）。

```bash
ssh -i ~/.ssh/llm630 debian@llm630.local
```

`llm630.local` は、ボードのホスト名に `.local` を付けた mDNS（マルチキャスト DNS）の名前です。ボードの Avahi が、同じネットワークの中でこの名前に応答します。ボードのアドレスを調べる必要はありません。PC にも、`.local` の名前を解決する機能が必要です。Linux の PC では、Avahi と `libnss-mdns` を使います。

- 鍵ペア `~/.ssh/llm630` がない場合は、`rootfs/build.sh` が生成します。別の公開鍵を登録するには、`SSH_KEY=ファイル.pub rootfs/build.sh` でビルドします。
- 公開鍵は `/home` ではなく `/etc/ssh/authorized_keys.d/debian` に配置されます。microSD を交換しても SSH でログインできます。
- ホスト鍵は、ボードが最初の起動時に生成します。[更新](getting_started.md#カーネルと-debian-を更新する)のときも引き継がれます。
- SSH のセッションのロケールは `C.UTF-8` です。ボードにあるロケールは `C.UTF-8` だけなので、sshd が `LANG` と `LC_ALL` を `C.UTF-8` に設定します（`/etc/ssh/sshd_config.d/llm630.conf` の `SetEnv LANG=C.UTF-8 LC_ALL=C.UTF-8`）。PC から受け取った `LC_TIME` などは環境変数に残りますが、`LC_ALL` が優先されます。ロケールを追加して SSH でも使うときは、この行を削除します。

PC が `.local` の名前を解決できないときは、`llm630.local` の代わりにボードのアドレスを指定します。ボードのアドレスは、ボード上で `hostname -I` を実行すると確認できます。

2026-12-24 に、Linux 7.3.10、Wi-Fi、Linux の PC（Avahi と `libnss-mdns`）の条件で、次のことを確認しました。

- PC が `llm630.local` を IPv4 と IPv6 のアドレスに解決し、この名前での `ping` と SSH が成功しました。ホスト鍵は、アドレスで接続したときと同じでした。
- `LANG=ja_JP.UTF-8` の PC からの SSH のセッションで、ロケールは `C.UTF-8` になり、`locale` と `perl` の警告は 0 行でした。

有線 LAN、同じホスト名のボードが同じネットワークに 2 台あるとき、Windows と macOS の PC からの名前解決は、未確認です。

## 電源を切る

ケーブルを抜く前に、ボードをシャットダウンしてください。

```bash
sudo poweroff
```

## 出荷時のシステムを起動したとき

[スロット B](boot_slots.md) の出荷時のシステムは、ログインの方法が異なります。`adb shell` は root のシェルになり、SSH でも root を使います。ユーザー `debian` と鍵 `~/.ssh/llm630` は、Debian でのみ使えます。
