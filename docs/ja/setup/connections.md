# ボードへの接続

Debian には、adb、シリアル、SSH の 3 つの方法で入れます。ユーザーは `debian` です。

| 方法 | 使い方 | 向いている場面 |
|---|---|---|
| adb（USB） | `adb shell` | ふだんの作業。アプリの配置と実行もこれを使います |
| シリアル | 115200 bps | 起動のログを見る。カーネルを試すとき |
| SSH（ネットワーク） | `ssh -i ~/.ssh/llm630 debian@アドレス` | USB をつながずに使う |

## ログインの決まり

- ユーザーは `debian` だけです。root ではログインできません。
- **パスワードはありません。** adb とシリアルは何も聞かずにシェルに入り、`sudo` もパスワードを聞きません。
- SSH は、ビルドのときに入れた鍵だけを受け付けます。パスワードでは入れません。

!!! warning "ボードを手にした人は root になれます"
    USB かシリアルをつなげば、誰でもパスワードなしでシェルに入れて `sudo` が使えます。人の手が届く場所に置くときは注意してください。

## adb（USB）

ボードのデータ用（OTG）の USB-C を PC につなぎます。どちらの端子か分からないときは、つないで `adb devices` に機器が出るほうです。

```bash
adb devices                 # llm630  device
adb shell                   # ユーザー debian のシェル
adb push ファイル /home/debian/work/
adb pull /home/debian/work/ファイル .
```

`adb devices` に出る名前 `llm630` は、ボードのホスト名です。

ボードで動くサーバーのポートを PC から開くには、`adb forward` を使います。アプリの `run` ターゲットは、これを自動で行います（[アプリのビルドと実行](../development/app_basics.md)）。

```bash
adb forward tcp:8080 tcp:8080   # PC の 127.0.0.1:8080 → ボードの 8080
```

## シリアル

ボードには USB-C が 2 つあります。adb に使うデータ用（OTG）ではないほうは、USB とシリアルの変換チップにつながっています。こちらを PC につなぐと、PC にシリアルの機器（`/dev/ttyACM0` など）が現れます。速度は 115200 bps です。

```bash
picocom -b 115200 /dev/ttyACM0
```

電源を入れた直後からのログが見えます。Debian が起動すると、ユーザー `debian` で自動でログインします。

ネットワークも adb も使えなくなったときに、頼れるのはシリアルです。カーネルやデバイスツリーを変えて試すときは、必ずつないでおいてください。

## SSH

ボードをネットワークにつないでから使います（[Wi-Fi の設定](wifi_sd.md)）。

```bash
ssh -i ~/.ssh/llm630 debian@ボードのアドレス
```

- 鍵 `~/.ssh/llm630` は、`rootfs/build.sh` が作ります。別の鍵を使うには、`SSH_KEY=ファイル.pub rootfs/build.sh` でビルドします。
- 公開鍵は `/home` ではなく `/etc/ssh/authorized_keys.d/debian` に入ります。microSD を差し替えても SSH で入れます。
- ホスト鍵はボードが最初の起動で作り、[更新](getting_started.md#更新する)のときも引き継がれます。

ボードのアドレスは、ボードの上で `hostname -I` を実行すると分かります。

## 電源を切る

ケーブルを抜く前に、ボードを止めてください。

```bash
sudo poweroff
```

## 純正のシステムを起動したとき

[スロット B](boot_slots.md) の純正のシステムは、ログインの方法が違います。`adb shell` は root のシェルになり、SSH も root を使います。ユーザー `debian` と鍵 `~/.ssh/llm630` は、Debian だけのものです。
