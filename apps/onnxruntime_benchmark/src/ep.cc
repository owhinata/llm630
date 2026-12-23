#include "ep.h"

#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <utility>

namespace {

// Errors of this file and of npu.cc are exceptions; ONNX Runtime wants them
// returned.
OrtStatus* Failed(const std::exception& error) {
  return Ort::Status(error).release();
}

std::string Attribute(const Ort::ConstNode& node, const char* name) {
  Ort::ConstOpAttr attribute;
  std::string value;
  if (!node.GetAttributeByName(name, attribute).IsOK() || !attribute ||
      !attribute.GetValue(value).IsOK())
    throw std::runtime_error(std::string("a node EPContext has no ") + name);
  return value;
}

bool IsOurs(const Ort::ConstNode& node) {
  if (node.GetOperatorType() != "EPContext" ||
      node.GetDomain() != "com.microsoft")
    return false;
  Ort::ConstOpAttr attribute;
  std::string source;
  return node.GetAttributeByName("source", attribute).IsOK() && attribute &&
         attribute.GetValue(source).IsOK() && source == kEpName;
}

// The compiled model of a node EPContext: in the node, or in a file next to
// the ONNX model.
std::string CompiledModel(const Ort::ConstGraph& graph,
                          const Ort::ConstNode& node) {
  std::string value = Attribute(node, "ep_cache_context");
  Ort::ConstOpAttr attribute;
  int64_t embedded = 1;
  if (node.GetAttributeByName("embed_mode", attribute).IsOK() && attribute &&
      !attribute.GetValue(embedded).IsOK())
    throw std::runtime_error("cannot read embed_mode of a node EPContext");
  if (embedded) return value;
  std::filesystem::path path(value);
  if (path.is_relative())
    path = std::filesystem::path(graph.GetModelPath()).parent_path() / path;
  std::ifstream file(path, std::ios::binary);
  std::string data((std::istreambuf_iterator<char>(file)),
                   std::istreambuf_iterator<char>());
  if (data.empty()) throw std::runtime_error("cannot read " + path.string());
  return data;
}

ONNXTensorElementDataType TypeOf(AX_ENGINE_DATA_TYPE_T type) {
  switch (type) {
    case AX_ENGINE_DT_UINT8:
      return ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT8;
    case AX_ENGINE_DT_SINT8:
      return ONNX_TENSOR_ELEMENT_DATA_TYPE_INT8;
    case AX_ENGINE_DT_UINT16:
      return ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT16;
    case AX_ENGINE_DT_SINT16:
      return ONNX_TENSOR_ELEMENT_DATA_TYPE_INT16;
    case AX_ENGINE_DT_UINT32:
      return ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT32;
    case AX_ENGINE_DT_SINT32:
      return ONNX_TENSOR_ELEMENT_DATA_TYPE_INT32;
    case AX_ENGINE_DT_FLOAT32:
      return ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT;
    case AX_ENGINE_DT_FLOAT64:
      return ONNX_TENSOR_ELEMENT_DATA_TYPE_DOUBLE;
    default:
      return ONNX_TENSOR_ELEMENT_DATA_TYPE_UNDEFINED;
  }
}

// Which tensor of the compiled model is each input or output of the node: the
// one with the same name. Where the names are not the model's (the picture has
// the name that it has in the ONNX model), the first one that is left and has
// the same type and size.
std::vector<size_t> Match(const std::vector<Ort::ConstValueInfo>& values,
                          const std::vector<NpuTensor>& tensors,
                          const std::string& node) {
  const size_t none = tensors.size();
  std::vector<size_t> found(values.size(), none);
  std::vector<bool> used(tensors.size(), false);
  for (size_t i = 0; i < values.size(); ++i) {
    const std::string name = values[i].GetName();
    for (size_t k = 0; k < tensors.size() && found[i] == none; ++k) {
      if (used[k] || tensors[k].name != name) continue;
      found[i] = k;
      used[k] = true;
    }
  }
  for (size_t i = 0; i < values.size(); ++i) {
    const auto info = values[i].TypeInfo().GetTensorTypeAndShapeInfo();
    const ONNXTensorElementDataType type = info.GetElementType();
    // 0 when ONNX Runtime does not know the shape yet; Compute checks then.
    size_t size = 0;
    if (type == ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT8 ||
        type == ONNX_TENSOR_ELEMENT_DATA_TYPE_INT8)
      size = 1;
    else if (type == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT)
      size = 4;
    for (const int64_t dimension : info.GetShape())
      size = dimension > 0 ? size * dimension : 0;
    for (size_t k = 0; k < tensors.size() && found[i] == none; ++k) {
      if (used[k] || TypeOf(tensors[k].type) != type ||
          (size && tensors[k].size != size))
        continue;
      found[i] = k;
      used[k] = true;
    }
    if (found[i] == none || TypeOf(tensors[found[i]].type) != type ||
        (size && tensors[found[i]].size != size))
      throw std::runtime_error("the compiled model of " + node +
                               " has nothing with the type and size of " +
                               values[i].GetName());
  }
  return found;
}

// How ONNX Runtime runs a node that this provider has taken.
struct ComputeInfo : OrtNodeComputeInfo {
  explicit ComputeInfo(AxeraEp* provider) : OrtNodeComputeInfo{}, ep(provider) {
    ort_version_supported = ORT_API_VERSION;
    CreateState = CreateStateImpl;
    Compute = ComputeImpl;
    ReleaseState = ReleaseStateImpl;
  }

