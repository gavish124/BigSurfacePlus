//
//  SurfaceButtonDriver.hpp
//  SurfaceButton
//
//  Created by Xavier on 22/03/2021.
//  Copyright © 2021 Xia Shangning. All rights reserved.
//

#include "SurfaceButtonDriver.hpp"

#define super IOService
OSDefineMetaClassAndStructors(SurfaceButtonDriver, IOService)

VoodooGPIO* SurfaceButtonDriver::getGPIOController() {
    VoodooGPIO* gpio_controller = NULL;

    // Wait for GPIO controller, up to 1 second
    OSDictionary* name_match = serviceMatching("VoodooGPIO");
    IOService* matched = waitForMatchingService(name_match, 1000000000);
    gpio_controller = OSDynamicCast(VoodooGPIO, matched);
    if (gpio_controller != NULL)
        DBG_LOG("Got GPIO Controller! %s", gpio_controller->getName());
    OSSafeReleaseNULL(name_match);
    OSSafeReleaseNULL(matched);

    return gpio_controller;
}

IOReturn SurfaceButtonDriver::parseButtonResources(VoodooACPIResourcesParser* parser1, VoodooACPIResourcesParser* parser2, VoodooACPIResourcesParser* parser3) {
    OSObject *result = nullptr;
    OSData *data = nullptr;
    if (acpi_device->evaluateObject("_CRS", &result) != kIOReturnSuccess ||
        !(data = OSDynamicCast(OSData, result))) {
        LOG("Could not find or evaluate _CRS method");
        OSSafeReleaseNULL(result);
        return kIOReturnNotFound;
    }

    // There are three GPIO buttons so the CRS function returns in total 6 resources, GpioInt & GpioIo for each
    UInt8 const* crs = reinterpret_cast<UInt8 const*>(data->getBytesNoCopy());
    unsigned int length = data->getLength();
    UInt32 offset =  parser1->parseACPIResources(crs, 0, length);
    offset = parser2->parseACPIResources(crs, offset, length);
    parser3->parseACPIResources(crs, offset, length);

    OSSafeReleaseNULL(data);

    return kIOReturnSuccess;
}

IOReturn SurfaceButtonDriver::getDeviceResources() {
    VoodooACPIResourcesParser parser1, parser2, parser3;
    
    parseButtonResources(&parser1, &parser2, &parser3);

    if (parser1.found_gpio_interrupts && parser2.found_gpio_interrupts && parser3.found_gpio_interrupts) {
        DBG_LOG("Found valid GPIO interrupts");

        // Power Button, Volume Up Button, Volume Down Button
        setProperty("powerBtnGPIOPin", parser1.gpio_interrupts.pin_number, 16);
        setProperty("powerBtnGPIOIRQ", parser1.gpio_interrupts.irq_type, 16);

        gpio_pin[POWER_BUTTON_IDX] = parser1.gpio_interrupts.pin_number;
        gpio_irq[POWER_BUTTON_IDX] = parser1.gpio_interrupts.irq_type;
        
        setProperty("volUpBtnGPIOPin", parser2.gpio_interrupts.pin_number, 16);
        setProperty("volUpBtnGPIOIRQ", parser2.gpio_interrupts.irq_type, 16);

        gpio_pin[VOLUME_UP_BUTTON_IDX] = parser2.gpio_interrupts.pin_number;
        gpio_irq[VOLUME_UP_BUTTON_IDX] = parser2.gpio_interrupts.irq_type;
        
        setProperty("volDownBtnGPIOPin", parser3.gpio_interrupts.pin_number, 16);
        setProperty("volDownBtnGPIOIRQ", parser3.gpio_interrupts.irq_type, 16);

        gpio_pin[VOLUME_DOWN_BUTTON_IDX] = parser3.gpio_interrupts.pin_number;
        gpio_irq[VOLUME_DOWN_BUTTON_IDX] = parser3.gpio_interrupts.irq_type;
        
        return kIOReturnSuccess;
    }else{
        LOG("GPIO interrupts missing!");
        return kIOReturnError;
    }
}

void SurfaceButtonDriver::powerInterruptOccured(IOInterruptEventSource* src, int intCount) {
    response(POWER_BUTTON_IDX, intCount % 2);
}

void SurfaceButtonDriver::volumeUpInterruptOccured(IOInterruptEventSource* src, int intCount) {
    if (!awake)
        return;
    stopInterrupt(VOLUME_DOWN_BUTTON_IDX);
    bool button_status = (intCount & 1) ? !btn_status[VOLUME_UP_BUTTON_IDX] : btn_status[VOLUME_UP_BUTTON_IDX];   // pin level always reads released on this device, toggle like the power button
    response(VOLUME_UP_BUTTON_IDX, button_status);
    startInterrupt(VOLUME_DOWN_BUTTON_IDX);
}

