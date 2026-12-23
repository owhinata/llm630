#include "npu.h"

#include <ax_sys_api.h>

#include <cstdio>
#include <cstring>
#include <stdexcept>

namespace {

void Check(AX_S32 result, const char* what) {
  if (result == 0) return;
  char text[160];
  snprintf(text, sizeof(text), "%s failed: 0x%x", what,
           static_cast<unsigned>(result));
  throw std::runtime_error(text);
}

}  // namespace

NpuRuntime::NpuRuntime() {
  Check(AX_SYS_Init(), "starting Axera's SDK (are the drivers loaded?)");
  AX_ENGINE_NPU_ATTR_T npu = {};
  npu.eHardMode = AX_ENGINE_VIRTUAL_NPU_DISABLE;
  if (const AX_S32 result = AX_ENGINE_Init(&npu)) {
    AX_SYS_Deinit();
    Check(result, "starting the NPU");
  }
}

NpuRuntime::~NpuRuntime() {
  AX_ENGINE_Deinit();
  AX_SYS_Deinit();
}

NpuModel::NpuModel(const void* data, size_t size) {
  try {
    Open(data, size);
  } catch (...) {
    Close();
    throw;
  }
}

NpuModel::~NpuModel() { Close(); }

void NpuModel::Open(const void* data, size_t size) {
  Check(AX_ENGINE_CreateHandle(&handle_, data, size), "loading the model");
  Check(AX_ENGINE_CreateContext(handle_), "loading the model");
  AX_ENGINE_IO_INFO_T* info = nullptr;
  Check(AX_ENGINE_GetIOInfo(handle_, &info), "reading the model");
  for (AX_U32 i = 0; i < info->nInputSize; ++i)
    inputs_.push_back(Allocate(info->pInputs[i]));
  for (AX_U32 i = 0; i < info->nOutputSize; ++i)
    outputs_.push_back(Allocate(info->pOutputs[i]));
  for (const auto* tensors : {&inputs_, &outputs_}) {
    auto& io = tensors == &inputs_ ? input_io_ : output_io_;
    for (const NpuTensor& t : *tensors) {
      AX_ENGINE_IO_BUFFER_T buffer = {};
      buffer.phyAddr = t.address;
      buffer.pVirAddr = t.data;
      buffer.nSize = t.size;
      io.push_back(buffer);
    }
  }
}

void NpuModel::Close() {
  if (handle_) AX_ENGINE_DestroyHandle(handle_);
  for (const auto* tensors : {&inputs_, &outputs_})
    for (const NpuTensor& t : *tensors) AX_SYS_MemFree(t.address, t.data);
}

NpuTensor NpuModel::Allocate(const AX_ENGINE_IOMETA_T& meta) {
  NpuTensor t = {};
  t.name = meta.pName ? meta.pName : "";
  t.shape.assign(meta.pShape, meta.pShape + meta.nShapeSize);
  t.type = meta.eDataType;
  t.size = meta.nSize;
  // With the CPU's cache: the CPU reads and writes all of it. Run tells the
  // hardware and the CPU when the other has written.
  Check(AX_SYS_MemAllocCached(&t.address, &t.data, t.size, 4096,
                              reinterpret_cast<const AX_S8*>("onnxruntime")),
        "allocating memory for the NPU");
  memset(t.data, 0, t.size);
  return t;
}

void NpuModel::Run() {
  for (const NpuTensor& t : inputs_)
    AX_SYS_MflushCache(t.address, t.data, t.size);
  AX_ENGINE_IO_T io = {};
  io.pInputs = input_io_.data();
  io.nInputSize = input_io_.size();
  io.pOutputs = output_io_.data();
  io.nOutputSize = output_io_.size();
  Check(AX_ENGINE_RunSync(handle_, &io), "running the NPU");
  for (const NpuTensor& t : outputs_)
    AX_SYS_MinvalidateCache(t.address, t.data, t.size);
}
