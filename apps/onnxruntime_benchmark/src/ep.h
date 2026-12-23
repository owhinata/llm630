// An execution provider for ONNX Runtime that runs models on Axera's NPU.
//
// The NPU runs only models that Pulsar2 has compiled on a PC, so this provider
// compiles nothing. It takes the nodes "EPContext" that models/convert_onnx.py
// puts into a model: each names an .axmodel file, which runs in its place.
// All other nodes of the model run on the CPU.
#ifndef APPS_ONNXRUNTIME_BENCHMARK_SRC_EP_H_
#define APPS_ONNXRUNTIME_BENCHMARK_SRC_EP_H_

#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#define ORT_API_MANUAL_INIT
#include "onnxruntime_cxx_api.h"
#undef ORT_API_MANUAL_INIT

#include "npu.h"

// What the nodes "EPContext" for this provider have as "source", and the name
// for --plugin_eps of onnxruntime_perf_test.
inline constexpr char kEpName[] = "AxeraExecutionProvider";

// Makes the providers; one per library.
class AxeraEpFactory : public OrtEpFactory {
 public:
  AxeraEpFactory(const OrtApi& ort, const OrtEpApi& ep);

  const OrtApi& ort;
  const OrtEpApi& ep;

 private:
  static const char* ORT_API_CALL
  GetNameImpl(const OrtEpFactory* self) noexcept;
  static const char* ORT_API_CALL
  GetVendorImpl(const OrtEpFactory* self) noexcept;
  static uint32_t ORT_API_CALL
  GetVendorIdImpl(const OrtEpFactory* self) noexcept;
  static const char* ORT_API_CALL
  GetVersionImpl(const OrtEpFactory* self) noexcept;
  static OrtStatus* ORT_API_CALL GetSupportedDevicesImpl(
      OrtEpFactory* self, const OrtHardwareDevice* const* devices,
      size_t device_count, OrtEpDevice** ep_devices, size_t max_ep_devices,
      size_t* ep_device_count) noexcept;
  static OrtStatus* ORT_API_CALL
  CreateEpImpl(OrtEpFactory* self, const OrtHardwareDevice* const* devices,
               const OrtKeyValuePairs* const* metadata, size_t device_count,
               const OrtSessionOptions* options, const OrtLogger* logger,
               OrtEp** ep) noexcept;
  static void ORT_API_CALL ReleaseEpImpl(OrtEpFactory* self,
                                         OrtEp* ep) noexcept;
  static OrtStatus* ORT_API_CALL CreateAllocatorImpl(
      OrtEpFactory* self, const OrtMemoryInfo* memory,
      const OrtKeyValuePairs* options, OrtAllocator** allocator) noexcept;
  static void ORT_API_CALL
  ReleaseAllocatorImpl(OrtEpFactory* self, OrtAllocator* allocator) noexcept;
  static OrtStatus* ORT_API_CALL CreateDataTransferImpl(
      OrtEpFactory* self, OrtDataTransferImpl** transfer) noexcept;
  static bool ORT_API_CALL IsStreamAwareImpl(const OrtEpFactory* self) noexcept;
  static OrtStatus* ORT_API_CALL CreateSyncStreamImpl(
      OrtEpFactory* self, const OrtMemoryDevice* device,
      const OrtKeyValuePairs* options, OrtSyncStreamImpl** stream) noexcept;

  std::mutex mutex_;
  // Started with the first provider, so that listing the devices does not
  // need the NPU.
  std::unique_ptr<NpuRuntime> runtime_;
};

// One compiled model in the place of a node, and which of its tensors is
// which input and output of that node.
struct NpuNode {
  std::unique_ptr<NpuModel> model;
  std::vector<size_t> inputs, outputs;
  std::mutex mutex;  // the NPU runs one at a time
};

// The provider of one session.
class AxeraEp : public OrtEp {
 public:
  explicit AxeraEp(const AxeraEpFactory& factory);

  const OrtApi& ort;
  const OrtEpApi& ep;
  // By the name that ONNX Runtime gives the node
  std::unordered_map<std::string, std::unique_ptr<NpuNode>> nodes;

 private:
  static const char* ORT_API_CALL GetNameImpl(const OrtEp* self) noexcept;
  static OrtStatus* ORT_API_CALL
  GetCapabilityImpl(OrtEp* self, const OrtGraph* graph,
                    OrtEpGraphSupportInfo* support) noexcept;
  static OrtStatus* ORT_API_CALL
  CompileImpl(OrtEp* self, const OrtGraph** graphs, const OrtNode** fused_nodes,
              size_t count, OrtNodeComputeInfo** compute_infos,
              OrtNode** ep_context_nodes) noexcept;
  static void ORT_API_CALL ReleaseNodeComputeInfosImpl(
      OrtEp* self, OrtNodeComputeInfo** compute_infos, size_t count) noexcept;
};

#endif  // APPS_ONNXRUNTIME_BENCHMARK_SRC_EP_H_
