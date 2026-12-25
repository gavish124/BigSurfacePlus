# BigSurface
The name comes from macOS Big Sur.
Big Sur + Surface -> Big Surface (LOL)

PS : If you have a better name, please let me know.

**A proposition for a fully intergrated kext for all Surface related hardwares**

## How to install

You will need to first **DELETE** all the original **VoodooI2C** kexts including its plugins (all of them), **SMCBatteryManager.kext**, **SMCLightSensor.kext** and **SSDT_ALS0.aml**, then add BigSurface and SSDT-SURFACE.aml into opencore's `config.plist` in the order specified as below<img width="897" alt="截屏2023-02-09 23 22 47" src="https://user-images.githubusercontent.com/18528518/217953005-a00e42ff-39c5-44f8-90e9-4e8efba6b1ea.png">


## How to build
With Apple's command line tools installed:
```
git clone --recurse-submodules https://github.com/gavish124/BigSurfacePlus.git
cd BigSurfacePlus
python3 Scripts/build-kext.py
```
The kext ends up in `build/kext`. GitHub also builds every push: see the Actions page for the zips.

## Which Surface series are supported ?
Check your UART device id in Windows, currently device id `34a8` is supported perfectly, `9d27` still needs some ameliorations but usable
- Surface Pro 7 & Laptop 3 & Book 3 & Laptop Go 1     -> 34a8
- Surface Pro 4, 5, 6 & Book 2 & Laptop 1, 2    -> 9d27

See my sub-repo `VoodooSerial` for details

## What works
- Surface Type Cover
  > The code is based on VoodooI2CHID.kext, but added **integrated and hot pluggable touchpad&keyboard support**.
- Buttons
  > Power/VolumeUp/VolumeDown buttons all works properly
- Ambient Light Sensor
  > ACPI device name: ACSD, attached under I2C4. **ONLY SP7 and SL3 devices use this hardware** for other devices, you need to write your own driver and then make a pull request. I am happy to merge your driver in :)
- Surface Pro 9 Ambient Light Sensor (sensor hub `045E:005D` behind the Surface Serial Hub)
  > Works with automatic brightness in macOS. No SSDT patch or SMCLightSensor.kext needed.
  > 
  > The sensor starts about half a minute after macOS. `ioreg` shows `AmbientLux` under `SurfaceSAMLightSensor`, or `LightSensorError` if it could not start.
  > 
  > The protocol follows Linux's `surface_hid` and `hid-sensor-hub` drivers.
- Surface Pro 9 motion sensors (same sensor hub) and Vehicle Motion Cues
  > The Motion Cues that are part of macOS Tahoe work: System Settings > Accessibility > Motion, or Control Center. There is nothing else to install.
  > 
  > macOS has them on Intel too, but hides them because of a fixed list of Macs with a motion sensor. Through Lilu, the kext changes that answer in one page of CoreMotion in memory and supplies the data of the Surface's sensors. No file is changed. On a macOS version with different code nothing is changed and the switch stays hidden. Tested with 26.7.1.
  > 
  > Boot argument `-bscuesoff` turns this off. The code that is placed into that page is in [Scripts/motion-cues](Scripts/motion-cues).
  > 
  > Other programs can read acceleration, gravity, movement, rotation and orientation through `SurfaceMotionSensorShared.h`. The sensors are off while nothing uses them.
- Battery status--Surface Serial Hub
  > UART driver as well as MS's SAM module driver are implemented. 
  > **TODO**: support dual batteries for SB3.
- Performance mode
  > Right now it is set by `PerformanceMode` in `SurfaceBattery` (default 0x01), changing it to other values is not observed to have any effects. If you find any difference (fan speed or battery life), please let me know
  > 
  > Right now it can only be set by changing the plist or using `ioio`
  > We need a userspace software to control it if it actually has something useful.
- Heat control (made for and tested on the Surface Pro 9 only)
  > When the Surface gets warm, the driver first asks for a stronger fan profile and then lowers the CPU power limit step by step, so the Surface does not reach the hard throttling to about 400 MHz.
  > 
  > The current values are in `ioreg` under `SurfaceBatteryDriver`: `ThermalHot`, `ThermalPL1`, `FanProfile` and `FanSpeed`. To turn off lowering the CPU power and setting the fan profile, add the number `ThermalTarget` = 0 to `Surface Battery` in `Info.plist`.
- Surface Laptop3's keyboard & touchpad
  > Works now, all keys and gestures are recognised properly.
  > 
  > Known issue: neither keyboard nor touchpad can wake up the system.
- Touch Screen & Stylus Yes, this also works :)
  > The code is ported from linux, including `mei` and surface-linux's `ipts` & `iptsd` drivers.
  > 
  > 10 finger touch & stylus
  > 
  > **Important**: need a SSDT patch (SSDT-SURFACE) and a user-space daemon ([IPTSDaemon](https://github.com/Xiashangning/IPTSDaemon)) to work with.
- Surface Pro 9 Touch Screen (Intel Touch Host Controller, `8086:51d0`)
  > One finger works with the kext alone: tap, drag, double tap, and hold for a right click. No SSDT patch needed.
  > 
  > Multi-touch gestures and the Surface Pen (hover, pressure, side button) need the user-space daemon in [TouchDaemon](TouchDaemon).
  > 
  > The code is based on [ithc-linux](https://github.com/quo/ithc-linux) and [iptsd](https://github.com/linux-surface/iptsd). Boot argument `-bstouchoff` turns it off.
  
Possible values for Performance mode are:

      State              Value
      
    Recommended          0x01
    
    Battery Saver        0x02 (Only in battery mode)
    
    Better Performance   0x03
    
    Best Performance     0x04
    
## TODO
- Cameras                            Impossible so far
  > ACPI devices: CAMR,CAMF,CAM3(infrared camera)
  > 
  > Corresponding device id: OV8865,OV5693,OV7251
  > 
  > Even Linux failed to drive the cameras on SP7 (IPU4), SP6 and before (IPU3) might be possible but I do not have the device.

## Important
Surface Pro 7 and Book 3 seem to have issues for macOS to recognize properly the battery in System Preferences. PM Profile in FACP is tablet not laptop.

Thus, an ACPI patch is needed:

```
Table Signature: 46414350
Find: 00080900 B2000000 F0F1
Replace: 00020900 B2000000 F0F1
```

Thanks to @he1833

## If you like my project, please consider to star this project, thanks!
### If you appreciate my effort and would like to pay me a coffee, here is my PayPal address: `ritchiexia@163.com`
