//
//  SurfaceSAMLightSensor.cpp
//  SurfaceSerialHubDevices
//
//  The sensor hub of the Surface Pro 9 is a HID device on SAM itself (target 1), not on the type
//  cover's target 2 like the keyboard and the touchpad. The protocol follows Linux (surface_hid,
//  hid-sensor-hub, hid-sensor-als).
//
//  macOS gets the light through the SMC keys of VirtualSMC. Its own driver for them (AppleSMCLMU)
//  starts on any service with the name ACPI0008, so no SSDT is needed: that service is published
//  here, but only after the sensor has delivered a first reading.
//

#include "SurfaceSAMLightSensor.hpp"

#define super SurfaceSerialHubClient
OSDefineMetaClassAndStructors(SurfaceSAMLightSensor, SurfaceSerialHubClient)

bool SurfaceSAMLightSensor::attach(IOService* provider) {
    if (!super::attach(provider))
        return false;
    ssh = OSDynamicCast(SurfaceSerialHubDriver, provider);
    return ssh != nullptr;
}

void SurfaceSAMLightSensor::detach(IOService* provider) {
    ssh = nullptr;
    super::detach(provider);
}

bool SurfaceSAMLightSensor::start(IOService *provider) {
    if (!super::start(provider))
        return false;

    atomic_init(&ready, false);
    atomic_init(&plugin_submitted, false);
    atomic_init(&pending_lux, NoLight);
    atomic_init(&current_lux, NoLight);

    // A work loop of its own: requests to the hub wait for the answer
    work_loop = IOWorkLoop::workLoop();
    if (!work_loop)
        goto exit;
    timer = IOTimerEventSource::timerEventSource(this, OSMemberFunctionCast(IOTimerEventSource::Action, this, &SurfaceSAMLightSensor::step));
    light_changed = IOInterruptEventSource::interruptEventSource(this, OSMemberFunctionCast(IOInterruptEventAction, this, &SurfaceSAMLightSensor::lightChanged));
    if (!timer || !light_changed)
        goto exit;
    if (work_loop->addEventSource(timer) != kIOReturnSuccess || work_loop->addEventSource(light_changed) != kIOReturnSuccess)
        goto exit;
    light_changed->enable();

    PMinit();
    ssh->joinPMtree(this);
    registerPowerDriver(this, myIOPMPowerStates, kIOPMNumberPowerStates);

    // Let the keyboard and the battery start first
    timer->setTimeoutMS(5000);
    return true;
exit:
    LOG("Could not create event sources");
    releaseResources();
    return false;
}

void SurfaceSAMLightSensor::stop(IOService *provider) {
    atomic_store_explicit(&ready, false, memory_order_release);
    if (timer) {
        timer->cancelTimeout();
        timer->disable();
    }
    if (registered) {
        ssh->unregisterEvent(this, SurfaceSerialEventSAMHosted, SSH_TC_HID, SensorHub);
        registered = false;
    }
    if (vsmc_notifier) {
        vsmc_notifier->remove();
        vsmc_notifier = nullptr;
    }
    if (als_device) {
        als_device->terminate();
        OSSafeReleaseNULL(als_device);
    }
    PMstop();
    // The SMC keys stay valid: VirtualSMC keeps a reference to this object
    releaseResources();
    super::stop(provider);
}

void SurfaceSAMLightSensor::releaseResources() {
    if (timer) {
        timer->cancelTimeout();
        timer->disable();
        if (work_loop)
            work_loop->removeEventSource(timer);
        OSSafeReleaseNULL(timer);
    }
    if (light_changed) {
        light_changed->disable();
        if (work_loop)
            work_loop->removeEventSource(light_changed);
        OSSafeReleaseNULL(light_changed);
    }
    OSSafeReleaseNULL(work_loop);
}

IOReturn SurfaceSAMLightSensor::setPowerState(unsigned long whichState, IOService *device) {
    if (device != this)
        return kIOReturnInvalid;
    if (whichState == kIOPMPowerOff) {
        if (awake) {
            awake = false;
            timer->cancelTimeout();
            timer->disable();
        }
    } else if (!awake) {
        awake = true;
        timer->enable();
        if (stage != Failed) {
            tries = 0;
            if (stage != FindSensor)
                stage = SwitchOn;
            timer->setTimeoutMS(3000);
        }
    }
    return kIOPMAckImplied;
}

void SurfaceSAMLightSensor::fail(const char *reason) {
    LOG("Light sensor not available: %s", reason);
    setProperty("LightSensorError", reason);
    stage = Failed;
}

