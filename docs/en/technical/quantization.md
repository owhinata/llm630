# Quantization and accuracy

Pulsar2 quantizes a model to 8 bits and compiles it for the NPU. This page records the accuracy loss from quantization, the measurement method, and the methods we tried to reduce the loss.

The conclusions are as follows. Quantization lowered the mAP50-95 of YOLO26 by 2 to 3 points for the official models and by 2 to 4 points for the head detection models. Of the calibration methods (the ways to determine the value ranges for quantization), MinMax gave the higher accuracy for the COCO models with 80 classes, and KL for the head detection models. We also tried quantization-aware training (QAT) and a DETR-style model (DEIMv2 Nano), but adopted neither.

The conversion steps are in [Model conversion](../development/model_conversion.md) and [Train and convert a head detection model](../development/head_detector.md).

## Measurement method

```mermaid
flowchart LR
  IMG["500 evaluation images<br>padded to a square"] --> BOARD["Board<br>inference on the NPU, box decoding on the CPU"]
  IMG --> PC["Computer<br>inference with the ONNX model before quantization"]
  GT["Ground-truth boxes"] --> SCORE["Evaluation<br>mAP50-95, mAP50"]
  BOARD --> SCORE
  PC --> SCORE
```

- **Evaluation images**: The official models use the first 500 images of COCO val2017, and the head detection models use 500 images selected from the test images of Open Images. Each image is resized with its aspect ratio kept and padded to the input size of the model.
- **Board**: A small measurement program runs on the board. It uses `sdk.cc` and `yolo.cc` of `camera_detect` unchanged. It reads images one after another from standard input, runs detection on each image and prints one line per bounding box. The program measures the time around the detection call. The measured value is therefore the detection time: the sum of the NPU inference time and the post-processing time on the CPU (decoding the bounding boxes).
- **Before quantization (floating point)**: The same images are fed to the ONNX model from before quantization, which runs with onnxruntime.
- **Evaluation**: The output of the board and the output of the ONNX model before quantization are both evaluated on the computer, which gives the mAP50-95 and the mAP50 over the 500 images.

The measurement programs and data are not included in the repository.

## Accuracy loss from quantization

Measured on 2026-12-20 and 2026-12-21 on the board running the 6.18 kernel.

| Model | Detection time | mAP50-95 (%) | mAP50-95 (%) before quantization (floating point) |
|---|---|---|---|
| `yolo26n-320-npu2` | 3.1 ms | 29.9 | 32.0 |
| `yolo26n-480-npu2` | 5.7 ms | 37.5 | 39.5 |
| `yolo26n-640-npu2` | 10.8 ms | 40.8 | 43.8 |
| `yolo26s-480-npu2` | 11.0 ms | 45.0 | 47.0 |
| `yolo26s-640-npu2` | 21.0 ms | 47.1 | 49.7 |
| Head detection model (YOLO26n, 480 × 480), `CALIBRATION=KL` | 3.2 ms | 43.8 | 45.6 |
| Head detection model (YOLO26s, 480 × 480), `CALIBRATION=KL` | 8.6 ms | 43.7 | 46.6 |
| Head detection model (YOLO26s, 640 × 640), `CALIBRATION=KL` | 16.4 ms | 44.6 | 48.2 |

- Quantization lowered the mAP50-95 by 2 to 3 points for the official models and by 2 to 4 points for the head detection models.
- The values in this table were measured before the apps began to remove [duplicate detections](yolo26_double_boxes.md) (two bounding boxes for the same object). With this removal, the mAP50-95 was 46.9 for `yolo26s-640-npu2` and 44.5 for the head detection model (YOLO26s, 640 × 640) (2026-12-22).

## Calibration methods

Pulsar2 feeds the calibration images to the model and determines the value range for quantization of each tensor (calibration). `calibration_method` in the Pulsar2 configuration selects how the ranges are determined (the calibration method). In `models/build.sh`, the environment variable `CALIBRATION` sets it.

| Value | How the range is determined |
|---|---|
| `MinMax` (default) | Uses the range from the minimum to the maximum of the observed values |
| `Percentile` | Excludes rare outliers from the range |
| `MSE` | Uses the range that minimizes the mean squared error caused by quantization |
| `KL` | Uses the range that minimizes the difference between the value distributions before and after quantization (KL divergence) |

