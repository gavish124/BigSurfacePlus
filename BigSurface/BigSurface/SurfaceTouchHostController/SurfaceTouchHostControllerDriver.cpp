//
//  SurfaceTouchHostControllerDriver.cpp
//  BigSurface
//
//  See the header. Sequence and register names follow quo/ithc-linux (public domain / CC0).
//

#include <IOKit/IOMessage.h>
#include <pexpert/pexpert.h>

#include "SurfaceTouchHostControllerDevice.hpp"
#include "SurfaceTouchHostControllerDriver.hpp"
#include "SurfaceTouchHostControllerUserClient.hpp"

#define super IOService
OSDefineMetaClassAndStructors(SurfaceTouchHostControllerDriver, IOService)

// Registers
#define THC_LTR_CONFIG          0x0014
#define THC_CONTROL             0x1008
#define THC_SPI_CONFIG          0x1010
#define THC_ERROR_CONTROL       0x1020
#define THC_ERROR_STATUS        0x1024
#define THC_ERROR_FLAGS         0x1028
#define THC_CMD_CONTROL         0x1040
#define THC_CMD_CODE            0x1041
#define THC_CMD_SIZE            0x1042
#define THC_CMD_STATUS          0x1044
#define THC_CMD_OFFSET          0x1048
#define THC_CMD_DATA            0x104c
#define THC_TX_CONTROL          0x1098
#define THC_TX_STATUS           0x109c
#define THC_TX_ADDR             0x1090
#define THC_TX_NUM_REGIONS      0x109b
#define THC_IRQ_CAUSE           0x10bc
#define THC_RX_CONTROL(c)       (0x110c + 0x100 * (c))
#define THC_RX_STATUS(c)        (0x1110 + 0x100 * (c))
#define THC_RX_ADDR(c)          (0x1100 + 0x100 * (c))
#define THC_RX_NUM_BUFFERS(c)   (0x1108 + 0x100 * (c))
#define THC_RX_NUM_REGIONS(c)   (0x1109 + 0x100 * (c))
#define THC_RX_HEAD(c)          (0x110d + 0x100 * (c))
#define THC_RX_TAIL(c)          (0x110e + 0x100 * (c))
#define THC_RX_CONTROL2(c)      (0x110f + 0x100 * (c))
#define THC_RX_INIT(c)          (0x1128 + 0x100 * (c))

#define CONTROL_QUIESCE         (1u << 1)
#define CONTROL_IS_QUIESCED     (1u << 2)
#define CONTROL_NRESET          (1u << 3)
#define CONTROL_READY           (1u << 29)
#define CMD_CONTROL_SEND        (1u << 0)
#define CMD_CONTROL_IRQ         (1u << 1)
#define CMD_STATUS_DONE         (1u << 0)
#define CMD_STATUS_ERROR        (1u << 1)
#define CMD_STATUS_BUSY         (1u << 3)
#define CMD_READ                4
#define CMD_WRITE               6
#define RX_STATUS_READY         (1u << 4)
#define PCI_COMMAND_INTX_OFF    0x0400

#define RX                      1           // the touch data channel
#define RX_CONTROL_ENABLE       (1u << 0)
#define RX_CONTROL_IRQ_ERROR    (1u << 3)
#define RX_CONTROL_IRQ_DATA     (1u << 5)
#define RX_CONTROL2_RESET       (1u << 7)
#define RX_WRAP                 0x80
#define RX_STATUS_ERROR         (1u << 3)
#define RX_STATUS_DATA          (1u << 5)
#define RX_STATUS_ENABLED       (1u << 8)
#define TX_CONTROL_SEND         (1u << 0)
#define TX_STATUS_DONE          (1u << 0)
#define REGION_SIZE_MASK        0xffffffu
#define REGION_END              0x1000000u

#define MSG_INPUT_REPORT        3
#define MSG_FEATURE_REPORT      4
#define MSG_REPORT_DESCRIPTOR   5
#define MSG_RESET               7
#define SEND_SET_FEATURE        3
#define SEND_GET_FEATURE        4
#define SEND_GET_DESCRIPTOR     7
#define MODE_REPORT             5           // feature report: 0 = single touch, 1 = raw data
#define MSG_HEADER_SIZE         64

#define TOUCH_CFG_OFFSET        0x0c
#define DEVICE_ID_TIC           0x43495424  // "$TIC"

#define LTR_TOGGLE              (1u << 1)
#define LTR_APPLY               (1u << 3)
#define LTR_STATUS_ACTIVE       (1u << 30)

#define BOOT_DELAY_MS           3000
#define RETRY_DELAY_MS          2000
#define MAX_ATTEMPTS            5
#define STABLE_AFTER_MS         60000       // forget earlier failed attempts
#define POLL_MS                 5
#define POLL_IDLE_MS            20
#define CHECK_MS                250         // with interrupts: only for lost lifts and link power
#define CHECK_IDLE_MS           2000        // with interrupts: catch a missed interrupt
#define IDLE_AFTER_MS           1000        // then allow deeper CPU idle states
#define LOST_LIFT_MS            1500        // no report for this long while touching: lift the finger
#define LOST_PEN_MS             500

static const UInt8 guid_hidspi[16] = {0x36,0xc4,0x2a,0x6e, 0xcf,0x0f, 0xaf,0x41, 0xa2,0x65,0xb3,0x2a,0x22,0x0d,0xcf,0xab};

