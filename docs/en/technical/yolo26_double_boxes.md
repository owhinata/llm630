# Duplicate detections in YOLO26

YOLO26 is a model trained to output one bounding box per object. Even so, it sometimes produces duplicate detections (two bounding boxes for the same object). This page records what we found about the rate, the cause and the countermeasures (2026-12-22).

Duplicate detections occurred to about the same extent with the ONNX before quantization, and with the official `ultralytics` without any conversion. Neither quantization nor the conversion steps therefore cause them. We think that the main factors are the structure of the head and the way it is trained. The mechanism, however, is a **guess**. When two boxes of the same class have an IoU (overlap ratio) of more than 0.6, the apps remove the one with the lower confidence score. We also studied ways to suppress duplicate detections in the model architecture, but adopted none of them.

## Symptom

When [webrtc_detect](../development/webrtc_detect.md) overlaid cartoon faces on heads, the cartoon face shown for the same person sometimes changed frequently. In these cases, the model output two boxes for one head, so that two tracks (tracked objects) and two cartoon faces overlapped. A slight difference in size between the two cartoon faces changed which one was drawn on top.

- With the head detection model (YOLO26s, 640 × 640), we recorded the detections with a score of 0.1 or more. 64 of 1855 frames had duplicate detections. The IoU of every pair of duplicate boxes was 0.6 or more.
- When we fed this recording to the tracking code on the computer, the cartoon faces swapped 5 times between consecutive frames. With the duplicate detections removed, they swapped 0 times.

## Rate of duplicate detections

We measured the rate of duplicate detections with 500 images. Here, a box counts as a duplicate detection when its IoU with a higher-scoring box of the same class is more than 0.6.

| Model | Quantization | Score 0.1 or more | Score 0.25 or more | Score 0.45 or more |
|---|---|---|---|---|
| Head detection model (YOLO26s, 640 × 640) | Before quantization (floating point) | 6.5 % | 2.1 % | 0.8 % |
| Head detection model (YOLO26s, 640 × 640) | After quantization | 6.8 % | 2.2 % | 0.8 % |
| Official COCO model | Before quantization (floating point) | 10.2 % | 3.8 % | 1.0 % |
| Official COCO model | After quantization | 10.7 % | 3.9 % | 1.2 % |

- **Quantization is not the cause.** The ONNX model before quantization produces duplicate detections at about the same rate.
- **The conversion steps are not the cause either.** The official `ultralytics` 8.4.239, run with `nms=False`, produced the same number of duplicate detections on 250 images as the ONNX model before quantization (with a score of 0.25 or more: 47 for the official COCO model and 17 for the head detection model).
- The lower the score of a box, the higher the rate of duplicate detections. For the head detection model before quantization, 28 % of the boxes with a score of 0.1 or more and less than 0.2 were duplicate detections, and 0.1 % of the boxes with a score of 0.7 or more.

## Likely factors: structure and training of the head

