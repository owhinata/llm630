#include "npu_model.h"

#include <ax_sys_api.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>

namespace {

void Check(AX_S32 result, const std::string& what) {
  if (result == 0) return;
  char code[16];
  snprintf(code, sizeof(code), "0x%x", static_cast<unsigned>(result));
  Die(what + " failed: " + code);
}

}  // namespace

void Die(const std::string& message) {
  fprintf(stderr, "error: %s\n", message.c_str());
  exit(1);
}

NpuRuntime::NpuRuntime() {
  // The SDK prints a message about a missing log control file, which is not
  // part of the answer.
  fflush(stdout);
  const int output = dup(STDOUT_FILENO);
  dup2(STDERR_FILENO, STDOUT_FILENO);
  const AX_S32 result = AX_SYS_Init();
  fflush(stdout);
  dup2(output, STDOUT_FILENO);
  close(output);
  Check(result, "starting Axera's SDK (are the drivers loaded?)");
  AX_ENGINE_NPU_ATTR_T npu = {};
  npu.eHardMode = AX_ENGINE_VIRTUAL_NPU_DISABLE;
  Check(AX_ENGINE_Init(&npu), "starting the NPU");
}

NpuRuntime::~NpuRuntime() {
  AX_ENGINE_Deinit();
  AX_SYS_Deinit();
}

NpuModel::NpuModel(const std::string& path) {
  std::ifstream file(path, std::ios::binary);
  const std::vector<char> data((std::istreambuf_iterator<char>(file)),
                               std::istreambuf_iterator<char>());
  if (data.empty()) Die("cannot read " + path);
  Check(AX_ENGINE_CreateHandle(&handle_, data.data(), data.size()),
        "loading " + path);
  Check(AX_ENGINE_CreateContextV2(handle_, &context_), "loading " + path);
  AX_U32 count = 0;
  Check(AX_ENGINE_GetGroupIOInfoCount(handle_, &count), "reading " + path);
  programs_.resize(count);
  for (AX_U32 i = 0; i < count; ++i) {
    AX_ENGINE_IO_INFO_T* info = nullptr;
    Check(AX_ENGINE_GetGroupIOInfo(handle_, i, &info), "reading " + path);
    Program& p = programs_[i];
    for (AX_U32 k = 0; k < info->nInputSize; ++k)
      p.inputs.push_back(Allocate(info->pInputs[k], &p.tensors));
    for (AX_U32 k = 0; k < info->nOutputSize; ++k)
      p.outputs.push_back(Allocate(info->pOutputs[k], &p.tensors));
  }
}

NpuModel::~NpuModel() {
  AX_ENGINE_DestroyHandle(handle_);
  for (const Program& p : programs_)
    for (const Tensor& t : p.tensors) AX_SYS_MemFree(t.phys, t.data);
}

AX_ENGINE_IO_BUFFER_T NpuModel::Allocate(const AX_ENGINE_IOMETA_T& meta,
                                         std::vector<Tensor>* tensors) {
  AX_U64 phys = 0;
  void* data = nullptr;
  Check(AX_SYS_MemAllocCached(&phys, &data, meta.nSize, 128,
                              reinterpret_cast<const AX_S8*>("npu_llm")),
        "allocating memory for the NPU");
  memset(data, 0, meta.nSize);
  AX_SYS_MflushCache(phys, data, meta.nSize);
  tensors->push_back(
      {meta.pName, static_cast<uint8_t*>(data), meta.nSize, phys});
  AX_ENGINE_IO_BUFFER_T buffer = {};
  buffer.phyAddr = phys;
  buffer.pVirAddr = data;
  buffer.nSize = meta.nSize;
  return buffer;
}

const Tensor& NpuModel::Find(int program, const std::string& name) const {
  for (const Tensor& t : programs_.at(program).tensors)
    if (t.name == name) return t;
  Die("the model has no tensor " + name);
}

void NpuModel::Flush(const Tensor& t, size_t offset, size_t size) {
  AX_SYS_MflushCache(t.phys + offset, t.data + offset, size);
}

void NpuModel::Invalidate(const Tensor& t, size_t size) {
  AX_SYS_MinvalidateCache(t.phys, t.data, size);
}

void NpuModel::Run(int program) {
  Program& p = programs_.at(program);
  AX_ENGINE_IO_T io = {};
  io.pInputs = p.inputs.data();
  io.nInputSize = p.inputs.size();
  io.pOutputs = p.outputs.data();
  io.nOutputSize = p.outputs.size();
  Check(programs_.size() > 1
            ? AX_ENGINE_RunGroupIOSync(handle_, context_, program, &io)
            : AX_ENGINE_RunSyncV2(handle_, context_, &io),
        "running the NPU");
}
