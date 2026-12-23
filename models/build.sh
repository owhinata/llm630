#!/usr/bin/env bash
# build.sh — Make models for the NPU (.axmodel) with Axera's compiler, Pulsar2.
#
# Usage: models/build.sh fetch
#        models/build.sh yolo [MODEL.pt] [SIZE] [NPU1|NPU2]
#        models/build.sh tflite [MODEL.tflite]
#        models/build.sh onnx MODEL.onnx [NPU1|NPU2] [OPTION...]
#        models/build.sh benchmark
#        models/build.sh test
#   fetch   Download the compiler (1.1 GB), YOLO26n, YOLO11n and pictures; build the container that writes ONNX
#   yolo    Convert a YOLO26 or YOLO11 detection model to models/out/MODEL-SIZE-NPU.axmodel
#           (default: the official YOLO26n, 640, NPU2)
#   tflite  Write a TensorFlow Lite model as ONNX, models/out/MODEL.onnx; 8-bit numbers become float
#           (default: Coral's face detector, which it downloads). The first time it builds a
#           container with TensorFlow (1.7 GB).
#   onnx    Convert an ONNX model that takes one picture to models/out/MODEL-NPU.axmodel, and write
#           MODEL-NPU.onnx, which runs it in ONNX Runtime (apps/onnxruntime_benchmark). The options
#           say what the model expects: see convert_onnx.py
#   benchmark  Download the models of apps/onnxruntime_benchmark and convert them with tflite and
#           onnx (NPU2). Needs fetch first.
#   test    Check convert_onnx.py with small models (test_convert_onnx.py). Needs fetch first.
# IMAGES=file.zip uses your own pictures for the quantization.
# CALIBRATION=KL|MSE|Percentile chooses how Pulsar2 sets the 8-bit ranges (default MinMax).
set -euo pipefail

DIR="$(cd "$(dirname "$0")" && pwd)"
DL="$DIR/dl" WORK="$DIR/work" OUT="$DIR/out"
PULSAR2=pulsar2:8.0-lite EXPORT=llm630-yolo-export TFLITE=llm630-tflite-onnx
HF=https://huggingface.co/AXERA-TECH/Pulsar2/resolve/main
ASSETS=https://github.com/ultralytics/assets/releases/download
CORAL=https://github.com/google-coral/test_data/raw/104342d2d3480b3e66203073dac24f4e2dbb4c41
ZOO=https://huggingface.co/onnxmodelzoo

get() {  # file sha256 url
    if [ ! -f "$DL/$1" ]; then
        curl -fL --retry 3 -o "$DL/$1.part" "$3"
        mv "$DL/$1.part" "$DL/$1"
    fi
    echo "$2  $DL/$1" | sha256sum -c --quiet
}

