# アプリのビルドと実行

アプリは PC でビルドし、USB（adb）でボードに送って動かします。コンパイラーとボード用のライブラリはコンテナに入っているので、PC に入れるものは Docker と adb だけです。

```mermaid
flowchart LR
  subgraph PC["PC"]
    direction TB
    SRC["apps/NAME/<br>CMakeLists.txt、src/"]
    C["llm630 cmake<br>（コンテナの中でクロスコンパイル）"]
    OUT["build/NAME/"]
    SRC --> C --> OUT
  end
  subgraph BOARD["ボード（Debian 13）"]
    W["/home/debian/work/NAME/"]
  end
  OUT -- "deploy: adb で、変わったファイルだけ送る" --> W
  W -- "run: 実行し、ポートを PC に開く" --> PC
```

## 準備

- [ビルドとインストール](../setup/getting_started.md)が済み、Debian が動いているボードを USB でつないであること。
- `kernel/6.18/build.sh` を実行してあること。アプリは、そこで取り出した SDK のヘッダーとライブラリを使います。SDK だけなら `kernel/6.18/build.sh sdk` で取り出せます。

## llm630 コマンド

```bash
source apps/llm630.sh                                      # シェルごとに 1 回。bash と zsh で使える
llm630 cmake -G Ninja -S apps/camera_detect -B build/camera_detect
llm630 cmake --build build/camera_detect                  # ビルドだけ
llm630 cmake --build build/camera_detect --target deploy  # 変わったファイルを /home/debian/work/camera_detect へ送る
llm630 cmake --build build/camera_detect --target run     # deploy してから実行する。Ctrl-C で終わる
llm630 ctest --test-dir build/camera_detect               # 全テスト。-LE board でボードを使わないものだけ
```

`llm630` は、後ろに書いたコマンドをコンテナの中で実行します。

- リポジトリの中なら、どのディレクトリでも使えます。
- CMake のツールチェーンファイルは自動で指定されます。
- コンテナは PC のネットワークを共有し、PC の adb サーバーを通してボードに接続します。
- 最初の実行ではコンテナのイメージを作るので、数分かかります。
- `~/.bashrc` に `source` の行をフルパスで書いておくと、いつでも使えます。スクリプトからは `apps/llm630.sh cmake ...` と書けます。

## ターゲットとオプション

| ターゲット | 行うこと |
|---|---|
| （なし） | ビルドする |
| `deploy` | ビルドし、`install` で指定したファイルを `/home/debian/work/プロジェクト名/` へ送る。大きさか時刻が変わったファイルだけを送る |
| `run` | `deploy` の後、ボードで実行する。アプリがポートを使う場合は、PC の同じ番号のポートに開く |

最初の `cmake` で、次のオプションを指定できます。

| オプション | 意味 |
|---|---|
| `-DMODEL=ファイル` | 純正のモデルの代わりに、PC にあるモデルを使う。`ファイル.names`（クラスの名前）があれば一緒に送る |
| `-DRUN_COMMAND='コマンド'` | `run` で実行するコマンドを変える。`@MODEL@` はモデルの名前に置き換わる |

```bash
llm630 cmake -S apps/camera_detect -B build/camera_detect \
    -DMODEL=models/out/yolo26n-480-npu2.axmodel \
    -DRUN_COMMAND='./camera_detect --frames 100 @MODEL@'
```

`-DMODEL` を指定しないとき、`deploy` は純正のシステムに入っているモデルを、ボードの中でアプリのディレクトリへ写します。

## テスト

`ctest` で動くテストは 2 種類あります。

| 種類 | 動く場所 | 内容 |
|---|---|---|
| `usage` | PC（QEMU） | プログラムが SDK のライブラリと一緒に起動し、引数の説明を表示する |
| ラベル `board` | ボード | `deploy` の後、ボードでコマンドを実行し、終了コードと出力を確かめる |

```bash
llm630 ctest --test-dir build/camera_detect -LE board   # ボードなしで動くものだけ
llm630 ctest --test-dir build/camera_detect             # 全部
```

