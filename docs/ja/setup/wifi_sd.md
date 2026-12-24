# Wi-Fi と microSD

インストール直後の Debian は、Wi-Fi に接続していません。`/home` は eMMC にあります。このページでは、Wi-Fi の設定と、microSD を `/home` にマウントする方法を説明します。

## Wi-Fi

ボードの Wi-Fi には ESP32-C6 を使っています。対応する周波数帯は **2.4 GHz だけ**です。**付属の外付けアンテナを取り付けてください。** 測定では、アンテナを外すと受信信号強度が約 20 dB 下がりました。

adb かシリアルでボードにログインし、NetworkManager の `nmcli` で設定します。

```bash
nmcli device wifi list                      # 検出されたアクセスポイントの一覧
nmcli device wifi connect SSID --ask        # パスワードの入力を求められる
hostname -I                                 # ボードのアドレス
```

`SSID` は、接続するアクセスポイントの SSID に置き換えてください。設定はボードに保存され、次の起動からは自動で接続します。[更新](getting_started.md#カーネルと-debian-を更新する)のときも引き継がれます。

接続後は、同じネットワークの PC から、ボードを `llm630.local` という名前で参照できます（マルチキャスト DNS）。SSH の手順は[ボードへの接続](connections.md#ssh)を参照してください。

### 受信信号強度を確認する

`nmcli device wifi list` の `SIGNAL` は dBm ではなく、0〜100 の値です。NetworkManager は −40 dBm 以上を 100、−100 dBm を 0 として換算します（75 は −55 dBm）。dBm 単位の受信信号強度は、次のコマンドで確認できます。

```bash
cat /proc/net/wireless
```

このボードでの測定では、近くに設置したアクセスポイントでも −55 dBm 前後でした。

### 受信信号強度が低いと映像が途切れるとき

NetworkManager は、wpa_supplicant にバックグラウンドスキャンの設定 `bgscan`（値は `simple:30:-70:86400`）を渡します。バックグラウンドスキャンは、接続を保ったまま、ほかのアクセスポイントを探す処理です。この設定では、受信信号強度が −70 dBm より低いと、ボードは 30 秒ごとにバックグラウンドスキャンを実行します。測定では、スキャンのたびに通信が約 1.7 秒止まりました（UDP の送信中に 8 回確認）。

この途切れを防ぐには、接続先を 1 つのアクセスポイントに固定します。BSSID は `nmcli device wifi list` で確認できます。

```bash
sudo nmcli connection modify 接続プロファイル名 wifi.bssid BSSID
sudo nmcli connection up 接続プロファイル名
```

接続プロファイル名は、`nmcli connection show` で確認できます。`nmcli device wifi connect` で作成した接続では、SSID と同じ名前になります。

## microSD を /home にマウントする

Debian は、ラベルが `home` の ext4 ファイルシステムを `/home` にマウントします。アプリは `/home/debian/work/` に配置するので、microSD を使うと、アプリが eMMC の容量を消費しません。

### カードを用意する

PC で、microSD カードのパーティションを ext4 で初期化し、ラベルを `home` にします。

!!! danger "指定したパーティションのデータは消えます"
    `/dev/sdX1` は、microSD カードのパーティションのデバイス名に置き換えてください。デバイス名は `lsblk` で確認できます。パーティションがマウントされている場合は、先にアンマウントしてください。デバイス名を間違えると、PC のほかのディスクのデータを失います。

```bash
sudo mkfs.ext4 -L home /dev/sdX1
```

### カードを挿入してマウントを確認する

カードをボードに挿入してから、電源を入れます。新しいカードには、起動時にホームディレクトリ `/home/debian` が自動で作成されます。

```bash
findmnt /home      # 1 行表示されれば、カードがマウントされている。何も表示されなければ、/home は eMMC 上のディレクトリ
```

- `/etc/fstab` で `nofail` と `x-systemd.device-timeout=10s` を指定しているので、ラベルが `home` のファイルシステムが見つからなくても、ボードは起動する設計です。その場合の `/home` は eMMC 上のディレクトリです。確認したのは、カードのラベルを変えた場合だけです。カードを抜いた状態での起動は未確認です。
- eMMC の `/home` にあったファイルは、カードにはコピーされません。必要なファイルは手動でコピーしてください。
- SSH の公開鍵は `/home` の外にあるので、カードを交換しても SSH でログインできます。
