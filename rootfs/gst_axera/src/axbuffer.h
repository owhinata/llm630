// Axera's picture memory in GStreamer's buffers, without copying.
#ifndef ROOTFS_GST_AXERA_SRC_AXBUFFER_H_
#define ROOTFS_GST_AXERA_SRC_AXBUFFER_H_

#include <ax_global_type.h>
#include <gst/gst.h>

#include <functional>
#include <memory>

#include "sdk.h"

namespace ax {

// The SDK of this process, for all elements and the app. It ends with the last
// of these pointers. Throws an exception if it does not start.
std::shared_ptr<Sdk> GetSdk();

// Makes a buffer of an NV12 picture whose rows follow each other without gaps.
// `release` is called when nobody uses the memory any more, in any thread.
// The CPU sees the memory cached; mapping and unmapping the buffer keeps the
// cache and the hardware consistent.
GstBuffer* Wrap(const AX_VIDEO_FRAME_T& picture, std::shared_ptr<Sdk> sdk,
                std::function<void()> release);

// The picture in a buffer, for calls of the SDK. Null if it is not Axera's.
const AX_VIDEO_FRAME_T* GetPicture(GstBuffer* buffer);

}  // namespace ax

#endif  // ROOTFS_GST_AXERA_SRC_AXBUFFER_H_