void SurfaceButtonDriver::volumeDownInterruptOccured(IOInterruptEventSource* src, int intCount) {
    if (!awake)
        return;
    stopInterrupt(VOLUME_UP_BUTTON_IDX);
    bool button_status = (intCount & 1) ? !btn_status[VOLUME_DOWN_BUTTON_IDX] : btn_status[VOLUME_DOWN_BUTTON_IDX];   // pin level always reads released on this device, toggle like the power button
    response(VOLUME_DOWN_BUTTON_IDX, button_status);
    startInterrupt(VOLUME_UP_BUTTON_IDX);
}

void SurfaceButtonDriver::response(int btn_idx, bool status) {
    if (btn_idx >= BTN_CNT)
        return;
    
    if (btn_idx == POWER_BUTTON_IDX) {
        // mannually maintain the power button status(pin status always return true)
        if (status)
            btn_status[btn_idx] = !btn_status[btn_idx];
    } else
        btn_status[btn_idx] = status;
    DBG_LOG("%s %s!", BTN_DESCRIPTION[btn_idx], btn_status[btn_idx]?"pressed":"released");
    button_device->simulateKeyboardEvent(BTN_CMD_PAGE[btn_idx], BTN_CMD[btn_idx], btn_status[btn_idx]);
}

IOService *SurfaceButtonDriver::probe(IOService *provider, SInt32 *score){
    if (!super::probe(provider, score))
        return nullptr;
    
    acpi_device = OSDynamicCast(IOACPIPlatformDevice, provider);
    if (!acpi_device)
        return nullptr;
    
    if (getDeviceResources() != kIOReturnSuccess) {
        LOG("Could not parse GPIO infos");
        return nullptr;
    }
    
    gpio_controller = getGPIOController();
    if (!gpio_controller) {
        LOG("Could not find GPIO controller, exiting");
        return nullptr;
    }
    // Give the GPIO controller some time to load
    IOSleep(100);
    
    LOG("Surface ACPI button device found!");
    
    return this;
}

bool SurfaceButtonDriver::start(IOService *provider) {
    if (!super::start(provider))
        return false;

    work_loop = IOWorkLoop::workLoop();
    if (!work_loop) {
        LOG("Could not get work loop");
        goto exit;
    }
    interrupt_source[POWER_BUTTON_IDX] = IOInterruptEventSource::interruptEventSource(this, OSMemberFunctionCast(IOInterruptEventAction, this, &SurfaceButtonDriver::powerInterruptOccured), this, POWER_BUTTON_IDX);
    interrupt_source[VOLUME_UP_BUTTON_IDX] = IOInterruptEventSource::interruptEventSource(this, OSMemberFunctionCast(IOInterruptEventAction, this, &SurfaceButtonDriver::volumeUpInterruptOccured), this, VOLUME_UP_BUTTON_IDX);
    interrupt_source[VOLUME_DOWN_BUTTON_IDX] = IOInterruptEventSource::interruptEventSource(this, OSMemberFunctionCast(IOInterruptEventAction, this, &SurfaceButtonDriver::volumeDownInterruptOccured), this, VOLUME_DOWN_BUTTON_IDX);
    if (!interrupt_source[POWER_BUTTON_IDX] || !interrupt_source[VOLUME_UP_BUTTON_IDX] || !interrupt_source[VOLUME_DOWN_BUTTON_IDX]) {
        LOG("Could not create interrupt event source");
        goto exit;
    }
    work_loop->addEventSource(interrupt_source[POWER_BUTTON_IDX]);
    work_loop->addEventSource(interrupt_source[VOLUME_UP_BUTTON_IDX]);
    work_loop->addEventSource(interrupt_source[VOLUME_DOWN_BUTTON_IDX]);

    check_timer = IOTimerEventSource::timerEventSource(this, OSMemberFunctionCast(IOTimerEventSource::Action, this, &SurfaceButtonDriver::checkInterrupts));
    if (!check_timer || work_loop->addEventSource(check_timer) != kIOReturnSuccess) {
        LOG("Could not create the button check timer");
        goto exit;
    }
    
    button_device = OSTypeAlloc(SurfaceButtonDevice);
    if (!button_device || !button_device->init() || !button_device->attach(this) || !button_device->start(this)) {
        LOG("Failed to init and start Surface Button HID Device!");
        goto exit;
    }
    
    PMinit();
    acpi_device->joinPMtree(this);
    registerPowerDriver(this, myIOPMPowerStates, kIOPMNumberPowerStates);
    
    return true;
exit:
    releaseResources();
    return false;
}

void SurfaceButtonDriver::stop(IOService *provider) {
    PMstop();
    releaseResources();
    super::stop(provider);
}

