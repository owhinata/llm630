#include "axbuffer.h"

#include <ax_sys_api.h>
#include <gst/video/video.h>

#include <map>
#include <mutex>
#include <utility>

#include "camera.h"

namespace ax {
namespace {

constexpr char kMemoryType[] = "AxeraMemory";

// The SDK and the CPU's view of its memory. The hardware uses the same few
// blocks again and again, so each is mapped only once.
class Process : public Sdk {
 public:
  Process() : Sdk(Camera::Pools()) {}
  ~Process() {
    for (const auto& m : mappings_) AX_SYS_Munmap(m.second, m.first.second);
  }

  void* Map(AX_U64 address, AX_U32 size) {
    std::lock_guard<std::mutex> lock(mutex_);
    void*& data = mappings_[{address, size}];
    if (data == nullptr) data = AX_SYS_MmapCache(address, size);
    return data;
  }

 private:
  std::mutex mutex_;
  std::map<std::pair<AX_U64, AX_U32>, void*> mappings_;
};

struct Memory {
  GstMemory base;  // must be first
  AX_VIDEO_FRAME_T picture;
  std::shared_ptr<Process> process;
  std::function<void()> release;
  void* data;
};

gpointer Map(GstMemory* base, GstMapInfo* info, gsize) {
  Memory* m = reinterpret_cast<Memory*>(base);
  if (m->data == nullptr)
    m->data = m->process->Map(m->picture.u64PhyAddr[0], base->maxsize);
  // The CPU may have read ahead before the hardware wrote the picture. This is
  // also needed for writing: parts of the old picture can stay.
  if (m->data != nullptr && info->flags & GST_MAP_READWRITE)
    AX_SYS_MinvalidateCache(m->picture.u64PhyAddr[0], m->data, base->maxsize);
  return m->data;
}

void Unmap(GstMemory* base, GstMapInfo* info) {
  Memory* m = reinterpret_cast<Memory*>(base);
  if (info->flags & GST_MAP_WRITE)
    AX_SYS_MflushCache(m->picture.u64PhyAddr[0], m->data, base->maxsize);
}

// Another view of the same picture, as for a copy of a buffer that differs only
// in its time. GStreamer still copies the picture before someone writes to it
// while others use it.
GstMemory* Share(GstMemory* base, gssize offset, gssize size) {
  const Memory* from = reinterpret_cast<Memory*>(base);
  GstMemory* parent = base->parent ? base->parent : base;
  Memory* m = new Memory();
  gst_memory_init(
      &m->base,
      static_cast<GstMemoryFlags>(GST_MINI_OBJECT_FLAGS(parent) |
                                  GST_MINI_OBJECT_FLAG_LOCK_READONLY),
      base->allocator, parent, base->maxsize, base->align,
      base->offset + offset, size < 0 ? base->size - offset : size);
  m->picture = from->picture;
  m->process = from->process;
  return &m->base;
}

struct Allocator {
  GstAllocator base;
};
struct AllocatorClass {
  GstAllocatorClass base;
};
G_DEFINE_TYPE(Allocator, allocator, GST_TYPE_ALLOCATOR)

void Free(GstAllocator*, GstMemory* base) {
  Memory* m = reinterpret_cast<Memory*>(base);
  if (m->release) m->release();  // Views have none.
  delete m;
}

void allocator_class_init(AllocatorClass* c) {
  c->base.alloc = nullptr;
  c->base.free = Free;
}

void allocator_init(Allocator* a) {
  a->base.mem_type = kMemoryType;
  a->base.mem_map_full = Map;
  a->base.mem_unmap_full = Unmap;
  a->base.mem_share = Share;
  GST_OBJECT_FLAG_SET(a, GST_ALLOCATOR_FLAG_CUSTOM_ALLOC);
}

GstAllocator* GetAllocator() {
  static GstAllocator* const allocator = [] {
    auto* a =
        static_cast<GstAllocator*>(g_object_new(allocator_get_type(), nullptr));
    gst_object_ref_sink(a);
    GST_OBJECT_FLAG_SET(a, GST_OBJECT_FLAG_MAY_BE_LEAKED);
    return a;
  }();
  return allocator;
}

}  // namespace

std::shared_ptr<Sdk> GetSdk() {
  static std::mutex mutex;
  static std::weak_ptr<Process> current;
  std::lock_guard<std::mutex> lock(mutex);
  std::shared_ptr<Process> process = current.lock();
  if (!process) {
    process = std::make_shared<Process>();
    current = process;
  }
  return process;
}

GstBuffer* Wrap(const AX_VIDEO_FRAME_T& picture, std::shared_ptr<Sdk> sdk,
                std::function<void()> release) {
  const gsize pixels =
      static_cast<gsize>(picture.u32PicStride[0]) * picture.u32Height;
  const gsize size = pixels * 3 / 2;
  Memory* m = new Memory();
  gst_memory_init(&m->base, static_cast<GstMemoryFlags>(0), GetAllocator(),
                  nullptr, size, 0, 0, size);
  m->picture = picture;
  m->process = std::static_pointer_cast<Process>(std::move(sdk));
  m->release = std::move(release);
  GstBuffer* buffer = gst_buffer_new();
  gst_buffer_append_memory(buffer, &m->base);
  const gsize offsets[] = {0, pixels, 0, 0};
  const gint strides[] = {static_cast<gint>(picture.u32PicStride[0]),
                          static_cast<gint>(picture.u32PicStride[0]), 0, 0};
  gst_buffer_add_video_meta_full(buffer, GST_VIDEO_FRAME_FLAG_NONE,
                                 GST_VIDEO_FORMAT_NV12, picture.u32Width,
                                 picture.u32Height, 2, offsets, strides);
  return buffer;
}

const AX_VIDEO_FRAME_T* GetPicture(GstBuffer* buffer) {
  if (gst_buffer_n_memory(buffer) != 1) return nullptr;
  GstMemory* memory = gst_buffer_peek_memory(buffer, 0);
  if (memory->allocator != GetAllocator() || memory->size != memory->maxsize)
    return nullptr;
  const Memory* m = reinterpret_cast<Memory*>(memory);
  return &m->picture;
}

}  // namespace ax