bool SurfaceTouchHostControllerDriver::start(IOService *provider) {
    pci = OSDynamicCast(IOPCIDevice, provider);
    if (!pci || !super::start(provider))
        return false;

    lock = IOLockAlloc();
    work_loop = IOWorkLoop::workLoop();
    control_loop = IOWorkLoop::workLoop();
    if (lock && work_loop && control_loop) {
        timer = IOTimerEventSource::timerEventSource(this, OSMemberFunctionCast(IOTimerEventSource::Action, this, &SurfaceTouchHostControllerDriver::tick));
        control_timer = IOTimerEventSource::timerEventSource(this, OSMemberFunctionCast(IOTimerEventSource::Action, this, &SurfaceTouchHostControllerDriver::control));
    }
    if (!timer || !control_timer ||
        work_loop->addEventSource(timer) != kIOReturnSuccess ||
        control_loop->addEventSource(control_timer) != kIOReturnSuccess) {
        LOG("Could not create work loops!");
        releaseResources();
        super::stop(provider);
        return false;
    }
    clock_get_uptime(&epoch);
    setProperty("TouchOn", false);
    setProperty("IOUserClientClass", "SurfaceTouchHostControllerUserClient");

    PMinit();
    pci->joinPMtree(this);
    registerPowerDriver(this, myIOPMPowerStates, kIOPMNumberPowerStates);
    registerService();

    int off = 0;
    touch_wanted = !PE_parse_boot_argn("-bstouchoff", &off, sizeof(off));
    if (touch_wanted)
        control_timer->setTimeoutMS(BOOT_DELAY_MS);
    return true;
}

void SurfaceTouchHostControllerDriver::releaseResources() {
    if (control_timer) {
        control_timer->cancelTimeout();
        control_loop->removeEventSource(control_timer);
        OSSafeReleaseNULL(control_timer);
    }
    if (interrupt) {
        interrupt->disable();
        work_loop->removeEventSource(interrupt);
        OSSafeReleaseNULL(interrupt);
    }
    if (timer) {
        timer->cancelTimeout();
        work_loop->removeEventSource(timer);
        OSSafeReleaseNULL(timer);
    }
    OSSafeReleaseNULL(control_loop);
    OSSafeReleaseNULL(work_loop);
    OSSafeReleaseNULL(map);
    regs = nullptr;
    if (lock) {
        IOLockFree(lock);
        lock = nullptr;
    }
}

void SurfaceTouchHostControllerDriver::stop(IOService *provider) {
    IOLockLock(lock);
    touch_wanted = false;
    stopTouch();
    IOLockUnlock(lock);
    if (touch_device) {
        touch_device->terminate(kIOServiceRequired | kIOServiceSynchronous);
        OSSafeReleaseNULL(touch_device);
    }
    PMstop();
    releaseResources();
    super::stop(provider);
}

IOWorkLoop *SurfaceTouchHostControllerDriver::getWorkLoop() const {
    return work_loop;
}

IOReturn SurfaceTouchHostControllerDriver::setPowerState(unsigned long state, IOService *device) {
    if (device != this)
        return kIOReturnInvalid;
    IOLockLock(lock);
    if (state == kIOPMPowerOff) {
        awake = false;
        stopTouch();
    } else if (!awake) {
        awake = true;
        attempts = 0;
        if (touch_wanted)
            control_timer->setTimeoutMS(1);
    }
    IOLockUnlock(lock);
    return kIOPMAckImplied;
}

void SurfaceTouchHostControllerDriver::systemWillShutdown(IOOptionBits specifier) {
    if (specifier == kIOMessageSystemWillPowerOff || specifier == kIOMessageSystemWillRestart) {
        // The controller must not write to memory once this kernel is gone.
        IOLockLock(lock);
        touch_wanted = false;
        stopTouch();
        IOLockUnlock(lock);
    }
    super::systemWillShutdown(specifier);
}

IOReturn SurfaceTouchHostControllerDriver::fail(const char *why, UInt32 value) {
    char text[128];
    snprintf(text, sizeof(text), "%s (0x%08x)", why, value);
    setProperty("TouchError", text);
    LOG("%s", text);
    return kIOReturnError;
}

bool SurfaceTouchHostControllerDriver::wait32(UInt32 off, UInt32 mask, UInt32 v, UInt32 timeout_ms) {
    for (UInt32 i = 0; i <= timeout_ms; i++) {
        if ((rd32(off) & mask) == v)
            return true;
        IOSleep(1);
    }
    return false;
}

UInt32 SurfaceTouchHostControllerDriver::elapsedMs() {
    UInt64 now, ns;
    clock_get_uptime(&now);
    absolutetime_to_nanoseconds(now - epoch, &ns);
    return (UInt32)(ns / 1000000);
}

#pragma mark - Controller

// Newer touch devices use HID over SPI and describe it with an ACPI _DSM. Not supported here.
bool SurfaceTouchHostControllerDriver::usesQuickSPI() {
    IOACPIPlatformDevice *acpi = OSDynamicCast(IOACPIPlatformDevice, pci->getProperty("acpi-device"));
    if (!acpi)
        return false;
    OSObject *result = nullptr;
    OSObject *params[4] = {
        OSData::withBytes(guid_hidspi, sizeof(guid_hidspi)),
        OSNumber::withNumber(2ULL, 32),
        OSNumber::withNumber(0ULL, 32),
        OSArray::withCapacity(1)
    };
    bool found = false;
    if (params[0] && params[1] && params[2] && params[3] &&
        acpi->evaluateObject("_DSM", &result, params, 4) == kIOReturnSuccess) {
        if (OSData *d = OSDynamicCast(OSData, result))
            found = d->getLength() && (*static_cast<const UInt8 *>(d->getBytesNoCopy()) & 1);
        else if (OSNumber *n = OSDynamicCast(OSNumber, result))
            found = n->unsigned32BitValue() & 1;
    }
    for (int i = 0; i < 4; i++)
        OSSafeReleaseNULL(params[i]);
    OSSafeReleaseNULL(result);
    return found;
}

