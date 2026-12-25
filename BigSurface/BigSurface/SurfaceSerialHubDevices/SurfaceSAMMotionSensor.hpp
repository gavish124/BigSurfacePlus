//
//  SurfaceSAMMotionSensor.hpp
//  SurfaceSerialHubDevices
//
//  Motion sensors of the HID sensor hub behind the Surface Serial Hub (see SurfaceSAMLightSensor).
//

#ifndef SurfaceSAMMotionSensor_hpp
#define SurfaceSAMMotionSensor_hpp

#include <stdatomic.h>

#include "../SurfaceSerialHub/SurfaceSerialHubDriver.hpp"
#include "../SurfaceMotionCues/MotionCuesData.h"
#include "HIDSensorLayout.hpp"
#include "SurfaceHIDNub.hpp"
#include "SurfaceMotionSensorShared.h"

class SurfaceMotionSensorUserClient;

class EXPORT SurfaceSAMMotionSensor : public SurfaceSerialHubClient {
    OSDeclareDefaultStructors(SurfaceSAMMotionSensor);

public:
    bool attach(IOService* provider) override;

    void detach(IOService* provider) override;

    bool start(IOService* provider) override;

    void stop(IOService* provider) override;

    IOReturn setPowerState(unsigned long whichState, IOService *device) override;

    void eventReceived(UInt8 tc, UInt8 tid, UInt8 iid, UInt8 cid, UInt8 *data_buffer, UInt16 length) override;

    // For the user client
    bool attachClient(SurfaceMotionSensorUserClient *client);

    void detachClient(SurfaceMotionSensorUserClient *client);

    IOReturn setSensor(SurfaceMotionSensorUserClient *client, UInt32 sensor, UInt32 interval);

    void getInfo(SMSInfo *info);

    // For Motion Cues. The sensors run as long as it keeps asking.
    bool getMotionCuesData(MotionCuesData *data);

private:
    static constexpr UInt8  SensorHub = 0x06;           // HID instance on SAM itself (target 1)
    static constexpr UInt16 MaxDescriptor = 16 * 1024;
    static constexpr UInt16 MaxFeatureReport = 200;     // the serial hub takes messages up to 256 bytes
    static constexpr UInt8  MaxTries = 4;
    static constexpr int    MaxClients = 4;
    static constexpr UInt32 RingSize = 64;              // power of 2
    static constexpr UInt32 CuesInterval = 20;          // ms
    static constexpr UInt32 CuesIdle = 3000;            // ms without a request until the sensors go off

    struct Client {
        SurfaceMotionSensorUserClient *client;
        UInt32 interval[kSMSSensorCount];               // ms, 0 = off
    };

    SurfaceSerialHubDriver* ssh {nullptr};
    IOWorkLoop*             work_loop {nullptr};
    IOCommandGate*          gate {nullptr};
    IOTimerEventSource*     timer {nullptr};
    IOInterruptEventSource* samples_ready {nullptr};
    IOInterruptEventSource* cues_wanted {nullptr};
    IOTimerEventSource*     cues_timer {nullptr};

    HIDSensorLayout layouts[kSMSSensorCount];
    UInt32  sensors {0};                                // bit n: sensor n exists
    UInt32  running[kSMSSensorCount];                   // ms, what the hub was told, 0 = off
    Client  clients[MaxClients];
    bool    found {false};
    bool    registered {false};
    bool    awake {true};
    UInt8   tries {0};

    // Filled by the serial hub's thread, emptied on our work loop
    SMSSample       ring[RingSize];
    _Atomic(UInt32) ring_in;
    _Atomic(UInt32) ring_out;
    _Atomic(bool)   ready;                              // the layouts can be used

    // Motion Cues
    struct RawMotion {
        SInt32 linear[3];
        SInt32 rate[3];
        SInt32 orientation[4];
        UInt32 linear_time, rate_time, orientation_time;    // ms, 0 = none yet
    };
    IOSimpleLock*   cues_lock {nullptr};
    RawMotion       cues_raw;                           // protected by cues_lock
    _Atomic(UInt32) cues_asked;                         // ms, time of the last request
    _Atomic(bool)   cues_on;

    static UInt32 uptime();

    void startCues(IOInterruptEventSource *sender, int count);

    void checkCues(IOTimerEventSource *sender);

    void step(IOTimerEventSource *sender);

    void deliverSamples(IOInterruptEventSource *sender, int count);

    bool readDescriptor(SurfaceHIDDescriptorEntryType entry, UInt8 *buffer, UInt16 len);

    bool findSensors(bool *no_answer);

    // Tells the hub about every sensor whose wanted interval has changed
    bool update();

    bool switchSensor(UInt32 sensor, UInt32 interval);

    IOReturn attachClientGated(SurfaceMotionSensorUserClient *client);

    IOReturn detachClientGated(SurfaceMotionSensorUserClient *client);

    IOReturn setSensorGated(SurfaceMotionSensorUserClient *client, UInt32 *sensor, UInt32 *interval);

    IOReturn powerGated(bool *on);

    void releaseResources();
};

#endif /* SurfaceSAMMotionSensor_hpp */