IOReturn SurfaceButtonDriver::setPowerState(unsigned long whichState, IOService *whatDevice) {
    if (whatDevice != this)
        return kIOReturnInvalid;
    if (whichState == 0) {
        if (awake) {
            check_timer->cancelTimeout();
            stopInterrupt(POWER_BUTTON_IDX);
            stopInterrupt(VOLUME_UP_BUTTON_IDX);
            stopInterrupt(VOLUME_DOWN_BUTTON_IDX);
            DBG_LOG("Going to sleep");
            awake = false;
        }
    } else {
        if (!awake) {
            awake = true;
            IOSleep(100);   // Wait for SSH to notify d0-entry and display-on
            startInterrupt(POWER_BUTTON_IDX);
            startInterrupt(VOLUME_UP_BUTTON_IDX);
            startInterrupt(VOLUME_DOWN_BUTTON_IDX);
            check_timer->setTimeoutMS(BTN_CHECK_MS);
            DBG_LOG("Woke up");
        }
    }
    return kIOPMAckImplied;
}

IOReturn SurfaceButtonDriver::enableInterrupt(int source) {
    return gpio_controller->enableInterrupt(gpio_pin[source]);
}

IOReturn SurfaceButtonDriver::disableInterrupt(int source) {
    return gpio_controller->disableInterrupt(gpio_pin[source]);
}

IOReturn SurfaceButtonDriver::getInterruptType(int source, int* interrupt_type) {
    return gpio_controller->getInterruptType(gpio_pin[source], interrupt_type);
}

IOReturn SurfaceButtonDriver::registerInterrupt(int source, OSObject *target, IOInterruptAction handler, void *refcon) {
    gpio_controller->setInterruptTypeForPin(gpio_pin[source], gpio_irq[source]);
    return gpio_controller->registerInterrupt(gpio_pin[source], target, handler, refcon);
}

IOReturn SurfaceButtonDriver::unregisterInterrupt(int source) {
    return gpio_controller->unregisterInterrupt(gpio_pin[source]);
}

void SurfaceButtonDriver::startInterrupt(int source) {
    if (is_interrupt_started[source])
        return;

    interrupt_source[source]->enable();
    is_interrupt_started[source] = true;
}

void SurfaceButtonDriver::stopInterrupt(int source) {
    if (!is_interrupt_started[source])
        return;

    interrupt_source[source]->disable();
    is_interrupt_started[source] = false;
}

// Runs on the work loop, like the button handlers.
void SurfaceButtonDriver::checkInterrupts(IOTimerEventSource* timer) {
    if (!awake)
        return;

    bool confirm = false;
    for (int i = 0; i < BTN_CNT; i++) {
        if (!is_interrupt_started[i])
            continue;

        UInt32 faults = gpio_controller->checkInterrupt(gpio_pin[i]) & ~fault_ignored[i];
        UInt32 lasting = faults & fault_seen[i];
        fault_seen[i] = faults;
        if (!lasting) {
            confirm |= faults != 0;     // a button may just be in use, look again
            continue;
        }

        gpio_controller->repairInterrupt(gpio_pin[i], lasting);
        // An undelivered press shows up again until its handler has run, the others are gone at once
        fault_ignored[i] |= gpio_controller->checkInterrupt(gpio_pin[i]) & lasting & ~VoodooGPIO::kPinUndelivered;
        fault_seen[i] = 0;

        // Its release may have been lost, do not leave it pressed
        if (lasting != VoodooGPIO::kPinUndelivered && btn_status[i]) {
            btn_status[i] = false;
            button_device->simulateKeyboardEvent(BTN_CMD_PAGE[i], BTN_CMD[i], false);
        }
    }
    timer->setTimeoutMS(confirm ? BTN_CONFIRM_MS : BTN_CHECK_MS);
}

void SurfaceButtonDriver::releaseResources() {
    if (check_timer) {
        check_timer->cancelTimeout();
        work_loop->removeEventSource(check_timer);
        OSSafeReleaseNULL(check_timer);
    }
    if (interrupt_source[POWER_BUTTON_IDX]) {
        stopInterrupt(POWER_BUTTON_IDX);
        work_loop->removeEventSource(interrupt_source[POWER_BUTTON_IDX]);
        OSSafeReleaseNULL(interrupt_source[POWER_BUTTON_IDX]);
    }
    if (interrupt_source[VOLUME_UP_BUTTON_IDX]) {
        stopInterrupt(VOLUME_UP_BUTTON_IDX);
        work_loop->removeEventSource(interrupt_source[VOLUME_UP_BUTTON_IDX]);
        OSSafeReleaseNULL(interrupt_source[VOLUME_UP_BUTTON_IDX]);
    }
    if (interrupt_source[VOLUME_DOWN_BUTTON_IDX]) {
        stopInterrupt(VOLUME_DOWN_BUTTON_IDX);
        work_loop->removeEventSource(interrupt_source[VOLUME_DOWN_BUTTON_IDX]);
        OSSafeReleaseNULL(interrupt_source[VOLUME_DOWN_BUTTON_IDX]);
    }
    OSSafeReleaseNULL(work_loop);
    
    OSSafeReleaseNULL(button_device);
}