void SurfaceTouchHostControllerDriver::quiesce() {
    bits32(THC_CONTROL, CONTROL_QUIESCE, CONTROL_QUIESCE);
    if (!wait32(THC_CONTROL, CONTROL_IS_QUIESCED, CONTROL_IS_QUIESCED))
        LOG("controller did not report quiesced");
    bits32(THC_CONTROL, CONTROL_NRESET, 0);
    // stop transfers and mask every interrupt source
    wr32(THC_ERROR_CONTROL, 0);
    bits8(THC_CMD_CONTROL, CMD_CONTROL_SEND | CMD_CONTROL_IRQ, 0);
    bits8(THC_TX_CONTROL, 0x09, 0);
    bits8(THC_RX_CONTROL(0), 0x3b, 0);
    bits8(THC_RX_CONTROL(1), 0x3b, 0);
    // clear what is pending
    wr32(THC_ERROR_FLAGS, 0xffffffff);
    wr32(THC_ERROR_STATUS, (1u << 28) | (1u << 30));
    wr32(THC_CMD_STATUS, CMD_STATUS_DONE | CMD_STATUS_ERROR);
    wr32(THC_RX_STATUS(0), 0x38);
    wr32(THC_RX_STATUS(1), 0x38);
    wr32(THC_TX_STATUS, 0x7);
}

void SurfaceTouchHostControllerDriver::setSPIConfig(UInt32 clkdiv, bool div8, UInt32 read_mode, UInt32 write_mode) {
    bits32(THC_SPI_CONFIG, (3u << 2) | (7u << 4) | (3u << 18) | (7u << 20) | (1u << 23),
           (read_mode << 2) | (clkdiv << 4) | (write_mode << 18) | (clkdiv << 20) | (div8 ? 1u << 23 : 0));
}

IOReturn SurfaceTouchHostControllerDriver::spiCommand(UInt8 code, UInt32 offset, UInt32 size, UInt32 *data) {
    if (size > THC_CONFIG_WORDS * 4)
        return fail("command too long", size);
    if (!wait32(THC_CMD_STATUS, CMD_STATUS_BUSY, 0))
        return fail("command unit busy", rd32(THC_CMD_STATUS));
    wr32(THC_CMD_STATUS, CMD_STATUS_DONE | CMD_STATUS_ERROR);
    wr8(THC_CMD_CODE, code);
    *reinterpret_cast<volatile UInt16 *>(regs + THC_CMD_SIZE) = (UInt16)size;
    wr32(THC_CMD_OFFSET, offset);
    UInt32 words = (size + 3) / 4;
    for (UInt32 i = 0; i < words; i++)
        wr32(THC_CMD_DATA + 4 * i, data[i]);
    bits8(THC_CMD_CONTROL, CMD_CONTROL_SEND, CMD_CONTROL_SEND);
    if (!wait32(THC_CMD_STATUS, CMD_STATUS_BUSY, 0))
        return fail("command did not finish", rd32(THC_CMD_STATUS));
    UInt32 status = rd32(THC_CMD_STATUS);
    if ((status & (CMD_STATUS_DONE | CMD_STATUS_ERROR)) != CMD_STATUS_DONE)
        return fail("command failed", status);
    UInt16 got = *reinterpret_cast<volatile UInt16 *>(regs + THC_CMD_SIZE);
    if (got != size)
        return fail("wrong answer size", got);
    for (UInt32 i = 0; i < words; i++)
        data[i] = rd32(THC_CMD_DATA + 4 * i);
    wr32(THC_CMD_STATUS, CMD_STATUS_DONE | CMD_STATUS_ERROR);
    return kIOReturnSuccess;
}

IOReturn SurfaceTouchHostControllerDriver::wakeController() {
    IOByteCount pm = 0;
    if (pci->extendedFindPCICapability(kIOPCIPowerManagementCapability, &pm) && pm) {
        UInt16 pmcsr = pci->configRead16(pm + 4);
        if (pmcsr & 3) {        // not in D0
            pci->configWrite16(pm + 4, pmcsr & ~3);
            IOSleep(20);
        }
    }
    pci->configWrite16(kIOPCIConfigCommand, pci->configRead16(kIOPCIConfigCommand) | PCI_COMMAND_INTX_OFF);
    pci->setBusMasterEnable(false);
    pci->setMemoryEnable(true);
    if (!map) {
        map = pci->mapDeviceMemoryWithIndex(0);
        if (!map || map->getLength() < 0x1300) {
            OSSafeReleaseNULL(map);
            return fail("could not map registers", 0);
        }
        regs = reinterpret_cast<volatile UInt8 *>(map->getVirtualAddress());
    }
    UInt32 control = rd32(THC_CONTROL);
    if (control == 0xffffffff)
        return fail("controller is powered off", control);
    quiesce();
    if (!wait32(THC_CONTROL, CONTROL_READY, CONTROL_READY))
        return fail("controller not ready", rd32(THC_CONTROL));
    if (control & CONTROL_NRESET)
        IOSleep(100);           // it was running, let it shut down
    // Latency tolerance, ithc defaults: active 50 us = 48 * 32^2 ns, idle 100 ms = 95 * 32^4 ns
    wr32(THC_LTR_CONFIG, (1u << 0) | (1u << 2) | LTR_APPLY | (4u << 4) | (95u << 7) | (2u << 17) | (48u << 20));
    return kIOReturnSuccess;
}

