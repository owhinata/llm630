#!/usr/bin/env bash
# train_heads.sh — Train YOLO26 to find heads. Runs on a computer with a GPU, not in a container.
#
# Usage: train_heads.sh HEADS OUT [MODEL.pt] [SIZE] [option=value ...]
#   HEADS     directory that fetch_heads.py made
#   OUT       gets MODEL-head.pt and heads.zip, pictures for the quantization in models/build.sh
#   MODEL.pt  where the training starts (default yolo26s.pt; downloaded if there is no such file)
#   SIZE      size of the pictures (default 640)
#   options   more settings for "yolo detect train"
# EPOCHS (default 30) and BATCH (default 32) are variables of the environment.
#
# Run it again with the same OUT to continue after an interruption.
set -euo pipefail

[ $# -ge 2 ] || { sed -n '2,/^set/p' "$0" | grep '^#' >&2; exit 1; }
heads="$(realpath "$1")"
mkdir -p "$2"
out="$(realpath "$2")" model="${3:-yolo26s.pt}" size="${4:-640}"
shift $(($# < 4 ? $# : 4))
[ ! -f "$model" ] || model="$(realpath "$model")"
name="$(basename "$model" .pt)-head"
export YOLO_AUTOINSTALL=false
cd "$out"

# The paths in the file that fetch_heads.py wrote are wrong if the directory was moved.
printf 'path: %s\ntrain: images/train\nval: images/validation\nnames:\n  0: head\n' "$heads" > heads.yaml

if [ ! -f "$name.pt" ]; then
    last="runs/$name/weights/last.pt"
    if [ -f "$last" ]; then
        yolo detect train resume=True model="$last"
    else
        yolo detect train data=heads.yaml model="$model" imgsz="$size" epochs="${EPOCHS:-30}" \
            batch="${BATCH:-32}" workers=8 project="$out/runs" name="$name" exist_ok=True plots=False "$@"
    fi
    cp "runs/$name/weights/best.pt" "$name.pt"
fi

python - "$heads/images/train" heads.zip <<'PY'
import pathlib, sys, zipfile
pictures = sorted(pathlib.Path(sys.argv[1]).glob("*.jpg"))
with zipfile.ZipFile(sys.argv[2], "w") as out:
    for picture in pictures[::max(1, len(pictures) // 64)][:64]:
        out.write(picture, picture.name)
PY
echo "$out/$name.pt"
