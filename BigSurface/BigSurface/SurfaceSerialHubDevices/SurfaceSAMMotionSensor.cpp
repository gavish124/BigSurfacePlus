//
//  SurfaceSAMMotionSensor.cpp
//  SurfaceSerialHubDevices
//
//  The hub has several motion sensors. They are all off until an app asks for one, see
//  SurfaceMotionSensorShared.h.
//

#include <sys/proc.h>
#include <sys/sysctl.h>

#include "../SurfaceMotionCues/MotionLevel.hpp"
#include "SurfaceSAMMotionSensor.hpp"
#include "SurfaceMotionSensorUserClient.hpp"

#define super SurfaceSerialHubClient
OSDefineMetaClassAndStructors(SurfaceSAMMotionSensor, SurfaceSerialHubClient)

struct MotionSensorUsages {
    uint32_t sensor;
    uint32_t values[4];
    int      count;
};

#define XYZ(first) { HID_SENSOR_USAGE(first), HID_SENSOR_USAGE((first) + 1), HID_SENSOR_USAGE((first) + 2) }, 3

static const MotionSensorUsages motion_sensors[kSMSSensorCount] = {     // in the order of the kSMS enum
    { HID_SENSOR_USAGE(0x73), XYZ(0x0453) },
    { HID_SENSOR_USAGE(0x7B), XYZ(0x0453) },
    { HID_SENSOR_USAGE(0x7C), XYZ(0x0453) },
    { HID_SENSOR_USAGE(0x76), XYZ(0x0457) },
    { HID_SENSOR_USAGE(0x8A), { HID_SENSOR_USAGE(0x0483), HID_SENSOR_USAGE(0x0483), HID_SENSOR_USAGE(0x0483), HID_SENSOR_USAGE(0x0483) }, 4 },
};

// Motion Cues reads its data here, see SurfaceMotionCues/blob.c
static SurfaceSAMMotionSensor *cues_source = nullptr;

static int cuesHandler SYSCTL_HANDLER_ARGS {
    // Motion can give away typing, so only for the process that draws the dots
    char name[32] = {0};
    proc_selfname(name, sizeof(name));
    if (strncmp(name, "AccessibilityUI", 15) != 0)
        return ENOENT;
    MotionCuesData data;
    if (!cues_source || !cues_source->getMotionCuesData(&data))
        return ENXIO;
    return SYSCTL_OUT(req, &data, sizeof(data));
}

SYSCTL_PROC(_kern, OID_AUTO, surfmotion, CTLTYPE_OPAQUE | CTLFLAG_RD | CTLFLAG_ANYBODY | CTLFLAG_LOCKED, nullptr, 0, cuesHandler, "S", "Motion for Motion Cues");

bool SurfaceSAMMotionSensor::attach(IOService* provider) {
    if (!super::attach(provider))
        return false;
    ssh = OSDynamicCast(SurfaceSerialHubDriver, provider);
    return ssh != nullptr;
}

void SurfaceSAMMotionSensor::detach(IOService* provider) {
    ssh = nullptr;
    super::detach(provider);
}

bool SurfaceSAMMotionSensor::start(IOService *provider) {
    if (!super::start(provider))
        return false;

    memset(running, 0, sizeof(running));
    memset(clients, 0, sizeof(clients));
    memset(&cues_raw, 0, sizeof(cues_raw));
    atomic_init(&cues_asked, 0);
    atomic_init(&cues_on, false);
    atomic_init(&ring_in, 0);
    atomic_init(&ring_out, 0);
    atomic_init(&ready, false);

    // A work loop of its own: requests to the hub wait for the answer
    work_loop = IOWorkLoop::workLoop();
    if (!work_loop)
        goto exit;
    gate = IOCommandGate::commandGate(this);
    timer = IOTimerEventSource::timerEventSource(this, OSMemberFunctionCast(IOTimerEventSource::Action, this, &SurfaceSAMMotionSensor::step));
    samples_ready = IOInterruptEventSource::interruptEventSource(this, OSMemberFunctionCast(IOInterruptEventAction, this, &SurfaceSAMMotionSensor::deliverSamples));
    cues_wanted = IOInterruptEventSource::interruptEventSource(this, OSMemberFunctionCast(IOInterruptEventAction, this, &SurfaceSAMMotionSensor::startCues));
    cues_timer = IOTimerEventSource::timerEventSource(this, OSMemberFunctionCast(IOTimerEventSource::Action, this, &SurfaceSAMMotionSensor::checkCues));
    cues_lock = IOSimpleLockAlloc();
    if (!gate || !timer || !samples_ready || !cues_wanted || !cues_timer || !cues_lock)
        goto exit;
    if (work_loop->addEventSource(gate) != kIOReturnSuccess || work_loop->addEventSource(timer) != kIOReturnSuccess ||
        work_loop->addEventSource(samples_ready) != kIOReturnSuccess || work_loop->addEventSource(cues_wanted) != kIOReturnSuccess ||
        work_loop->addEventSource(cues_timer) != kIOReturnSuccess)
        goto exit;
    samples_ready->enable();
    cues_wanted->enable();

    PMinit();
    ssh->joinPMtree(this);
    registerPowerDriver(this, myIOPMPowerStates, kIOPMNumberPowerStates);

    // After the light sensor, which uses the same hub
    timer->setTimeoutMS(12000);
    return true;
exit:
    LOG("Could not create event sources");
    releaseResources();
    return false;
}