## 新しいアプリを作る

アプリは `apps/アプリ名/` に、`CMakeLists.txt` と `src/` を置きます。既存のアプリの `CMakeLists.txt` を写して直すのが早道です。次は最小の例です。

```
apps/hello/
├── CMakeLists.txt
└── src/
    └── main.cc
```

```cmake
cmake_minimum_required(VERSION 3.16)
project(hello CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

add_executable(hello src/main.cc)
target_compile_options(hello PRIVATE -Wall -Wextra)

# deploy がボードへ送るもの
install(TARGETS hello DESTINATION .)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../cmake/llm630-board.cmake)
llm630_add_board_targets(RUN "./hello")
```

```bash
llm630 cmake -G Ninja -S apps/hello -B build/hello
llm630 cmake --build build/hello --target run
```

### CMake の部品

| 関数 | ファイル | 役割 |
|---|---|---|
| `target_link_axera(ターゲット ライブラリ...)` | `cmake/axera-sdk.cmake` | Axera の SDK のライブラリをリンクする。名前は `ax_` を除いて書く（`sys`、`engine`、`ivps`、`venc` など） |
| `llm630_add_board_targets(RUN "コマンド" [STOCK_MODEL パス] [PORT 番号])` | `cmake/llm630-board.cmake` | `deploy` と `run` を作る。`STOCK_MODEL` は純正のシステムの `/opt/m5stack/data` の中のモデル、`PORT` は実行中に PC へ開くポート |
| `llm630_add_usage_test()` | 同上 | 引数なしで起動すると `usage: ` を表示することを、PC で確かめるテスト |
| `llm630_add_board_test(名前 "コマンド" "パターン")` | 同上 | ボードでコマンドを実行し、成功して出力がパターンに合うことを確かめるテスト |

SDK を使うアプリは、[camera_detect の CMakeLists.txt](https://github.com/owhinata/llm630/blob/52791121671a307913e63f094900437e95404f70/apps/camera_detect/CMakeLists.txt) が見本になります。

### コードの書き方

- C は `.c` と `.h`、C++ は `.cc` と `.h`。
- Google のスタイル（`clang-format -style=google`）。
- `cpplint` のエラーを、次のフィルターで 0 件にします。

```bash
cpplint --filter=-legal/copyright,-build/include_subdir,-build/namespaces,-build/c++11,-runtime/references,-build/include_order ファイル...
```

## OpenCV と GStreamer を使う

```cmake
find_package(OpenCV REQUIRED COMPONENTS core imgproc)
find_package(PkgConfig REQUIRED)
pkg_check_modules(GST REQUIRED IMPORTED_TARGET gstreamer-1.0 gstreamer-app-1.0 gstreamer-video-1.0)
target_link_libraries(myapp PRIVATE ${OpenCV_LIBS} PkgConfig::GST)
```

OpenCV は `core` と `imgproc` だけが入っています。`imgcodecs` などを使うには、パッケージを 2 か所に追加します。

- ビルド用: `rootfs/Dockerfile` に `libopencv-imgcodecs-dev:arm64`
- ボード用: `rootfs/packages` に `libopencv-imgcodecs410`

インストール済みのボードには、`sudo apt install` で入れられます。

## ボードの上での決まり

- **カメラと NPU を使えるプログラムは、同時に 1 つだけです。** 前のアプリを止めてから次を動かしてください。
- カメラ、NPU、エンコーダーは、グループ `axera` のユーザーなら root でなくても使えます。`debian` はこのグループに入っています。
- SDK のライブラリは `/opt/axera/lib` にあります。純正のシステムの `/opt/lib` にあるものは版が古いので、混ぜて使えません。

### ログを見る

Axera のライブラリのメッセージは、journal に入ります。

```bash
journalctl _COMM=camera_detect            # プログラムの名前で絞る
cat /proc/ax_proc/logctl                  # 今のログの量
echo ulog console > /proc/ax_proc/logctl  # ライブラリのメッセージを端末に出す
echo klog all 3 > /proc/ax_proc/logctl    # ドライバーはエラーだけにする
```
