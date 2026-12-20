#!/usr/bin/env python3
"""Open Images V7 "Human head" -> a YOLO dataset and COCO-style ground truth (about 18 GB).

Downloads the box annotations (2.4 GB) and every image with at least one head box. The annotations
are CC BY 4.0; the images are listed as CC BY 2.0 (see the Open Images site).

  <out>/csv/                       the box annotations of the three splits
  <out>/images/<split>/<id>.jpg
  <out>/labels/<split>/<id>.txt    class 0 = head, normalized xc yc w h. Train images with a group
                                   box have no label file, so they are trained on as background.
  <out>/heads_<split>.json         COCO-style ground truth; group boxes (IsGroupOf) as iscrowd=1,
                                   which the evaluation ignores
  <out>/heads.yaml                 the dataset description for Ultralytics
"""
import argparse
import collections
import concurrent.futures
import csv
import json
import os
import urllib.request

from PIL import Image

HEAD = '/m/04hgtk'
CSV = {
    'train': 'v6/oidv6-train-annotations-bbox.csv',
    'validation': 'v5/validation-annotations-bbox.csv',
    'test': 'v5/test-annotations-bbox.csv',
}
CSV_URL = 'https://storage.googleapis.com/openimages/'
IMAGE_URL = 'https://open-images-dataset.s3.amazonaws.com/'


def download(url, path):
    """Fetch url to path unless it is already there; an interrupted download leaves only a .part file."""
    if os.path.exists(path) and os.path.getsize(path) > 0:
        return True
    for _ in range(3):
        try:
            with urllib.request.urlopen(url, timeout=60) as r, open(path + '.part', 'wb') as f:
                while True:
                    block = r.read(1 << 20)
                    if not block:
                        break
                    f.write(block)
            os.replace(path + '.part', path)
            return True
        except OSError as e:
            err = e
    print('failed', url, err, flush=True)
    return False


def fetch_split(out, split, workers):
    table = f'{out}/csv/{os.path.basename(CSV[split])}'
    if not download(CSV_URL + CSV[split], table):
        raise SystemExit(1)
    boxes = collections.defaultdict(list)
    with open(table) as f:
        for r in csv.DictReader(f):
            if r['LabelName'] == HEAD:
                boxes[r['ImageID']].append([float(r[k]) for k in ('XMin', 'YMin', 'XMax', 'YMax')] +
                                           [r['IsGroupOf'] == '1'])
    os.makedirs(f'{out}/images/{split}', exist_ok=True)
    os.makedirs(f'{out}/labels/{split}', exist_ok=True)
    ids = sorted(boxes)
    print(split, len(ids), 'images', flush=True)

    images, anns = [], []
    with concurrent.futures.ThreadPoolExecutor(workers) as ex:
        done = ex.map(lambda i: download(f'{IMAGE_URL}{split}/{i}.jpg', f'{out}/images/{split}/{i}.jpg'), ids)
        for iid, ok in zip(ids, done):
            if not ok:
                continue
            with Image.open(f'{out}/images/{split}/{iid}.jpg') as im:
                w, h = im.size
            if split != 'train' or not any(b[4] for b in boxes[iid]):
                with open(f'{out}/labels/{split}/{iid}.txt', 'w') as f:
                    for x1, y1, x2, y2, _ in boxes[iid]:
                        f.write(f'0 {(x1 + x2) / 2:.6f} {(y1 + y2) / 2:.6f} {x2 - x1:.6f} {y2 - y1:.6f}\n')
            images.append(dict(id=len(images) + 1, file_name=f'{iid}.jpg', width=w, height=h))
            for x1, y1, x2, y2, group in boxes[iid]:
                bw, bh = (x2 - x1) * w, (y2 - y1) * h
                anns.append(dict(id=len(anns) + 1, image_id=len(images), category_id=1,
                                 bbox=[x1 * w, y1 * h, bw, bh], area=bw * bh, iscrowd=int(group)))
            if len(images) % 5000 == 0:
                print(split, len(images), flush=True)
    with open(f'{out}/heads_{split}.json', 'w') as f:
        json.dump(dict(images=images, annotations=anns, categories=[dict(id=1, name='head')]), f)
    print(split, 'done:', len(images), 'images', len(anns), 'boxes', flush=True)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('out', help='dataset directory')
    ap.add_argument('--splits', nargs='+', choices=list(CSV), default=list(CSV))
    ap.add_argument('--workers', type=int, default=32, help='parallel downloads')
    a = ap.parse_args()
    out = os.path.abspath(a.out)
    os.makedirs(f'{out}/csv', exist_ok=True)
    with open(f'{out}/heads.yaml', 'w') as f:
        f.write(f'path: {out}\ntrain: images/train\nval: images/validation\nnames:\n  0: head\n')
    for split in a.splits:
        fetch_split(out, split, a.workers)


if __name__ == '__main__':
    main()