void SurfaceSAMLightSensor::step(IOTimerEventSource *sender) {
    if (!awake)
        return;

    switch (stage) {
        case FindSensor: {
            bool no_answer = false;
            if (!findSensor(&no_answer)) {
                if (no_answer && ++tries < MaxTries)
                    timer->setTimeoutMS(5000);
                else
                    fail(no_answer ? "no sensor hub" : "sensor hub without a known light sensor");
                return;
            }
            tries = 0;
            first_choice = layout.firstChoice();
            atomic_store_explicit(&ready, true, memory_order_release);
            stage = SwitchOn;
            // fall through
        }
        case SwitchOn: {
            IOReturn ret = ssh->registerEvent(registered ? nullptr : this, SurfaceSerialEventSAMHosted, SSH_TC_HID, SensorHub);
            if (ret == kIOReturnSuccess)
                registered = true;
            // With thresholds the sensor stays silent in steady light, so set them only after
            // the first reading.
            if (ret != kIOReturnSuccess || !switchSensor(true, true)) {
                if (++tries < MaxTries)
                    timer->setTimeoutMS(5000);
                else
                    fail(ret != kIOReturnSuccess ? "events refused" : "could not switch the sensor on");
                return;
            }
            stage = WaitForLight;
            timer->setTimeoutMS(10000);
            return;
        }
        case WaitForLight:
            // lightChanged ends this stage
            if (++tries < MaxTries) {
                first_choice ^= 1;
                stage = SwitchOn;
                timer->setTimeoutMS(100);
            } else {
                switchSensor(false, false);
                fail("no readings");
            }
            return;
        case Running:
            // From now on only real changes of the light
            if (thresholds_off && !switchSensor(true, false) && ++tries < MaxTries)
                timer->setTimeoutMS(5000);
            return;
        case Failed:
            return;
    }
}

void SurfaceSAMLightSensor::eventReceived(UInt8 tc, UInt8 tid, UInt8 iid, UInt8 cid, UInt8 *data_buffer, UInt16 length) {
    if (tc != SSH_TC_HID || tid != SSH_TID_PRIMARY || iid != SensorHub || cid != SSH_EVENT_CID_HID_INPUT ||
        !atomic_load_explicit(&ready, memory_order_acquire))
        return;
    UInt32 lux;
    if (!layout.readLux(data_buffer, length, &lux))
        return;
    atomic_store_explicit(&pending_lux, lux, memory_order_release);
    light_changed->interruptOccurred(nullptr, this, 0);
}

void SurfaceSAMLightSensor::lightChanged(IOInterruptEventSource *sender, int count) {
    UInt32 lux = atomic_load_explicit(&pending_lux, memory_order_acquire);
    if (lux == NoLight || !awake)
        return;
    UInt32 before = atomic_load_explicit(&current_lux, memory_order_relaxed);
    atomic_store_explicit(&current_lux, lux, memory_order_release);

    if (stage == WaitForLight) {
        stage = Running;
        tries = 0;
        timer->setTimeoutMS(10);
        publishToMacOS();
    }
    if (lux != before) {
        setProperty("AmbientLux", lux, 32);
        if (atomic_load_explicit(&plugin_submitted, memory_order_acquire))
            VirtualSMCAPI::postInterrupt(SmcEventALSChange);
    }
}

