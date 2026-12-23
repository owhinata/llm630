# アプリのビルドと実行

アプリは PC でビルドし、USB（adb）でボードに転送して実行します。コンパイラーとボード用のライブラリはコンテナに含まれているので、PC にインストールするのは Docker と adb だけです。

```mermaid
flowchart LR
  subgraph PC["PC"]
    direction TB
    SRC["apps/NAME/<br>CMakeLists.txt、src/"]
    C["llm630 cmake<br>（コンテナ内でクロスコンパイル）"]
    OUT["build/NAME/"]
    SRC --> C --> OUT
  end
  subgraph BOARD["ボード（Debian 13）"]
    W["/home/debian/work/NAME/"]
  end
  OUT -- "deploy: adb で、変更されたファイルだけを転送する" --> W
  W -- "run: 実行し、指定したポートを PC に転送する" --> PC
```

## 準備

- [ビルドとインストール](../setup/getting_started.md)が完了し、Debian が起動しているボードを USB で接続していること。
- `kernel/7.3/build.sh` を実行済みであること。アプリは、このスクリプトが SDK から `kernel/7.3/work/axera-sdk` に抽出したヘッダーとライブラリを使います。SDK のヘッダーとライブラリだけを抽出するには、`kernel/7.3/build.sh sdk` を実行します。
- SDK のディレクトリは、CMake のキャッシュ変数 `AX_SDK_DIR` に保存されます。Linux 6.18 が標準だったときに作成したビルドディレクトリは、`llm630 cmake -U AX_SDK_DIR build/NAME` を実行するまで、`kernel/6.18/work/axera-sdk` を使い続けます。

## llm630 コマンド

```bash
source apps/llm630.sh                                      # シェルごとに 1 回。bash と zsh で使える
llm630 cmake -G Ninja -S apps/camera_detect -B build/camera_detect
llm630 cmake --build build/camera_detect                  # ビルドだけ
llm630 cmake --build build/camera_detect --target deploy  # 変更されたファイルを /home/debian/work/camera_detect へ転送する
llm630 cmake --build build/camera_detect --target run     # deploy してから実行する。Ctrl-C で終了する
llm630 ctest --test-dir build/camera_detect               # すべてのテスト。-LE board を付けると、ボードを使わないテストだけ
```

`llm630` は、引数に指定したコマンドをコンテナ内で実行します。

- リポジトリ内であれば、どのディレクトリでも実行できます。
- CMake のツールチェーンファイルは自動で指定されます。
- コンテナは PC のネットワークを共有し、PC の adb サーバーを経由してボードに接続します。
- 初回の実行ではコンテナイメージをビルドするので、数分かかります。
- `~/.bashrc` に `source` の行をフルパスで書いておくと、新しいシェルでもそのまま使えます。スクリプトからは `apps/llm630.sh cmake ...` の形で実行できます。

## ターゲットとオプション

| ターゲット | 処理内容 |
|---|---|
| （なし） | ビルドする |
| `deploy` | ビルドし、`install` で指定したファイルを `/home/debian/work/プロジェクト名/` へ転送する。サイズまたは更新日時が変わったファイルだけを転送する |
| `run` | `deploy` の後、ボードで実行する。`llm630_add_board_targets()` の `PORT` にポートを指定している場合は、実行中、ボードのそのポートを PC の同じ番号のポートに転送する（ポートフォワーディング） |

`run` が PC に転送するのは、`PORT` に指定したポートだけです。アプリが使うポートを自動で検出するわけではありません。

CMake の構成時（`llm630 cmake -S ... -B ...`）に、次のオプションを指定できます。

| オプション | 意味 |
|---|---|
| `-DMODEL=ファイル` | アプリの既定のモデルの代わりに、PC にあるモデルを使う。`ファイル.names`（クラス名）があれば一緒に転送する |
| `-DRUN_COMMAND='コマンド'` | `run` で実行するコマンドを変更する。`@MODEL@` はモデルの名前に置き換わる |

```bash
llm630 cmake -S apps/camera_detect -B build/camera_detect \
    -DMODEL=models/out/yolo26n-480-npu2.axmodel \
    -DRUN_COMMAND='./camera_detect --frames 100 @MODEL@'
```

`-DMODEL` を省略したときに使うモデルは、アプリごとに決まっています。

- camera_detect と npu_llm は、出荷時のシステムに含まれるモデルを使います。`deploy` が、ボード上で、出荷時のシステムの `/opt/m5stack/data` からアプリのディレクトリへモデルをコピーします。
- webrtc_detect は、PC に `models/out/yolo26n-480-npu2.axmodel` があれば、そのモデルを使います。なければ、出荷時のシステムに含まれる YOLO11n を使います。

`MODEL` は CMake のキャッシュ変数です。一度 `-DMODEL=...` を指定すると、その後に `-DMODEL` を付けずに `cmake` を実行しても、指定は残ります。

- 出荷時のシステムに含まれるモデルを使うには、`-DMODEL=`（値は空）を指定します。
- アプリの既定のモデルに戻すには、`-UMODEL` を指定します。