IOReturn SurfaceTouchHostControllerDriver::readDeviceConfig() {
    setSPIConfig(2, true, 0, 0);
    bits32(THC_RX_INIT(0), (1u << 31) | (1u << 5), (1u << 31) | (1u << 5));
    bits32(THC_CONTROL, CONTROL_QUIESCE, 0);
    if (!wait32(THC_CONTROL, CONTROL_IS_QUIESCED, 0))
        return fail("controller stayed quiesced", rd32(THC_CONTROL));

    bool up = false;
    for (int i = 0; i < 3 && !up; i++) {
        if (i) {
            bits32(THC_CONTROL, CONTROL_NRESET, 0);
            IOSleep(1000);
        }
        bits32(THC_CONTROL, CONTROL_NRESET, CONTROL_NRESET);
        up = wait32(THC_IRQ_CAUSE, 0xf, 2);
    }
    if (!up)
        return fail("touch device did not come out of reset", rd32(THC_IRQ_CAUSE));
    if (!wait32(THC_RX_STATUS(0), RX_STATUS_READY, RX_STATUS_READY))
        LOG("ready flag not set, trying anyway");

    UInt32 buf[THC_CONFIG_WORDS];
    for (int i = 0; i < 10; i++) {
        bzero(buf, sizeof(buf));
        IOReturn ret = spiCommand(CMD_READ, 0, sizeof(buf), buf);
        if (ret != kIOReturnSuccess)
            return ret;
        if (buf[5] == DEVICE_ID_TIC) {
            memcpy(devcfg, buf, sizeof(devcfg));
            return kIOReturnSuccess;
        }
        IOSleep(100);
    }
    return fail("unknown device id", buf[5]);
}

IOReturn SurfaceTouchHostControllerDriver::setDeviceEnabled(bool enable) {
    UInt32 v = (devcfg[3] & ~0x3fu) | (1u << 2) | (enable ? (1u << 0) | (3u << 3) : 0);
    return spiCommand(CMD_WRITE, TOUCH_CFG_OFFSET, sizeof(v), &v);
}

#pragma mark - Memory

bool SurfaceTouchHostControllerDriver::allocBuffer(THCBuffer *b, UInt32 size) {
    bzero(b, sizeof(*b));
    b->mem = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task,
        kIODirectionInOut | kIOMemoryPhysicallyContiguous, size, 0xfffff000ULL);
    if (!b->mem)
        return false;
    b->va = static_cast<UInt8 *>(b->mem->getBytesNoCopy());
    bzero(b->va, size);
    IOMapper *mapper = IOMapper::copyMapperForDevice(pci);
    b->cmd = IODMACommand::withSpecification(kIODMACommandOutputHost64, 64, 0, IODMACommand::kMapped, 0, THC_PAGE, mapper);
    OSSafeReleaseNULL(mapper);
    if (!b->cmd || b->cmd->setMemoryDescriptor(b->mem) != kIOReturnSuccess) {
        OSSafeReleaseNULL(b->cmd);
        freeBuffer(b);
        return false;
    }
    IODMACommand::Segment64 seg;
    UInt64 offset = 0;
    UInt32 count = 1;
    // One segment covering the whole buffer, page aligned, or nothing at all.
    if (b->cmd->gen64IOVMSegments(&offset, &seg, &count) != kIOReturnSuccess || count != 1 ||
        seg.fLength < size || (seg.fIOVMAddr & (THC_PAGE - 1))) {
        freeBuffer(b);
        return false;
    }
    b->bus = seg.fIOVMAddr;
    b->size = size;
    return true;
}

void SurfaceTouchHostControllerDriver::freeBuffer(THCBuffer *b) {
    if (b->cmd) {
        b->cmd->clearMemoryDescriptor();
        OSSafeReleaseNULL(b->cmd);
    }
    OSSafeReleaseNULL(b->mem);
    bzero(b, sizeof(*b));
}

void SurfaceTouchHostControllerDriver::giveBuffer(UInt32 idx) {
    THCRegion *r = reinterpret_cast<THCRegion *>(rx_table.va) + idx * rx_pages;
    for (UInt32 i = 0; i < rx_pages; i++) {
        r[i].addr = (rx_data[idx].bus + i * THC_PAGE) >> 10;
        r[i].size = THC_PAGE | (i == rx_pages - 1 ? REGION_END : 0);
    }
    __sync_synchronize();
}

IOReturn SurfaceTouchHostControllerDriver::setupDMA() {
    UInt32 max_rx = ((devcfg[2] & 0x3fff) + 1) << 6;
    rx_pages = (max_rx + THC_PAGE - 1) / THC_PAGE;
    if (rx_pages > THC_MAX_RX_PAGES)
        return fail("touch data larger than expected", max_rx);

    if (!allocBuffer(&rx_table, THC_PAGE) || !allocBuffer(&tx_table, THC_PAGE) || !allocBuffer(&tx_data, THC_PAGE))
        return fail("no memory for tables", 0);
    for (UInt32 i = 0; i < THC_RX_BUFFERS; i++)
        if (!allocBuffer(&rx_data[i], rx_pages * THC_PAGE))
            return fail("no memory for touch data", i);

    rx_count = 0;
    wr8(THC_RX_CONTROL2(RX), RX_CONTROL2_RESET);
    wr32(THC_RX_ADDR(RX), (UInt32)rx_table.bus);
    wr32(THC_RX_ADDR(RX) + 4, (UInt32)(rx_table.bus >> 32));
    wr8(THC_RX_NUM_BUFFERS(RX), THC_RX_BUFFERS - 1);
    wr8(THC_RX_NUM_REGIONS(RX), (UInt8)(rx_pages - 1));
    UInt8 head = rd8(THC_RX_HEAD(RX));
    if (head)
        return fail("receive ring did not reset", head);
    for (UInt32 i = 0; i < THC_RX_BUFFERS; i++)
        giveBuffer(i);
    wr8(THC_RX_TAIL(RX), RX_WRAP);

    wr32(THC_TX_ADDR, (UInt32)tx_table.bus);
    wr32(THC_TX_ADDR + 4, (UInt32)(tx_table.bus >> 32));
    wr8(THC_TX_NUM_REGIONS, 0);
    return kIOReturnSuccess;
}

