//
//  SurfaceTouchHostControllerDevice.hpp
//  BigSurface
//
//  The touchscreen as a HID touch screen with up to 10 fingers and a pen. SurfaceTouchscreenHIDEventDriver
//  (BigSurfaceHIDDriver) matches it and turns its reports into pointer events.
//

#ifndef SurfaceTouchHostControllerDevice_hpp
#define SurfaceTouchHostControllerDevice_hpp

#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/hid/IOHIDDevice.h>

#include "../helpers.hpp"
#include "SurfaceTouchHostControllerShared.h"

#define THC_HID_TOUCH_REPORT        0x40
#define THC_HID_MAX_COUNT_REPORT    0x41
#define THC_HID_PEN_REPORT          0x50

struct __attribute__((packed)) THCFinger {
    UInt8  tip:1;
    UInt8  contact_id:7;
    UInt16 x;       // 0-kTHCMaxPosition
    UInt16 y;
};

struct __attribute__((packed)) THCTouchReport {
    UInt8     report_id;
    THCFinger fingers[kTHCMaxContacts];
    UInt8     contact_count;
};
static_assert(sizeof(THCTouchReport) == 2 + 5 * kTHCMaxContacts, "unexpected THCTouchReport size");

struct __attribute__((packed)) THCPenReport {
    UInt8  report_id;
    UInt8  in_range:1;
    UInt8  tip:1;
    UInt8  button:1;
    UInt8  eraser:1;
    UInt8  reserved:4;
    UInt16 x;
    UInt16 y;
    UInt16 pressure;
    UInt16 tilt_x;      // 0-18000 for -90 to 90 degrees
    UInt16 tilt_y;
};
static_assert(sizeof(THCPenReport) == 12, "THCPenReport must be 12 bytes");

class EXPORT SurfaceTouchHostControllerDevice : public IOHIDDevice {
    OSDeclareDefaultStructors(SurfaceTouchHostControllerDevice)

public:
    void setIdentity(UInt16 vendor, UInt16 product, UInt32 version);
    // Lifted fingers have to be included once, with touching = 0.
    IOReturn sendContacts(const THCContacts *contacts);
    IOReturn sendPen(const THCPen *pen);

    bool handleStart(IOService *provider) override;
    void free() override;
    IOReturn getReport(IOMemoryDescriptor *report, IOHIDReportType type, IOOptionBits options) override;
    IOReturn setReport(IOMemoryDescriptor *report, IOHIDReportType type, IOOptionBits options) override;
    IOReturn newReportDescriptor(IOMemoryDescriptor **descriptor) const override;
    OSString *newTransportString() const override;
    OSString *newManufacturerString() const override;
    OSString *newProductString() const override;
    OSNumber *newVendorIDNumber() const override;
    OSNumber *newProductIDNumber() const override;
    OSNumber *newVersionNumber() const override;

private:
    IOBufferMemoryDescriptor *buffer {nullptr};
    IOBufferMemoryDescriptor *pen_buffer {nullptr};
    UInt16 vendor_id {0};
    UInt16 product_id {0};
    UInt32 version_number {0};
};

#endif /* SurfaceTouchHostControllerDevice_hpp */