YOLO26 has two heads. The conversion in this repository uses the one-to-one head, which outputs one bounding box per object ([export_yolo.py](https://github.com/owhinata/llm630/blob/ad99340e164311a752ed431e42fb1d65cd0d65f4/models/export_yolo.py#L35-L38)).

```mermaid
flowchart LR
  B["Backbone and neck<br>feature maps at 3 scales"] --> M["One-to-many head<br>several cells per object"]
  B -- "gradient stopped during training" --> O["One-to-one head<br>one cell per object"]
  M --> N["NMS removes the duplicates"]
  O --> X["Used directly as boxes<br>the conversion in this repository"]
```

We confirmed the following by reading the source code of `ultralytics` 8.4.239 (`nn/modules/head.py`, `utils/loss.py`, `utils/tal.py`).

- The one-to-one head is a copy of the one-to-many head. It consists of separate small convolution layers for each scale (the resolution of a feature map; at the 3 scales, one cell of the feature map corresponds to 8, 16 and 32 pixels of the input), and no path connects the scales. The receptive field of the branch that outputs the scores (the score branch below) covers only 5 × 5 cells of the same scale.
- During training, the one-to-one head receives feature maps with the gradient stopped. The backbone and the neck are trained only by the loss of the one-to-many head. Only the one-to-one head decides which cell represents an object.
- In the head detection model (YOLO26s), the score branch of the one-to-one head has about 0.18 M parameters, 1.8 % of the whole model (9.95 M).
- In the training of the one-to-one head, one cell per object becomes the positive sample (the cell assigned as the target for that object). This cell is selected from the top 7 candidate cells. The selection criterion is the score of the prediction at that moment and the IoU between the predicted box and the ground-truth box.

So, by its structure, the one-to-one head cannot refer to the outputs of another scale. Even when the same object is detected at another scale, the head cannot lower the score in response.

We think that, when 2 cells are nearly tied under the selection criterion, the cell that becomes the positive sample changes with the image and with the stage of training, and as a result the 2 cells come to share the score. This is **a guess**, but it agrees with the measurement results below.

The literature contains similar statements.

- The DeFCN paper states that, in a convolutional detector trained with one-to-one assignment, duplicate predictions appear near the most confident prediction, across adjacent scales. As the reason, it gives that a convolution returns similar outputs for similar patterns even at different positions ([End-to-End Object Detection with Fully Convolutional Network](https://arxiv.org/abs/2012.03544)).
- The YOLOv10 paper states that training without NMS still leaves an accuracy gap to one-to-many assignment combined with NMS ([YOLOv10: Real-Time End-to-End Object Detection](https://arxiv.org/abs/2405.14458), section 4.3).

## Where duplicate detections occur

With the ONNX model before quantization (640 × 640), 500 images and a score of 0.1 or more, we examined the positional relation between the cell that output the box of a duplicate detection and the cell that output its counterpart box.

| Relation between the two cells | Head detection model (YOLO26s), 117 duplicates | Official COCO YOLO26s, 467 duplicates |
|---|---|---|
| Adjacent cell at the same scale | 56 (48 %) | 163 (35 %) |
| 2 or more cells apart at the same scale | 6 (5 %) | 100 (21 %) |
| Cell at the same position at the adjacent scale | 17 (15 %) | 126 (27 %) |
| Adjacent cell at the adjacent scale | 37 (32 %) | 73 (16 %) |
| 2 or more cells apart at the adjacent scale | 1 (1 %) | 5 (1 %) |

- About half (47 % for the head detection model, 44 % for the COCO model) are duplicates between outputs of different scales.
- Neither model had a duplicate detection between the scale with 8 pixels per cell and the scale with 32 pixels per cell.
- Both boxes had a score of 0.5 or more in 7 of 117 pairs for the head detection model and in 14 of 467 pairs for the COCO model. The median of the sum of the 2 scores was 0.69 and 0.59, respectively. In most pairs, 2 cells share the score of a single detection.

## Adopted countermeasure

After decoding the bounding boxes, `camera_detect` and `webrtc_detect` keep only the higher-scoring box when two boxes of the same class have an IoU of more than 0.6 ([yolo.cc](https://github.com/owhinata/llm630/blob/db6f4298d88bc307f993d9fe0f8ca60ee12b1e6b/apps/camera_detect/src/yolo.cc#L224-L238)).

A lower IoU threshold also removes the boxes of other objects nearby and lowers the accuracy. We measured and compared the mAP50-95 / mAP50 over 500 images on the board.

| IoU threshold | mAP50-95 / mAP50 (%) of the head detection model (YOLO26s, 640 × 640, KL) | mAP50-95 / mAP50 (%) of `yolo26s-640-npu2` |
|---|---|---|
| No removal | 44.6 / 75.0 | 47.1 / 63.8 |
| 0.45 (the value for YOLO11) | 43.8 / 75.1 | 45.9 / 64.5 |
| 0.6 (adopted) | 44.5 / 75.8 | 46.9 / 64.9 |
| 0.7 | 44.7 / 75.6 | 47.3 / 64.8 |

- When the version with this countermeasure ran on the board, 0 of 812 frames had a duplicate detection. The cartoon faces also swapped 0 times between consecutive frames. The frame rate was 29.5 fps with no dropped frames (the scene differs from that of the 1855 frames above).
- Tracking still uses the detections with a score of 0.1 or more. When we removed the duplicate detections and also raised this confidence threshold to 0.25, the number of times a cartoon face changed to a different one after the track was lost rose from 1 to 36.

## Suppressing duplicate detections in the model architecture

### Fixed filter (not adopted)

This method removes the cells of the score map (the scores of all cells) that are not the maximum of their neighbourhood. It consists only of MaxPool and a comparison, so it can be added to the output side of the model without training. We tried it with the ONNX model before quantization and the same 500 images. The remaining duplicate detections were counted among the boxes with a score of 0.25 or more. The mAP columns show mAP50-95 / mAP50 (%).

| Method | Head detection model: remaining duplicate detections | Head detection model: mAP50-95 / mAP50 (%) | COCO model: remaining duplicate detections | COCO model: mAP50-95 / mAP50 (%) |
|---|---|---|---|---|
| No processing | 31 | 48.20 / 78.06 | 108 | 49.67 / 66.09 |
| Removal of boxes with an IoU of more than 0.6 (adopted) | 0 | 48.06 / 78.46 | 0 | 49.27 / 67.08 |
| Keep only the maximum of 3 × 3 cells at the same scale | 17 | 48.13 / 78.07 | 72 | 49.35 / 66.03 |
| In addition to the above, compare with the cell at the same position at the adjacent scales | 12 | 48.00 / 78.03 | 42 | 49.15 / 65.99 |
| Compare with 3 × 3 cells at the adjacent scales as well | 3 | 47.62 / 77.42 | 24 | 48.49 / 65.19 |

Even the strongest filter leaves duplicate detections, and it also removes boxes that are not duplicate detections (with a score of 0.25 or more: 4 of the 32 removed boxes for the head detection model, 81 of 164 for the COCO model). It has no advantage over the removal by IoU.

### Trainable selector branch (not tested)

- **3D Max Filtering** (DeFCN): A trainable module that is added to the head. It resizes the feature maps of the adjacent scales to the same size and takes the maximum along the scale dimension and over the 3 × 3 neighbourhood. It then passes the result through convolution layers to refine the scores. The mAP (%) on COCO (ResNet-50) reported in the paper, without / with NMS, is 38.0 / 38.6 with one-to-one assignment alone and 39.8 / 40.0 with 3D Max Filtering added. The gap to the result with NMS narrows but does not become 0. An [implementation](https://github.com/Megvii-BaseDetection/DeFCN) is also public.
- **PSS** ([Object Detection Made Simpler by Eliminating Heuristic NMS](https://arxiv.org/abs/2101.11782)): It adds a selector branch of 2 convolution layers and multiplies the scores by its output. The paper states that it is better not to propagate the gradient of this branch into the original network. The one-to-one head of YOLO26 has a similar structure.

We think that what YOLO26 lacks is the part that passes information about neighbouring cells and adjacent scales to the one-to-one head (the counterpart of 3D Max Filtering) (**a guess**).

### Comparison of countermeasure options

| Option | Required training | Result or expectation | Decision |
|---|---|---|---|
| Remove boxes with an IoU of more than 0.6 in post-processing | None | 0 duplicate detections. The mAP50-95 dropped by 0.1 to 0.4 points and the mAP50 rose by 0.4 to 1.1 points (the two tables above) | Adopted |
| Fixed maximum filter | None | Duplicate detections remained, and the accuracy also dropped | Not adopted |
| Add a trainable selector branch (3D Max Filtering) to the score branch of the one-to-one head | Train only the branch | In the DeFCN paper, the gap to the result with NMS narrows from 0.6 points to 0.2 points. Not tested with YOLO26 | Worth trying, but we expect that duplicate detections do not become 0 |
| Propagate the gradient of the one-to-one head into the backbone as well | Retrain the whole model | In the PSS paper, stopping the gradient is better | Not adopted |
| Train longer | Retrain | The official models, which were trained for a long time, produce duplicate detections in the same way, so we expect no effect | Not adopted |
| Replace the model with a DETR-style model | Replace the model | Tested with DEIMv2 Nano. The rate of duplicate detections was about the same as with YOLO26s | Not adopted |

The outlook for trying 3D Max Filtering is as follows.

- The intermediate feature maps of the score branch have 128 channels at all 3 scales (head detection model, YOLO26s). Taking the maximum across the scales therefore needs no layer to match the number of channels.
- The one-to-one head is originally trained with gradient-stopped feature maps. Training only the branch with the other parts frozen therefore gives the same conditions as the original training.
- Of the required operators, MaxPool and Resize (nearest) are already in the current model and run on the NPU. The element-wise Max is in the [list of supported operators](https://pulsar2-docs.readthedocs.io/en/latest/appendix/op_support_list_ax620e.html) for the AX620E.
- It requires changes to the export code (`export_yolo.py`) and to `yolo.cc`, and the model then departs from standard Ultralytics.

## DETR-style models

In DETR-style models, the predictions attend to each other through the self-attention of the decoder. Training uses one-to-one assignment. This structure suppresses duplicate detections, but there is no guarantee that they become 0.

The following are examples of real-time models. The values are taken from the tables of the respective papers.

| Model | Parameters | Input size | AP (%) on COCO | Backbone |
|---|---|---|---|---|
| [DEIMv2](https://arxiv.org/abs/2509.20787) Atto | 0.49 M | 320 | 23.8 | HGNetv2 (CNN) |
| DEIMv2 Femto | 0.96 M | 416 | 31.0 | HGNetv2 |
| DEIMv2 Pico | 1.51 M | 640 | 38.5 | HGNetv2 |
| DEIMv2 Nano | 3.57 M | 640 | 43.0 | HGNetv2 |
| DEIMv2 S | 9.71 M | 640 | 50.9 | ViT-T |
| [RF-DETR](https://arxiv.org/abs/2511.09554) N | 30.5 M | 384 | 48.0 | DINOv2-S (ViT) |
| RF-DETR S | 32.1 M | 512 | 52.9 | DINOv2-S |

Axera [has converted](https://huggingface.co/AXERA-TECH/rf-detr-small) RF-DETR S for the higher-end chip AX650. That page reports 37.3 ms at 512 × 512, and an AP that drops from 52.3 before quantization to 49.0. On the AX630C, we expect that the same model does not reach 30 fps (**a guess**).

On this board, we converted the Nano model of DEIMv2 and measured it ([Quantization and accuracy](quantization.md)). The following table shows the share of duplicate detections among the K top-scoring boxes, obtained with the models before quantization and the same 500 images (3552 objects). The score scales differ between the models, so we compared at the same number of boxes, not at the same confidence threshold.

| K top-scoring boxes | DEIMv2 Nano | YOLO26s | YOLO26n |
|---|---|---|---|
| 1000 | 0.0 % | 0.2 % | 0.1 % |
| 2000 | 1.1 % | 0.9 % | 3.7 % |
| 3000 | 3.9 % | 4.5 % | 8.2 % |
| 4000 | 7.3 % | 8.3 % | 12.1 % |
| 6000 | 12.4 % | 13.9 % | 17.7 % |

- The rate of duplicate detections of DEIMv2 Nano (3.6 M parameters) was about half that of YOLO26n (2.4 M) and almost the same as that of YOLO26s (9.9 M). It did not become 0.
- Quantization to 8 bits increased the duplicate detections instead (16.5 % among the top 2000).
- On the board it is slower and less accurate than YOLO26s, so we did not replace YOLO26 with DEIMv2 Nano.

## Unverified items

- Why 2 cells share the score (the guess above).
- How much 3D Max Filtering reduces the duplicate detections of YOLO26. We have also not tested whether the model converts and runs on the NPU, or how much the inference time increases.
- We have not tried the one-to-many head combined with NMS.
- We have not found literature that describes duplicate detections in YOLO26 itself. We have not looked at the GitHub issues.