void SurfaceTouchHostControllerDriver::teardownDMA() {
    quiesce();
    if (!wait32(THC_RX_STATUS(RX), RX_STATUS_ENABLED, 0))
        LOG("receive channel did not report stopped");
    pci->setBusMasterEnable(false);
    IOSleep(20);
    bool off = !(pci->configRead16(kIOPCIConfigCommand) & kIOPCICommandBusMaster);
    wr32(THC_RX_ADDR(RX), 0);
    wr32(THC_RX_ADDR(RX) + 4, 0);
    wr8(THC_RX_NUM_BUFFERS(RX), 0);
    wr8(THC_RX_NUM_REGIONS(RX), 0);
    wr32(THC_TX_ADDR, 0);
    wr32(THC_TX_ADDR + 4, 0);
    if (!off) {
        // Leak the buffers rather than free memory the device could still write to.
        LOG("bus mastering still on, keeping buffers");
        bzero(&rx_table, sizeof(rx_table));
        bzero(&tx_table, sizeof(tx_table));
        bzero(&tx_data, sizeof(tx_data));
        bzero(rx_data, sizeof(rx_data));
        return;
    }
    freeBuffer(&rx_table);
    freeBuffer(&tx_table);
    freeBuffer(&tx_data);
    for (UInt32 i = 0; i < THC_RX_BUFFERS; i++)
        freeBuffer(&rx_data[i]);
}

// Creates the MSI source once. Without one the driver polls.
void SurfaceTouchHostControllerDriver::setupInterrupt() {
    if (interrupt)
        return;
    int type = 0;
    for (int i = 0; pci->getInterruptType(i, &type) == kIOReturnSuccess; i++) {
        if (!(type & kIOInterruptTypePCIMessaged))
            continue;
        interrupt = IOInterruptEventSource::interruptEventSource(this, OSMemberFunctionCast(IOInterruptEventAction, this, &SurfaceTouchHostControllerDriver::interruptOccurred), pci, i);
        if (interrupt && work_loop->addEventSource(interrupt) != kIOReturnSuccess)
            OSSafeReleaseNULL(interrupt);
        break;
    }
    if (!interrupt)
        LOG("No message interrupt, polling instead");
}

#pragma mark - Data

// Enables the touch device and starts receiving. On failure the caller tears down.
IOReturn SurfaceTouchHostControllerDriver::openStream() {
    have_descriptor = reset_requested = false;
    irq_count = 0;
    UInt32 spi = devcfg[6], clkdiv = (spi >> 1) & 7;
    if (!clkdiv)
        return fail("invalid SPI speed in device config", spi);
    setSPIConfig(clkdiv, (spi & (1u << 4)) != 0, (spi & (1u << 7)) ? 2 : (spi & (1u << 6)) ? 1 : 0, 0);
    IOReturn ret = setDeviceEnabled(true);
    if (ret != kIOReturnSuccess)
        return ret;
    ret = setupDMA();
    if (ret != kIOReturnSuccess)
        return ret;
    pci->setBusMasterEnable(true);
    setupInterrupt();
    if (interrupt)
        interrupt->enable();
    bits8(THC_RX_CONTROL(RX), RX_CONTROL_ENABLE | RX_CONTROL_IRQ_ERROR | RX_CONTROL_IRQ_DATA,
          RX_CONTROL_ENABLE | RX_CONTROL_IRQ_ERROR | RX_CONTROL_IRQ_DATA);
    if (!wait32(THC_RX_STATUS(RX), RX_STATUS_ENABLED, RX_STATUS_ENABLED))
        return fail("receive channel did not start", rd32(THC_RX_STATUS(RX)));
    return kIOReturnSuccess;
}

// Called with the lock held, so messages do not overlap.
IOReturn SurfaceTouchHostControllerDriver::sendMessage(UInt32 code, const void *data, UInt32 size) {
    UInt32 padded = (size + 3) & ~3u;
    if (!tx_data.va || 8 + padded > tx_data.size)
        return fail("cannot send message", size);
    bzero(tx_data.va, 8 + padded);
    reinterpret_cast<UInt32 *>(tx_data.va)[0] = code;
    reinterpret_cast<UInt32 *>(tx_data.va)[1] = size;
    memcpy(tx_data.va + 8, data, size);
    THCRegion *r = reinterpret_cast<THCRegion *>(tx_table.va);
    r->addr = tx_data.bus >> 10;
    r->size = (8 + padded) | REGION_END;
    __sync_synchronize();
    bits8(THC_TX_CONTROL, TX_CONTROL_SEND, TX_CONTROL_SEND);
    for (int i = 0; rd8(THC_TX_CONTROL) & TX_CONTROL_SEND; i++) {
        if (i >= 1000)
            return fail("message was not sent", rd32(THC_TX_STATUS));
        IOSleep(1);
    }
    wr32(THC_TX_STATUS, TX_STATUS_DONE);
    return kIOReturnSuccess;
}