void SurfaceSAMMotionSensor::stop(IOService *provider) {
    atomic_store_explicit(&ready, false, memory_order_release);
    if (cues_source == this) {
        sysctl_unregister_oid(&sysctl__kern_surfmotion);    // waits for requests in progress
        cues_source = nullptr;
    }
    if (registered) {
        ssh->unregisterEvent(this, SurfaceSerialEventSAMHosted, SSH_TC_HID, SensorHub);
        registered = false;
    }
    PMstop();
    releaseResources();
    super::stop(provider);
}

void SurfaceSAMMotionSensor::releaseResources() {
    if (timer) {
        timer->cancelTimeout();
        timer->disable();
        if (work_loop)
            work_loop->removeEventSource(timer);
        OSSafeReleaseNULL(timer);
    }
    if (samples_ready) {
        samples_ready->disable();
        if (work_loop)
            work_loop->removeEventSource(samples_ready);
        OSSafeReleaseNULL(samples_ready);
    }
    if (cues_wanted) {
        cues_wanted->disable();
        if (work_loop)
            work_loop->removeEventSource(cues_wanted);
        OSSafeReleaseNULL(cues_wanted);
    }
    if (cues_timer) {
        cues_timer->cancelTimeout();
        cues_timer->disable();
        if (work_loop)
            work_loop->removeEventSource(cues_timer);
        OSSafeReleaseNULL(cues_timer);
    }
    if (cues_lock) {
        IOSimpleLockFree(cues_lock);
        cues_lock = nullptr;
    }
    if (gate) {
        if (work_loop)
            work_loop->removeEventSource(gate);
        OSSafeReleaseNULL(gate);
    }
    OSSafeReleaseNULL(work_loop);
}

IOReturn SurfaceSAMMotionSensor::setPowerState(unsigned long whichState, IOService *device) {
    if (device != this)
        return kIOReturnInvalid;
    bool on = whichState != kIOPMPowerOff;
    if (gate)
        gate->runAction(OSMemberFunctionCast(IOCommandGate::Action, this, &SurfaceSAMMotionSensor::powerGated), &on);
    return kIOPMAckImplied;
}

IOReturn SurfaceSAMMotionSensor::powerGated(bool *on) {
    if (*on == awake)
        return kIOReturnSuccess;
    if (!*on) {
        timer->cancelTimeout();
        awake = false;
        update();                   // turns everything off
    } else {
        awake = true;
        tries = 0;
        memset(running, 0, sizeof(running));
        timer->setTimeoutMS(3000);
    }
    return kIOReturnSuccess;
}

void SurfaceSAMMotionSensor::step(IOTimerEventSource *sender) {
    if (!awake)
        return;
    if (!found) {
        bool no_answer = false;
        if (findSensors(&no_answer)) {
            found = true;
            tries = 0;
            atomic_store_explicit(&ready, true, memory_order_release);
            setProperty("MotionSensors", sensors, 32);
            setProperty("IOUserClientClass", "SurfaceMotionSensorUserClient");
            registerService();      // from here on apps can find it
            const UInt32 needed = 1u << kSMSLinearAcceleration | 1u << kSMSRotationRate | 1u << kSMSOrientation;
            if ((sensors & needed) == needed && !cues_source) {
                cues_source = this;
                sysctl_register_oid(&sysctl__kern_surfmotion);
            }
        } else if (no_answer && ++tries < MaxTries) {
            timer->setTimeoutMS(5000);
        } else {
            LOG("No motion sensors found");
        }
        return;
    }
    // Something could not be switched, or the Surface has just woken up
    if (!update() && ++tries < MaxTries)
        timer->setTimeoutMS(2000);
}

