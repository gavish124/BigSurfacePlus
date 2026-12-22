//
//  SurfaceBatteryDriver.hpp
//  SurfaceBattery
//
//  Copyright © 2022 Xia Shangning. All rights reserved.
//

#ifndef SurfaceBatteryDriver_hpp
#define SurfaceBatteryDriver_hpp

#include "BatteryManager.hpp"
#include "../SurfaceSerialHubDevices/SurfaceBatteryNub.hpp"

#define BST_UPDATE_QUICK    1000
#define BST_UPDATE_NORMAL   30000
#define BST_UPDATE_QUICK_CNT    5

// Thermal governor (Pro 9). Measured: the EC clamps the CPU to 397 MHz when the
// board sensors reach about 3350 raw and releases it near 3265. Lower PL1 before that
// point. The values below were chosen by hand, not taken from Microsoft or Intel.
#define THERMAL_TARGET_DEFAULT  3310    // start lowering PL1 here (raw)
#define THERMAL_UP_BAND         25      // <= target - this: raise again
#define THERMAL_DOWN_DIV        10      // cut 1 W + 1 W per this many raw above target
#define THERMAL_FORCE_TICKS     6       // act at least this often even if the sensor value has not changed
#define THERMAL_PL1_MIN_W       8
#define THERMAL_TICK_MS         3000

class EXPORT SurfaceBatteryDriver : public IOService {
	OSDeclareDefaultStructors(SurfaceBatteryDriver)

	/**
	 *  Key name index mapping
	 */
	static constexpr size_t MaxIndexCount = sizeof("0123456789ABCDEF") - 1;
	static constexpr const char *KeyIndexes = "0123456789ABCDEF";

	/**
	 *  Key name declarations
	 */
	static constexpr SMC_KEY KeyAC_N = SMC_MAKE_IDENTIFIER('A','C','-','N');
	static constexpr SMC_KEY KeyACEN = SMC_MAKE_IDENTIFIER('A','C','E','N');
	static constexpr SMC_KEY KeyACFP = SMC_MAKE_IDENTIFIER('A','C','F','P');
	static constexpr SMC_KEY KeyACID = SMC_MAKE_IDENTIFIER('A','C','I','D');
	static constexpr SMC_KEY KeyACIN = SMC_MAKE_IDENTIFIER('A','C','I','N');
	static constexpr SMC_KEY KeyBATP = SMC_MAKE_IDENTIFIER('B','A','T','P');
	static constexpr SMC_KEY KeyBBAD = SMC_MAKE_IDENTIFIER('B','B','A','D');
	static constexpr SMC_KEY KeyBBIN = SMC_MAKE_IDENTIFIER('B','B','I','N');
	static constexpr SMC_KEY KeyBFCL = SMC_MAKE_IDENTIFIER('B','F','C','L');
	static constexpr SMC_KEY KeyBNum = SMC_MAKE_IDENTIFIER('B','N','u','m');
	static constexpr SMC_KEY KeyBRSC = SMC_MAKE_IDENTIFIER('B','R','S','C');
	static constexpr SMC_KEY KeyBSIn = SMC_MAKE_IDENTIFIER('B','S','I','n');
	static constexpr SMC_KEY KeyCHBI = SMC_MAKE_IDENTIFIER('C','H','B','I');
	static constexpr SMC_KEY KeyCHBV = SMC_MAKE_IDENTIFIER('C','H','B','V');
	static constexpr SMC_KEY KeyCHLC = SMC_MAKE_IDENTIFIER('C','H','L','C');