// The device answers with its report descriptor. We know the reports already, but asking is
// part of the startup, and the answer shows that both directions and the interrupt work.
IOReturn SurfaceTouchHostControllerDriver::requestReportDescriptor() {
    const UInt64 zero = 0;
    for (int attempt = 0; attempt < 6; attempt++) {
        IOReturn ret = sendMessage(SEND_GET_DESCRIPTOR, &zero, sizeof(zero));
        if (ret != kIOReturnSuccess)
            return ret;
        for (int t = 0; t < 200 / POLL_MS; t++) {
            IOSleep(POLL_MS);
            receive();          // reports are not delivered yet, and interrupts only counted
            if (have_descriptor) {
                IOSleep(POLL_MS);
                use_interrupt = irq_count > 0;
                return kIOReturnSuccess;
            }
        }
    }
    return fail("touch device did not answer", rx_count);
}

void SurfaceTouchHostControllerDriver::handleMessage(const UInt8 *msg, UInt32 len) {
    const UInt32 *hdr = reinterpret_cast<const UInt32 *>(msg);
    if (len < MSG_HEADER_SIZE || hdr[1] > len - MSG_HEADER_SIZE) {
        LOG("invalid message, length %u", len);
        return;
    }
    const UInt8 *data = msg + MSG_HEADER_SIZE;
    UInt32 size = hdr[1];
    switch (hdr[0]) {
        case MSG_REPORT_DESCRIPTOR:
            have_descriptor = true;
            break;
        case MSG_INPUT_REPORT:
            if (!streaming)
                break;
            last_report_ms = elapsedMs();
            if (link_idle) {
                link_idle = false;
                timer->setTimeoutMS(use_interrupt ? CHECK_MS : POLL_MS);
            }
            if (multitouch && client && size)
                client->enqueueReport(data, size);
            else if (size >= 6 && data[0] == THC_HID_TOUCH_REPORT)
                deliverTouch(data[1] & 1, (UInt16)(data[2] | (data[3] << 8)), (UInt16)(data[4] | (data[5] << 8)));
            break;
        case MSG_FEATURE_REPORT:
            if (size && feature_id && !feature_ready) {
                feature_size = size < sizeof(feature) ? size : (UInt32)sizeof(feature);
                memcpy(feature, data, feature_size);
                __sync_synchronize();
                feature_ready = true;
            }
            break;
        case MSG_RESET:
            // The device wants to be initialized again. That takes a while, so not here.
            if (!reset_requested) {
                reset_requested = true;
                LOG("touch device asked for a reset");
                if (streaming)
                    control_timer->setTimeoutMS(1);
            }
            break;
        default:
            break;
    }
}

void SurfaceTouchHostControllerDriver::receive() {
    UInt32 err = rd32(THC_ERROR_FLAGS);
    if (err) {
        wr32(THC_ERROR_FLAGS, err);
        LOG("controller error flags 0x%08x", err);
    }
    // Clear first: data that arrives from here on raises the interrupt again.
    wr32(THC_RX_STATUS(RX), RX_STATUS_ERROR | RX_STATUS_READY | RX_STATUS_DATA);

    UInt8 head = rd8(THC_RX_HEAD(RX));
    // At most one full ring per call, whatever the controller reports.
    for (UInt32 done = 0; done <= THC_RX_BUFFERS; done++) {
        UInt32 idx = rx_count % THC_RX_BUFFERS;
        UInt8 tail = (UInt8)(idx | (((rx_count / THC_RX_BUFFERS) & 1) ? 0 : RX_WRAP));
        if (done)
            wr8(THC_RX_TAIL(RX), tail);     // return the buffer handled last
        if (tail == (head ^ RX_WRAP))
            return;
        __sync_synchronize();
        const THCRegion *r = reinterpret_cast<const THCRegion *>(rx_table.va) + idx * rx_pages;
        UInt32 len = 0;
        for (UInt32 i = 0; i < rx_pages; i++) {
            UInt32 sz = r[i].size, part = sz & REGION_SIZE_MASK;
            if (part > THC_PAGE)
                part = THC_PAGE;
            len += part;
            if ((sz & REGION_END) || part != THC_PAGE)
                break;
        }
        rx_count++;
        handleMessage(rx_data[idx].va, len);
        giveBuffer(idx);
    }
}

void SurfaceTouchHostControllerDriver::deliverTouch(bool tip, UInt16 x, UInt16 y) {
    if (!tip && !finger_down)
        return;
    finger_down = tip;
    last_x = x;
    last_y = y;
    THCContacts c = {};
    c.count = 1;        // also for the lift, so it is not dropped as an empty frame
    c.contacts[0].touching = tip;
    c.contacts[0].x = x;
    c.contacts[0].y = y;
    if (touch_device)
        touch_device->sendContacts(&c);
}

void SurfaceTouchHostControllerDriver::interruptOccurred(IOInterruptEventSource *sender, int count) {
    irq_count++;
    if (streaming)
        receive();
}

void SurfaceTouchHostControllerDriver::tick(IOTimerEventSource *sender) {
    if (!streaming)
        return;
    receive();
    UInt32 quiet = elapsedMs() - last_report_ms;
    if (finger_down && quiet > LOST_LIFT_MS)
        deliverTouch(false, last_x, last_y);
    if (last_contacts.count && elapsedMs() - last_contacts_ms > LOST_LIFT_MS)
        liftContacts();         // the client stopped answering
    if (last_pen.in_range && elapsedMs() - last_pen_ms > LOST_PEN_MS)
        liftPen();
    if (quiet > IDLE_AFTER_MS && !finger_down && !last_contacts.count && !last_pen.in_range && !link_idle) {
        // The controller asks for low latency by itself when data starts, but never goes back.
        UInt32 ltr = rd32(THC_LTR_CONFIG);
        if (ltr & LTR_STATUS_ACTIVE)
            wr32(THC_LTR_CONFIG, ltr | LTR_TOGGLE | LTR_APPLY);
        link_idle = true;
    }
    if (use_interrupt)
        timer->setTimeoutMS(link_idle ? CHECK_IDLE_MS : CHECK_MS);
    else
        timer->setTimeoutMS(link_idle ? POLL_IDLE_MS : POLL_MS);
}

