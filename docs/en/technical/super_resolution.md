# Super-resolution study

We studied a feature that raises the resolution of a region of interest (ROI) in the camera video and overlays it on the video (2026-12-22). The study covered model conversion and image quality checks on the computer, and processing time and image quality checks on the board (6.18.70).

The conclusions are as follows. The most effective method is not AI but cropping the region of interest from the original 4K frame. Super-resolution models run on the NPU, but we found that they have little effect on the frames of this camera. We ended the study here and did not integrate the feature into [webrtc_detect](../development/webrtc_detect.md).

## Conclusions

- **Cropping the region of interest from the original 4K frame** is the most effective method. Without AI, it gives real detail up to 3 times the width and height of the streamed video (1280 × 720).
- QuickSRNet ran in 0.6 to 9 ms up to an output of 640 × 640, with small at 2x and large at 4x. With the weights for 8-bit quantization (weights that the distributor retrained for 8 bits), quantization to 8 bits lowered the luma PSNR of small and large by 0.01 dB (large at 4x) to about 0.4 dB (small at 2x). However, when applied to the 4K frames of this camera, the result looked almost the same as bicubic upscaling.
- realesr-general-x4v3 changes how the image looks. The noise pattern disappears and the edges become sharper. However, the model generates the detail, and false edges appear in blurred parts. The processing time was 9 ms for 80 × 80 to 320 × 320 and 38 ms for 160 × 160 to 640 × 640.
- With models that run DepthToSpace (the operator that rearranges channel data into pixels) on the NPU, the NPU of the board timed out at some input sizes. In the configuration where the CPU does the rearrangement (0.2 to 0.8 ms), all 10 models that we tried ran.

## Approach

The camera outputs 3840 × 2160, and the streamed video is 1280 × 720 (1/9 of the pixels). `webrtc_detect` scales the 4K frame down and then detects and streams. A region of interest cropped from the 4K frame is therefore up to 3 times finer in width and height, without AI. A super-resolution model is needed only for more upscaling than that, or to correct noise and blur.

```mermaid
flowchart LR
  CAM["Camera<br>3840 × 2160, NV12"] --> SC["Scaling down<br>1280 × 720"]
  CAM --> CR["Crop the region of interest<br>e.g. 160 × 160"]
  CR --> SR["Super-resolution<br>NPU, stays NV12"]
  SR --> SO["Rearrangement<br>CPU"]
  SC --> OUT["Frame to stream<br>written into the inset"]
  SO --> OUT
```

The figure shows the integration that we studied. It is not implemented. The inset is the area of the streamed frame where the region of interest is overlaid.

## Candidate models

