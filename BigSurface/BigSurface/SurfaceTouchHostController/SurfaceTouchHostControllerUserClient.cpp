//
//  SurfaceTouchHostControllerUserClient.cpp
//  BigSurface
//

#include "SurfaceTouchHostControllerUserClient.hpp"

#define super IOUserClient
OSDefineMetaClassAndStructors(SurfaceTouchHostControllerUserClient, IOUserClient)

#define QUEUE_SIZE  (256 * 1024)    // about 30 of the largest reports

const IOExternalMethodDispatch SurfaceTouchHostControllerUserClient::methods[kTHCMethodCount] = {
    // function, scalars in, struct in, scalars out, struct out
    { getInfo,       0, 0,                   0, sizeof(THCInfo) },
    { setMultitouch, 1, 0,                   0, 0 },
    { getFeature,    1, 0,                   0, kIOUCVariableStructureSize },
    { sendContacts,  0, sizeof(THCContacts), 0, 0 },
    { sendPen,       0, sizeof(THCPen),      0, 0 },
};

bool SurfaceTouchHostControllerUserClient::initWithTask(task_t task, void *token, UInt32 type) {
    // Raw touches and injected ones are both sensitive.
    if (clientHasPrivilege(token, kIOClientPrivilegeAdministrator) != kIOReturnSuccess)
        return false;
    return super::initWithTask(task, token, type);
}

bool SurfaceTouchHostControllerUserClient::start(IOService *provider) {
    driver = OSDynamicCast(SurfaceTouchHostControllerDriver, provider);
    if (!driver || !super::start(provider))
        return false;
    queue = IOSharedDataQueue::withCapacity(QUEUE_SIZE);
    if (!queue || !driver->attachClient(this)) {
        super::stop(provider);
        return false;
    }
    attached = true;
    return true;
}

IOReturn SurfaceTouchHostControllerUserClient::clientClose() {
    if (attached) {
        attached = false;
        driver->detachClient(this);     // after this enqueueReport is not called again
    }
    terminate();
    return kIOReturnSuccess;
}

void SurfaceTouchHostControllerUserClient::stop(IOService *provider) {
    if (attached) {
        attached = false;
        driver->detachClient(this);
    }
    super::stop(provider);
}

void SurfaceTouchHostControllerUserClient::free() {
    OSSafeReleaseNULL(queue);
    super::free();
}

void SurfaceTouchHostControllerUserClient::enqueueReport(const UInt8 *data, UInt32 size) {
    // A full queue drops the report. (The parentheses avoid the enqueue macro of kern/queue.h.)
    (queue->enqueue)(const_cast<UInt8 *>(data), size);
}

IOReturn SurfaceTouchHostControllerUserClient::clientMemoryForType(UInt32 type, IOOptionBits *options, IOMemoryDescriptor **memory) {
    if (type != kTHCQueueMemoryType || !queue)
        return kIOReturnBadArgument;
    *options = 0;
    *memory = queue->getMemoryDescriptor();     // the caller releases it
    return *memory ? kIOReturnSuccess : kIOReturnNoMemory;
}

IOReturn SurfaceTouchHostControllerUserClient::registerNotificationPort(mach_port_t port, UInt32 type, UInt32 refCon) {
    if (type != kTHCQueueMemoryType || !queue)
        return kIOReturnBadArgument;
    queue->setNotificationPort(port);
    return kIOReturnSuccess;
}

IOReturn SurfaceTouchHostControllerUserClient::externalMethod(uint32_t selector, IOExternalMethodArguments *args, IOExternalMethodDispatch *dispatch, OSObject *target, void *reference) {
    if (selector >= kTHCMethodCount)
        return kIOReturnUnsupported;
    if (!attached)
        return kIOReturnNotAttached;
    return super::externalMethod(selector, args, const_cast<IOExternalMethodDispatch *>(&methods[selector]), this, reference);
}

IOReturn SurfaceTouchHostControllerUserClient::getInfo(OSObject *target, void *reference, IOExternalMethodArguments *args) {
    return static_cast<SurfaceTouchHostControllerUserClient *>(target)->driver->getInfo(static_cast<THCInfo *>(args->structureOutput));
}

IOReturn SurfaceTouchHostControllerUserClient::setMultitouch(OSObject *target, void *reference, IOExternalMethodArguments *args) {
    return static_cast<SurfaceTouchHostControllerUserClient *>(target)->driver->setMultitouch(args->scalarInput[0] != 0);
}

IOReturn SurfaceTouchHostControllerUserClient::getFeature(OSObject *target, void *reference, IOExternalMethodArguments *args) {
    if (!args->structureOutput || args->structureOutputSize > kTHCMaxFeatureSize || args->scalarInput[0] > 0xff)
        return kIOReturnBadArgument;
    UInt32 size = args->structureOutputSize;
    IOReturn ret = static_cast<SurfaceTouchHostControllerUserClient *>(target)->driver->getFeature(
        (UInt8)args->scalarInput[0], static_cast<UInt8 *>(args->structureOutput), &size);
    args->structureOutputSize = ret == kIOReturnSuccess ? size : 0;
    return ret;
}

IOReturn SurfaceTouchHostControllerUserClient::sendContacts(OSObject *target, void *reference, IOExternalMethodArguments *args) {
    const THCContacts *contacts = static_cast<const THCContacts *>(args->structureInput);
    if (contacts->count > kTHCMaxContacts)
        return kIOReturnBadArgument;
    return static_cast<SurfaceTouchHostControllerUserClient *>(target)->driver->sendContacts(contacts);
}

IOReturn SurfaceTouchHostControllerUserClient::sendPen(OSObject *target, void *reference, IOExternalMethodArguments *args) {
    return static_cast<SurfaceTouchHostControllerUserClient *>(target)->driver->sendPen(static_cast<const THCPen *>(args->structureInput));
}
