# Wi-Fi と microSD

インストールした直後の Debian は、Wi-Fi につながっていません。`/home` は eMMC にあります。ここでは、Wi-Fi の設定と、microSD を `/home` にする方法を説明します。

## Wi-Fi

ボードの Wi-Fi は ESP32-C6 で、**2.4 GHz だけ**を使えます。**付属の外付けアンテナを付けてください。** 外すと、電波は約 20 dB 弱くなりました。

adb かシリアルでボードに入り、NetworkManager の `nmcli` で設定します。

```bash
nmcli device wifi list                      # 見えているアクセスポイント
nmcli device wifi connect 名前 --ask        # パスワードを聞かれる
hostname -I                                 # ボードのアドレス
```

設定はボードに保存され、次の起動からは自動でつながります。[更新](getting_started.md#更新する)のときも引き継がれます。

### 電波の強さを見る

`nmcli device wifi list` の `SIGNAL` は dBm ではなく、0〜100 の値です。NetworkManager は −40 dBm 以上を 100、−100 dBm を 0 として換算します（75 は −55 dBm）。実際の dBm は次で見られます。

```bash
cat /proc/net/wireless
```

このボードでは、すぐそばのアクセスポイントでも −55 dBm 前後でした。

### 電波が弱いと映像が途切れるとき

電波が弱いと（−70 dBm より下）、ボードは 30 秒ごとにもっとよいアクセスポイントを探します。その間、1.7 秒ほど通信が止まります。これを防ぐには、接続を 1 つのアクセスポイントに固定します。BSSID は `nmcli device wifi list` で分かります。

```bash
sudo nmcli connection modify 名前 wifi.bssid BSSID
sudo nmcli connection up 名前
```

## microSD を /home にする

Debian は、ラベルが `home` の ext4 ファイルシステムを `/home` として使います。アプリは `/home/debian/work/` に置くので、microSD を使えば eMMC を消費しません。

### カードを用意する

PC で、カードの区画を ext4 で初期化し、ラベルを `home` にします。

!!! danger "カードの中身はすべて消えます"
    `/dev/sdX1` は、カードの区画の名前に置き換えてください。`lsblk` で確かめられます。間違えると、PC のほかのディスクを消します。

```bash
sudo mkfs.ext4 -L home /dev/sdX1
```

### 使う

カードをボードに差してから、電源を入れます。新しいカードには、起動のときにホームディレクトリ `/home/debian` が自動で作られます。

```bash
findmnt /home      # 1 行表示されれば、カードを使っている。何も出なければ eMMC の中のディレクトリ
```

- カードがなくても、ボードは起動します。そのときの `/home` は eMMC の中のディレクトリです。
- eMMC の `/home` にあったファイルは、カードには移りません。要るものは自分で写してください。
- SSH の鍵は `/home` の外にあるので、カードを替えても SSH で入れます。
