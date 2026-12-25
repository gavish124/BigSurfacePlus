//
//  HIDSensorLayout.hpp
//  SurfaceSerialHubDevices
//
//  Finds one sensor in the report descriptor of a HID sensor hub
//  (HID Usage Tables, page 0x20) and reads and writes its fields.
//  No kernel calls in here, so it can be tested in user space.
//

#ifndef HIDSensorLayout_hpp
#define HIDSensorLayout_hpp

#include <stdint.h>
#include <stddef.h>

#define HID_SENSOR_USAGE(u)                 (0x00200000u | (u))
#define HID_SENSOR_PROP_MIN_INTERVAL        HID_SENSOR_USAGE(0x0304)
#define HID_SENSOR_PROP_INTERVAL            HID_SENSOR_USAGE(0x030E)
#define HID_SENSOR_PROP_REPORT_STATE        HID_SENSOR_USAGE(0x0316)
#define HID_SENSOR_PROP_POWER_STATE         HID_SENSOR_USAGE(0x0319)
#define HID_SENSOR_REPORT_NO_EVENTS         HID_SENSOR_USAGE(0x0840)
#define HID_SENSOR_REPORT_ALL_EVENTS        HID_SENSOR_USAGE(0x0841)
#define HID_SENSOR_POWER_FULL               HID_SENSOR_USAGE(0x0851)
#define HID_SENSOR_POWER_OFF                HID_SENSOR_USAGE(0x0855)

class HIDSensorLayout {
public:
    struct Field {
        bool     valid;
        uint8_t  report_id;
        uint16_t bit;           // offset in the report, report ID byte included
        uint8_t  size;          // bits
        bool     is_signed;
        int8_t   exponent;      // value * 10^exponent
    };
    // A property that is chosen from a list: value = position in the list + logical minimum
    // (but see firstChoice)
    struct Selector {
        Field    field;
        int32_t  on;
        int32_t  off;
        bool     has_on;
        bool     has_off;
        bool     zero_based;
    };

    enum ThresholdKind : uint8_t {
        LightPercent,       // change of the light in percent
        LightLux,           // change of the light in lux
        Color,              // change of the color (x and y, 0 to 1)
        Motion,             // change of an acceleration, a rotation or a direction
    };
    struct Threshold {
        Field         field;
        ThresholdKind kind;
    };
    static const int MaxThresholds = 12;
    static const int MaxValues = 4;

    Field    values[MaxValues]; // in the order asked for
    int      value_count;
    Selector power;
    Selector reporting;
    Field    interval;          // ms between two reports
    Field    min_interval;
    Threshold thresholds[MaxThresholds];
    int      threshold_count;
    uint16_t input_len;         // bytes, report ID included
    uint16_t feature_len;

