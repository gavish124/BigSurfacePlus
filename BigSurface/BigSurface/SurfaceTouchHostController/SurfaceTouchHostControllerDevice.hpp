//
//  SurfaceTouchHostControllerDevice.hpp
//  BigSurface
//
//  The touchscreen as a one-finger HID touch screen. SurfaceTouchscreenHIDEventDriver
//  (BigSurfaceHIDDriver) matches it and turns its reports into pointer events.
//

#ifndef SurfaceTouchHostControllerDevice_hpp
#define SurfaceTouchHostControllerDevice_hpp

#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/hid/IOHIDDevice.h>

#include "../helpers.hpp"

#define THC_HID_TOUCH_REPORT        0x40
#define THC_HID_MAX_COUNT_REPORT    0x41

struct __attribute__((packed)) THCTouchReport {
    UInt8  report_id;
    UInt8  tip:1;
    UInt8  contact_id:7;
    UInt16 x;       // 0-32767
    UInt16 y;       // 0-32767
    UInt8  contact_count;
};
static_assert(sizeof(THCTouchReport) == 7, "THCTouchReport must be 7 bytes");

class EXPORT SurfaceTouchHostControllerDevice : public IOHIDDevice {
    OSDeclareDefaultStructors(SurfaceTouchHostControllerDevice)

public:
    void setIdentity(UInt16 vendor, UInt16 product, UInt32 version);
    IOReturn sendTouch(bool tip, UInt16 x, UInt16 y);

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
    UInt16 vendor_id {0};
    UInt16 product_id {0};
    UInt32 version_number {0};
};

#endif /* SurfaceTouchHostControllerDevice_hpp */
