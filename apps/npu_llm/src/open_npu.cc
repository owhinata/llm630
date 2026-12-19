// Runs .axmodel files on the open NPU driver (/dev/onekvm-ax-npu).
//
// The file is an ONNX graph. Each node is one NPU program: a FlatBuffers
// initializer with the commands, the names of the buffers and the index of the
// 32-bit word in the on-chip memory (OCM) that holds each buffer's address.
// The format and the start sequence follow backends/ax of onekvm/onekvm-npu
// (MIT license); this version takes files with several programs and lets them
// use the same parameters.
#include <fcntl.h>
#include <onekvm/ax630c_npu.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <utility>
#include <vector>

#include "npu_model.h"

void Die(const std::string& message) {
  fprintf(stderr, "error: %s\n", message.c_str());
  exit(1);
}

namespace {

constexpr uint32_t kOcmSize = 0x280000;

struct Span {
  const uint8_t* data = nullptr;
  size_t size = 0;
};

std::string ToString(Span s) {
  return std::string(reinterpret_cast<const char*>(s.data), s.size);
}

// Reads the fields of a protobuf message.
class ProtoReader {
 public:
  explicit ProtoReader(Span s) : p_(s.data), end_(s.data + s.size) {}

  // For fields with a length, value is the length and bytes the content.
  bool Next(uint32_t* field, uint64_t* value, Span* bytes) {
    if (p_ >= end_) return false;
    const uint64_t tag = Varint();
    *field = tag >> 3;
    *bytes = Span();
    switch (tag & 7) {
      case 0:
        *value = Varint();
        return true;
      case 1:
        Skip(8);
        return true;
      case 2:
        *value = Varint();
        bytes->data = p_;
        bytes->size = *value;
        Skip(*value);
        return true;
      case 5:
        Skip(4);
        return true;
      default:
        Die("bad protobuf field");
    }
  }

 private:
  uint64_t Varint() {
    uint64_t v = 0;
    for (int shift = 0; shift < 64; shift += 7) {
      if (p_ >= end_) Die("protobuf data ends early");
      const uint8_t c = *p_++;
      v |= uint64_t{c & 0x7fu} << shift;
      if (!(c & 0x80)) return v;
    }
    Die("bad protobuf number");
  }
  void Skip(uint64_t n) {
    if (n > static_cast<uint64_t>(end_ - p_)) Die("protobuf data ends early");
    p_ += n;
  }

  const uint8_t* p_;
  const uint8_t* end_;
};

// A FlatBuffers table. A field that is absent reads as 0 or as empty.
class FlatTable {
 public:
  static FlatTable Root(Span fb) {
    return FlatTable(fb, Load<uint32_t>(fb, 0));
  }

  template <typename T>
  T Get(int field) const {
    const size_t offset = FieldOffset(field);
    return offset ? Load<T>(fb_, pos_ + offset) : T{};
  }
  bool Has(int field) const { return FieldOffset(field) != 0; }
  FlatTable Table(int field) const {
    if (!Has(field)) Die("NPU program: a table is missing");
    return FlatTable(fb_, Target(pos_ + FieldOffset(field)));
  }
  // The elements of a vector, each of elem_size bytes.
  Span Vector(int field, size_t elem_size) const {
    if (!Has(field)) return Span();
    const size_t at = Target(pos_ + FieldOffset(field));
    const uint64_t bytes = uint64_t{Load<uint32_t>(fb_, at)} * elem_size;
    if (bytes > fb_.size - at - 4) Die("NPU program ends early");
    Span s;
    s.data = fb_.data + at + 4;
    s.size = bytes;
    return s;
  }
  std::string String(int field) const { return ToString(Vector(field, 1)); }
  std::vector<FlatTable> Tables(int field) const {
    std::vector<FlatTable> tables;
    const Span v = Vector(field, 4);
    for (size_t i = 0; i < v.size; i += 4)
      tables.push_back(FlatTable(fb_, Target(v.data - fb_.data + i)));
    return tables;
  }

 private:
  FlatTable(Span fb, size_t pos) : fb_(fb), pos_(pos) {
    const int64_t vtable = static_cast<int64_t>(pos) - Load<int32_t>(fb, pos);
    if (vtable < 0) Die("bad table in NPU program");
    vtable_ = vtable;
  }
  template <typename T>
  static T Load(Span fb, size_t at) {
    if (at > fb.size || sizeof(T) > fb.size - at) Die("NPU program ends early");
    T v;
    memcpy(&v, fb.data + at, sizeof(v));
    return v;
  }
  size_t FieldOffset(int field) const {
    const size_t slot = 4 + 2 * field;
    if (slot + 2 > Load<uint16_t>(fb_, vtable_)) return 0;
    return Load<uint16_t>(fb_, vtable_ + slot);
  }
  size_t Target(size_t at) const { return at + Load<uint32_t>(fb_, at); }

