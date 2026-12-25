//
//  SurfaceSAMLightSensor.hpp
//  SurfaceSerialHubDevices
//
//  Ambient light sensor behind the Surface Serial Hub (Surface Pro 9: HID sensor hub 045E:005D,
//  "ssam:01:15:01:06:00" in Linux's surface_aggregator_registry).
//

#ifndef SurfaceSAMLightSensor_hpp
#define SurfaceSAMLightSensor_hpp

#include <VirtualSMCSDK/kern_vsmcapi.hpp>

#include "../SurfaceAmbientLightSensor/AmbientLightValue.hpp"
#include "../SurfaceAmbientLightSensor/HIDLightSensorLayout.hpp"
#include "../SurfaceSerialHub/SurfaceSerialHubDriver.hpp"
#include "SurfaceHIDNub.hpp"

class EXPORT SurfaceSAMLightSensor : public SurfaceSerialHubClient {
    OSDeclareDefaultStructors(SurfaceSAMLightSensor);

public:
    bool attach(IOService* provider) override;

    void detach(IOService* provider) override;

    bool start(IOService* provider) override;

    void stop(IOService* provider) override;

    IOReturn setPowerState(unsigned long whichState, IOService *device) override;

    void eventReceived(UInt8 tc, UInt8 tid, UInt8 iid, UInt8 cid, UInt8 *data_buffer, UInt16 length) override;

    static bool vsmcNotificationHandler(void *sensors, void *refCon, IOService *vsmc, IONotifier *notifier);

private:
    enum Stage : UInt8 {
        FindSensor,         // read the descriptor of the sensor hub
        SwitchOn,           // turn the sensor on, without thresholds so that it reports at once
        WaitForLight,       // no reading yet
        Running,
        Failed,
    };

    static constexpr UInt8  SensorHub = 0x06;           // HID instance on SAM itself (target 1)
    static constexpr UInt16 MaxDescriptor = 16 * 1024;
    static constexpr UInt16 MaxFeatureReport = 200;     // the serial hub takes messages up to 256 bytes
    static constexpr UInt8  MaxTries = 4;
    static constexpr UInt32 ReportInterval = 750;       // ms

    SurfaceSerialHubDriver* ssh {nullptr};
    IOWorkLoop*             work_loop {nullptr};
    IOTimerEventSource*     timer {nullptr};
    IOInterruptEventSource* light_changed {nullptr};
    IOService*              als_device {nullptr};
    IONotifier*             vsmc_notifier {nullptr};

    Stage   stage {FindSensor};
    UInt8   tries {0};
    bool    awake {true};
    bool    registered {false};
    bool    thresholds_off {false};
    // The descriptor of the Surface Pro 9 says that lists of choices start at 0, but the firmware
    // counts from 1 (measured: 2 = all events and 2 = full power, 1 = no events).
    UInt8   first_choice {0};
    HIDLightSensorLayout layout;

    _Atomic(bool)   ready;          // layout is valid, eventReceived may use it
    _Atomic(bool)   plugin_submitted;
    _Atomic(UInt32) pending_lux;    // written by the serial hub's thread
    _Atomic(UInt32) current_lux;    // read by VirtualSMC

    static constexpr UInt32 NoLight = 0xFFFFFFFF;

    static constexpr SMC_KEY KeyAL   = SMC_MAKE_IDENTIFIER('A','L','!',' ');
    static constexpr SMC_KEY KeyALI0 = SMC_MAKE_IDENTIFIER('A','L','I','0');
    static constexpr SMC_KEY KeyALI1 = SMC_MAKE_IDENTIFIER('A','L','I','1');
    static constexpr SMC_KEY KeyALRV = SMC_MAKE_IDENTIFIER('A','L','R','V');
    static constexpr SMC_KEY KeyALV0 = SMC_MAKE_IDENTIFIER('A','L','V','0');
    static constexpr SMC_KEY KeyALV1 = SMC_MAKE_IDENTIFIER('A','L','V','1');
    static constexpr SMC_KEY KeyMSLD = SMC_MAKE_IDENTIFIER('M','S','L','D');
    VirtualSMCAPI::Plugin vsmcPlugin {
        "SurfaceSAMLightSensor",
        parseModuleVersion(xStringify(MODULE_VERSION)),
        VirtualSMCAPI::Version,
    };
    ALSForceBits forceBits;

    void step(IOTimerEventSource *sender);

    void lightChanged(IOInterruptEventSource *sender, int count);

    bool findSensor(bool *no_answer);

    bool readDescriptor(SurfaceHIDDescriptorEntryType entry, UInt8 *buffer, UInt16 len);

    bool switchSensor(bool on, bool report_everything);

    void addKeys();

    void publishToMacOS();

    void fail(const char *reason);

    void releaseResources();
};

#endif /* SurfaceSAMLightSensor_hpp */
