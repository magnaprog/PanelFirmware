// Copyright (c) 2026 Kevin Lee. Licensed under the GNU GPL v3. See LICENSE.

// The light of the OLED and of the ScreenPad, and the ScreenPad's level through the ASUS firmware.
// Around sleep both panels go dark before macOS stops their picture and light again once it has one. A panel lit without a
// picture can flash green or show a white line.
#include "Firmware.h"
#include "Graphics.h"
#include <IOKit/pwr_mgt/RootDomain.h>

class UX582PanelFirmware : public IOService {
    OSDeclareDefaultStructors(UX582PanelFirmware)
    Firmware firmware;
    IONotifier *sleepNotice = nullptr;
    IOLock *lock = nullptr; // one request at a time: apps, sleep and wake all come on their own threads
    volatile UInt32 waking = 0; // one light-up at a time
    volatile bool asleep = false, woken = false;
    bool darkened = false; // this driver dimmed the ScreenPad for sleep
    uint32_t before = 100; // and its level then
    // The firmware reported it off: by its key, or by a closed lid. It lights it itself when the lid opens, so only the level counts.
    bool off = false;

    static constexpr uint32_t Power = 0x00050031, Level = 0x00050032;
    static constexpr uint32_t Settle = 300;    // ms a picture must stay before its light. macOS sets a panel up again after 0.13 to 0.27 s
    static constexpr uint32_t Alone = 3000;    // ms, when the OLED stops waiting for the ScreenPad's picture
    static constexpr uint32_t Longest = 10000; // ms, when to stop waiting for one

    // Registers of the Intel display engine. The OLED is on pipe A and the ScreenPad on pipe B.
    struct Display : Graphics {
        Display() : Graphics(Last) {}
        static constexpr uint32_t Ready = 0xC4030, Control = 0xC7204, OnDelays = 0xC7208, OffDelays = 0xC720C;
        static constexpr uint32_t Pipe = 0x1000, Last = 0xC7210, Powered = 1, Light = 4;
        bool drawn(uint32_t pipe) {
            const uint32_t plane = at(0x70180 + pipe * Pipe), address = at(0x7019C + pipe * Pipe);
            return plane != UINT32_MAX && (plane >> 31) && address;
        }
        // After it sets a panel up, macOS keeps the picture black until the first real one. The gamma table then ends at 0.
        bool picture(uint32_t pipe) {
            const uint32_t white = at(0x4A410 + pipe * 0x800);
            return drawn(pipe) && white && white != UINT32_MAX;
        }
        bool powered() { return at(Control) != UINT32_MAX && (at(Control) & Powered); }
        bool lit() { return powered() && (at(Control) & Light); }
        void light(bool on) { at(Control) = on ? at(Control) | Light : at(Control) & ~Light; }
        // Sleep clears both registers. macOS then listens for the ready signals of external displays only, and waits 0.3 s for
        // the OLED's. It also writes the power-on delay just before the power. Half of the time the controller missed it and
        // let its whole timer run, 0.8 s.
        bool prepare() {
            const uint32_t now = at(Ready);
            if (now == UINT32_MAX || !(now & 0x00101010)) return false; // macOS has not set the external ones yet
            if (!(now & 0x10000000)) at(Ready) = (now & ~0x03030303U) | 0x10000000; // a 1 in the low bits would clear an event
            if (!at(OnDelays)) at(OnDelays) = 0x007D0834; // the value macOS writes
            return true;
        }
    };

    static bool steady(Display &display, uint32_t pipe, uint64_t &since) {
        if (!display.picture(pipe)) since = 0;
        else if (!since) since = uptime();
        return since && uptime() - since >= Settle;
    }