#pragma mark - Starting and stopping

bool SurfaceTouchHostControllerDriver::publishTouchDevice() {
    // Published once and kept, so a restart of the touchscreen does not replug a HID device.
    if (touch_device)
        return true;
    touch_device = OSTypeAlloc(SurfaceTouchHostControllerDevice);
    if (!touch_device)
        return false;
    if (!touch_device->init()) {
        OSSafeReleaseNULL(touch_device);
        return false;
    }
    touch_device->setIdentity(devcfg[7] & 0xffff, devcfg[7] >> 16, devcfg[8]);
    if (!touch_device->attach(this)) {
        OSSafeReleaseNULL(touch_device);
        return false;
    }
    if (!touch_device->start(this)) {
        touch_device->detach(this);
        OSSafeReleaseNULL(touch_device);
        return false;
    }
    return true;
}

// These two run on the touch loop, so tick() and interruptOccurred() cannot run meanwhile.
IOReturn SurfaceTouchHostControllerDriver::beginStreamingGated() {
    finger_down = link_idle = false;
    last_report_ms = started_ms = elapsedMs();
    streaming = true;
    timer->enable();
    timer->setTimeoutMS(1);     // also picks up what arrived before this
    return kIOReturnSuccess;
}

IOReturn SurfaceTouchHostControllerDriver::endStreamingGated() {
    streaming = false;
    timer->cancelTimeout();
    timer->disable();
    if (finger_down)
        deliverTouch(false, last_x, last_y);
    liftContacts();
    multitouch = false;         // the device starts in single touch mode
    return kIOReturnSuccess;
}

IOReturn SurfaceTouchHostControllerDriver::startTouch() {
    if (streaming)
        return kIOReturnSuccess;
    if (usesQuickSPI()) {
        touch_wanted = false;
        return fail("HID over SPI touch devices are not supported", 0);
    }
    IOReturn ret = wakeController();
    if (!regs || rd32(THC_CONTROL) == 0xffffffff)
        return ret == kIOReturnSuccess ? kIOReturnNoDevice : ret;
    if (ret == kIOReturnSuccess)
        ret = readDeviceConfig();
    if (ret == kIOReturnSuccess)
        ret = openStream();
    if (ret == kIOReturnSuccess)
        ret = requestReportDescriptor();
    if (ret == kIOReturnSuccess && reset_requested)
        ret = fail("touch device asked for a reset while starting", 0);
    if (ret == kIOReturnSuccess && !publishTouchDevice())
        ret = fail("could not publish the touch screen", 0);
    if (ret != kIOReturnSuccess) {
        if (interrupt)
            interrupt->disable();
        teardownDMA();
        return ret;
    }
    if (interrupt && !use_interrupt) {
        interrupt->disable();
        LOG("Interrupt did not arrive, polling instead");
    }
    work_loop->runAction(OSMemberFunctionCast(IOWorkLoop::Action, this, &SurfaceTouchHostControllerDriver::beginStreamingGated), this);
    removeProperty("TouchError");
    setProperty("TouchMode", use_interrupt ? "interrupt" : "polling");
    setProperty("TouchOn", true);
    if (multitouch_wanted)
        applyMode();            // the client is still there after a restart of the device
    return kIOReturnSuccess;
}

void SurfaceTouchHostControllerDriver::stopTouch() {
    if (!streaming)
        return;
    work_loop->runAction(OSMemberFunctionCast(IOWorkLoop::Action, this, &SurfaceTouchHostControllerDriver::endStreamingGated), this);
    if (interrupt)
        interrupt->disable();
    setDeviceEnabled(false);
    teardownDMA();
    setProperty("TouchOn", false);
    setProperty("TouchMultitouch", false);
}

// Runs on the control loop: first start, start after wake, and restart on request or failure.
void SurfaceTouchHostControllerDriver::control(IOTimerEventSource *sender) {
    IOLockLock(lock);
    if (touch_wanted && awake) {
        if (streaming) {
            if (elapsedMs() - started_ms > STABLE_AFTER_MS)
                attempts = 0;
            stopTouch();
        }
        if (attempts++ >= MAX_ATTEMPTS)
            fail("giving up after repeated failures", attempts);
        else if (startTouch() != kIOReturnSuccess && touch_wanted)
            control_timer->setTimeoutMS(RETRY_DELAY_MS);
    }
    IOLockUnlock(lock);
}

#pragma mark - Multi-touch

IOReturn SurfaceTouchHostControllerDriver::setClientGated(void *new_client) {
    client = static_cast<SurfaceTouchHostControllerUserClient *>(new_client);
    if (!client)
        liftContacts();
    return kIOReturnSuccess;
}

IOReturn SurfaceTouchHostControllerDriver::setMultitouchGated(void *on) {
    if (finger_down)
        deliverTouch(false, last_x, last_y);
    liftContacts();
    multitouch = on != nullptr;
    return kIOReturnSuccess;
}

IOReturn SurfaceTouchHostControllerDriver::expectFeatureGated(void *report_id) {
    feature_id = (UInt8)reinterpret_cast<uintptr_t>(report_id);
    feature_size = 0;
    feature_ready = false;
    return kIOReturnSuccess;
}

void SurfaceTouchHostControllerDriver::liftPen() {
    if (!last_pen.in_range)
        return;
    // Out of range alone is not passed on to macOS, so lift the tip first.
    last_pen.touching = last_pen.button = last_pen.eraser = 0;
    last_pen.pressure = 0;
    if (touch_device)
        touch_device->sendPen(&last_pen);
    last_pen.in_range = 0;
    if (touch_device)
        touch_device->sendPen(&last_pen);
}

