#!/usr/bin/env bash
# build.sh — Make models for the NPU (.axmodel) with Axera's compiler, Pulsar2.
#
# Usage: models/build.sh fetch
#        models/build.sh yolo [MODEL.pt] [SIZE] [NPU1|NPU2]
#   fetch   Download the compiler (1.1 GB), YOLO26n, YOLO11n and pictures; build the container that writes ONNX
#   yolo    Convert a YOLO26 or YOLO11 detection model to models/out/MODEL-SIZE-NPU.axmodel
#           (default: the official YOLO26n, 640, NPU2)
# IMAGES=file.zip uses your own pictures for the quantization.
# CALIBRATION=KL|MSE|Percentile chooses how Pulsar2 sets the 8-bit ranges (default MinMax).
set -euo pipefail

DIR="$(cd "$(dirname "$0")" && pwd)"
DL="$DIR/dl" WORK="$DIR/work" OUT="$DIR/out"
PULSAR2=pulsar2:8.0-lite EXPORT=llm630-yolo-export
HF=https://huggingface.co/AXERA-TECH/Pulsar2/resolve/main
ASSETS=https://github.com/ultralytics/assets/releases/download

get() {  # file sha256 url
    if [ ! -f "$DL/$1" ]; then
        curl -fL --retry 3 -o "$DL/$1.part" "$3"
        mv "$DL/$1.part" "$DL/$1"
    fi
    echo "$2  $DL/$1" | sha256sum -c --quiet
}

case "${1:-}" in
    fetch)
        mkdir -p "$DL"
        get ax_pulsar2_8.0_lite.tar.gz 7708f9f83a50c4df8c7e3e73a0cba8ee5bf026ac84fded080ac4bd6bb50db936 \
            "$HF/8.0/ax_pulsar2_8.0_lite.tar.gz"
        get yolo26n.pt 9b09cc8bf347f0fc8a5f7657480587f25db09b34bf33b0652110fb03a8ad4fef \
            "$ASSETS/v8.4.0/yolo26n.pt"
        get yolo11n.pt 0ebbc80d4a7680d14987a577cd21342b65ecfd94632bd9a8da63ae6417644ee1 \
            "$ASSETS/v8.3.0/yolo11n.pt"
        get coco128.zip 61e5e3028863d8ffc3b81d6a514603954889f0edd5e4b44c4ce60b2da99aeb8e \
            "$ASSETS/v0.0.0/coco128.zip"
        docker image inspect "$PULSAR2" > /dev/null 2>&1 ||
            docker load -i "$DL/ax_pulsar2_8.0_lite.tar.gz"
        docker build -q -t "$EXPORT" -f "$DIR/Dockerfile" "$DIR"
        ;;
    yolo)
        weights="${2:-$DL/yolo26n.pt}" size="${3:-640}" npu="${4:-NPU2}"
        name="$(basename "$weights" .pt)-$size-${npu,,}"
        work="$WORK/$name"
        rm -rf "$work" && mkdir -p "$work" "$OUT"
        cp "$weights" "$work/model.pt"
        docker run --rm --network none -u "$(id -u):$(id -g)" -v "$work:/data" \
            -v "$DIR/export_yolo.py:/export_yolo.py:ro" \
            -v "$(realpath "${IMAGES:-$DL/coco128.zip}"):/images.zip:ro" "$EXPORT" \
            python /export_yolo.py model.pt "$size" /images.zip .
        sed "s/\"MinMax\"/\"${CALIBRATION:-MinMax}\"/" "$DIR/yolo.json" > "$work/config.json"
        # Pulsar2 finds its licence, which is part of the image, only as root.
        docker run --rm --network none -v "$work:/data" -w /data "$PULSAR2" -c \
            "pulsar2 build --input model.onnx --config config.json --npu_mode $npu --output_dir output
             status=\$?; chown -R $(id -u):$(id -g) output; exit \$status"
        cp "$work/output/compiled.axmodel" "$OUT/$name.axmodel"
        cp "$work/model.names" "$OUT/$name.axmodel.names"   # what the classes are called
        echo "$OUT/$name.axmodel"
        ;;
    *) sed -n '2,/^set/p' "$0" | grep '^#' >&2; exit 1 ;;
esac