  // The state of a node is its compiled model, which the provider owns.
  static OrtStatus* ORT_API_CALL CreateStateImpl(OrtNodeComputeInfo* self,
                                                 OrtNodeComputeContext* context,
                                                 void** state) noexcept {
    AxeraEp* ep = static_cast<ComputeInfo*>(self)->ep;
    const auto node =
        ep->nodes.find(ep->ep.NodeComputeContext_NodeName(context));
    if (node == ep->nodes.end())
      return ep->ort.CreateStatus(ORT_EP_FAIL, "a node without compiled model");
    *state = node->second.get();
    return nullptr;
  }

  static OrtStatus* ORT_API_CALL ComputeImpl(
      OrtNodeComputeInfo*, void* state, OrtKernelContext* kernel) noexcept {
    auto* node = static_cast<NpuNode*>(state);
    try {
      const Ort::KernelContext context(kernel);
      const std::lock_guard<std::mutex> lock(node->mutex);
      for (size_t i = 0; i < node->inputs.size(); ++i) {
        const NpuTensor& tensor = node->model->inputs()[node->inputs[i]];
        const Ort::ConstValue value = context.GetInput(i);
        if (value.GetTensorSizeInBytes() != tensor.size)
          throw std::runtime_error(
              tensor.name + " has " +
              std::to_string(value.GetTensorSizeInBytes()) +
              " bytes; the compiled model takes " +
              std::to_string(tensor.size));
        memcpy(tensor.data, value.GetTensorRawData(), tensor.size);
      }
      node->model->Run();
      for (size_t i = 0; i < node->outputs.size(); ++i) {
        const NpuTensor& tensor = node->model->outputs()[node->outputs[i]];
        Ort::UnownedValue value = context.GetOutput(i, tensor.shape);
        if (value.GetTensorSizeInBytes() != tensor.size)
          throw std::runtime_error(
              "the compiled model gives " + std::to_string(tensor.size) +
              " bytes for " + tensor.name + ", its shape says " +
              std::to_string(value.GetTensorSizeInBytes()));
        memcpy(value.GetTensorMutableRawData(), tensor.data, tensor.size);
      }
    } catch (const std::exception& error) {
      return Failed(error);
    }
    return nullptr;
  }

  static void ORT_API_CALL ReleaseStateImpl(OrtNodeComputeInfo*,
                                            void*) noexcept {}

  AxeraEp* ep;
};

}  // namespace

AxeraEp::AxeraEp(const AxeraEpFactory& factory)
    : OrtEp{}, ort(factory.ort), ep(factory.ep) {
  ort_version_supported = ORT_API_VERSION;
  GetName = GetNameImpl;
  GetCapability = GetCapabilityImpl;
  Compile = CompileImpl;
  ReleaseNodeComputeInfos = ReleaseNodeComputeInfosImpl;
}

const char* ORT_API_CALL AxeraEp::GetNameImpl(const OrtEp*) noexcept {
  return kEpName;
}

// Takes the nodes EPContext that are for this provider, each on its own.
OrtStatus* ORT_API_CALL
AxeraEp::GetCapabilityImpl(OrtEp* self, const OrtGraph* graph,
                           OrtEpGraphSupportInfo* support) noexcept {
  auto* ep = static_cast<AxeraEp*>(self);
  try {
    for (const Ort::ConstNode& node : Ort::ConstGraph{graph}.GetNodes()) {
      if (!IsOurs(node)) continue;
      const OrtNode* one = node;
      OrtNodeFusionOptions options = {};
      options.ort_version_supported = ORT_API_VERSION;
      if (OrtStatus* status = ep->ep.EpGraphSupportInfo_AddNodesToFuse(
              support, &one, 1, &options))
        return status;
    }
  } catch (const std::exception& error) {
    return Failed(error);
  }
  return nullptr;
}

// Loads the compiled model of each node that GetCapability took.
OrtStatus* ORT_API_CALL AxeraEp::CompileImpl(
    OrtEp* self, const OrtGraph** graphs, const OrtNode** fused_nodes,
    size_t count, OrtNodeComputeInfo** compute_infos, OrtNode**) noexcept {
  auto* ep = static_cast<AxeraEp*>(self);
  try {
    for (size_t i = 0; i < count; ++i) {
      const Ort::ConstGraph graph{graphs[i]};
      const std::vector<Ort::ConstNode> nodes = graph.GetNodes();
      if (nodes.size() != 1 || !IsOurs(nodes[0]))
        throw std::runtime_error("not a node EPContext of " +
                                 std::string(kEpName));
      const Ort::ConstNode fused{fused_nodes[i]};
      const std::string name = fused.GetName();
      const std::string data = CompiledModel(graph, nodes[0]);
      auto node = std::make_unique<NpuNode>();
      node->model = std::make_unique<NpuModel>(data.data(), data.size());
      if (fused.GetInputs().size() != node->model->inputs().size())
        throw std::runtime_error("the compiled model of " + name + " takes " +
                                 std::to_string(node->model->inputs().size()) +
                                 " inputs");
      node->inputs = Match(fused.GetInputs(), node->model->inputs(), name);
      node->outputs = Match(fused.GetOutputs(), node->model->outputs(), name);
      ep->nodes[name] = std::move(node);
      compute_infos[i] = new ComputeInfo(ep);
    }
  } catch (const std::exception& error) {
    return Failed(error);
  }
  return nullptr;
}

void ORT_API_CALL AxeraEp::ReleaseNodeComputeInfosImpl(
    OrtEp*, OrtNodeComputeInfo** compute_infos, size_t count) noexcept {
  for (size_t i = 0; i < count; ++i)
    delete static_cast<ComputeInfo*>(compute_infos[i]);
}