    // sensor: usage of the sensor's collection, wanted: usages of the values it must have.
    // A usage can be repeated for a field with several parts.
    bool parse(const uint8_t *desc, size_t len, uint32_t sensor, const uint32_t *wanted, int wanted_count) {
        clear(this, sizeof(*this));
        if (wanted_count < 1 || wanted_count > MaxValues)
            return false;
        value_count = wanted_count;
        bool found = false;
        State st;
        clear(&st, sizeof(st));
        State saved[4];
        int saved_count = 0;
        uint32_t stack[16];
        int depth = 0;
        int sensor_depth = 0;   // depth of the sensor's collection, 0 = outside
        static const int MaxReports = 64;
        struct { uint8_t id; uint8_t type; uint16_t bits; } reports[MaxReports];
        int report_count = 0;
        size_t pos = 0;

        while (pos < len) {
            uint8_t head = desc[pos++];
            if (head == 0xFE) {     // long item
                if (pos + 2 > len)
                    return false;
                pos += 2 + (size_t)desc[pos];
                continue;
            }
            size_t size = (head & 3) == 3 ? 4 : (head & 3);
            if (pos + size > len)
                return false;
            uint32_t u = 0;
            for (size_t i = 0; i < size; i++)
                u |= (uint32_t)desc[pos + i] << (8 * i);
            int32_t s = size == 1 ? (int8_t)u : size == 2 ? (int16_t)u : (int32_t)u;
            pos += size;

            switch (head & 0xFC) {
                // global items
                case 0x04: st.page = (uint16_t)u; break;
                case 0x14: st.logical_min = s; break;
                case 0x54: st.exponent = (int8_t)((u & 0xF) > 7 ? (int)(u & 0xF) - 16 : (int)(u & 0xF)); break;
                case 0x74: st.size = u; break;
                case 0x84: st.report_id = (uint8_t)u; break;
                case 0x94: st.count = u; break;
                case 0xA4:
                    if (saved_count == 4)
                        return false;
                    saved[saved_count++] = st;
                    break;
                case 0xB4: {
                    if (!saved_count)
                        return false;
                    // Push and Pop only keep the global items
                    State now = st;
                    st = saved[--saved_count];
                    copyLocals(st, now);
                    break;
                }
                // local items
                case 0x08:
                    if (st.usage_count < MaxUsages)
                        st.usages[st.usage_count++] = fullUsage(st, u, size);
                    break;
                case 0x18: st.usage_min = fullUsage(st, u, size); st.has_min = true; break;
                case 0x28:
                    if (st.has_min) {
                        uint32_t last = fullUsage(st, u, size);
                        for (uint32_t x = st.usage_min; x <= last && st.usage_count < MaxUsages; x++)
                            st.usages[st.usage_count++] = x;
                        st.has_min = false;
                    }
                    break;
                // main items
                case 0xA0: {
                    if (depth == 16)
                        return false;
                    uint32_t usage = st.usage_count ? st.usages[0] : 0;
                    stack[depth++] = usage;
                    if (!found && usage == sensor) {
                        sensor_depth = depth;
                        found = true;
                    }
                    clearLocals(st);
                    break;
                }
                case 0xC0:
                    if (!depth)
                        return false;
                    if (depth == sensor_depth)
                        sensor_depth = 0;
                    depth--;
                    clearLocals(st);
                    break;
                case 0x80:          // Input
                case 0x90:          // Output
                case 0xB0: {        // Feature
                    uint8_t type = head & 0xFC;
                    int r = 0;
                    while (r < report_count && (reports[r].id != st.report_id || reports[r].type != type))
                        r++;
                    if (r == report_count) {
                        if (report_count == MaxReports)
                            return false;
                        reports[r].id = st.report_id;
                        reports[r].type = type;
                        reports[r].bits = st.report_id ? 8 : 0;
                        report_count++;
                    }
                    if (st.size > 1024 || st.count > 1024 || reports[r].bits + st.size * st.count > 8 * 1024)
                        return false;
                    if (sensor_depth && !(u & 1) && type != 0x90)
                        addField(st, type == 0xB0, (u & 2) != 0, reports[r].bits, stack[depth - 1], wanted);
                    reports[r].bits += st.size * st.count;
                    clearLocals(st);
                    break;
                }
                default: break;
            }
        }
        for (int i = 0; i < value_count; i++)
            if (!values[i].valid || values[i].report_id != values[0].report_id)
                return false;
        if (!power.field.valid || !power.has_on || !reporting.field.valid || !reporting.has_on ||
            power.field.report_id != reporting.field.report_id)
            return false;
        for (int r = 0; r < report_count; r++) {
            if (reports[r].type == 0x80 && reports[r].id == values[0].report_id)
                input_len = (reports[r].bits + 7) / 8;
            if (reports[r].type == 0xB0 && reports[r].id == power.field.report_id)
                feature_len = (reports[r].bits + 7) / 8;
        }
        // Only settings in the same report as the switches can be changed together with them
        if (interval.report_id != power.field.report_id)
            interval.valid = false;
        if (min_interval.report_id != power.field.report_id)
            min_interval.valid = false;
        int kept = 0;
        for (int i = 0; i < threshold_count; i++)
            if (thresholds[i].field.report_id == power.field.report_id)
                thresholds[kept++] = thresholds[i];
        threshold_count = kept;
        return true;
    }

    // The firmware of the Surface Pro 9 counts the choices of a list from 1, although its descriptor
    // says that they start at 0 (measured: 2 = all events and 2 = full power, 1 = no events).
    uint8_t firstChoice() const { return power.zero_based ? 1 : 0; }

    // true if this is a complete input report of the sensor
    bool isReport(const uint8_t *report, size_t len) const {
        return input_len && len >= input_len && (!values[0].report_id || report[0] == values[0].report_id);
    }

    // Value i in millionths of its unit
    int32_t readMicro(int i, const uint8_t *report) const {
        const Field &f = values[i];
        uint32_t raw = get(f, report);
        int64_t v = raw;
        if (f.is_signed && f.size < 32 && (raw >> (f.size - 1)) & 1)
            v -= 1ll << f.size;
        else if (f.is_signed && f.size == 32)
            v = (int32_t)raw;
        int e = f.exponent + 6;
        for (; e > 0; e--)
            v *= 10;
        for (; e < 0; e++)
            v /= 10;
        return v > INT32_MAX ? INT32_MAX : v < -INT32_MAX ? -INT32_MAX : (int32_t)v;
    }

    static uint32_t get(const Field &f, const uint8_t *report) {
        uint32_t v = 0;
        for (int i = 0; i < f.size; i++) {
            uint32_t b = f.bit + i;
            v |= (uint32_t)((report[b / 8] >> (b % 8)) & 1) << i;
        }
        return v;
    }

    static void set(const Field &f, uint8_t *report, uint32_t v) {
        for (int i = 0; i < f.size; i++) {
            uint32_t b = f.bit + i;
            uint8_t mask = (uint8_t)(1 << (b % 8));
            report[b / 8] = (v >> i) & 1 ? report[b / 8] | mask : report[b / 8] & ~mask;
        }
    }

