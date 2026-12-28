# How PanelFirmware works

## Sleep and wake

Both panels need their picture before their light. The display table in BIOS 305 (panel type 2) gives the times.

| Moment | macOS | This driver |
|---|---|---|
| OLED wake | Light on 0.9 to 1.4 seconds before there is a picture, seen as a green flash | Holds the light off until a real picture has stayed for 0.3 seconds |
| ScreenPad wake | Its light returns before its picture | Powered but dark until a real picture has stayed for 0.3 seconds. Then both panels light up within a few milliseconds |
| OLED sleep | 3 ms between light off and the end of the picture | 200 ms, as the table asks |
| OLED power on after a sleep | 0.37 or 1.03 seconds. Sleep clears the panel's ready signal and power-on delays, and macOS sets the delays too late half of the time | 0.24 seconds. Both are set about 0.1 seconds before macOS turns the panel on |
| OLED power off | 74 ms between the last picture and power off | 500 ms, as the table asks. Published as `PanelPowerOffDelay` |

The ScreenPad must keep its power while macOS is awake. An early build cut it before sleep. macOS saw the display leave, set the displays up three to six times on each wake, and both screens blinked. The driver now only sets the ScreenPad's level to 0 and restores it later, which gives one display setup per wake. To check a wake, count the lines:

```sh
log show --last 5m --predicate 'sender == "AppleIntelCFLGraphicsFramebuffer" AND eventMessage CONTAINS "Fitter modeset"'
```

After the lid opens, the ScreenPad joins as a new display, and macOS sets both panels up twice within half a second. After each time it keeps the picture black until the first real one comes: the panel's gamma table then ends at 0. An early build counted that black picture as one, so the lights went on, off, and on again. The driver now also reads the end of that table (`0x4A410` for the OLED, `0x4AC10` for the ScreenPad).

The lid switch cuts the ScreenPad's signal about 1.5 seconds before macOS hears of the lid. macOS therefore treats it as a new display after each lid wake, waits, and sets both panels up again. In two recorded lid wakes the lasting picture came after 4.2 to 4.4 seconds. The OLED would show the lock screen for 0.2 seconds in between and then stay black, so the driver keeps both lights off until then. After a sleep with the lid open, both lit up after 2.3 seconds.

If the ScreenPad has no picture 3 seconds after the OLED has one, the OLED lights up alone. After 10 seconds both panels light up whatever happens. If a sleep is called off, both lights come back. If the ScreenPad stays dark, press its key.

Closing the lid cuts the ScreenPad off before macOS sleeps, and from then on the firmware seems to report it as off. Opening the lid lights it again before macOS runs. The driver therefore sets the level to 0 before every sleep, also when the ScreenPad is reported off, and leaves the power alone in that case. The boot options `iog=0x200 niog=0x1` are needed for the lid: without them macOS takes the OLED away too while it is closed.

A short flash of the ScreenPad's light is left at wake. The controller resets itself during sleep: when the driver first runs again, about 0.05 seconds after the kernel wakes, the ScreenPad is powered and at level 82, even if its power was cut and confirmed off before the sleep. The driver sets the level to 0 about 0.03 seconds later. The part before that belongs to the firmware, so neither a driver nor `_WAK` can remove it.

None of this may happen while macOS starts. The picture is then still the firmware's, and these checks do not count that as one. macOS usually finds the graphics unit after this driver has started, so there was nothing to switch. In one start on Tahoe it was the other way round, and the OLED stayed dark for 16 seconds. The driver now leaves the panels alone until the first sleep.