bool SurfaceSAMLightSensor::readDescriptor(SurfaceHIDDescriptorEntryType entry, UInt8 *buffer, UInt16 len) {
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

bool SurfaceSAMLightSensor::findSensor(bool *no_answer) {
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

    bool found = false;
    if (readDescriptor(SurfaceReportDescriptorEntry, desc, len)) {
        *no_answer = false;
        found = layout.parse(desc, len) && layout.feature_len <= MaxFeatureReport;
        if (!found) {
            // Keep what is needed to add support for it
            OSData *data = OSData::withBytes(desc, len);
            if (data) {
                setProperty("LightSensorDescriptor", data);
                data->release();
            }
        }
    }
    IOFree(desc, len);
    return found;
}

bool SurfaceSAMLightSensor::switchSensor(bool on, bool report_everything) {
    UInt8 report[MaxFeatureReport];
    UInt8 id = layout.power.field.report_id;

    // Change only the fields we know and send the rest back as it was
    memset(report, 0, sizeof(report));
    if (ssh->getResponse(SSH_TC_HID, SSH_TID_PRIMARY, SensorHub, SSH_CID_HID_GET_FEAT_REPORT, &id, 1, true, report, layout.feature_len) != kIOReturnSuccess)
        return false;
    if (id && report[0] != id) {
        LOG("Unexpected sensor settings: report %x instead of %x", report[0], id);
        return false;
    }

    HIDLightSensorLayout::set(layout.power.field, report, first_choice + (on ? layout.power.on : layout.power.off));
    HIDLightSensorLayout::set(layout.reporting.field, report, first_choice + (on ? layout.reporting.on : layout.reporting.off));
    if (layout.interval.valid) {
        UInt32 interval = ReportInterval;
        if (layout.min_interval.valid) {
            UInt32 min = HIDLightSensorLayout::get(layout.min_interval, report);
            if (min > interval && min <= 5000)
                interval = min;
        }
        HIDLightSensorLayout::set(layout.interval, report, interval);
    }
    for (int i = 0; i < layout.threshold_count; i++) {
        UInt32 milli = 0;
        if (!report_everything) {
            switch (layout.thresholds[i].kind) {
                case HIDLightSensorLayout::LightPercent: milli = 5000; break;
                case HIDLightSensorLayout::LightLux:     milli = 500; break;
                case HIDLightSensorLayout::Color:        milli = 100; break;    // not used, so keep its noise out
                case HIDLightSensorLayout::Motion:       break;                 // not part of a light sensor
            }
        }
        HIDLightSensorLayout::setMilli(layout.thresholds[i].field, report, milli);
    }

    if (!ssh->sendCommand(SSH_TC_HID, SSH_TID_PRIMARY, SensorHub, SSH_CID_HID_SET_FEAT_REPORT, report, layout.feature_len, true))
        return false;
    thresholds_off = report_everything;
    return true;
}

void SurfaceSAMLightSensor::addKeys() {
    // type, valid when the lid is closed, features (none: the keyboard light is not macOS's), SIL
    const UInt8 sensor[4] = {7, 1, 0, 0};
    const UInt8 no_sensor[4] = {0, 0, 0, 0};
    SMCAmbientLightValue::Value empty;

    // sorted by name
    VirtualSMCAPI::addKey(KeyAL, vsmcPlugin.data, VirtualSMCAPI::valueWithUint16(0, &forceBits, SMC_KEY_ATTRIBUTE_READ | SMC_KEY_ATTRIBUTE_WRITE));
    VirtualSMCAPI::addKey(KeyALI0, vsmcPlugin.data, VirtualSMCAPI::valueWithData(
        sensor, sizeof(sensor), SmcKeyTypeAli, nullptr, SMC_KEY_ATTRIBUTE_CONST | SMC_KEY_ATTRIBUTE_READ));
    VirtualSMCAPI::addKey(KeyALI1, vsmcPlugin.data, VirtualSMCAPI::valueWithData(
        no_sensor, sizeof(no_sensor), SmcKeyTypeAli, nullptr, SMC_KEY_ATTRIBUTE_CONST | SMC_KEY_ATTRIBUTE_READ));
    VirtualSMCAPI::addKey(KeyALRV, vsmcPlugin.data, VirtualSMCAPI::valueWithUint16(1, nullptr, SMC_KEY_ATTRIBUTE_CONST | SMC_KEY_ATTRIBUTE_READ));
    VirtualSMCAPI::addKey(KeyALV0, vsmcPlugin.data, VirtualSMCAPI::valueWithData(
        reinterpret_cast<const SMC_DATA *>(&empty), sizeof(empty), SmcKeyTypeAlv, new SMCAmbientLightValue(&current_lux, &forceBits),
        SMC_KEY_ATTRIBUTE_READ | SMC_KEY_ATTRIBUTE_WRITE));
    VirtualSMCAPI::addKey(KeyALV1, vsmcPlugin.data, VirtualSMCAPI::valueWithData(
        reinterpret_cast<const SMC_DATA *>(&empty), sizeof(empty), SmcKeyTypeAlv, nullptr,
        SMC_KEY_ATTRIBUTE_READ | SMC_KEY_ATTRIBUTE_WRITE));
    VirtualSMCAPI::addKey(KeyMSLD, vsmcPlugin.data, VirtualSMCAPI::valueWithUint8(0));
}

void SurfaceSAMLightSensor::publishToMacOS() {
    if (vsmc_notifier)
        return;     // already done, this is a wake
    addKeys();
    vsmc_notifier = VirtualSMCAPI::registerHandler(vsmcNotificationHandler, this);
    if (!vsmc_notifier)
        LOG("Could not wait for VirtualSMC");
}

bool SurfaceSAMLightSensor::vsmcNotificationHandler(void *sensors, void *refCon, IOService *vsmc, IONotifier *notifier) {
    auto self = static_cast<SurfaceSAMLightSensor *>(sensors);
    if (!self || !vsmc || atomic_load_explicit(&self->plugin_submitted, memory_order_acquire))
        return false;

    IOReturn ret = vsmc->callPlatformFunction(VirtualSMCAPI::SubmitPlugin, true, sensors, &self->vsmcPlugin, nullptr, nullptr);
    if (ret != kIOReturnSuccess) {
        IOLog("SurfaceSAMLightSensor::Plugin submission failure %X\n", ret);
        return false;
    }
    atomic_store_explicit(&self->plugin_submitted, true, memory_order_release);

    // AppleSMCLMU matches on this name
    IOService *device = OSTypeAlloc(IOService);
    if (device && device->init()) {
        device->setName("ACPI0008");
        if (device->attach(self)) {
            self->als_device = device;
            device->registerService();
            IOLog("SurfaceSAMLightSensor::Light sensor published\n");
            return true;
        }
    }
    OSSafeReleaseNULL(device);
    return true;
}