	static constexpr SMC_KEY KeyB0AC(size_t i) { return SMC_MAKE_IDENTIFIER('B',KeyIndexes[i],'A','C'); }
	static constexpr SMC_KEY KeyB0AV(size_t i) { return SMC_MAKE_IDENTIFIER('B',KeyIndexes[i],'A','V'); }
	static constexpr SMC_KEY KeyB0BI(size_t i) { return SMC_MAKE_IDENTIFIER('B',KeyIndexes[i],'B','I'); }
	static constexpr SMC_KEY KeyB0CT(size_t i) { return SMC_MAKE_IDENTIFIER('B',KeyIndexes[i],'C','T'); }
	static constexpr SMC_KEY KeyB0FC(size_t i) { return SMC_MAKE_IDENTIFIER('B',KeyIndexes[i],'F','C'); }
	static constexpr SMC_KEY KeyB0PS(size_t i) { return SMC_MAKE_IDENTIFIER('B',KeyIndexes[i],'P','S'); }
	static constexpr SMC_KEY KeyB0RM(size_t i) { return SMC_MAKE_IDENTIFIER('B',KeyIndexes[i],'R','M'); }
	static constexpr SMC_KEY KeyB0St(size_t i) { return SMC_MAKE_IDENTIFIER('B',KeyIndexes[i],'S','t'); }
	static constexpr SMC_KEY KeyB0TF(size_t i) { return SMC_MAKE_IDENTIFIER('B',KeyIndexes[i],'T','F'); }
	static constexpr SMC_KEY KeyD0IR(size_t i) { return SMC_MAKE_IDENTIFIER('D',KeyIndexes[i],'I','R'); }
	static constexpr SMC_KEY KeyD0VM(size_t i) { return SMC_MAKE_IDENTIFIER('D',KeyIndexes[i],'V','M'); }
	static constexpr SMC_KEY KeyD0VR(size_t i) { return SMC_MAKE_IDENTIFIER('D',KeyIndexes[i],'V','R'); }
	static constexpr SMC_KEY KeyD0VX(size_t i) { return SMC_MAKE_IDENTIFIER('D',KeyIndexes[i],'V','X'); }
	static constexpr SMC_KEY KeyTB0T(size_t i) { return SMC_MAKE_IDENTIFIER('T','B',KeyIndexes[i],'T'); }

	// Keys used in BigSur 10.16 and later
	static constexpr SMC_KEY KeyBC1V(size_t i) { return SMC_MAKE_IDENTIFIER('B','C',KeyIndexes[i],'V'); }
	
	/**
	 *  VirtualSMC service registration notifier
	 */
	IONotifier *vsmcNotifier {nullptr};

	VirtualSMCAPI::Plugin vsmcPlugin {
		"SurfaceBatteryDriver",
		parseModuleVersion(xStringify(MODULE_VERSION)),
		VirtualSMCAPI::Version,
	};

public:
	IOService *probe(IOService *provider, SInt32 *score) override;
	
	bool start(IOService *provider) override;
	
	void stop(IOService *provider) override;
    
    IOReturn setPowerState(unsigned long whichState, IOService * device) override;
    
    IOReturn setProperties(OSObject* props) override;
	
	static bool vsmcNotificationHandler(void *sensors, void *refCon, IOService *vsmc, IONotifier *notifier);
    
private:
    IOWorkLoop*             work_loop {nullptr};
    IOTimerEventSource*     timer {nullptr};
    IOInterruptEventSource* update_bix {nullptr};
    IOInterruptEventSource* update_bst {nullptr};
    SurfaceBatteryNub*      nub {nullptr};
    
    bool    awake {false};
    bool    power_connected {true};
    bool    bix_fail {true};
    int     quick_cnt {0};
    bool    bat_missing {false};
    bool    sync {false};
    AbsoluteTime last_update {0};

    // Thermal governor: lowers RAPL PL1 before the EC's hard clamp (397 MHz) kicks in.
    IOTimerEventSource*     thermal_timer {nullptr};
    UInt32  pl1_max {0};        // boot PL1, in RAPL power units
    UInt32  pl1_cur {0};
    UInt32  pl1_upw {8};        // power units per watt (from MSR 0x606)
    UInt32  thermal_target {0}; // raw sensor value, 0 = governor off
    UInt16  thermal_last {0};   // last sensor value seen
    UInt16  thermal_prev {0};   // sensor value at the last control action
    UInt32  thermal_idle_ticks {0};

    void thermalTick(IOTimerEventSource* sender);
    
    // Performance mode: plist value, or 2 (Battery Saver) while macOS Low Power Mode
    // is on and the charger is unplugged. LowPowerMode is set from userspace (surface-lpm agent).
    bool    low_power {false};
    UInt32  perf_sent {0};
    
    void applyPerformanceMode();

    void eventReceived(SurfaceBatteryNub *sender, SurfaceBatteryEventType type);
    
    void updateBatteryInformation(IOInterruptEventSource *sender, int count);
    
    void updateBatteryStatus(IOInterruptEventSource *sender, int count);
    
    void pollBatteryStatus(IOTimerEventSource* sender);
    
    void releaseResources();
};

#endif /* SurfaceBatteryDriver_hpp */