On 2026-12-21, we measured and compared the mAP50-95 on the board. Bold marks the higher value of the two methods.

| Model | mAP50-95 (%) with MinMax | mAP50-95 (%) with KL |
|---|---|---|
| `yolo26n-480-npu2` | **37.5** | 34.6 |
| `yolo26n-640-npu2` | **40.8** | 38.7 |
| `yolo26s-480-npu2` | **45.0** | 42.1 |
| `yolo26s-640-npu2` | **47.1** | 41.9 |
| Head detection model (YOLO26n, 480 × 480) | 42.3 | **43.8** |
| Head detection model (YOLO26s, 480 × 480) | 40.3 | **43.7** |
| Head detection model (YOLO26s, 640 × 640) | 41.8 | **44.6** |

- The mAP50-95 with KL was higher than with MinMax for the head detection models with 1 class, and lower for the COCO models with 80 classes. For this reason, the default stays MinMax.
- For the head detection model (YOLO26s, 640 × 640), the mAP50-95 was 42.6 with MSE and 40.2 with Percentile.
- The calibration method does not change the detection time.

## Quantization-aware training (QAT)

Quantization-aware training (QAT) simulates the rounding of 8-bit quantization during training and retrains the model so that it reproduces the outputs of the original model. We tried it with the head detection model (YOLO26s, 640 × 640) for 2 epochs (1.5 hours).

| Model | mAP50-95 (%) before quantization (floating point) | mAP50-95 (%) with MinMax | mAP50-95 (%) with KL |
|---|---|---|---|
| Original model | 48.2 | 41.8 | 44.6 |
| Model after QAT | 43.6 | 44.5 | 41.2 |

- The mAP50-95 with MinMax rose from 41.8 to 44.5. However, this value is about the same as the 44.6 of the original model converted with KL.
- Converting the model after QAT with KL lowered the mAP50-95 to 41.2. The mAP50-95 before quantization also dropped, from 48.2 to 43.6.
- QAT was not better than KL alone, so we did not adopt it. The script used for QAT is not included in the repository.
- The reason it was not better is **a guess**. The QAT simulated quantization to 8 bits only for the outputs of the convolutions, and left the outputs of additions, concatenations and attention unquantized. We think that this simulation does not match what Pulsar2 computes.

## AdaRound

Pulsar2's `--quant.enable_adaround` (AdaRound) uses the calibration images to adjust how the weights are rounded. It processes one image at a time on the CPU. When we started it for the head detection model (YOLO26s, 640 × 640), the first 222 iterations of block 1 took 38 minutes, out of 66 blocks × 500 iterations (2026-12-21). At this speed it would have taken about 90 hours to finish, so we stopped it (not measured).

## DEIMv2 Nano