| Model | Parameters | Scale factor | Characteristics |
|---|---|---|---|
| [QuickSRNet](https://arxiv.org/abs/2303.04336) small / medium / large | 22.9 K / 50.6 K / 415 K (for 2x) | 2, 3, 4 | Prioritizes fidelity and does not generate detail. Designed for NPUs that run models quantized to 8 bits |
| realesr-general-x4v3 ([Real-ESRGAN](https://github.com/xinntao/Real-ESRGAN)) | 1.21 M | 4 | Corrects the noise and blur of real photos. Generates detail |
| Real-ESRGAN x4 ([model distributed by Axera](https://huggingface.co/AXERA-TECH/Real-ESRGAN)) | not checked | 4 | On the AX630C, 64 × 64 to 256 × 256 takes 76 ms (the distributor's value). Too slow for real-time processing |

- The [weights and definition](https://github.com/quic/aimet-model-zoo/tree/develop/aimet_zoo_torch/quicksrnet) of QuickSRNet and Real-ESRGAN are both under the BSD 3-Clause licence.
- We did not consider models that regenerate faces (such as GFPGAN), because they would alter the faces of real people.

## Image quality

To measure the image quality, we downscaled the BSD100 images, upscaled them again and measured the difference from the original images as the luma PSNR (dB). A larger value means that the result is closer to the original.

### Before quantization (floating point)

Measured on the computer with the 100 images of BSD100.

| Method | 2x | 4x |
|---|---|---|
| Bicubic upscaling | 29.56 | 25.96 |
| QuickSRNet small | 31.61 | 27.06 |
| QuickSRNet medium | 31.81 | 27.22 |
| QuickSRNet large | 32.11 | 27.48 |
| realesr-general-x4v3 | — | 25.56 |

The QuickSRNet values agreed with those of the paper. realesr-general-x4v3 was not trained to raise the PSNR, so its value is low.

### Notes on 8-bit quantization

- **Converting the float weights of QuickSRNet as they are lowers the image quality considerably.** Small at 2x became worse than bicubic. The cause is the rounding of the weights. The weights of the second convolution have large values (up to 28.45), which makes the 8-bit quantization step coarse.
- The distributor also publishes weights retrained for 8-bit quantization, and how to round them (a quantization step for each output channel). **Round the weights with these quantization steps before the conversion.** Without the rounding, the image quality drops considerably.
- Large has a skip connection from the input to the output, so its image quality drops less even with the float weights.

The following table shows the results of simulating the converted models on the computer (`pulsar2 run`, the central 320 × 320 of 20 BSD100 images).

| Model | Weights | bicubic | Before quantization (floating point) | After quantization (8 bits) |
|---|---|---|---|---|
| small, 2x | for 8-bit quantization | 29.80 | 31.90 | 31.55 |
| medium, 2x | for 8-bit quantization | 29.80 | 32.05 | 30.78 |
| medium, 2x | float | 29.80 | 32.12 | 31.11 |
| small, 4x | for 8-bit quantization | 25.95 | 27.11 | 26.99 |
| large, 4x | for 8-bit quantization | 25.95 | 27.54 | 27.53 |

### Image quality on the board

Measured on 2026-12-22 with the central 320 × 320 of 100 BSD100 images. The models have RGB input and output. Bicubic gave 29.23 at 2x and 25.62 at 4x. "Before quantization (floating point)" is the value of the same ONNX model run on the computer. "PSNR against the output before quantization" is the PSNR between the output of the board and the output before quantization; a larger value means that the two outputs are closer.

| Model | Weights, calibration method | Before quantization (floating point) | Board | PSNR against the output before quantization |
|---|---|---|---|---|
| small, 2x | for 8-bit quantization | 31.31 | 30.93 | 43.56 |
| small, 2x | float | 31.32 | 28.08 | 31.78 |
| medium, 2x | for 8-bit quantization | 31.46 | 30.19 | 38.11 |
| medium, 2x | float | 31.53 | 30.42 | 38.16 |
| large, 2x | for 8-bit quantization | 31.79 | 31.76 | 50.19 |
| large, 2x | float | 31.83 | 31.72 | 47.97 |
| small, 4x | for 8-bit quantization | 26.74 | 26.62 | 43.45 |
| large, 4x | for 8-bit quantization | 27.17 | 27.16 | 49.35 |
| realesr, 4x | MinMax | 25.26 | 25.10 | 33.36 |
| realesr, 4x | KL | 25.26 | 25.42 | 33.15 |
| realesr, 4x | Percentile | 25.26 | 25.29 | 36.57 |
| realesr, 4x | MSE | 25.26 | 25.47 | 36.25 |
| realesr, 4x | Whole model quantized to 16 bits (MinMax) | 25.26 | 25.51 | 40.34 |

- Medium became worse than small when quantized to 8 bits. If you use QuickSRNet, choose small or large.
- In realesr, the values between the layers have a wide range, so 8 bits represent them only coarsely. Among the 8-bit calibration methods, Percentile was closest to the output before quantization. Quantizing the whole model to 16 bits made the processing time 2.1 times as long.

## Inference time on the board

Measured on 2026-12-22. The condition is `NPU2`. The values are the NPU inference time, averaged over 30 runs. The models have RGB input and output and run DepthToSpace on the NPU. The next section explains "timeout". "Not measured" marks the combinations that we did not try.

| 2x: input (output) | small | medium | large |
|---|---|---|---|
| 160 (320) | 0.87 ms | 1.35 ms | 7.46 ms |
| 192 (384) | timeout | not measured | not measured |
| 224 (448) | 1.74 ms | not measured | timeout |
| 256 (512) | 2.32 ms | 3.76 ms | timeout |
| 288 (576) | timeout | not measured | 27.31 ms |
| 320 (640) | timeout | timeout | 32.88 ms |

| 4x: input (output) | small | large | realesr |
|---|---|---|---|
| 80 (320) | 0.55 ms | 2.17 ms | 9.95 ms |
| 96 (384) | not measured | 3.22 ms | 11.25 ms |
| 128 (512) | 1.32 ms | timeout | timeout |
| 144 (576) | not measured | 7.42 ms | 32.88 ms |
| 160 (640) | timeout | 9.27 ms | 40.53 ms |

`max_cycle` in the conversion log almost matched the inference time on the board (in ns). For example, the model with 801,152 took 0.87 ms and the model with 32,001,044 took 32.88 ms.

## The NPU times out with DepthToSpace

- **Symptom**: The inference function (`AX_ENGINE_RunSync`) returns the error `0x8006008a` after about 31 seconds. The kernel log shows `Timeout waiting for NPU to finish running` and `npu hard error, please reset npu`.
- The same model times out every time. After a timeout, the next model still runs normally without a reboot.
- There is no simple rule for how the timeout depends on the input size. It does not correspond to the size of `max_cycle` either. We tried 28 combinations of input size and model type, and 10 of them timed out: 9 of the 27 in the tables above, and one that is not in the tables (small at 2x with input 320, with NV12 output and DepthToSpace on the NPU).
- DepthToSpace has two orders (DCR and CRD). The tables above show the results with DCR. With the order of PyTorch's `pixel_shuffle` (CRD) left unchanged, 8 of the combinations that timed out with DCR ran. However, small at 2x with 192 times out with CRD, too. CRD is therefore not a workaround.
- **Of the models without DepthToSpace, all 10 that we tried ran.** The CPU does the rearrangement (next section).

The cause is unknown. Whether the same models run with the stock 4.19 kernel is also unverified. Verifying it would show whether the problem is in the conversion tool (Pulsar2) or in the port to 6.18 ([Using Axera's drivers on Linux 6.18 (OSAL)](axera_osal.md)).

## NV12 input and NV12 output

The video is NV12, so the NPU also does the colour space conversion. The NPU does not do the rearrangement (DepthToSpace); the CPU does it while it copies the data into the inset.

- **Input**: Specify `"src_format": "YUV420SP"` and `"csc_mode": "FullRange"` in `input_processors` of the Pulsar2 configuration. Pulsar2 adds the colour space conversion in front of the model.
- **Output**: Add two 1 × 1 convolutions to the output of the last convolution, so that luma (`y`) and chroma (`uv`) are separate outputs. The coefficients are those of BT.601 full range. In `output_processors`, specify `"output_dtype": "U8"` and `"dst_perm": [0, 2, 3, 1]` for both outputs.
- For each pixel of the NPU output, the CPU copies factor × factor values: as many bytes as the factor into each of as many rows as the factor.

!!! warning "A U8 output is a pixel value only when the value range is exactly 0 to 1"
    A `U8` output is the integers quantized to 8 bits themselves. Percentile and MSE sometimes choose a narrow value range, and then the colours break (with realesr, the chroma dropped to 12.38 dB). Putting a band of 8 colours (each of the R, G and B components is 0 or 255) side by side into the top 1/8 of every calibration image made the value range almost 0 to 1 and fixed the colours (38.80 dB). With MinMax, adding one image of these 8 colours is enough.

The image quality on the board (100 BSD100 images, luma PSNR; bicubic gave 27.89 at 2x and 24.30 at 4x) and the processing times were as follows.

| Model | Before quantization (floating point, RGB input) | Board | Chroma (difference from the ground truth, dB) |
|---|---|---|---|
| small, 2x | 29.97 | 29.51 | 42.85 |
| large, 4x | 25.85 | 25.39 | 39.18 |
| realesr, 4x (Percentile, band of 8 colours) | 23.94 | 24.01 | 38.80 |

| Model | Input (output) | NPU inference time | Rearrangement on the CPU |
|---|---|---|---|
| small, 2x | 160 (320) | 0.61 ms | 0.15 ms |
| small, 2x | 320 (640) | 2.43 ms | 0.56 ms |
| large, 4x | 80 (320) | 1.86 ms | 0.19 ms |
| large, 4x | 160 (640) | 8.70 ms | 0.75 ms |
| realesr, 4x | 80 (320) | 9.14 ms | 0.19 ms |
| realesr, 4x | 160 (640) | 38.46 ms | 0.76 ms |

## 4K images from this camera

We examined two 4K images captured from the ISP of the board on 2026-12-19.

- When a 4K image was downscaled to half and upscaled back with bicubic, the difference from the original was 33 to 35 dB even in parts with many edges. For sharp photos (BSD100) it is 28.3 dB, so the 4K images of this camera do not contain much detail at the level of single pixels.
- When an image was downscaled to 1/3 (the size that corresponds to the 720p of the streamed video) and upscaled back, the parts with many edges gave 29.7 to 31.4 dB. This confirmed that 4K has more detail than 720p.
- When a 160 × 160 region of a 4K image was upscaled and compared visually, the QuickSRNet result was almost the same as bicubic upscaling. The pattern from the ISP's noise reduction is also upscaled unchanged.
- With realesr-general-x4v3, the noise pattern disappeared and the edges became sharper. However, the detail is not restored; the image becomes flat, with little texture. In parts that are out of focus, false patterns appear at the edges.
- In the evaluation that downscales a 4K image and restores it to its original size (average of 6 places, luma PSNR), 2x gave 43.77 for bicubic, 45.34 for small and 45.70 for large. 4x gave 39.14 for bicubic, 40.92 for small, 41.34 for large and 34.63 for realesr.

Both images were captured on the same day at the same place. The results may change with the focus and the ISP settings.

## Proposed integration into webrtc_detect

This proposal is not implemented. We keep it as a starting point for resuming the study.

1. Determine the region of interest from the tracking result up to the previous frame (or from a selection made in the browser). This does not wait for the detection on the current frame, so the 4K frame need not be kept.
2. In the step that scales 4K down to 720p, also crop the region of interest from the same 4K frame. Without AI, copying the cropped region into the inset of the 720p frame completes the processing.
3. With AI, input the cropped NV12 frame to the NPU. The CPU writes the output `y` and `uv` directly into the inset while it rearranges them.
4. Use the NPU alternately with the detection. The detection time including preprocessing of the head detection (YOLO26s, 640 × 640) is 20.6 ms, so about 12 ms remain if 30 fps (frames per second) is to be kept. Judging from the inference times of the models alone, large at 4x with 160 (640) and realesr with 80 (320) should fit into every frame. They are not built into the app, so whether 30 fps holds after integration is unverified.

## Information for reproducing the study

The files used for this work are not in the repository. They can be recreated from the following information.

- **Weights**: The QuickSRNet weights are `quicksrnet_{small,medium,large}_{2x,4x}_checkpoint_float32.pth.tar` in `https://github.com/quic/aimet-model-zoo/releases/download/phase_2_january_artifacts/`. The weights for 8-bit quantization are `..._checkpoint_int8.pth` and `..._checkpoint_int8_params_only.encodings` in the same place. The realesr weights are `https://github.com/xinntao/Real-ESRGAN/releases/download/v0.2.5.0/realesr-general-x4v3.pth`.
- **Model definition**: We did not run the distributor's code but rewrote the definitions. QuickSRNet repeats a 3 × 3 convolution followed by clipping to the range 0 to 1 (the number of channels and the number of middle layers are 32 and 2 for small, 32 and 5 for medium, and 64 and 11 for large) and runs `pixel_shuffle` at the end. Only large adds the result of applying a 1 × 1 convolution to the input. realesr repeats a 3 × 3 convolution with PReLU 33 times, applies a 3 × 3 convolution, and adds the input upscaled 4 times by nearest-neighbour interpolation to the result of `pixel_shuffle`.
- **Loading the weights**: `torch.load(weights_only=True)` cannot read the QuickSRNet weight files. We read them with an Unpickler that allows only the classes needed to restore tensors. Run this in a container with networking disabled.
- **Rounding the weights for 8-bit quantization**: Round them with the quantization step `step` of each output channel, as follows.

```python
state[key] = (state[key] / step).round().clamp(-128, 127) * step
```

- **Calibration images**: 32 images cropped from the COCO training images at the input size of the model. For converting realesr at 160 × 160 with Percentile, the memory was not enough for 32 images, so we used 16.
- **Evaluation**: Use the original BSD100 images and downscale them with PIL's bicubic filter. The distributed images that are already downscaled were not aligned with the original images.
- **Verification on the computer**: `pulsar2 run` simulates the converted model on the computer. The results agreed with those on the board.

## Unverified items

- The cause of the NPU timeout. It looks like a problem in the instruction sequence that the conversion tool generates, but this is **a guess**. It is unverified on the stock 4.19.
- With NV12 input and output, the luma PSNR of QuickSRNet on the board was about 0.5 dB lower than before quantization. This is a larger loss than with the RGB models (about 0.4 dB for small 2x and 0.01 dB for large 4x). We think this is because the chroma of the input has half the resolution, but this is **a guess**, and we have not isolated the cause.
- The time that cropping from a 4K frame takes is not measured.
- Whether 30 fps holds with super-resolution built into the app is unverified. The estimate that it fits into every frame comes from the inference times of the models alone.
- The current ISP settings for edge enhancement and noise reduction are unverified. These settings may change the image quality before super-resolution does.
- The placement of the inset and the method for determining the region of interest are undecided.
