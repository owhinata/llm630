// Runs .axmodel files on the NPU with Axera's SDK.
#ifndef APPS_NPU_LLM_SRC_NPU_MODEL_H_
#define APPS_NPU_LLM_SRC_NPU_MODEL_H_

#include <ax_engine_api.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// Prints a message and ends the process.
[[noreturn]] void Die(const std::string& message);

// The SDK and the NPU. Must exist as long as any NpuModel.
class NpuRuntime {
 public:
  // Dies with a message if Axera's drivers are not loaded.
  NpuRuntime();
  ~NpuRuntime();
  NpuRuntime(const NpuRuntime&) = delete;
  NpuRuntime& operator=(const NpuRuntime&) = delete;
};

// A tensor in memory that the NPU reads or writes.
struct Tensor {
  std::string name;
  uint8_t* data = nullptr;
  size_t size = 0;
  uint64_t phys = 0;
};

// A .axmodel file. It has one or more programs with their own tensors and
// common parameters.
class NpuModel {
 public:
  // Dies with a message if the model does not load.
  explicit NpuModel(const std::string& path);
  ~NpuModel();
  NpuModel(const NpuModel&) = delete;
  NpuModel& operator=(const NpuModel&) = delete;

  int num_programs() const { return programs_.size(); }
  // Dies if there is no such tensor.
  const Tensor& Find(int program, const std::string& name) const;
  // Makes what the CPU wrote visible to the NPU.
  void Flush(const Tensor& tensor, size_t offset, size_t size);
  // Makes what the NPU wrote visible to the CPU.
  void Invalidate(const Tensor& tensor, size_t size);
  // Dies if the NPU fails.
  void Run(int program);

 private:
  struct Program {
    std::vector<Tensor> tensors;
    std::vector<AX_ENGINE_IO_BUFFER_T> inputs;
    std::vector<AX_ENGINE_IO_BUFFER_T> outputs;
  };
  static AX_ENGINE_IO_BUFFER_T Allocate(const AX_ENGINE_IOMETA_T& meta,
                                        std::vector<Tensor>* tensors);

  AX_ENGINE_HANDLE handle_ = nullptr;
  AX_ENGINE_CONTEXT_T context_ = nullptr;
  std::vector<Program> programs_;
};

#endif  // APPS_NPU_LLM_SRC_NPU_MODEL_H_
