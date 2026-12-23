// Runs stub.onnx with the execution provider and the stub of the NPU, and
// checks the results. Usage: ep_test LIBRARY MODEL.onnx
#include <cstdio>
#include <string>
#include <unordered_map>
#include <vector>

#include "onnxruntime_cxx_api.h"

int main(int argc, char** argv) {
  if (argc != 3) {
    fprintf(stderr, "Usage: ep_test LIBRARY MODEL.onnx\n");
    return 2;
  }
  try {
    Ort::Env env(ORT_LOGGING_LEVEL_WARNING, "ep_test");
    env.RegisterExecutionProviderLibrary("axera", argv[1]);
    {
      std::vector<Ort::ConstEpDevice> devices;
      for (const Ort::ConstEpDevice& device : env.GetEpDevices())
        if (std::string(device.EpName()) == "AxeraExecutionProvider")
          devices.push_back(device);
      if (devices.size() != 1) {
        fprintf(stderr, "%zu devices of the provider\n", devices.size());
        return 1;
      }
      Ort::SessionOptions options;
      options.AppendExecutionProvider_V2(
          env, devices, std::unordered_map<std::string, std::string>());
      Ort::Session session(env, argv[2], options);

      std::vector<uint8_t> picture(12, 0);
      picture[0] = 7;
      const std::vector<int64_t> shape = {1, 2, 2, 3};
      const Ort::MemoryInfo memory =
          Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
      const Ort::Value input = Ort::Value::CreateTensor<uint8_t>(
          memory, picture.data(), picture.size(), shape.data(), shape.size());
      const char* const inputs[] = {"picture"};
      const char* const outputs[] = {"boxes", "negative"};
      for (int run = 0; run < 3; ++run) {
        picture[0] = 7 + run;
        const std::vector<Ort::Value> results =
            session.Run(Ort::RunOptions(), inputs, &input, 1, outputs, 2);
        // In stub.axmodel the scores are output 0 and the boxes output 1.
        const float* boxes = results[0].GetTensorData<float>();
        const float* negative = results[1].GetTensorData<float>();
        for (int i = 0; i < 12; ++i) {
          if (boxes[i] != 1000 + i + 7 + run) {
            fprintf(stderr, "run %d: boxes[%d] is %g\n", run, i, boxes[i]);
            return 1;
          }
        }
        for (int i = 0; i < 6; ++i) {
          if (negative[i] != -(i + 7 + run)) {
            fprintf(stderr, "run %d: negative[%d] is %g\n", run, i,
                    negative[i]);
            return 1;
          }
        }
      }
    }
    env.UnregisterExecutionProviderLibrary("axera");
  } catch (const std::exception& error) {
    fprintf(stderr, "error: %s\n", error.what());
    return 1;
  }
  printf("ep_test: the results are right\n");
  return 0;
}
