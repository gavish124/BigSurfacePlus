//
//  SurfaceMotionCues.cpp
//  SurfaceMotionCues
//
//  macOS contains Motion Cues for Intel too, but CoreMotion has a fixed list of Macs with a motion
//  sensor. This changes the page of CoreMotion with that answer while macOS reads it into memory:
//  the answer becomes yes, and the motion data comes from SurfaceSAMMotionSensor (sysctl
//  kern.surfmotion). Nothing on the disk is changed. The switch, the settings and the dots are
//  macOS's own.
//
//  Boot argument -bscuesoff turns it off.
//

#include <Headers/kern_api.hpp>
#include <Headers/kern_patcher.hpp>
#include <Headers/kern_user.hpp>
#include <Headers/kern_util.hpp>
#include <Headers/kern_version.hpp>

#include "MotionCuesBlob.h"
#include "MotionCuesPatch.hpp"
#include "SurfaceMotionCues.hpp"

bool ADDPR(debugEnabled) = false;
uint32_t ADDPR(debugPrintDelay) = 0;

#define super IOService
OSDefineMetaClassAndStructors(SurfaceMotionCues, IOService);

static _Atomic(bool) cues_patched;

IOService* SurfaceMotionCues::probe(IOService *provider, SInt32 *score) {
    // Always stay: a hooked kernel function must never lose its kext
    return super::probe(provider, score);
}

static_assert(MotionCues::PageSize == PAGE_SIZE, "one page at a time");

static mach_vm_address_t org_cs_validate_page {0};

static void wrap_cs_validate_page(vnode_t vp, memory_object_t pager, memory_object_offset_t page_offset, const void *data, int *validated_p, int *tainted_p, int *nx_p) {
    FunctionCast(wrap_cs_validate_page, org_cs_validate_page)(vp, pager, page_offset, data, validated_p, tainted_p, nx_p);

    // This runs for every page of every program, so look at the content first
    UInt8 *page = static_cast<UInt8 *>(const_cast<void *>(data));
    if (!MotionCues::isRightPage(page))
        return;
    char path[PATH_MAX];
    int length = PATH_MAX;
    if (vn_getpath(vp, path, &length) != 0 || !UserPatcher::matchSharedCachePath(path))
        return;
    if (MachInfo::setKernelWriting(true, KernelPatcher::kernelWriteLock) != KERN_SUCCESS)
        return;
    bool done = MotionCues::patch(page, motion_cues_blob, sizeof(motion_cues_blob));
    MachInfo::setKernelWriting(false, KernelPatcher::kernelWriteLock);
    if (done && !atomic_exchange_explicit(&cues_patched, true, memory_order_relaxed))
        IOLog("SurfaceMotionCues::Motion Cues turned on in CoreMotion\n");
}

// Mobile Alder Lake, as in the Surface Pro 9. The other models have no driver for a motion sensor.
// Asks the processor itself, because the EFI may give macOS a different model.
static bool isAlderLake() {
    UInt32 a = 1, b, c = 0, d;
    asm volatile("cpuid" : "+a"(a), "=b"(b), "+c"(c), "=d"(d));
    return ((a >> 8) & 0xf) == 6 && (((a >> 12) & 0xf0) | ((a >> 4) & 0xf)) == 0x9a;
}

static void hook() {
    lilu.onPatcherLoad([](void *user, KernelPatcher &patcher) {
        KernelPatcher::RouteRequest request("_cs_validate_page", wrap_cs_validate_page, org_cs_validate_page);
        if (!patcher.routeMultipleLong(KernelPatcher::KernelID, &request, 1))
            patcher.clearError();
    });
}

// Called when the kext is loaded, see kmod_info
extern "C" kern_return_t bigsurface_kext_start(kmod_info_t *, void *) {
    static const char *off[] = { "-bscuesoff" };
    if (lilu.requestAccess() == LiluAPI::Error::NoError) {
        bool debug = false;
        if (isAlderLake() && lilu.shouldLoad("BigSurface", parseModuleVersion(xStringify(MODULE_VERSION)), LiluAPI::AllowNormal, off, 1, nullptr, 0, nullptr, 0,
                            KernelVersion::Tahoe, KernelVersion::Tahoe, debug) == LiluAPI::Error::NoError)
            hook();
        lilu.releaseAccess();
    }
    return KERN_SUCCESS;    // the rest of BigSurface does not depend on this
}
