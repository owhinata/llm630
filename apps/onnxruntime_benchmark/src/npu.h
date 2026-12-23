// Compiled models (.axmodel) on the NPU, with Axera's SDK.
#ifndef APPS_ONNXRUNTIME_BENCHMARK_SRC_NPU_H_
#define APPS_ONNXRUNTIME_BENCHMARK_SRC_NPU_H_

#include <ax_engine_api.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// The SDK and the NPU. Must exist as long as any NpuModel.
class NpuRuntime {
 public:
  NpuRuntime();
  ~NpuRuntime();
  NpuRuntime(const NpuRuntime&) = delete;
  NpuRuntime& operator=(const NpuRuntime&) = delete;
};

// An input or output of a model, in memory that the NPU can use.
struct NpuTensor {
  std::string name;
  std::vector<int64_t> shape;
  AX_ENGINE_DATA_TYPE_T type;
  size_t size;  // bytes
  AX_U64 address;
  void* data;
};

class NpuModel {
 public:
  // `data` is the content of an .axmodel file. Throws std::runtime_error.
  NpuModel(const void* data, size_t size);
  ~NpuModel();
  NpuModel(const NpuModel&) = delete;
  NpuModel& operator=(const NpuModel&) = delete;

  const std::vector<NpuTensor>& inputs() const { return inputs_; }
  const std::vector<NpuTensor>& outputs() const { return outputs_; }
  // Runs the model with what is in the memory of the inputs. After it the
  // results are in the memory of the outputs.
  void Run();

 private:
  void Open(const void* data, size_t size);
  void Close();
  NpuTensor Allocate(const AX_ENGINE_IOMETA_T& meta);

  AX_ENGINE_HANDLE handle_ = nullptr;
  std::vector<NpuTensor> inputs_, outputs_;
  std::vector<AX_ENGINE_IO_BUFFER_T> input_io_, output_io_;
};

#endif  // APPS_ONNXRUNTIME_BENCHMARK_SRC_NPU_H_
