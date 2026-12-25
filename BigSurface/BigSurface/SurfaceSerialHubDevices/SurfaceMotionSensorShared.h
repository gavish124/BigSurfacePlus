//
//  SurfaceMotionSensorShared.h
//  SurfaceSerialHubDevices
//
//  Interface between the motion sensor driver and apps.
//
//  Open the service kSMSServiceClass, map the queue, then turn on the sensors you need. A sensor only
//  runs while an app uses it. The app must run as administrator or belong to the user at the screen.
//

#ifndef SurfaceMotionSensorShared_h
#define SurfaceMotionSensorShared_h

#include <IOKit/IOTypes.h>

#define kSMSServiceClass        "SurfaceSAMMotionSensor"
#define kSMSInterfaceVersion    1
#define kSMSQueueMemoryType     0       // IOConnectMapMemory: IODataQueue with SMSSample
#define kSMSMaxInterval         10000   // ms

enum {                                  // values in millionths of
    kSMSAcceleration,                   // g, x y z, with gravity
    kSMSGravity,                        // g, x y z
    kSMSLinearAcceleration,             // g, x y z, without gravity
    kSMSRotationRate,                   // degrees per second, x y z
    kSMSOrientation,                    // quaternion, 4 values in the order of the sensor
    kSMSSensorCount
};

enum {
    kSMSMethodGetInfo,                  // out: struct SMSInfo
    kSMSMethodSetSensor,                // in: scalar sensor, scalar interval in ms (0 = off)
    kSMSMethodCount
};

typedef struct __attribute__((packed)) {
    UInt32 interface_version;
    UInt32 sensors;                     // bit n: sensor n exists
} SMSInfo;

typedef struct __attribute__((packed)) {
    UInt64 time;                        // ns since startup, without sleep
    UInt32 sensor;
    SInt32 values[4];
} SMSSample;

#endif /* SurfaceMotionSensorShared_h */
