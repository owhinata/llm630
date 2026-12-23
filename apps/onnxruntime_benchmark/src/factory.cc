#include <exception>

#include "ep.h"

namespace {

OrtStatus* Failed(const OrtApi& ort, const std::exception& error) {
  return ort.CreateStatus(ORT_EP_FAIL, error.what());
}

}  // namespace

AxeraEpFactory::AxeraEpFactory(const OrtApi& ort_api, const OrtEpApi& ep_api)
    : OrtEpFactory{}, ort(ort_api), ep(ep_api) {
  ort_version_supported = ORT_API_VERSION;
  GetName = GetNameImpl;
  GetVendor = GetVendorImpl;
  GetVendorId = GetVendorIdImpl;
  GetVersion = GetVersionImpl;
  GetSupportedDevices = GetSupportedDevicesImpl;
  CreateEp = CreateEpImpl;
  ReleaseEp = ReleaseEpImpl;
  CreateAllocator = CreateAllocatorImpl;
  ReleaseAllocator = ReleaseAllocatorImpl;
  CreateDataTransfer = CreateDataTransferImpl;
  IsStreamAware = IsStreamAwareImpl;
  CreateSyncStreamForDevice = CreateSyncStreamImpl;
}

const char* ORT_API_CALL
AxeraEpFactory::GetNameImpl(const OrtEpFactory*) noexcept {
  return kEpName;
}

const char* ORT_API_CALL
AxeraEpFactory::GetVendorImpl(const OrtEpFactory*) noexcept {
  return "Axera";
}

uint32_t ORT_API_CALL
AxeraEpFactory::GetVendorIdImpl(const OrtEpFactory*) noexcept {
  return 0;  // Axera has no PCI vendor number.
}

const char* ORT_API_CALL
AxeraEpFactory::GetVersionImpl(const OrtEpFactory*) noexcept {
  return "0.1.0";
}

// ONNX Runtime does not know the NPU as a device, so the provider belongs to
// the CPU.
OrtStatus* ORT_API_CALL AxeraEpFactory::GetSupportedDevicesImpl(
    OrtEpFactory* self, const OrtHardwareDevice* const* devices,
    size_t device_count, OrtEpDevice** ep_devices, size_t max_ep_devices,
    size_t* ep_device_count) noexcept {
  auto* factory = static_cast<AxeraEpFactory*>(self);
  *ep_device_count = 0;
  for (size_t i = 0; i < device_count && *ep_device_count < max_ep_devices;
       ++i) {
    if (factory->ort.HardwareDevice_Type(devices[i]) !=
        OrtHardwareDeviceType_CPU)
      continue;
    OrtEpDevice* device = nullptr;
    if (OrtStatus* status = factory->ep.CreateEpDevice(
            factory, devices[i], nullptr, nullptr, &device))
      return status;
    ep_devices[(*ep_device_count)++] = device;
    break;
  }
  return nullptr;
}

OrtStatus* ORT_API_CALL AxeraEpFactory::CreateEpImpl(
    OrtEpFactory* self, const OrtHardwareDevice* const*,
    const OrtKeyValuePairs* const*, size_t, const OrtSessionOptions*,
    const OrtLogger*, OrtEp** ep) noexcept {
  auto* factory = static_cast<AxeraEpFactory*>(self);
  *ep = nullptr;
  try {
    const std::lock_guard<std::mutex> lock(factory->mutex_);
    if (!factory->runtime_) factory->runtime_ = std::make_unique<NpuRuntime>();
    *ep = new AxeraEp(*factory);
  } catch (const std::exception& error) {
    return Failed(factory->ort, error);
  }
  return nullptr;
}

void ORT_API_CALL AxeraEpFactory::ReleaseEpImpl(OrtEpFactory*,
                                                OrtEp* ep) noexcept {
  delete static_cast<AxeraEp*>(ep);
}

// The tensors are in the CPU's memory; Compute copies them.
OrtStatus* ORT_API_CALL AxeraEpFactory::CreateAllocatorImpl(
    OrtEpFactory*, const OrtMemoryInfo*, const OrtKeyValuePairs*,
    OrtAllocator** allocator) noexcept {
  *allocator = nullptr;
  return nullptr;
}

void ORT_API_CALL AxeraEpFactory::ReleaseAllocatorImpl(OrtEpFactory*,
                                                       OrtAllocator*) noexcept {
}

OrtStatus* ORT_API_CALL AxeraEpFactory::CreateDataTransferImpl(
    OrtEpFactory*, OrtDataTransferImpl** transfer) noexcept {
  *transfer = nullptr;
  return nullptr;
}

bool ORT_API_CALL
AxeraEpFactory::IsStreamAwareImpl(const OrtEpFactory*) noexcept {
  return false;
}

OrtStatus* ORT_API_CALL AxeraEpFactory::CreateSyncStreamImpl(
    OrtEpFactory*, const OrtMemoryDevice*, const OrtKeyValuePairs*,
    OrtSyncStreamImpl** stream) noexcept {
  *stream = nullptr;
  return nullptr;
}

// What ONNX Runtime calls in a library with execution providers.
extern "C" {

__attribute__((visibility("default"))) OrtStatus* CreateEpFactories(
    const char*, const OrtApiBase* base, const OrtLogger*,
    OrtEpFactory** factories, size_t max_factories, size_t* factory_count) {
  const OrtApi* ort = base->GetApi(ORT_API_VERSION);
  if (!ort) return nullptr;  // an older ONNX Runtime; it has no way to say so
  if (max_factories < 1)
    return ort->CreateStatus(ORT_INVALID_ARGUMENT, "no room for a factory");
  Ort::InitApi(ort);  // for the C++ classes of onnxruntime_cxx_api.h
  factories[0] = new AxeraEpFactory(*ort, *ort->GetEpApi());
  *factory_count = 1;
  return nullptr;
}

__attribute__((visibility("default"))) OrtStatus* ReleaseEpFactory(
    OrtEpFactory* factory) {
  delete static_cast<AxeraEpFactory*>(factory);
  return nullptr;
}

}  // extern "C"