IOReturn SurfaceTouchHostControllerDriver::sendPenGated(void *pen) {
    if (!streaming || !multitouch || !touch_device)
        return kIOReturnNotReady;
    last_pen = *static_cast<const THCPen *>(pen);
    last_pen_ms = elapsedMs();
    return touch_device->sendPen(&last_pen);
}

void SurfaceTouchHostControllerDriver::liftContacts() {
    liftPen();
    if (!last_contacts.count)
        return;
    for (UInt8 i = 0; i < last_contacts.count; i++)
        last_contacts.contacts[i].touching = 0;
    if (touch_device)
        touch_device->sendContacts(&last_contacts);
    last_contacts.count = 0;
}

IOReturn SurfaceTouchHostControllerDriver::sendContactsGated(void *contacts) {
    if (!streaming || !multitouch || !touch_device)
        return kIOReturnNotReady;
    const THCContacts *c = static_cast<const THCContacts *>(contacts);
    if (!c->count)
        return kIOReturnSuccess;
    IOReturn ret = touch_device->sendContacts(c);
    last_contacts_ms = elapsedMs();
    last_contacts.count = 0;
    for (UInt8 i = 0; i < c->count; i++)
        if (c->contacts[i].touching)
            last_contacts.contacts[last_contacts.count++] = c->contacts[i];
    return ret;
}

// Sends the wanted mode to the touch device. With the lock held.
IOReturn SurfaceTouchHostControllerDriver::applyMode() {
    if (!streaming)
        return kIOReturnNotReady;
    const bool on = multitouch_wanted;
    // Stop using single touch reports before the switch, and raw ones after it.
    if (on)
        work_loop->runAction(OSMemberFunctionCast(IOWorkLoop::Action, this, &SurfaceTouchHostControllerDriver::setMultitouchGated), this, this);
    const UInt8 report[2] = { MODE_REPORT, (UInt8)(on ? 1 : 0) };
    IOReturn ret = sendMessage(SEND_SET_FEATURE, report, sizeof(report));
    if (!on || ret != kIOReturnSuccess)
        work_loop->runAction(OSMemberFunctionCast(IOWorkLoop::Action, this, &SurfaceTouchHostControllerDriver::setMultitouchGated), this, nullptr);
    setProperty("TouchMultitouch", on && ret == kIOReturnSuccess);
    return ret;
}

bool SurfaceTouchHostControllerDriver::attachClient(SurfaceTouchHostControllerUserClient *new_client) {
    IOLockLock(lock);
    const bool ok = !client;
    if (ok)
        work_loop->runAction(OSMemberFunctionCast(IOWorkLoop::Action, this, &SurfaceTouchHostControllerDriver::setClientGated), this, new_client);
    IOLockUnlock(lock);
    return ok;
}

void SurfaceTouchHostControllerDriver::detachClient(SurfaceTouchHostControllerUserClient *old_client) {
    IOLockLock(lock);
    if (client == old_client) {
        const bool was_on = multitouch_wanted;
        multitouch_wanted = false;
        work_loop->runAction(OSMemberFunctionCast(IOWorkLoop::Action, this, &SurfaceTouchHostControllerDriver::setClientGated), this, nullptr);
        if (was_on)
            applyMode();
    }
    IOLockUnlock(lock);
}

IOReturn SurfaceTouchHostControllerDriver::getInfo(THCInfo *info) {
    IOLockLock(lock);
    info->interface_version = kTHCInterfaceVersion;
    info->vendor = devcfg[7] & 0xffff;
    info->product = devcfg[7] >> 16;
    info->max_report_size = ((devcfg[2] & 0x3fff) + 1) << 6;
    const bool ready = streaming;
    IOLockUnlock(lock);
    return ready ? kIOReturnSuccess : kIOReturnNotReady;
}

IOReturn SurfaceTouchHostControllerDriver::setMultitouch(bool on) {
    IOLockLock(lock);
    multitouch_wanted = on;
    IOReturn ret = applyMode();
    IOLockUnlock(lock);
    return ret;
}

IOReturn SurfaceTouchHostControllerDriver::getFeature(UInt8 report_id, UInt8 *data, UInt32 *size) {
    IOLockLock(lock);
    IOReturn ret = kIOReturnNotReady;
    if (streaming) {
        work_loop->runAction(OSMemberFunctionCast(IOWorkLoop::Action, this, &SurfaceTouchHostControllerDriver::expectFeatureGated), this, reinterpret_cast<void *>((uintptr_t)report_id));
        ret = sendMessage(SEND_GET_FEATURE, &report_id, sizeof(report_id));
        for (int i = 0; i < 1000 && ret == kIOReturnSuccess && !feature_ready; i++)
            IOSleep(1);
        if (ret == kIOReturnSuccess && !feature_ready)
            ret = kIOReturnTimeout;
    }
    if (ret == kIOReturnSuccess) {
        if (*size > feature_size)
            *size = feature_size;
        memcpy(data, feature, *size);
    }
    IOLockUnlock(lock);
    return ret;
}

IOReturn SurfaceTouchHostControllerDriver::sendContacts(const THCContacts *contacts) {
    return work_loop->runAction(OSMemberFunctionCast(IOWorkLoop::Action, this, &SurfaceTouchHostControllerDriver::sendContactsGated), this, const_cast<THCContacts *>(contacts));
}

IOReturn SurfaceTouchHostControllerDriver::sendPen(const THCPen *pen) {
    return work_loop->runAction(OSMemberFunctionCast(IOWorkLoop::Action, this, &SurfaceTouchHostControllerDriver::sendPenGated), this, const_cast<THCPen *>(pen));
}
