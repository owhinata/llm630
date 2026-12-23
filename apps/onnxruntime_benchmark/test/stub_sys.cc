// Stands for libax_sys.so in the tests on the PC, where there is no NPU.
#include <ax_sys_api.h>

#include <cstdlib>

extern "C" {

AX_S32 AX_SYS_Init() { return 0; }
AX_S32 AX_SYS_Deinit() { return 0; }

AX_S32 AX_SYS_MemAllocCached(AX_U64* phys, AX_VOID** virt, AX_U32 size,
                             AX_U32 align, const AX_S8*) {
  *virt = aligned_alloc(align, (size + align - 1) / align * align);
  *phys = reinterpret_cast<AX_U64>(*virt);
  return *virt ? 0 : -1;
}

AX_S32 AX_SYS_MemFree(AX_U64, AX_VOID* virt) {
  free(virt);
  return 0;
}

AX_S32 AX_SYS_MflushCache(AX_U64, AX_VOID*, AX_U32) { return 0; }
AX_S32 AX_SYS_MinvalidateCache(AX_U64, AX_VOID*, AX_U32) { return 0; }

}  // extern "C"
