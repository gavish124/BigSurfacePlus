//
//  SurfaceTouchHostControllerDriver.hpp
//  BigSurface
//
//  Touchscreen of the Surface Pro 9, behind the Intel Touch Host Controller (THC).
//  Register layout and startup sequence follow quo/ithc-linux (public domain / CC0).
//
//  One finger, using the touch device's own single touch reports. Multi-touch and pen need
//  the raw sensor data to be processed (iptsd on Linux) and are not supported here.
//
//  Boot argument -bstouchoff keeps the touchscreen off.
//

#ifndef SurfaceTouchHostControllerDriver_hpp
#define SurfaceTouchHostControllerDriver_hpp

#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IODMACommand.h>
#include <IOKit/IOInterruptEventSource.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOMapper.h>
#include <IOKit/IOService.h>
#include <IOKit/IOTimerEventSource.h>
#include <IOKit/IOWorkLoop.h>
#include <IOKit/acpi/IOACPIPlatformDevice.h>
#include <IOKit/pci/IOPCIDevice.h>

#include "../helpers.hpp"

class SurfaceTouchHostControllerDevice;

#define THC_RX_BUFFERS      16
#define THC_PAGE            4096u
#define THC_MAX_RX_PAGES    4       // per buffer; the Pro 9 asks for 16 KB
#define THC_CONFIG_WORDS    16

// One entry of the controller's buffer tables
struct THCRegion {
    UInt64 addr;    // bus address / 1024
    UInt32 size;    // bytes, plus flags
    UInt32 unused;
};
static_assert(sizeof(THCRegion) == 16, "THCRegion must be 16 bytes");

struct THCBuffer {
    IOBufferMemoryDescriptor *mem;
    IODMACommand             *cmd;
    UInt8                    *va;
    UInt64                    bus;
    UInt32                    size;
};

class EXPORT SurfaceTouchHostControllerDriver : public IOService {
    OSDeclareDefaultStructors(SurfaceTouchHostControllerDriver)

public:
    bool start(IOService *provider) override;
    void stop(IOService *provider) override;
    IOWorkLoop *getWorkLoop() const override;
    IOReturn setPowerState(unsigned long state, IOService *device) override;
    void systemWillShutdown(IOOptionBits specifier) override;

private:
    IOPCIDevice          *pci {nullptr};
    IOMemoryMap          *map {nullptr};
    volatile UInt8       *regs {nullptr};

    // The touch loop handles reports. The control loop starts and stops the device, which
    // sleeps for up to a few seconds. `lock` serializes starting and stopping.
    IOLock                 *lock {nullptr};
    IOWorkLoop             *work_loop {nullptr};
    IOTimerEventSource     *timer {nullptr};
    IOInterruptEventSource *interrupt {nullptr};
    IOWorkLoop             *control_loop {nullptr};
    IOTimerEventSource     *control_timer {nullptr};
    SurfaceTouchHostControllerDevice *touch_device {nullptr};

    UInt32      devcfg[THC_CONFIG_WORDS] {};    // the touch device's config block
    THCBuffer   rx_table {}, tx_table {}, tx_data {};
    THCBuffer   rx_data[THC_RX_BUFFERS] {};
    UInt32      rx_pages {0}, rx_count {0};

    bool    touch_wanted {false};
    bool    streaming {false};      // reports go to touch_device
    bool    awake {true};
    bool    use_interrupt {false};
    bool    have_descriptor {false};
    bool    reset_requested {false};
    bool    finger_down {false};
    bool    link_idle {false};
    UInt16  last_x {0}, last_y {0};
    UInt64  epoch {0};
    UInt32  last_report_ms {0};
    UInt32  irq_count {0};
    UInt32  attempts {0};           // starts since the device last worked for a while
    UInt32  started_ms {0};

    UInt32 rd32(UInt32 off) { return *reinterpret_cast<volatile UInt32 *>(regs + off); }
    void   wr32(UInt32 off, UInt32 v) { *reinterpret_cast<volatile UInt32 *>(regs + off) = v; }
    UInt8  rd8(UInt32 off) { return *(regs + off); }
    void   wr8(UInt32 off, UInt8 v) { *(regs + off) = v; }
    void   bits32(UInt32 off, UInt32 mask, UInt32 v) { wr32(off, (rd32(off) & ~mask) | (v & mask)); }
    void   bits8(UInt32 off, UInt8 mask, UInt8 v) { wr8(off, (rd8(off) & ~mask) | (v & mask)); }
    bool   wait32(UInt32 off, UInt32 mask, UInt32 v, UInt32 timeout_ms = 1000);
    UInt32 elapsedMs();
    IOReturn fail(const char *why, UInt32 value);

    // Controller and touch device
    bool     usesQuickSPI();
    void     quiesce();
    void     setSPIConfig(UInt32 clkdiv, bool div8, UInt32 read_mode, UInt32 write_mode);
    IOReturn spiCommand(UInt8 code, UInt32 offset, UInt32 size, UInt32 *data);
    IOReturn wakeController();
    IOReturn readDeviceConfig();
    IOReturn setDeviceEnabled(bool enable);

    // Memory
    bool     allocBuffer(THCBuffer *b, UInt32 size);
    void     freeBuffer(THCBuffer *b);
    void     giveBuffer(UInt32 idx);
    IOReturn setupDMA();
    void     teardownDMA();
    void     setupInterrupt();

    // Data
    IOReturn openStream();
    IOReturn requestReportDescriptor();
    void     receive();
    void     handleMessage(const UInt8 *msg, UInt32 len);
    void     deliverTouch(bool tip, UInt16 x, UInt16 y);
    void     interruptOccurred(IOInterruptEventSource *sender, int count);
    void     tick(IOTimerEventSource *sender);

    // Starting and stopping, with `lock` held
    bool     publishTouchDevice();
    IOReturn startTouch();
    void     stopTouch();
    IOReturn beginStreamingGated();
    IOReturn endStreamingGated();
    void     control(IOTimerEventSource *sender);
    void     releaseResources();
};

#endif /* SurfaceTouchHostControllerDriver_hpp */