  Span fb_;
  size_t pos_;
  size_t vtable_ = 0;
};

// The file descriptor, the OCM and the memory that all models use.
class Device {
 public:
  Device() : fd_(open(ONEKVM_AXNPU_DEVICE, O_RDWR | O_CLOEXEC)) {
    if (fd_ < 0) Die(std::string(ONEKVM_AXNPU_DEVICE) + ": " + strerror(errno));
    void* ocm = mmap(nullptr, kOcmSize, PROT_READ | PROT_WRITE, MAP_SHARED, fd_,
                     ONEKVM_AXNPU_OCM_OFFSET);
    if (ocm == MAP_FAILED) Die("cannot map the on-chip memory");
    ocm_ = static_cast<volatile uint32_t*>(ocm);
    zero_ = Alloc("zero", 4096);
  }
  ~Device() {
    Free(zero_);
    if (scratch_.data) Free(scratch_);
    munmap(const_cast<uint32_t*>(ocm_), kOcmSize);
    close(fd_);
  }
  Device(const Device&) = delete;
  Device& operator=(const Device&) = delete;

  // The driver clears the memory.
  Tensor Alloc(const std::string& name, size_t size) {
    onekvm_axnpu_alloc request = {};
    request.size = size;
    if (ioctl(fd_, ONEKVM_AXNPU_IOC_ALLOC, &request))
      Die("no NPU memory for " + name + " (" + std::to_string(size) +
          " bytes): " + strerror(errno));
    void* data = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd_,
                      request.mmap_offset);
    if (data == MAP_FAILED) Die("cannot map " + name);
    Tensor t;
    t.name = name;
    t.data = static_cast<uint8_t*>(data);
    t.size = size;
    t.phys = request.phys;
    t.handle = request.handle;
    return t;
  }
  void Free(const Tensor& t) {
    uint32_t handle = t.handle;
    munmap(t.data, t.size);
    ioctl(fd_, ONEKVM_AXNPU_IOC_FREE, &handle);
  }
  void Sync(const Tensor& t, uint32_t direction, size_t offset, size_t size) {
    onekvm_axnpu_sync request = {};
    request.handle = t.handle;
    request.direction = direction;
    request.offset = offset;
    request.size = size;
    if (ioctl(fd_, ONEKVM_AXNPU_IOC_SYNC, &request))
      Die("cannot sync " + t.name);
  }
  // Scratch memory is the same for all programs: only one runs at a time.
  // Call this for all models before the first run, because it can move.
  void ReserveScratch(size_t size) {
    if (size <= scratch_.size) return;
    if (scratch_.data) Free(scratch_);
    scratch_ = Alloc("scratch", size);
  }
  // The OCM needs aligned 32-bit writes.
  void WriteOcm(uint32_t offset, const void* data, size_t size) {
    const uint8_t* p = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < size / 4; ++i) {
      uint32_t v;
      memcpy(&v, p + 4 * i, 4);
      ocm_[offset / 4 + i] = v;
    }
  }
  int Run(onekvm_axnpu_run* request) {
    return ioctl(fd_, ONEKVM_AXNPU_IOC_RUN, request) ? -errno : 0;
  }
  const Tensor& zero() const { return zero_; }
  const Tensor& scratch() const { return scratch_; }

 private:
  int fd_;
  volatile uint32_t* ocm_ = nullptr;
  Tensor zero_;
  Tensor scratch_;
};

struct Program {
  Tensor commands;
  onekvm_axnpu_queue queues[2] = {};
  std::vector<Tensor> tensors;
  // Word in the OCM -> index in tensors.
  std::vector<std::pair<uint32_t, size_t>> tensor_words;
  std::vector<uint32_t> param_words;
  std::vector<uint32_t> zero_words;
  std::vector<uint32_t> scratch_words;
  // Data to copy to the OCM before each run. The hardware overwrites it.
  std::vector<std::pair<uint32_t, std::string>> ocm_data;
};

