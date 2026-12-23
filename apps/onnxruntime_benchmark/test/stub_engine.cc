// Stands for libax_engine.so in the tests on the PC, where there is no NPU.
//
// Its "compiled model" is text, one line for each input and output:
//   input NAME u8|f32 SIZE...
//   output NAME u8|f32 SIZE...
// Running it sets value i of output k to 1000 * k + i + the first byte of
// the first input, so that a test can tell the outputs apart and see that the
// input arrived.
#include <ax_engine_api.h>

#include <cstdio>
#include <cstring>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace {

struct Tensor {
  std::string name;
  AX_ENGINE_DATA_TYPE_T type;
  std::vector<AX_S32> shape;
  AX_U32 size;
};

struct Model {
  std::vector<Tensor> inputs, outputs;
  std::vector<AX_ENGINE_IOMETA_T> input_meta, output_meta;
  AX_ENGINE_IO_INFO_T info;
};

int runs = 0;

std::vector<AX_ENGINE_IOMETA_T> Meta(std::vector<Tensor>* tensors) {
  std::vector<AX_ENGINE_IOMETA_T> metas;
  for (Tensor& t : *tensors) {
    AX_ENGINE_IOMETA_T meta = {};
    meta.pName = t.name.data();
    meta.pShape = t.shape.data();
    meta.nShapeSize = t.shape.size();
    meta.eDataType = t.type;
    meta.nSize = t.size;
    metas.push_back(meta);
  }
  return metas;
}

}  // namespace

extern "C" {

AX_S32 AX_ENGINE_Init(AX_ENGINE_NPU_ATTR_T*) { return 0; }

AX_S32 AX_ENGINE_Deinit() {
  fprintf(stderr, "stub engine: %d runs\n", runs);
  return 0;
}

AX_S32 AX_ENGINE_CreateHandle(AX_ENGINE_HANDLE* handle, const AX_VOID* data,
                              AX_U32 size) {
  auto model = std::make_unique<Model>();
  std::istringstream text(std::string(static_cast<const char*>(data), size));
  std::string line;
  while (std::getline(text, line)) {
    std::istringstream words(line);
    std::string kind, type;
    Tensor t;
    if (!(words >> kind >> t.name >> type)) continue;
    if ((kind != "input" && kind != "output") ||
        (type != "u8" && type != "f32"))
      return -1;
    t.type = type == "u8" ? AX_ENGINE_DT_UINT8 : AX_ENGINE_DT_FLOAT32;
    t.size = type == "u8" ? 1 : 4;
    for (AX_S32 d; words >> d;) {
      t.shape.push_back(d);
      t.size *= d;
    }
    (kind == "input" ? model->inputs : model->outputs).push_back(t);
  }
  if (model->inputs.empty() || model->outputs.empty()) return -1;
  model->input_meta = Meta(&model->inputs);
  model->output_meta = Meta(&model->outputs);
  model->info = {};
  model->info.pInputs = model->input_meta.data();
  model->info.nInputSize = model->input_meta.size();
  model->info.pOutputs = model->output_meta.data();
  model->info.nOutputSize = model->output_meta.size();
  *handle = model.release();
  return 0;
}

AX_S32 AX_ENGINE_CreateContext(AX_ENGINE_HANDLE) { return 0; }

AX_S32 AX_ENGINE_GetIOInfo(AX_ENGINE_HANDLE handle,
                           AX_ENGINE_IO_INFO_T** info) {
  Model* model = static_cast<Model*>(handle);
  *info = &model->info;
  return 0;
}

AX_S32 AX_ENGINE_RunSync(AX_ENGINE_HANDLE handle, AX_ENGINE_IO_T* io) {
  const Model* model = static_cast<Model*>(handle);
  if (io->nInputSize != model->inputs.size() ||
      io->nOutputSize != model->outputs.size())
    return -1;
  const int first = *static_cast<const unsigned char*>(io->pInputs[0].pVirAddr);
  for (AX_U32 k = 0; k < io->nOutputSize; ++k) {
    const Tensor& t = model->outputs[k];
    if (io->pOutputs[k].nSize != t.size) return -1;
    for (AX_U32 i = 0; i < t.size / 4 && t.type == AX_ENGINE_DT_FLOAT32; ++i)
      static_cast<float*>(io->pOutputs[k].pVirAddr)[i] = 1000 * k + i + first;
  }
  ++runs;
  return 0;
}

AX_S32 AX_ENGINE_DestroyHandle(AX_ENGINE_HANDLE handle) {
  delete static_cast<Model*>(handle);
  return 0;
}

}  // extern "C"
