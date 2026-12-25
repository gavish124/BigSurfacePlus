//
//  HIDLightSensorLayout.hpp
//  SurfaceAmbientLightSensor
//
//  The ambient light sensor of a HID sensor hub.
//

#ifndef HIDLightSensorLayout_hpp
#define HIDLightSensorLayout_hpp

#include "../SurfaceSerialHubDevices/HIDSensorLayout.hpp"

#define HID_SENSOR_ALS                      HID_SENSOR_USAGE(0x0041)
#define HID_SENSOR_ILLUMINANCE              HID_SENSOR_USAGE(0x04D1)

class HIDLightSensorLayout : public HIDSensorLayout {
public:
    bool parse(const uint8_t *desc, size_t len) {
        const uint32_t wanted[] = { HID_SENSOR_ILLUMINANCE };
        return HIDSensorLayout::parse(desc, len, HID_SENSOR_ALS, wanted, 1);
    }

    // Light in whole lux; false if this is not a report of the light sensor
    bool readLux(const uint8_t *report, size_t len, uint32_t *lux) const {
        const Field &illuminance = values[0];
        if (!illuminance.valid || len < (size_t)(illuminance.bit + illuminance.size + 7) / 8 ||
            (illuminance.report_id && report[0] != illuminance.report_id))
            return false;
        uint32_t raw = get(illuminance, report);
        uint64_t v = raw;
        if (illuminance.is_signed && illuminance.size && (raw >> (illuminance.size - 1)) & 1)
            v = 0;      // light cannot be negative
        for (int e = illuminance.exponent; e > 0; e--)
            v *= 10;
        for (int e = illuminance.exponent; e < 0; e++)
            v = e == -1 ? (v + 5) / 10 : v / 10;
        *lux = v > MaxLux ? MaxLux : (uint32_t)v;
        return true;
    }

    // macOS takes the value as fixed point with 18 integer bits
    static const uint32_t MaxLux = 0x3FFFF;
};

#endif /* HIDLightSensorLayout_hpp */