bool SurfaceSAMMotionSensor::readDescriptor(SurfaceHIDDescriptorEntryType entry, UInt8 *buffer, UInt16 len) {
    UInt8 cache[SURFACE_HID_DESC_HEADER_SIZE + 0x76];    // 0x76 is used by windows driver
    SurfaceHIDDescriptorBufferHeader *part = reinterpret_cast<SurfaceHIDDescriptorBufferHeader *>(cache);
    const UInt32 max = sizeof(cache) - SURFACE_HID_DESC_HEADER_SIZE;
    UInt32 offset = 0;

    while (offset < len) {
        IOReturn ret = kIOReturnError;
        for (int i = 0; i < 3 && ret != kIOReturnSuccess; i++) {
            memset(cache, 0, sizeof(cache));
            part->entry = entry;
            part->offset = offset;
            part->length = max;
            ret = ssh->getResponse(SSH_TC_HID, SSH_TID_PRIMARY, SensorHub, SSH_CID_HID_GET_DESCRIPTOR, cache, SURFACE_HID_DESC_HEADER_SIZE, true, cache, sizeof(cache));
        }
        if (ret != kIOReturnSuccess)
            return false;
        UInt32 got = part->length;
        if (part->offset != offset || got == 0 || got > max)
            return false;
        if (got > len - offset)
            got = len - offset;
        memcpy(buffer + offset, part->data, got);
        offset += got;
        if (part->finished)
            break;
    }
    return offset == len;
}

bool SurfaceSAMMotionSensor::findSensors(bool *no_answer) {
    SurfaceHIDDescriptor hid;
    *no_answer = true;
    if (!readDescriptor(SurfaceHIDDescriptorEntry, reinterpret_cast<UInt8 *>(&hid), sizeof(hid)))
        return false;
    UInt16 len = hid.report_desc_len;
    if (hid.desc_len != sizeof(hid) || len == 0 || len > MaxDescriptor) {
        *no_answer = false;
        return false;
    }
    UInt8 *desc = reinterpret_cast<UInt8 *>(IOMalloc(len));
    if (!desc)
        return false;
    if (readDescriptor(SurfaceReportDescriptorEntry, desc, len)) {
        *no_answer = false;
        sensors = 0;
        for (int i = 0; i < kSMSSensorCount; i++) {
            const MotionSensorUsages &u = motion_sensors[i];
            if (layouts[i].parse(desc, len, u.sensor, u.values, u.count) && layouts[i].interval.valid &&
                layouts[i].feature_len <= MaxFeatureReport)
                sensors |= 1u << i;
        }
    }
    IOFree(desc, len);
    return sensors != 0;
}

bool SurfaceSAMMotionSensor::switchSensor(UInt32 sensor, UInt32 interval) {
    const HIDSensorLayout &layout = layouts[sensor];
    UInt8 report[MaxFeatureReport];
    UInt8 id = layout.power.field.report_id;
    bool on = interval != 0;

    // Change only the fields we know and send the rest back as it was
    memset(report, 0, sizeof(report));
    if (ssh->getResponse(SSH_TC_HID, SSH_TID_PRIMARY, SensorHub, SSH_CID_HID_GET_FEAT_REPORT, &id, 1, true, report, layout.feature_len) != kIOReturnSuccess)
        return false;
    if (id && report[0] != id)
        return false;
    HIDSensorLayout::set(layout.power.field, report, layout.firstChoice() + (on ? layout.power.on : layout.power.off));
    HIDSensorLayout::set(layout.reporting.field, report, layout.firstChoice() + (on ? layout.reporting.on : layout.reporting.off));
    if (on) {
        if (layout.min_interval.valid) {
            UInt32 min = HIDSensorLayout::get(layout.min_interval, report);
            if (interval < min && min <= kSMSMaxInterval)
                interval = min;
        }
        HIDSensorLayout::set(layout.interval, report, interval);
        for (int i = 0; i < layout.threshold_count; i++)
            HIDSensorLayout::set(layout.thresholds[i].field, report, 0);    // report at every interval
    }
    return ssh->sendCommand(SSH_TC_HID, SSH_TID_PRIMARY, SensorHub, SSH_CID_HID_SET_FEAT_REPORT, report, layout.feature_len, true) != 0;
}