YOLO26 sometimes outputs two bounding boxes for the same object ([Duplicate detections in YOLO26](yolo26_double_boxes.md)). In DETR-style models, the predictions attend to each other. To check whether such a model produces fewer duplicate detections, we converted the Nano model of [DEIMv2](https://github.com/Intellindust-AI-Lab/DEIMv2) (3.57 M parameters, [weights](https://huggingface.co/Intellindust/DEIMv2_HGNetv2_N_COCO) trained on COCO) and measured it on the board.

```mermaid
flowchart LR
  IN["Image<br>resized to 640 × 640 (aspect ratio not kept)"] --> BB["Backbone, encoder<br>8 bits"]
  BB --> DEC["Decoder<br>16 bits"]
  DEC --> OUT["300 predictions<br>confidence scores and bounding boxes"]
  OUT --> CPU["CPU<br>selects the top-scoring boxes"]
```

The figure shows the "Only the decoder in 16 bits" setting from the table below.

### Measurement results

Measured on 2026-12-22. The conditions were the first 500 images of COCO val2017, an input size of 640 × 640, and `NPU2`. The time in the table is the NPU inference time and does not include the processing time on the CPU.

| Conversion setting | mAP50-95 / mAP50 (%) | NPU inference time | Share of duplicate detections among the 2000 top-scoring boxes |
|---|---|---|---|
| Before quantization (floating point; computer, ONNX) | 46.3 / 63.4 | — | 1.1 % |
| Whole model quantized to 8 bits (MinMax, 64 calibration images) | 25.1 / 39.6 | 30.1 ms | 16.5 % |
| Whole model quantized to 8 bits, 4 calibration images | 29.1 / 42.9 | 30.3 ms | 11.3 % |
| 8 bits + `transformer_opt_level: 1` | 0.3 / 1.4 | 33.4 ms | (no valid output) |
| Only the decoder in 16 bits | 43.6 / 60.3 | 36.2 ms | 1.9 % |
| Whole model quantized to 16 bits | 46.1 / 63.5 | 43.4 ms | 1.2 % |

We did not adopt it. The reasons are as follows.

- It was slower and less accurate than `yolo26s-640-npu2` (detection time 21.0 ms, mAP50-95 47.1). It does not reach 30 fps.
- Quantization to 8 bits lowers the accuracy considerably, so the model needs quantization to 16 bits.
- It produced duplicate detections at about the same rate as YOLO26s.
- The licence of the DEIMv2 code and weights permits only non-commercial use.

### Conversion findings

- The input is an image resized to 640 × 640 without keeping the aspect ratio (the format used to train and evaluate this model). With padded images, the mAP50-95 / mAP50 of the model before quantization dropped to 44.4 / 61.3. The preprocessing only divides the pixel values by 255, so the Pulsar2 configuration can be the same file as for YOLO ([yolo.json](https://github.com/owhinata/llm630/blob/ad99340e164311a752ed431e42fb1d65cd0d65f4/models/yolo.json)).
- We exported the ONNX model with opset 17. The outputs are the scores (1 × 300 × 80) and the boxes (1 × 300 × 4: centre coordinates, width and height) of 300 predictions. The last step, which selects the top-scoring predictions, runs on the CPU.
- Two parts could not be converted with the original code.
    - The `torch.gather` in the part that selects the queries becomes GatherElements in ONNX. GatherElements is not in the [list of supported operators](https://pulsar2-docs.readthedocs.io/en/latest/appendix/op_support_list_ax620e.html) for the AX620E. We restricted this part to a batch size of 1 (one image) and replaced `torch.gather` with `index_select`.
    - With the RMSNorm in the decoder, compilation fails with an `AxQuantizedRMSNorm` error. Compilation succeeds when the RMSNorm is replaced with "concatenate x and −x, apply LayerNorm and take the first half". The result is the same as that of the original RMSNorm.
- With these two parts rewritten, the whole model ran on the NPU, including GridSample, TopK, MatMul and Softmax. Compilation took 8 to 16 minutes (a few minutes for YOLO).
- To specify quantization to 16 bits, write the names of the start and end tensors of the range and `"data_type": "U16"` in `quant.layer_configs` of the Pulsar2 configuration. To quantize the whole model to 16 bits, set both the start and the end to `["DEFAULT"]`. We confirmed that models quantized to 16 bits run on the AX630C. However, a Pow quantized to 16 bits did not give valid output in another model ([Notes for converting other models](#notes-for-converting-other-models)).
- With `transformer_opt_level: 1`, this model did not produce valid output.

```python
def select_topk(self, memory, logits, anchors, topk):   # replaces DEIMTransformer._select_topk (batch size 1 only)
    index = torch.topk(logits.max(-1).values, topk, dim=-1).indices[0]
    return memory[0].index_select(0, index)[None], None, anchors[0].index_select(0, index)[None]

def rms_norm(self, x):                                   # replaces RMSNorm.forward
    both = torch.nn.functional.layer_norm(torch.cat([x, -x], -1), (2 * self.dim,), eps=self.eps)
    return both[..., :self.dim] * self.scale
```

We ran the DEIMv2 code only in a container with networking disabled. To verify the outputs after conversion, feed a photo instead of random numbers and compare the 20 top-scoring predictions. The order of the 300 predictions is not fixed, so a direct difference between the outputs looks large.

## Notes for converting other models

- When converting for the AX630C, specify `--target_hardware AX620E` for Pulsar2. `NPU2` uses the whole NPU, and `NPU1` uses half of it.
- Models converted with Pulsar2 8.0 run with the engine of SDK V3.0.0 (confirmed on the board).
- Run Pulsar2 as root in its container. As any other user, Pulsar2 fails at the final stage of its build with the error `H0007`. No network connection is needed.
- In the ONNX model that Ultralytics 8.4.250 exports, the structure of the detection head differs from earlier versions. Cutting off the end of the model at named tensors does not work, so we export the outputs of the head directly ([export_yolo.py](https://github.com/owhinata/llm630/blob/ad99340e164311a752ed431e42fb1d65cd0d65f4/models/export_yolo.py#L30-L38)).
- The box outputs and the score outputs of YOLO26 have very different value ranges. The value range for quantization is determined per output, so export the boxes and the scores as separate outputs.
- The weights (`.pt`) are not tied to a particular input size. The input size of an `.axmodel`, however, is fixed to the size specified at conversion. When a 16:9 video goes into a square input, about 44 % of the input (at the top and bottom) is padding.
- An output with `output_dtype: U8` contains the quantized 8-bit integers themselves. They can be used directly as pixel values only when the value range of the output is exactly 0 to 1 ([Super-resolution study](super_resolution.md)).
- With models that contain DepthToSpace, inference on the board's NPU times out at some input sizes. The models run when the CPU does the rearrangement (depth-to-space) ([Super-resolution study](super_resolution.md)).
- `max_cycle` in the conversion log is about the same as the NPU inference time on the board (in ns). The conversion alone is enough to estimate the inference time.
- The following six items are results measured on 2026-12-23 by converting ONNX models (Inception v1, Inception v4, SSD MobileNet v1 and others) with Pulsar2 8.0. We have not confirmed them as specifications of Pulsar2. [convert_onnx.py](https://github.com/owhinata/llm630/blob/23e2af106d49d5d5d687ca41e7c3693aafe13ae1/models/convert_onnx.py) implements the workarounds.
    - With `tensor_format` set to `BGR` and `src_format` set to `RGB` in the Pulsar2 configuration, the compiled model did not swap the colour order. For a model that expects BGR, reverse the order of the weights of the first Conv so that the model takes RGB ([red_first](https://github.com/owhinata/llm630/blob/23e2af106d49d5d5d687ca41e7c3693aafe13ae1/models/convert_onnx.py#L194-L220)).
    - A Pow quantized to 16 bits gave an output with the same value in every element in the compiled model. The result was the same in the simulator (`pulsar2 run`) and on the board. `precision_analysis` (a comparison before compilation) showed no problem, so verify the compiled model with `pulsar2 run` or on the board. A power of 0.75 can be written with two Sqrt nodes and a Mul.
    - LRN and Sum could not be converted. LRN can be split into Mul, Conv, two Sqrt nodes, Mul and Div ([split_lrn](https://github.com/owhinata/llm630/blob/23e2af106d49d5d5d687ca41e7c3693aafe13ae1/models/convert_onnx.py#L84-L140)). 8 bits are not accurate enough for this range, so set it to 16 bits with `quant.layer_configs`. Write Sum as a chain of Add nodes.
    - An AveragePool that has padding and leaves the padding out of the average (`count_include_pad=0`) was not compiled for the NPU and became a subgraph for the CPU inside the `.axmodel` (14 of them in Inception v4). When it is rewritten as an AveragePool that includes the padding followed by a Mul with a constant, or as a GlobalAveragePool, the whole model is compiled for the NPU. Nodes that use `dilations`, `ceil_mode` or `auto_pad` are not rewritten ([split_average](https://github.com/owhinata/llm630/blob/23e2af106d49d5d5d687ca41e7c3693aafe13ae1/models/convert_onnx.py#L143-L191)).
    - For a model with an NHWC input (1 × height × width × 3), Pulsar2 could not load the calibration images. Add a Transpose at the start so that the input is NCHW ([convert_onnx.py](https://github.com/owhinata/llm630/blob/23e2af106d49d5d5d687ca41e7c3693aafe13ae1/models/convert_onnx.py#L293-L299)).
    - The output of `pulsar2 run` matched the output of the board's NPU bit for bit (the four classification models). The preprocessing settings and the output after quantization can therefore be verified without a board.

## Unverified items

- Why quantization-aware training (QAT) was not better than KL alone (the guess above).
- Why quantization to 8 bits lowers the accuracy of DEIMv2 Nano so much. Our **guess** is that the self-attention weights of the decoder (the weights among the 300 predictions, 1/300 each on average) are rounded to almost 0.
- With DEIMv2 Nano, we have not tried other calibration methods such as KL, narrowing down the range that is quantized to 16 bits, or retraining the model for head detection.
- We have not tried wide inputs (for example 640 × 384).
- We have not tried Pulsar2 9.0.