// The string that follows "key": in JSON that has no escapes.
std::string JsonString(const std::string& json, const std::string& key) {
  size_t p = json.find("\"" + key + "\"");
  if (p == std::string::npos) return "";
  p = json.find('"', json.find(':', p) + 1);
  const size_t end = json.find('"', p + 1);
  if (p == std::string::npos || end == std::string::npos) return "";
  return json.substr(p + 1, end - p - 1);
}

class OpenModel : public NpuModel {
 public:
  OpenModel(std::shared_ptr<Device> device, Span file)
      : device_(std::move(device)) {
    std::vector<std::string> infos;
    std::map<std::string, Span> initializers;
    ReadOnnx(file, &infos, &initializers);
    if (infos.empty()) Die("the model has no NPU program");
    const std::string params_key = JsonString(infos[0], "const_data_key");
    const Span params = initializers[params_key];
    if (!params.size) Die("the model has no parameters");
    params_ = device_->Alloc("params", params.size);
    memcpy(params_.data, params.data, params.size);
    device_->Sync(params_, ONEKVM_AXNPU_SYNC_TO_DEVICE, 0, params.size);
    for (const std::string& info : infos) {
      if (JsonString(info, "const_data_key") != params_key)
        Die("the programs have different parameters");
      AddProgram(initializers[JsonString(info, "neu_key")]);
    }
  }
  ~OpenModel() override {
    for (const Program& p : programs_) {
      device_->Free(p.commands);
      for (const Tensor& t : p.tensors) device_->Free(t);
    }
    device_->Free(params_);
  }

  int num_programs() const override { return programs_.size(); }
  const Tensor& Find(int program, const std::string& name) const override {
    for (const Tensor& t : programs_.at(program).tensors)
      if (t.name == name) return t;
    Die("the model has no tensor " + name);
  }
  void Flush(const Tensor& t, size_t offset, size_t size) override {
    device_->Sync(t, ONEKVM_AXNPU_SYNC_TO_DEVICE, offset, size);
  }
  void Invalidate(const Tensor& t, size_t size) override {
    device_->Sync(t, ONEKVM_AXNPU_SYNC_FROM_DEVICE, 0, size);
  }
  int Run(int program) override {
    const Program& p = programs_.at(program);
    for (const auto& w : p.tensor_words)
      WriteAddress(w.first, p.tensors[w.second]);
    for (uint32_t w : p.param_words) WriteAddress(w, params_);
    for (uint32_t w : p.zero_words) WriteAddress(w, device_->zero());
    for (uint32_t w : p.scratch_words) WriteAddress(w, device_->scratch());
    for (const auto& d : p.ocm_data)
      device_->WriteOcm(d.first, d.second.data(), d.second.size());
    onekvm_axnpu_run request = {};
    request.program = p.commands.phys;
    request.queue[0] = p.queues[0];
    request.queue[1] = p.queues[1];
    request.timeout_ms = 5000;
    return device_->Run(&request);
  }

 private:
  static void ReadOnnx(Span file, std::vector<std::string>* infos,
                       std::map<std::string, Span>* initializers) {
    uint32_t field;
    uint64_t value;
    Span bytes;
    ProtoReader model(file);
    while (model.Next(&field, &value, &bytes)) {
      if (field != 7) continue;  // ModelProto.graph
      ProtoReader graph(bytes);
      while (graph.Next(&field, &value, &bytes)) {
        if (field == 1) {  // GraphProto.node
          const size_t count = infos->size();
          ProtoReader node(bytes);
          while (node.Next(&field, &value, &bytes)) {
            if (field != 5) continue;  // NodeProto.attribute
            ProtoReader attribute(bytes);
            while (attribute.Next(&field, &value, &bytes)) {
              if (field != 4) continue;  // AttributeProto.s
              const std::string s = ToString(bytes);
              if (s.find("\"dotneus\"") != std::string::npos)
                infos->push_back(s);
            }
          }
          if (infos->size() != count + 1)
            Die("the model has an operator that is not an NPU program");
        } else if (field == 5) {  // GraphProto.initializer
          std::string name;
          Span raw;
          ProtoReader tensor(bytes);
          while (tensor.Next(&field, &value, &bytes)) {
            if (field == 8) name = ToString(bytes);
            if (field == 9) raw = bytes;
          }
          (*initializers)[name] = raw;
        }
      }
    }
  }