bool SurfaceSAMMotionSensor::update() {
    bool ok = true;
    for (UInt32 s = 0; s < kSMSSensorCount; s++) {
        UInt32 wanted = 0;          // the fastest one counts
        for (int c = 0; awake && c < MaxClients; c++) {
            UInt32 interval = clients[c].client ? clients[c].interval[s] : 0;
            if (interval && (!wanted || interval < wanted))
                wanted = interval;
        }
        bool for_cues = s == kSMSLinearAcceleration || s == kSMSRotationRate || s == kSMSOrientation;
        if (awake && for_cues && atomic_load_explicit(&cues_on, memory_order_relaxed) && (!wanted || CuesInterval < wanted))
            wanted = CuesInterval;
        if (wanted == running[s])
            continue;
        if (wanted && !registered) {
            if (ssh->registerEvent(this, SurfaceSerialEventSAMHosted, SSH_TC_HID, SensorHub) != kIOReturnSuccess) {
                ok = false;
                continue;
            }
            registered = true;
        }
        if (switchSensor(s, wanted))
            running[s] = wanted;
        else
            ok = false;
    }
    return ok;
}

void SurfaceSAMMotionSensor::eventReceived(UInt8 tc, UInt8 tid, UInt8 iid, UInt8 cid, UInt8 *data_buffer, UInt16 length) {
    if (tc != SSH_TC_HID || tid != SSH_TID_PRIMARY || iid != SensorHub || cid != SSH_EVENT_CID_HID_INPUT ||
        !atomic_load_explicit(&ready, memory_order_acquire))
        return;
    for (UInt32 s = 0; s < kSMSSensorCount; s++) {
        if (!(sensors & (1u << s)) || !layouts[s].isReport(data_buffer, length))
            continue;
        UInt32 in = atomic_load_explicit(&ring_in, memory_order_relaxed);
        if (in - atomic_load_explicit(&ring_out, memory_order_acquire) < RingSize) {
            SMSSample &sample = ring[in % RingSize];
            AbsoluteTime now;
            UInt64 ns;
            clock_get_uptime(&now);
            absolutetime_to_nanoseconds(now, &ns);
            sample.time = ns;
            sample.sensor = s;
            for (int v = 0; v < 4; v++)
                sample.values[v] = v < layouts[s].value_count ? layouts[s].readMicro(v, data_buffer) : 0;
            atomic_store_explicit(&ring_in, in + 1, memory_order_release);
            if (atomic_load_explicit(&cues_on, memory_order_relaxed)) {
                UInt32 ms = uptime() | 1;
                IOSimpleLockLock(cues_lock);
                if (s == kSMSLinearAcceleration) {
                    memcpy(cues_raw.linear, sample.values, sizeof(cues_raw.linear));
                    cues_raw.linear_time = ms;
                } else if (s == kSMSRotationRate) {
                    memcpy(cues_raw.rate, sample.values, sizeof(cues_raw.rate));
                    cues_raw.rate_time = ms;
                } else if (s == kSMSOrientation) {
                    memcpy(cues_raw.orientation, sample.values, sizeof(cues_raw.orientation));
                    cues_raw.orientation_time = ms;
                }
                IOSimpleLockUnlock(cues_lock);
            }
        }
        samples_ready->interruptOccurred(nullptr, this, 0);
        return;
    }
}

void SurfaceSAMMotionSensor::deliverSamples(IOInterruptEventSource *sender, int count) {
    UInt32 out = atomic_load_explicit(&ring_out, memory_order_relaxed);
    while (out != atomic_load_explicit(&ring_in, memory_order_acquire)) {
        const SMSSample &sample = ring[out % RingSize];
        for (int c = 0; c < MaxClients; c++)
            if (clients[c].client && clients[c].interval[sample.sensor])
                clients[c].client->enqueueSample(&sample);
        atomic_store_explicit(&ring_out, ++out, memory_order_release);
    }
}

bool SurfaceSAMMotionSensor::attachClient(SurfaceMotionSensorUserClient *client) {
    return gate && gate->runAction(OSMemberFunctionCast(IOCommandGate::Action, this, &SurfaceSAMMotionSensor::attachClientGated), client) == kIOReturnSuccess;
}

IOReturn SurfaceSAMMotionSensor::attachClientGated(SurfaceMotionSensorUserClient *client) {
    for (int c = 0; c < MaxClients; c++) {
        if (!clients[c].client) {
            memset(&clients[c], 0, sizeof(clients[c]));
            clients[c].client = client;
            return kIOReturnSuccess;
        }
    }
    return kIOReturnNoResources;
}

