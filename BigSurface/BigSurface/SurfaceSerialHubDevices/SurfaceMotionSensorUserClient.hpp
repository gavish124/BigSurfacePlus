//
//  SurfaceMotionSensorUserClient.hpp
//  SurfaceSerialHubDevices
//

#ifndef SurfaceMotionSensorUserClient_hpp
#define SurfaceMotionSensorUserClient_hpp

#include <IOKit/IOSharedDataQueue.h>
#include <IOKit/IOUserClient.h>

#include "SurfaceSAMMotionSensor.hpp"

class EXPORT SurfaceMotionSensorUserClient : public IOUserClient {
    OSDeclareDefaultStructors(SurfaceMotionSensorUserClient)

public:
    // Called by the driver on its work loop.
    void enqueueSample(const SMSSample *sample);

    bool initWithTask(task_t task, void *token, UInt32 type) override;
    bool start(IOService *provider) override;
    void stop(IOService *provider) override;
    void free() override;
    IOReturn clientClose() override;
    IOReturn clientMemoryForType(UInt32 type, IOOptionBits *options, IOMemoryDescriptor **memory) override;
    IOReturn registerNotificationPort(mach_port_t port, UInt32 type, UInt32 refCon) override;
    IOReturn externalMethod(uint32_t selector, IOExternalMethodArguments *args, IOExternalMethodDispatch *dispatch, OSObject *target, void *reference) override;

private:
    SurfaceSAMMotionSensor *driver {nullptr};
    IOSharedDataQueue *queue {nullptr};
    bool attached {false};

    static IOReturn getInfo(OSObject *target, void *reference, IOExternalMethodArguments *args);
    static IOReturn setSensor(OSObject *target, void *reference, IOExternalMethodArguments *args);
    static const IOExternalMethodDispatch methods[kSMSMethodCount];
};

#endif /* SurfaceMotionSensorUserClient_hpp */
