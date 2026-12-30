<img src="images/icon.svg" width="128" height="128" alt="PanelFirmware icon">

# PanelFirmware

A macOS driver for the ASUS ZenBook Pro Duo 15 OLED UX582LR. It controls the light and power of the ScreenPad, and corrects the order in which both panels light up and go dark around sleep.

> [!WARNING]
> It writes to the laptop's controller and to registers of the graphics unit. Do not use it on another model.

| Property | Use |
|---|---|
| `ScreenPadLevel` | Set 10 to 255. Lower values are refused so the panel stays readable. |
| `ScreenPadPower` | Read only. |
| `PanelPowerOffDelay` | Read only. Milliseconds between the last picture of the OLED and its power off. |
| `Refresh` | Read the ScreenPad's level and power again. |

Every write is read back, and `ScreenPadLevel` shows what the firmware returned. Requests are handled one at a time.

## Sleep and wake

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="images/sleep-and-wake-dark.svg">
  <img alt="At wake, macOS alone lights the OLED 0.9 to 1.4 seconds before its picture, and PanelFirmware 0.3 seconds after it. At sleep, macOS alone ends the picture 3 ms and the power 77 ms after the light goes off. With PanelFirmware it is 200 ms and 700 ms." src="images/sleep-and-wake.svg">
</picture>

- At wake both panels stay dark until a real picture has stayed for 0.3 seconds. Then they light up within a few milliseconds of each other. Without the driver the OLED shows a green flash first.
- At sleep the OLED keeps its picture for 200 ms after its light goes off and its power for 500 ms after the picture, as the display table in the BIOS asks.
- The ScreenPad's level goes to 0 before sleep and comes back afterwards. Its power stays on, because macOS would otherwise set up both displays again.
- If the ScreenPad has no picture 3 seconds after the OLED has one, the OLED lights up alone. After 10 seconds both light up whatever happens. If the ScreenPad stays dark, press its key.

Two things are left. The ScreenPad's light flashes briefly at wake, because the controller switches it on before macOS runs. After the lid opens, the picture takes 4.2 to 4.4 seconds, because macOS sets up the displays twice.

The lid needs the boot options `iog=0x200 niog=0x1`. Without them macOS also takes the OLED away while the lid is closed.

[DETAILS.md](DETAILS.md) has the times, the registers, and the reasons.

## Install

The driver is part of the [UX582 EFI](https://github.com/magnaprog/ASUS-ZenBook-Pro-Duo-15-OLED-UX582-Hackintosh). To use it in another EFI for this laptop, put `PanelFirmware.kext` into `EFI/OC/Kexts` and add it to `Kernel > Add` in `config.plist`, after AsusSMC, with `MinKernel` 22.0.0 and `MaxKernel` 25.99.99.

Tested on macOS Tahoe 26.7.5 with BIOS 305. On Ventura only an earlier version was tried. macOS 14 and 15 are untested.

## Build

Get [MacKernelSDK](https://github.com/acidanthera/MacKernelSDK) and Apple's command line tools, then run:

```sh
SDK=/path/to/MacKernelSDK bash build.sh
```

## License and disclaimer

Copyright (c) 2026 Kevin Lee.

[GNU GPL v3](LICENSE), without any warranty. You use it at your own risk. This is an independent project, which ASUS, Intel, and Apple did not make or approve.
