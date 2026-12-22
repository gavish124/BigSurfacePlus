//
//  SurfaceTouchHostControllerShared.h
//  BigSurface
//
//  Interface between the touchscreen driver and a user space touch processor.
//
//  Only one process, running as administrator, can connect. While it has multi-touch turned on
//  the driver passes the touch device's raw reports to it and takes finished contacts back.
//  When it disconnects or dies, the driver goes back to the device's single touch mode.
//

#ifndef SurfaceTouchHostControllerShared_h
#define SurfaceTouchHostControllerShared_h

#include <IOKit/IOTypes.h>

#define kTHCServiceClass        "SurfaceTouchHostControllerDriver"
#define kTHCInterfaceVersion    1
#define kTHCQueueMemoryType     0       // IOConnectMapMemory: IODataQueue with raw reports
#define kTHCMaxContacts         10
#define kTHCMaxFeatureSize      128
#define kTHCMaxPosition         32767
#define kTHCMaxPressure         4096

enum {
    kTHCMethodGetInfo,          // out: struct THCInfo
    kTHCMethodSetMultitouch,    // in: scalar 0 or 1
    kTHCMethodGetFeature,       // in: scalar report ID, out: struct, the report with its ID
    kTHCMethodSendContacts,     // in: struct THCContacts
    kTHCMethodSendPen,          // in: struct THCPen (kIOReturnUnsupported in older versions)
    kTHCMethodCount
};

typedef struct __attribute__((packed)) {
    UInt32 interface_version;
    UInt16 vendor;
    UInt16 product;
    UInt32 max_report_size;
} THCInfo;

typedef struct __attribute__((packed)) {
    UInt8  touching;            // 0 once for a contact that was lifted
    UInt8  contact_id;          // 0-127, fixed while the finger stays down
    UInt16 x, y;                // 0-kTHCMaxPosition
} THCContact;

typedef struct __attribute__((packed)) {
    UInt8      count;           // including the ones lifted in this frame
    THCContact contacts[kTHCMaxContacts];
} THCContacts;

typedef struct __attribute__((packed)) {
    UInt8  in_range;            // before going out of range, send one frame with touching = 0
    UInt8  touching;
    UInt8  button;              // side button
    UInt8  eraser;
    UInt16 x, y;                // 0-kTHCMaxPosition
    UInt16 pressure;            // 0-kTHCMaxPressure
    SInt16 tilt_x, tilt_y;      // 1/100 degree, -9000 to 9000
} THCPen;

#endif /* SurfaceTouchHostControllerShared_h */