# Converts an ONNX model: file, NPU1 or NPU2, options of convert_onnx.py prepare
onnx() {
    local model="$1" npu="$2" name work
    shift 2
    name="$(basename "$model" .onnx)-${npu,,}"
    work="$WORK/$name"
    rm -rf "$work" && mkdir -p "$work" "$OUT"
    cp "$model" "$work/source.onnx"
    docker run --rm --network none -u "$(id -u):$(id -g)" -v "$work:/data" \
        -v "$DIR/convert_onnx.py:/convert_onnx.py:ro" \
        -v "$(realpath "${IMAGES:-$DL/coco128.zip}"):/images.zip:ro" "$EXPORT" \
        python /convert_onnx.py prepare source.onnx /images.zip . \
        --method "${CALIBRATION:-MinMax}" "$@"
    # Pulsar2 finds its licence, which is part of the image, only as root.
    docker run --rm --network none -v "$work:/data" -w /data "$PULSAR2" -c \
        "pulsar2 build --input model.onnx --config config.json --npu_mode $npu --output_dir output
         status=\$?; chown -R $(id -u):$(id -g) output; exit \$status"
    docker run --rm --network none -u "$(id -u):$(id -g)" -v "$work:/data" \
        -v "$DIR/convert_onnx.py:/convert_onnx.py:ro" "$EXPORT" \
        python /convert_onnx.py wrap . "$name"
    cp "$work/output/compiled.axmodel" "$OUT/$name.axmodel"
    cp "$work/$name.onnx" "$OUT/$name.onnx"
    echo "$OUT/$name.onnx"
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
    tflite)
        if [ $# -lt 2 ]; then
            mkdir -p "$DL"
            get ssd_mobilenet_v2_face_quant_postprocess.tflite \
                4c33a81508aed53a2b55b91693957d777f051e24cd62f69270f512957d422aa2 \
                "$CORAL/ssd_mobilenet_v2_face_quant_postprocess.tflite"
        fi
        model="${2:-$DL/ssd_mobilenet_v2_face_quant_postprocess.tflite}"
        name="$(basename "$model" .tflite)"
        work="$WORK/$name"
        rm -rf "$work" && mkdir -p "$work" "$OUT"
        cp "$model" "$work/model.tflite"
        docker build -q -t "$TFLITE" -f "$DIR/Dockerfile.tflite" "$DIR" > /dev/null
        # --dequantize: float instead of 8 bits. The part after the network of a detector
        # (TFLite_Detection_PostProcess) becomes ONNX's NonMaxSuppression.
        docker run --rm --network none -u "$(id -u):$(id -g)" -v "$work:/data" "$TFLITE" \
            python -m tf2onnx.convert --opset 17 --tflite model.tflite --dequantize --output model.onnx
        cp "$work/model.onnx" "$OUT/$name.onnx"
        echo "$OUT/$name.onnx"
        ;;
    onnx)
        [ $# -ge 2 ] || { sed -n '2,/^set/p' "$0" | grep '^#' >&2; exit 1; }
        model="$2" npu=NPU2
        shift 2
        case "${1:-}" in NPU1 | NPU2) npu="$1"; shift ;; esac
        onnx "$model" "$npu" "$@"
        ;;
    benchmark)
        # The models of coral-dev's litert-benchmark as float ONNX. Four are from the ONNX Model
        # Zoo and MobileNet v1, which the zoo does not have, from MLCommons (MLPerf). Coral's face
        # detector exists only as TensorFlow Lite with 8-bit numbers.
        mkdir -p "$DL"
        get inception-v1-12.onnx 814b31a6316873bd03d2d808415ce1f40a7bf48ad88eab5ecc3cdc8dc6cf38ec \
            "$ZOO/inception-v1-12/resolve/81b6d1904d509a0940c8fccfdcbcbb350e0d61cc/inception-v1-12.onnx"
        get inception_v4_Opset17.onnx b693399339ff86272b78bc5917c191727bb7f569513149c4a11c3acf208befe9 \
            "$ZOO/inception_v4_Opset17/resolve/66ecb8d0855eed066d340d8ea69a74e12b5106f2/inception_v4_Opset17.onnx"
        get mobilenet_v1_1.0_224.onnx b19e3fd4ae6260612561859ca38cf73a768d6e3b9d0ecee449f87f45157a8399 \
            https://zenodo.org/records/4735651/files/mobilenet_v1_1.0_224.onnx
        get mobilenetv2_100_Opset17.onnx fbfdd0ff7c3404264a44644a8d134e5a488e97a926beffb64c774cc534f90681 \
            "$ZOO/mobilenetv2_100_Opset17/resolve/7fd7ba96344f2cfc57ce64083c5029f44b9fc83f/mobilenetv2_100_Opset17.onnx"
        get ssd_mobilenet_v1_12.onnx b8fba5e404077d4048d27fcd1667e85e27e192eb9bf51e696c46a3acd7d21058 \
            "$ZOO/ssd_mobilenet_v1_12/resolve/019281f3fcb151a90e491f3b2f0273f9f31bd6be/ssd_mobilenet_v1_12.onnx"
        "$0" tflite

        # What each model expects of a picture. Inception v1 is from Caffe: blue first, and only
        # the mean subtracted. Of the detectors only the network goes to the NPU: from the picture
        # as the network takes it to the boxes and scores of every anchor. What makes the
        # detections of them (with loops and NonMaxSuppression) stays for the CPU.
        half=(--mean 127.5 127.5 127.5 --std 127.5 127.5 127.5)
        onnx "$DL/inception-v1-12.onnx" NPU2 --format BGR --mean 123 117 104 --std 1 1 1
        onnx "$DL/inception_v4_Opset17.onnx" NPU2 "${half[@]}"
        onnx "$DL/mobilenet_v1_1.0_224.onnx" NPU2 "${half[@]}"
        onnx "$DL/mobilenetv2_100_Opset17.onnx" NPU2 \
            --mean 123.675 116.28 103.53 --std 58.395 57.12 57.375
        # The model takes pictures of any size and scales them to 300 x 300.
        onnx "$DL/ssd_mobilenet_v1_12.onnx" NPU2 "${half[@]}" --size 300 300 \
            --start Preprocessor/sub:0 --end concat:0 concat_1:0
        onnx "$OUT/ssd_mobilenet_v2_face_quant_postprocess.onnx" NPU2 \
            --mean 128 128 128 --std 128 128 128 \
            --start 'normalized_input_image_tensor_dequant_Mul__*' \
            --end concat_prequant concat_1_prequant
        ;;
    test)
        docker run --rm --network none -u "$(id -u):$(id -g)" -v "$DIR:/models:ro" -w /tmp \
            -e HOME=/tmp "$EXPORT" python /models/test_convert_onnx.py
        ;;
    *) sed -n '2,/^set/p' "$0" | grep '^#' >&2; exit 1 ;;
esac
