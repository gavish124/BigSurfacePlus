//
//  SurfaceTouchHostControllerDevice.cpp
//  BigSurface
//

#include "SurfaceTouchHostControllerDevice.hpp"

#define super IOHIDDevice
OSDefineMetaClassAndStructors(SurfaceTouchHostControllerDevice, IOHIDDevice)

#define FINGER \
    0x05, 0x0D,        /*   Usage Page (Digitizer) */ \
    0x09, 0x22,        /*   Usage (Finger) */ \
    0xA1, 0x02,        /*   Collection (Logical) */ \
    0x65, 0x00,        /*     Unit (None) */ \
    0x55, 0x00,        /*     Unit Exponent (0) */ \
    0x45, 0x00,        /*     Physical Maximum (0) */ \
    0x95, 0x01,        /*     Report Count (1) */ \
    0x09, 0x42,        /*     Usage (Tip Switch) */ \
    0x25, 0x01,        /*     Logical Maximum (1) */ \
    0x75, 0x01,        /*     Report Size (1) */ \
    0x81, 0x02,        /*     Input (Variable) */ \
    0x09, 0x51,        /*     Usage (Contact Identifier) */ \
    0x25, 0x7F,        /*     Logical Maximum (127) */ \
    0x75, 0x07,        /*     Report Size (7) */ \
    0x81, 0x02,        /*     Input (Variable) */ \
    0x05, 0x01,        /*     Usage Page (Generic Desktop) */ \
    0x75, 0x10,        /*     Report Size (16) */ \
    0x55, 0x0E,        /*     Unit Exponent (-2) */ \
    0x65, 0x11,        /*     Unit (Centimeter) */ \
    0x26, 0xFF, 0x7F,  /*     Logical Maximum (32767) */ \
    0x09, 0x30,        /*     Usage (X) */ \
    0x46, 0xAB, 0x0A,  /*     Physical Maximum (2731), from the screen's own descriptor */ \
    0x81, 0x02,        /*     Input (Variable) */ \
    0x09, 0x31,        /*     Usage (Y) */ \
    0x46, 0x10, 0x07,  /*     Physical Maximum (1808) */ \
    0x81, 0x02,        /*     Input (Variable) */ \
    0xC0               /*   End Collection */

static const UInt8 touch_descriptor[] = {
    0x05, 0x0D,        // Usage Page (Digitizer)
    0x09, 0x04,        // Usage (Touch Screen)
    0xA1, 0x01,        // Collection (Application)
    0x85, THC_HID_TOUCH_REPORT,
    0x15, 0x00,        //   Logical Minimum (0)
    0x35, 0x00,        //   Physical Minimum (0)
    FINGER, FINGER, FINGER, FINGER, FINGER,
    FINGER, FINGER, FINGER, FINGER, FINGER,
    0x05, 0x0D,        //   Usage Page (Digitizer)
    0x65, 0x00,        //   Unit (None)
    0x55, 0x00,        //   Unit Exponent (0)
    0x45, 0x00,        //   Physical Maximum (0)
    0x25, kTHCMaxContacts,  // Logical Maximum
    0x75, 0x08,        //   Report Size (8)
    0x95, 0x01,        //   Report Count (1)
    0x09, 0x54,        //   Usage (Contact Count)
    0x81, 0x02,        //   Input (Variable)
    0x85, THC_HID_MAX_COUNT_REPORT,
    0x09, 0x55,        //   Usage (Contact Count Maximum)
    0xB1, 0x02,        //   Feature (Variable)
    0xC0,              // End Collection

    0x05, 0x0D,        // Usage Page (Digitizer)
    0x09, 0x02,        // Usage (Pen)
    0xA1, 0x01,        // Collection (Application)
    0x85, THC_HID_PEN_REPORT,
    0x09, 0x20,        //   Usage (Stylus)
    0xA1, 0x00,        //   Collection (Physical)
    0x09, 0x32,        //     Usage (In Range)
    0x09, 0x42,        //     Usage (Tip Switch)
    0x09, 0x44,        //     Usage (Barrel Switch)
    0x09, 0x45,        //     Usage (Eraser)
    0x15, 0x00,        //     Logical Minimum (0)
    0x25, 0x01,        //     Logical Maximum (1)
    0x35, 0x00,        //     Physical Minimum (0)
    0x45, 0x00,        //     Physical Maximum (0)
    0x75, 0x01,        //     Report Size (1)
    0x95, 0x04,        //     Report Count (4)
    0x81, 0x02,        //     Input (Variable)
    0x95, 0x04,        //     Report Count (4)
    0x81, 0x03,        //     Input (Constant)
    0x75, 0x10,        //     Report Size (16)
    0x95, 0x01,        //     Report Count (1)
    0x05, 0x01,        //     Usage Page (Generic Desktop)
    0x55, 0x0E,        //     Unit Exponent (-2)
    0x65, 0x11,        //     Unit (Centimeter)
    0x26, 0xFF, 0x7F,  //     Logical Maximum (32767)
    0x09, 0x30,        //     Usage (X)
    0x46, 0xAB, 0x0A,  //     Physical Maximum (2731)
    0x81, 0x02,        //     Input (Variable)
    0x09, 0x31,        //     Usage (Y)
    0x46, 0x10, 0x07,  //     Physical Maximum (1808)
    0x81, 0x02,        //     Input (Variable)
    0x05, 0x0D,        //     Usage Page (Digitizer)
    0x55, 0x00,        //     Unit Exponent (0)
    0x65, 0x00,        //     Unit (None)
    0x09, 0x30,        //     Usage (Tip Pressure)
    0x26, 0x00, 0x10,  //     Logical Maximum (4096)
    0x46, 0x00, 0x10,  //     Physical Maximum (4096)
    0x81, 0x02,        //     Input (Variable)
    0x55, 0x0E,        //     Unit Exponent (-2)
    0x65, 0x14,        //     Unit (Degrees)
    0x36, 0xD8, 0xDC,  //     Physical Minimum (-9000)
    0x46, 0x28, 0x23,  //     Physical Maximum (9000)
    0x26, 0x50, 0x46,  //     Logical Maximum (18000)
    0x09, 0x3D,        //     Usage (X Tilt)
    0x81, 0x02,        //     Input (Variable)
    0x09, 0x3E,        //     Usage (Y Tilt)
    0x81, 0x02,        //     Input (Variable)
    0xC0,              //   End Collection
    0xC0               // End Collection
};