`deploy` が出荷時のシステムのモデルをコピーするのは、アプリのディレクトリに同じ名前のファイルがないときだけです。自分で作成したモデルには、出荷時のシステムのモデル（`yolo11n.axmodel`、`qwen2.5-0.5B-prefill-20e`）と異なる名前を付けてください。同じ名前のモデルを転送してあると、`-DMODEL=` を指定しても、転送済みのモデルが使われます。

`RUN_COMMAND` もキャッシュ変数です。既定のコマンドに戻すには、`-URUN_COMMAND` を指定します。

## テスト

`ctest` で実行できるテストは 2 種類あります。

| 種類 | 実行環境 | 内容 |
|---|---|---|
| `usage` | PC（QEMU） | プログラムが SDK のライブラリをロードして起動し、引数の説明を表示することを確認する |
| ラベル `board` | ボード | `deploy` の後、ボードでコマンドを実行し、終了コードと出力を確認する |

```bash
llm630 ctest --test-dir build/camera_detect -LE board   # ボードを使わないテストだけ
llm630 ctest --test-dir build/camera_detect             # すべてのテスト
```

## 新しいアプリを作る

アプリは `apps/アプリ名/` に作り、`CMakeLists.txt` と `src/` を置きます。既存のアプリの `CMakeLists.txt` をコピーして、必要な箇所を変更すると簡単です。次は最小構成の例です。

```
apps/hello/
├── CMakeLists.txt
└── src/
    └── main.cc
```

`CMakeLists.txt` の内容は次のとおりです。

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

# deploy がボードへ転送するファイル
install(TARGETS hello DESTINATION .)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../cmake/llm630-board.cmake)
llm630_add_board_targets(RUN "./hello")
```

`src/main.cc` の内容は次のとおりです。

```cpp
#include <cstdio>

int main() {
  std::puts("Hello, LLM630!");
  return 0;
}
```

次のコマンドでビルドし、ボードで実行します。

```bash
llm630 cmake -G Ninja -S apps/hello -B build/hello
llm630 cmake --build build/hello --target run
```

`run` を実行すると、ボードで `./hello` が実行され、アプリは次の 1 行を表示します。

```text
Hello, LLM630!
```

この例は、2026-12-22 にクロスコンパイルし、PC の QEMU で実行して、この出力を確認しました。ボードでの `run` は、この例では未確認です。

### CMake のヘルパー関数

| 関数 | ファイル | 役割 |
|---|---|---|
| `target_link_axera(ターゲット ライブラリ...)` | `cmake/axera-sdk.cmake` | Axera の SDK のライブラリをリンクする。ライブラリ名は `ax_` を除いて書く（`sys`、`engine`、`ivps`、`venc` など） |
| `llm630_add_board_targets(RUN "コマンド" [STOCK_MODEL パス] [PORT 番号])` | `cmake/llm630-board.cmake` | `deploy` と `run` のターゲットを定義する。`STOCK_MODEL` は出荷時のシステムの `/opt/m5stack/data` にあるモデル、`PORT` は実行中に PC へ転送するボードのポート |
| `llm630_add_usage_test()` | 同上 | 引数なしで起動すると `usage: ` を表示することを、PC で確認するテスト |
| `llm630_add_board_test(名前 "コマンド" "パターン")` | 同上 | ボードでコマンドを実行し、正常終了して出力がパターンに一致することを確認するテスト |

SDK を使うアプリを作るときは、[camera_detect の CMakeLists.txt](https://github.com/owhinata/llm630/blob/52791121671a307913e63f094900437e95404f70/apps/camera_detect/CMakeLists.txt) を参考にしてください。

### コーディングスタイル

- C のファイルは `.c` と `.h`、C++ のファイルは `.cc` と `.h` にします。
- Google スタイルに従います（`clang-format -style=google`）。
- 次のフィルターを適用した `cpplint` のエラーを 0 件にします。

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

OpenCV は、`core` と `imgproc` のモジュールだけをインストールしています。`imgcodecs` などのほかのモジュールを使うには、パッケージを 2 か所に追加します。

- ビルド用: `rootfs/Dockerfile` に `libopencv-imgcodecs-dev:arm64`
- ボード用: `rootfs/packages` に `libopencv-imgcodecs410`

インストール済みのボードには、`sudo apt install` でパッケージを追加できます。

## ボード上での実行時の制約

- **カメラと NPU を使えるプログラムは、同時に 1 つだけです。** 実行中のアプリを終了してから、次のアプリを実行してください。
- カメラ、NPU、エンコーダーは、グループ `axera` に属するユーザーであれば、root でなくても使えます。`debian` はこのグループに属しています。
- SDK のライブラリは `/opt/axera/lib` にあります。出荷時のシステムの `/opt/lib` にあるライブラリはバージョンが古いので、混在させて使えません。

### ログを確認する

Axera のライブラリのメッセージは、systemd の journal に記録されます。

```bash
journalctl _COMM=camera_detect            # プログラム名で絞り込む
cat /proc/ax_proc/logctl                  # 現在のログ出力の設定
echo ulog console > /proc/ax_proc/logctl  # ライブラリのメッセージを端末に出力する
echo klog all 3 > /proc/ax_proc/logctl    # ドライバーのログをエラーだけにする
```