void SurfaceSAMMotionSensor::detachClient(SurfaceMotionSensorUserClient *client) {
    if (gate)
        gate->runAction(OSMemberFunctionCast(IOCommandGate::Action, this, &SurfaceSAMMotionSensor::detachClientGated), client);
}

IOReturn SurfaceSAMMotionSensor::detachClientGated(SurfaceMotionSensorUserClient *client) {
    for (int c = 0; c < MaxClients; c++)
        if (clients[c].client == client)
            memset(&clients[c], 0, sizeof(clients[c]));
    if (awake && !update()) {
        tries = 0;
        timer->setTimeoutMS(2000);
    }
    return kIOReturnSuccess;
}

IOReturn SurfaceSAMMotionSensor::setSensor(SurfaceMotionSensorUserClient *client, UInt32 sensor, UInt32 interval) {
    if (sensor >= kSMSSensorCount || interval > kSMSMaxInterval)
        return kIOReturnBadArgument;
    if (!(sensors & (1u << sensor)))
        return kIOReturnUnsupported;
    return gate->runAction(OSMemberFunctionCast(IOCommandGate::Action, this, &SurfaceSAMMotionSensor::setSensorGated), client, &sensor, &interval);
}

IOReturn SurfaceSAMMotionSensor::setSensorGated(SurfaceMotionSensorUserClient *client, UInt32 *sensor, UInt32 *interval) {
    for (int c = 0; c < MaxClients; c++) {
        if (clients[c].client != client)
            continue;
        clients[c].interval[*sensor] = *interval;
        if (awake && !update()) {
            tries = 0;
            timer->setTimeoutMS(2000);      // keeps trying, the app only has to wait for samples
        }
        return kIOReturnSuccess;
    }
    return kIOReturnNotAttached;
}

UInt32 SurfaceSAMMotionSensor::uptime() {
    AbsoluteTime now;
    UInt64 ns;
    clock_get_uptime(&now);
    absolutetime_to_nanoseconds(now, &ns);
    return (UInt32)(ns / 1000000);
}

void SurfaceSAMMotionSensor::startCues(IOInterruptEventSource *sender, int count) {
    if (atomic_load_explicit(&cues_on, memory_order_relaxed))
        return;
    IOSimpleLockLock(cues_lock);
    memset(&cues_raw, 0, sizeof(cues_raw));
    IOSimpleLockUnlock(cues_lock);
    atomic_store_explicit(&cues_on, true, memory_order_relaxed);
    if (awake && !update()) {
        tries = 0;
        timer->setTimeoutMS(2000);
    }
    cues_timer->setTimeoutMS(1000);
}

void SurfaceSAMMotionSensor::checkCues(IOTimerEventSource *sender) {
    if (uptime() - atomic_load_explicit(&cues_asked, memory_order_relaxed) < CuesIdle) {
        cues_timer->setTimeoutMS(1000);
        return;
    }
    atomic_store_explicit(&cues_on, false, memory_order_relaxed);
    if (awake && !update()) {
        tries = 0;
        timer->setTimeoutMS(2000);
    }
}

bool SurfaceSAMMotionSensor::getMotionCuesData(MotionCuesData *data) {
    if (!atomic_load_explicit(&ready, memory_order_acquire))
        return false;
    UInt32 now = uptime();
    atomic_store_explicit(&cues_asked, now, memory_order_relaxed);
    if (!atomic_load_explicit(&cues_on, memory_order_relaxed))
        cues_wanted->interruptOccurred(nullptr, this, 0);

    RawMotion raw;
    IOSimpleLockLock(cues_lock);
    raw = cues_raw;
    IOSimpleLockUnlock(cues_lock);

    // Resting until the sensors have started, and if they stop
    memset(data, 0, sizeof(*data));
    data->heading_w = 1000000;
    bool fresh = raw.linear_time && raw.rate_time && raw.orientation_time && (SInt32)(now - raw.linear_time) < 500 &&
                 (SInt32)(now - raw.rate_time) < 500 && (SInt32)(now - raw.orientation_time) < 500;
    if (fresh) {
        MotionCuesData moving;
        if (MotionCues::level(raw.linear, raw.rate, raw.orientation, &moving))
            *data = moving;
    }
    data->time_us = (UInt64)now * 1000;
    return true;
}

void SurfaceSAMMotionSensor::getInfo(SMSInfo *info) {
    info->interface_version = kSMSInterfaceVersion;
    info->sensors = sensors;
}