void SurfaceTouchHostControllerDevice::setIdentity(UInt16 vendor, UInt16 product, UInt32 version) {
    vendor_id = vendor;
    product_id = product;
    version_number = version;
}

bool SurfaceTouchHostControllerDevice::handleStart(IOService *provider) {
    if (!super::handleStart(provider))
        return false;
    buffer = IOBufferMemoryDescriptor::withCapacity(sizeof(THCTouchReport), kIODirectionNone);
    pen_buffer = IOBufferMemoryDescriptor::withCapacity(sizeof(THCPenReport), kIODirectionNone);
    if (!buffer || !pen_buffer)
        return false;
    setProperty("MaxContactCount", kTHCMaxContacts, 32);
    setProperty("Built-In", kOSBooleanTrue);
    setProperty("HIDDefaultBehavior", kOSBooleanTrue);
    return true;
}

void SurfaceTouchHostControllerDevice::free() {
    OSSafeReleaseNULL(buffer);
    OSSafeReleaseNULL(pen_buffer);
    super::free();
}

IOReturn SurfaceTouchHostControllerDevice::sendContacts(const THCContacts *contacts) {
    if (!buffer || isInactive())
        return kIOReturnNotReady;
    if (!contacts->count || contacts->count > kTHCMaxContacts)
        return kIOReturnBadArgument;
    THCTouchReport r = {};
    r.report_id = THC_HID_TOUCH_REPORT;
    r.contact_count = contacts->count;
    for (UInt8 i = 0; i < contacts->count; i++) {
        const THCContact &c = contacts->contacts[i];
        r.fingers[i].tip = c.touching != 0;
        r.fingers[i].contact_id = c.contact_id & 0x7f;
        r.fingers[i].x = c.x > kTHCMaxPosition ? kTHCMaxPosition : c.x;
        r.fingers[i].y = c.y > kTHCMaxPosition ? kTHCMaxPosition : c.y;
    }
    buffer->writeBytes(0, &r, sizeof(r));
    return handleReport(buffer);
}

IOReturn SurfaceTouchHostControllerDevice::sendPen(const THCPen *pen) {
    if (!pen_buffer || isInactive())
        return kIOReturnNotReady;
    auto tilt = [](SInt16 v) { return (UInt16)((v < -9000 ? -9000 : v > 9000 ? 9000 : v) + 9000); };
    THCPenReport r = {};
    r.report_id = THC_HID_PEN_REPORT;
    r.in_range = pen->in_range != 0;
    r.tip = pen->in_range && pen->touching;
    r.button = pen->in_range && pen->button;
    r.eraser = pen->in_range && pen->eraser;
    r.x = pen->x > kTHCMaxPosition ? kTHCMaxPosition : pen->x;
    r.y = pen->y > kTHCMaxPosition ? kTHCMaxPosition : pen->y;
    r.pressure = pen->pressure > kTHCMaxPressure ? kTHCMaxPressure : pen->pressure;
    r.tilt_x = tilt(pen->tilt_x);
    r.tilt_y = tilt(pen->tilt_y);
    pen_buffer->writeBytes(0, &r, sizeof(r));
    return handleReport(pen_buffer);
}

IOReturn SurfaceTouchHostControllerDevice::getReport(IOMemoryDescriptor *report, IOHIDReportType type, IOOptionBits options) {
    if (type == kIOHIDReportTypeFeature && (options & 0xff) == THC_HID_MAX_COUNT_REPORT) {
        UInt8 data[] = { THC_HID_MAX_COUNT_REPORT, kTHCMaxContacts };
        report->writeBytes(0, data, sizeof(data));
        return kIOReturnSuccess;
    }
    return kIOReturnUnsupported;
}

IOReturn SurfaceTouchHostControllerDevice::setReport(IOMemoryDescriptor *report, IOHIDReportType type, IOOptionBits options) {
    return kIOReturnUnsupported;
}

IOReturn SurfaceTouchHostControllerDevice::newReportDescriptor(IOMemoryDescriptor **descriptor) const {
    *descriptor = IOBufferMemoryDescriptor::withBytes(touch_descriptor, sizeof(touch_descriptor), kIODirectionNone);
    return *descriptor ? kIOReturnSuccess : kIOReturnNoMemory;
}

OSString *SurfaceTouchHostControllerDevice::newTransportString() const { return OSString::withCString("SPI"); }
OSString *SurfaceTouchHostControllerDevice::newManufacturerString() const { return OSString::withCString("Microsoft Inc."); }
OSString *SurfaceTouchHostControllerDevice::newProductString() const { return OSString::withCString("Surface Touch Screen"); }
OSNumber *SurfaceTouchHostControllerDevice::newVendorIDNumber() const { return OSNumber::withNumber(vendor_id, 32); }
OSNumber *SurfaceTouchHostControllerDevice::newProductIDNumber() const { return OSNumber::withNumber(product_id, 32); }
OSNumber *SurfaceTouchHostControllerDevice::newVersionNumber() const { return OSNumber::withNumber(version_number, 32); }