    // On wake macOS lights the OLED more than a second before it has a picture, and the ScreenPad comes back with its light on.
    // Only a real picture that stays counts, and both panels light up together. After the lid opens the ScreenPad joins as a new
    // display 0.7 s after the OLED's first picture, and macOS then sets both of them up again. Light before that shows as a blink.
    // Not at the start: the firmware's picture does not count here, and macOS has none for half a minute.
    void lightUp() {
        Display display;
        bool held = false, oled = !display.map || !woken, pad = !darkened, prepared = oled;
        uint64_t since[2] = {}; // when the picture came
        if (!pad) {
            firmware.request(Level, 0);
            if (!off) firmware.request(Power, 1);
        }
        for (const uint64_t end = uptime() + Longest; uptime() < end && !(oled && pad) && !asleep;) {
            if (!prepared) prepared = display.prepare();
            const bool upper = oled || steady(display, 0, since[0]), lower = pad || (display.map && steady(display, 1, since[1]));
            if (!oled && display.lit() && !upper) {
                display.light(false);
                held = true;
            }
            const bool ready = oled || (upper && (held || display.lit()));
            // The ScreenPad goes first, since its controller needs longer.
            if (ready && !pad && lower && !(pad = padOn())) since[1] = 0; // try again after another wait
            if (ready && !oled && (pad || uptime() - since[0] >= Alone)) {
                if (held && display.powered()) display.light(true);
                oled = held || display.lit();
            }
            IOSleep(1);
        }
        if (!asleep) {
            if (!oled && held && display.powered()) display.light(true);
            if (!pad) padOn();
            IOLockLock(lock);
            refresh();
            IOLockUnlock(lock);
            tell(this, 0); // an app that asked earlier may have read a dark ScreenPad
        }
    }
    static void wake(void *owner, wait_result_t) {
        auto self = static_cast<UX582PanelFirmware *>(owner);
        self->lightUp(); // returns before the thread ends, or its hold on the display engine would leak
        OSBitAndAtomic(0, &self->waking);
        self->release();
        thread_terminate(current_thread());
    }
    void padOff() {
        uint32_t power = 0, now = 0;
        IOLockLock(lock);
        // A sleep that starts before the ScreenPad is lit again still has to light it later, at the first level.
        if (!darkened && firmware.status(Power, power) && firmware.status(Level, now)) {
            // The firmware reports 0 when the controller does not answer in time. Keep the last level then.
            if ((now & 0xFF) >= 10) before = now & 0xFF;
            // Dim it only. Without power macOS sees the display leave, and sets both of them up twice on wake.
            darkened = firmware.request(Level, 0);
            off = !(power & 1);
        }
        IOLockUnlock(lock);
    }
    bool padOn() {
        IOLockLock(lock);
        const bool on = off || firmware.request(Power, 1), lit = firmware.request(Level, before) && on;
        if (!lit) IOLog("UX582PanelFirmware: the ScreenPad did not turn on after wake\n");
        darkened = !lit;
        IOLockUnlock(lock);
        return lit;
    }

    // The OLED's display table asks for 200 ms between its light and the end of the picture. macOS leaves 3 ms.
    static IOReturn sleepNotified(void *owner, void *, UInt32 type, IOService *, void *, vm_size_t) {
        auto self = static_cast<UX582PanelFirmware *>(owner);
        if (type == kIOMessageSystemWillSleep) {
            self->padOff();
            Display display;
            if (display.map && display.lit()) {
                display.light(false);
                IOSleep(200);
            }
        } else if ((type == kIOMessageSystemHasPoweredOn || type == kIOMessageSystemWillNotSleep) && !self->waking) {
            // A sleep that was called off never powers the panels down, so macOS would not light them again.
            if (self->darkened) self->padOn();
            Display display;
            if (display.map && display.powered() && !display.lit() && display.drawn(0)) display.light(true);
        }
        return kIOReturnSuccess;
    }

