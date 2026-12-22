//
//  SurfaceTouchHostControllerUserClient.hpp
//  BigSurface
//

#ifndef SurfaceTouchHostControllerUserClient_hpp
#define SurfaceTouchHostControllerUserClient_hpp

#include <IOKit/IOSharedDataQueue.h>
#include <IOKit/IOUserClient.h>

#include "SurfaceTouchHostControllerDriver.hpp"
#include "SurfaceTouchHostControllerShared.h"

class EXPORT SurfaceTouchHostControllerUserClient : public IOUserClient {
    OSDeclareDefaultStructors(SurfaceTouchHostControllerUserClient)

public:
    // Called by the driver on its touch loop.
    void enqueueReport(const UInt8 *data, UInt32 size);

    bool initWithTask(task_t task, void *token, UInt32 type) override;
    bool start(IOService *provider) override;
    void stop(IOService *provider) override;
    void free() override;
    IOReturn clientClose() override;
    IOReturn clientMemoryForType(UInt32 type, IOOptionBits *options, IOMemoryDescriptor **memory) override;
    IOReturn registerNotificationPort(mach_port_t port, UInt32 type, UInt32 refCon) override;
    IOReturn externalMethod(uint32_t selector, IOExternalMethodArguments *args, IOExternalMethodDispatch *dispatch, OSObject *target, void *reference) override;

private:
    SurfaceTouchHostControllerDriver *driver {nullptr};
    IOSharedDataQueue *queue {nullptr};
    bool attached {false};

    static IOReturn getInfo(OSObject *target, void *reference, IOExternalMethodArguments *args);
    static IOReturn setMultitouch(OSObject *target, void *reference, IOExternalMethodArguments *args);
    static IOReturn getFeature(OSObject *target, void *reference, IOExternalMethodArguments *args);
    static IOReturn sendContacts(OSObject *target, void *reference, IOExternalMethodArguments *args);
    static IOReturn sendPen(OSObject *target, void *reference, IOExternalMethodArguments *args);
    static const IOExternalMethodDispatch methods[kTHCMethodCount];
};

#endif /* SurfaceTouchHostControllerUserClient_hpp */
