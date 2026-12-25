//
//  SurfaceMotionSensorUserClient.cpp
//  SurfaceSerialHubDevices
//

#include "SurfaceMotionSensorUserClient.hpp"

#define super IOUserClient
OSDefineMetaClassAndStructors(SurfaceMotionSensorUserClient, IOUserClient)

#define QUEUE_SAMPLES   256

const IOExternalMethodDispatch SurfaceMotionSensorUserClient::methods[kSMSMethodCount] = {
    // function, scalars in, struct in, scalars out, struct out
    { getInfo,   0, 0, 0, sizeof(SMSInfo) },
    { setSensor, 2, 0, 0, 0 },
};

bool SurfaceMotionSensorUserClient::initWithTask(task_t task, void *token, UInt32 type) {
    // Motion can give away typing, so only for administrators and the user at the screen.
    if (clientHasPrivilege(token, kIOClientPrivilegeAdministrator) != kIOReturnSuccess &&
        clientHasPrivilege(token, kIOClientPrivilegeLocalUser) != kIOReturnSuccess)
        return false;
    return super::initWithTask(task, token, type);
}

bool SurfaceMotionSensorUserClient::start(IOService *provider) {
    driver = OSDynamicCast(SurfaceSAMMotionSensor, provider);
    if (!driver || !super::start(provider))
        return false;
    queue = IOSharedDataQueue::withCapacity(QUEUE_SAMPLES * (sizeof(SMSSample) + sizeof(UInt32)));
    if (!queue || !driver->attachClient(this)) {
        super::stop(provider);
        return false;
    }
    attached = true;
    return true;
}

IOReturn SurfaceMotionSensorUserClient::clientClose() {
    if (attached) {
        attached = false;
        driver->detachClient(this);     // after this enqueueSample is not called again
    }
    terminate();
    return kIOReturnSuccess;
}

void SurfaceMotionSensorUserClient::stop(IOService *provider) {
    if (attached) {
        attached = false;
        driver->detachClient(this);
    }
    super::stop(provider);
}

void SurfaceMotionSensorUserClient::free() {
    OSSafeReleaseNULL(queue);
    super::free();
}

void SurfaceMotionSensorUserClient::enqueueSample(const SMSSample *sample) {
    // A full queue drops the sample. (The parentheses avoid the enqueue macro of kern/queue.h.)
    (queue->enqueue)(const_cast<SMSSample *>(sample), sizeof(*sample));
}

IOReturn SurfaceMotionSensorUserClient::clientMemoryForType(UInt32 type, IOOptionBits *options, IOMemoryDescriptor **memory) {
    if (type != kSMSQueueMemoryType || !queue)
        return kIOReturnBadArgument;
    *options = 0;
    *memory = queue->getMemoryDescriptor();     // the caller releases it
    return *memory ? kIOReturnSuccess : kIOReturnNoMemory;
}

IOReturn SurfaceMotionSensorUserClient::registerNotificationPort(mach_port_t port, UInt32 type, UInt32 refCon) {
    if (type != kSMSQueueMemoryType || !queue)
        return kIOReturnBadArgument;
    queue->setNotificationPort(port);
    return kIOReturnSuccess;
}

IOReturn SurfaceMotionSensorUserClient::externalMethod(uint32_t selector, IOExternalMethodArguments *args, IOExternalMethodDispatch *dispatch, OSObject *target, void *reference) {
    if (selector >= kSMSMethodCount)
        return kIOReturnUnsupported;
    if (!attached)
        return kIOReturnNotAttached;
    return super::externalMethod(selector, args, const_cast<IOExternalMethodDispatch *>(&methods[selector]), this, reference);
}

IOReturn SurfaceMotionSensorUserClient::getInfo(OSObject *target, void *reference, IOExternalMethodArguments *args) {
    static_cast<SurfaceMotionSensorUserClient *>(target)->driver->getInfo(static_cast<SMSInfo *>(args->structureOutput));
    return kIOReturnSuccess;
}

IOReturn SurfaceMotionSensorUserClient::setSensor(OSObject *target, void *reference, IOExternalMethodArguments *args) {
    if (args->scalarInput[0] >= kSMSSensorCount || args->scalarInput[1] > kSMSMaxInterval)
        return kIOReturnBadArgument;
    auto self = static_cast<SurfaceMotionSensorUserClient *>(target);
    return self->driver->setSensor(self, (UInt32)args->scalarInput[0], (UInt32)args->scalarInput[1]);
}