    // Sets a field to thousandths of its unit, as far as its size allows
    static void setMilli(const Field &f, uint8_t *report, uint32_t milli) {
        uint64_t v = milli;
        int e = f.exponent + 3;     // value * 10^exponent = milli * 10^-3
        for (; e > 0; e--)
            v /= 10;
        for (; e < 0; e++)
            v *= 10;
        uint64_t max = f.is_signed ? (1ull << (f.size - 1)) - 1 : (1ull << f.size) - 1;
        set(f, report, (uint32_t)(v > max ? max : v));
    }

protected:
    static const int MaxUsages = 32;

    struct State {
        uint16_t page;
        int32_t  logical_min;
        int8_t   exponent;
        uint32_t size;
        uint32_t count;
        uint8_t  report_id;
        uint32_t usages[MaxUsages];
        int      usage_count;
        uint32_t usage_min;
        bool     has_min;
    };

    static void clear(void *p, size_t n) {
        uint8_t *b = (uint8_t *)p;
        while (n--)
            *b++ = 0;
    }

    static void clearLocals(State &st) {
        st.usage_count = 0;
        st.has_min = false;
    }

    static void copyLocals(State &to, const State &from) {
        for (int i = 0; i < from.usage_count; i++)
            to.usages[i] = from.usages[i];
        to.usage_count = from.usage_count;
        to.usage_min = from.usage_min;
        to.has_min = from.has_min;
    }

    static uint32_t fullUsage(const State &st, uint32_t u, size_t size) {
        return size == 4 ? u : (uint32_t)st.page << 16 | u;
    }

    // Data field with the modifier "change sensitivity": 1 absolute, 0xE relative in percent
    static bool isThreshold(uint32_t usage, ThresholdKind *kind) {
        switch (usage) {
            case HID_SENSOR_USAGE(0xE4D1): *kind = LightPercent; return true;
            case HID_SENSOR_USAGE(0x14D1): *kind = LightLux; return true;
            case HID_SENSOR_USAGE(0x14D3):
            case HID_SENSOR_USAGE(0x14D4):
            case HID_SENSOR_USAGE(0x14D5): *kind = Color; return true;
            case HID_SENSOR_USAGE(0x1452):
            case HID_SENSOR_USAGE(0x1456):
            case HID_SENSOR_USAGE(0x1483): *kind = Motion; return true;
            default: return false;
        }
    }

    static Field makeField(const State &st, uint32_t bit) {
        Field f;
        f.valid = st.size >= 1 && st.size <= 32;
        f.report_id = st.report_id;
        f.bit = (uint16_t)bit;
        f.size = (uint8_t)st.size;
        f.is_signed = st.logical_min < 0;
        f.exponent = st.exponent;
        return f;
    }

    void addField(const State &st, bool feature, bool variable, uint32_t bit, uint32_t collection, const uint32_t *wanted) {
        if (feature && !variable) {
            Selector *sel = collection == HID_SENSOR_PROP_POWER_STATE ? &power :
                            collection == HID_SENSOR_PROP_REPORT_STATE ? &reporting : nullptr;
            if (!sel || sel->field.valid)
                return;
            uint32_t on = sel == &power ? HID_SENSOR_POWER_FULL : HID_SENSOR_REPORT_ALL_EVENTS;
            uint32_t off = sel == &power ? HID_SENSOR_POWER_OFF : HID_SENSOR_REPORT_NO_EVENTS;
            sel->field = makeField(st, bit);
            sel->zero_based = st.logical_min == 0;
            for (int i = 0; i < st.usage_count; i++) {
                if (st.usages[i] == on) {
                    sel->on = st.logical_min + i;
                    sel->has_on = true;
                } else if (st.usages[i] == off) {
                    sel->off = st.logical_min + i;
                    sel->has_off = true;
                }
            }
            return;
        }
        if (!variable || !st.usage_count)
            return;
        for (uint32_t i = 0; i < st.count; i++) {
            uint32_t usage = st.usages[i < (uint32_t)st.usage_count ? i : (uint32_t)st.usage_count - 1];
            Field f = makeField(st, bit + i * st.size);
            if (!f.valid)
                return;
            ThresholdKind kind;
            if (!feature) {
                for (int v = 0; v < value_count; v++) {
                    if (usage == wanted[v] && !values[v].valid) {
                        values[v] = f;
                        break;
                    }
                }
            } else if (usage == HID_SENSOR_PROP_INTERVAL && !interval.valid) {
                interval = f;
            } else if (usage == HID_SENSOR_PROP_MIN_INTERVAL && !min_interval.valid) {
                min_interval = f;
            } else if (isThreshold(usage, &kind) && threshold_count < MaxThresholds) {
                thresholds[threshold_count].field = f;
                thresholds[threshold_count++].kind = kind;
            }
        }
    }
};

#endif /* HIDSensorLayout_hpp */