    // The same table asks for 500 ms between the last picture and the power off. macOS leaves 74 ms.
    void slowPanelPowerOff() {
        static constexpr uint32_t Mask = 0x1FFF0000, Wanted = 5000U << 16; // 100 us units
        Display display;
        if (!display.map) return;
        auto &delays = display.at(Display::OffDelays);
        const uint32_t now = delays;
        if (now != UINT32_MAX && (now & Mask) < Wanted) delays = (now & ~Mask) | Wanted;
        setProperty("PanelPowerOffDelay", ((delays & Mask) >> 16) / 10, 32); // ms
    }
    // Publish only what the firmware reports now.
    IOReturn refresh() {
        slowPanelPowerOff();
        uint32_t power = 0, level = 0;
        if (!firmware.status(Power, power) || !firmware.status(Level, level) ||
            (power & ~1U) != 0x00010000 || (level & ~0xFFU) != 0x0001FF00) {
            removeProperty("ScreenPadPower");
            removeProperty("ScreenPadLevel");
            return kIOReturnNotReady;
        }
        setProperty("ScreenPadPower", power & 1, 32);
        setProperty("ScreenPadLevel", level & 0xFF, 32);
        return kIOReturnSuccess;
    }
    uint32_t published(const char *key) {
        auto number = OSDynamicCast(OSNumber, getProperty(key));
        return number ? number->unsigned32BitValue() : UINT32_MAX;
    }
    IOReturn setLevel(uint32_t level) {
        const bool accepted = firmware.request(Level, level);
        // The controller applies a level shortly after it accepts the request.
        for (int i = 0; i < 10; ++i) {
            if (refresh() == kIOReturnSuccess && published("ScreenPadLevel") == level) return kIOReturnSuccess;
            IOSleep(20);
        }
        return accepted ? kIOReturnIOError : kIOReturnNotPermitted;
    }

public:
    IOService *probe(IOService *provider, SInt32 *score) override {
        return Firmware::matches(provider) ? IOService::probe(provider, score) : nullptr;
    }
    bool start(IOService *provider) override {
        if (!IOService::start(provider)) return false;
        firmware.atk = OSDynamicCast(IOACPIPlatformDevice, provider);
        lock = IOLockAlloc();
        if (lock) sleepNotice = registerPrioritySleepWakeInterest(sleepNotified, this);
        if (!firmware.atk || !sleepNotice) {
            stop(provider);
            return false;
        }
        joinPower(this, provider);
        registerService();
        return true;
    }
    void stop(IOService *provider) override {
        if (sleepNotice) {
            sleepNotice->remove();
            sleepNotice = nullptr;
        }
        PMstop();
        IOService::stop(provider);
    }
    void free() override {
        if (lock) IOLockFree(lock);
        IOService::free();
    }
    IOReturn setPowerState(unsigned long state, IOService *) override {
        if (!state) {
            asleep = true;
            padOff();
        } else {
            woken = asleep;
            asleep = false;
            thread_t thread;
            if (!OSBitOrAtomic(1, &waking)) {
                retain();
                if (kernel_thread_start(wake, this, &thread) == KERN_SUCCESS) {
                    thread_deallocate(thread);
                } else {
                    release();
                    waking = 0;
                }
            }
        }
        return kIOPMAckImplied;
    }
    IOReturn setProperties(OSObject *properties) override {
        if (!allowed()) return kIOReturnNotPrivileged;
        auto dict = OSDynamicCast(OSDictionary, properties);
        if (!dict || dict->getCount() != 1) return kIOReturnBadArgument;
        IOLockLock(lock);
        const IOReturn result = handle(dict);
        IOLockUnlock(lock);
        return result;
    }
    IOReturn handle(OSDictionary *dict) {
        if (dict->getObject("Refresh")) return refresh();
        auto number = OSDynamicCast(OSNumber, dict->getObject("ScreenPadLevel"));
        const uint64_t value = number ? number->unsigned64BitValue() : 0;
        if (value < 10 || value > 255) return kIOReturnBadArgument; // Windows never sets it below 10
        if (darkened && waking) { // the wake lights it at this level
            before = static_cast<uint32_t>(value);
            return kIOReturnSuccess;
        }
        IOReturn result = refresh();
        if (result != kIOReturnSuccess) return result;
        if (published("ScreenPadPower") != 1) return kIOReturnOffline;
        result = setLevel(static_cast<uint32_t>(value));
        if (result == kIOReturnSuccess) darkened = false;
        return result;
    }
};
OSDefineMetaClassAndStructors(UX582PanelFirmware, IOService)