  void AddProgram(Span blob) {
    if (!blob.size) Die("the NPU program is missing");
    programs_.emplace_back();
    Program& p = programs_.back();
    const FlatTable root = FlatTable::Root(blob);
    if (root.Get<uint8_t>(9) != 1) Die("unknown kind of NPU program");

    const FlatTable code = root.Table(5);
    const Span commands = code.Vector(2, 8);
    if (!commands.size) Die("the NPU program has no commands");
    p.commands = device_->Alloc("commands", commands.size);
    memcpy(p.commands.data, commands.data, commands.size);
    device_->Sync(p.commands, ONEKVM_AXNPU_SYNC_TO_DEVICE, 0, commands.size);
    for (const FlatTable& q : code.Tables(1)) {
      const uint8_t id = q.Get<uint8_t>(0);
      if (id > 1) Die("unknown NPU queue");
      p.queues[id].size = q.Get<uint32_t>(1);
      p.queues[id].ocm_offset = q.Get<uint32_t>(2);
    }

    const FlatTable ocm = root.Table(6);
    const uint32_t reserved = ocm.Get<uint32_t>(1);
    if (reserved > kOcmSize || ocm.Get<uint32_t>(0) > kOcmSize - reserved)
      Die("the NPU program needs too much on-chip memory");
    std::map<std::string, uint32_t> words;
    for (const FlatTable& t : ocm.Tables(2)) {
      const uint32_t word = t.Get<uint32_t>(1);
      if (word >= reserved / 4) Die("bad address table in NPU program");
      words[t.String(0)] = word;
    }
    const auto word_of = [&words](const std::string& name) {
      const auto it = words.find(name);
      if (it == words.end()) Die("the NPU program has no address of " + name);
      return it->second;
    };
    if (words.count("_ocm_base")) {
      const uint32_t base = (reserved + 31) / 32;
      p.ocm_data.emplace_back(
          4 * words["_ocm_base"],
          std::string(reinterpret_cast<const char*>(&base), sizeof(base)));
    }

    std::map<std::string, std::string> constants;
    for (const FlatTable& t : root.Tables(4))
      constants[t.String(1)] = t.String(0);

    const FlatTable buffers = root.Table(2);
    for (int output = 0; output < 2; ++output) {
      for (const FlatTable& t : buffers.Tables(output)) {
        const std::string name = t.String(0);
        const size_t size = t.Get<uint32_t>(2);
        if (t.Get<uint8_t>(3)) Die(name + " is in on-chip memory");
        if (name == "params") {
          if (size > params_.size) Die("the model's parameters end early");
          p.param_words.push_back(word_of(name));
        } else if (size == 4 && name.size() > 7 &&
                   name.compare(name.size() - 7, 7, "_offset") == 0) {
          p.zero_words.push_back(word_of(name));
        } else {
          p.tensor_words.emplace_back(word_of(name), p.tensors.size());
          p.tensors.push_back(device_->Alloc(name, size));
        }
      }
    }
    for (const FlatTable& t : buffers.Tables(2)) {
      p.scratch_words.push_back(word_of(t.String(0)));
      device_->ReserveScratch(t.Get<uint32_t>(2));
    }
    for (const FlatTable& t : buffers.Tables(3)) {
      const std::string& data = constants[t.String(0)];
      const uint32_t offset = t.Get<uint32_t>(1);
      if (!t.Get<uint8_t>(3)) Die("constant data outside on-chip memory");
      if (data.empty() || data.size() % 4 || offset % 4 || offset > kOcmSize ||
          data.size() > kOcmSize - offset)
        Die("bad constant data in NPU program");
      p.ocm_data.emplace_back(offset, data);
    }
  }

  void WriteAddress(uint32_t word, const Tensor& t) {
    const uint32_t address = t.phys >> 5;
    device_->WriteOcm(4 * word, &address, sizeof(address));
  }

  std::shared_ptr<Device> device_;
  Tensor params_;
  std::vector<Program> programs_;
};

class OpenRuntime : public NpuRuntime {
 public:
  OpenRuntime() : device_(std::make_shared<Device>()) {}

  std::unique_ptr<NpuModel> Load(const std::string& path) override {
    const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    struct stat st;
    if (fd < 0 || fstat(fd, &st) || !st.st_size)
      Die(path + ": " + strerror(errno));
    void* data = mmap(nullptr, st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (data == MAP_FAILED) Die("cannot map " + path);
    Span file;
    file.data = static_cast<const uint8_t*>(data);
    file.size = st.st_size;
    auto model = std::make_unique<OpenModel>(device_, file);
    munmap(data, st.st_size);
    return model;
  }

 private:
  std::shared_ptr<Device> device_;
};

}  // namespace

std::unique_ptr<NpuRuntime> OpenNpu() {
  return std::make_unique<OpenRuntime>();
}
