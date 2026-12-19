// The part of an NPU runtime that the language model needs.
#ifndef APPS_NPU_LLM_SRC_NPU_MODEL_H_
#define APPS_NPU_LLM_SRC_NPU_MODEL_H_

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

// A tensor in memory that the NPU reads or writes.
struct Tensor {
  std::string name;
  uint8_t* data = nullptr;
  size_t size = 0;
  uint64_t phys = 0;
  uint32_t handle = 0;
};

// A .axmodel file. It has one or more programs with their own tensors and
// common parameters.
class NpuModel {
 public:
  virtual ~NpuModel() = default;
  virtual int num_programs() const = 0;
  // Dies if there is no such tensor.
  virtual const Tensor& Find(int program, const std::string& name) const = 0;
  // Makes what the CPU wrote visible to the NPU.
  virtual void Flush(const Tensor& tensor, size_t offset, size_t size) = 0;
  // Makes what the NPU wrote visible to the CPU.
  virtual void Invalidate(const Tensor& tensor, size_t size) = 0;
  // Returns 0 or a negative error number.
  virtual int Run(int program) = 0;
};

class NpuRuntime {
 public:
  virtual ~NpuRuntime() = default;
  // Dies with a message if the model does not load.
  virtual std::unique_ptr<NpuModel> Load(const std::string& path) = 0;
};

// Prints a message and ends the process.
[[noreturn]] void Die(const std::string& message);

// Opens the NPU.
std::unique_ptr<NpuRuntime> OpenNpu();

#endif  // APPS_NPU_LLM_SRC_NPU_MODEL_H_
