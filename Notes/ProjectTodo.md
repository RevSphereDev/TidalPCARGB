# TidalPCARGB - Project Todo

One app to control every RGB/ARGB light in the PC, like OpenRGB or SignalRGB.
A **C++ Windows service** talks to the hardware. A **WinUI 3 client** is the interface.

`[x]` = done and tested. `[ ]` = not done yet. If something is written but not tested on real hardware, the line says so.

---

## Where we are

**Now (2026-12-31):** Version 0.5.1 is installed on this PC as a Windows service. All lights work: motherboard, LED strips and fans, graphics card, keyboard and memory. New: the colors can follow a temperature or the music ([Phase 9](#phase-9---lights-that-follow-the-pc)). The installed service reads the real CPU temperature and hears the music.

**Waiting on you:**
1. Look at the real lights: Tide with the color of the CPU temperature, Music bars and Music pulse. Is the CPU temperature in the app the same as in HWiNFO?
2. The rest of [Check by eye](#check-by-eye): the number of LEDs on the strips and the zone names.
3. After the next restart of the PC: do all lights start by themselves, also the memory?

**Next:** make TidalPCARGB open source, so that other people can add and test devices we do not have. The whole plan is in [Open source plan](#open-source-plan). Step 1 is installed. The repo is public, and every new version is released there. Effects as scripts (step 3) are installed here with version 0.4.0. They look right on the real lights. Since 0.4.1 the app tells about new versions. Now: more sources (step 4). The screen colors are installed here with version 0.5.1 (0.5.0 was never published). They work on the real lights, and 0.5.1 is the version on GitHub. Next: load of the processor and the graphics card, then key presses.

**Later:** use less processor time for the memory and the graphics card (Phases 7 and 8).

---

## How to run it

The app is in the Start menu. The lights start with Windows and keep running when you close the window.

**After a code change:**
1. Build: `scripts/build.sh` in Git Bash (builds everything and runs all tests), or open `TidalPCARGB.slnx` in Visual Studio 2026.
2. Raise the version in `src\TidalPCARGB.Client\TidalPCARGB.Client.csproj` and `src\TidalPCARGB.Core\ipc\Api.h`. The installer refuses the same version.
3. Run `Installer\BuildAndPackage.ps1`, then the new `Installer\Output\TidalPCARGB-Setup-<version>.exe`. It updates the installed version and keeps the settings.

**Without the service** (for example on another PC): double-click `build\Release\TidalPCARGB.Client\TidalPCARGB.exe` in File Explorer. The memory lights do not work this way. Before you build again, stop it with **...** at the bottom left > **Stop controlling the lights**, because it locks its files.

| What | Where |
|---|---|
| Git repository | `github.com/RevSphereDev/TidalPCARGB`, branch `main` (public). Older history: only on the local git server |
| Installed program | `C:\Program Files\RevSphereDev\TidalPCARGB`, remove it in the Windows settings under Installed apps. A PC that had 0.3.0 or older keeps its old folder `TidalWaveDev` |
| Settings and log, started from the app | `%LOCALAPPDATA%\TidalPCARGB` |
| Settings and log, as a Windows service | `%ProgramData%\TidalPCARGB` |
| List devices without changing any light | `TidalPCARGB.Service.exe --list` (`--list open` also asks experimental devices for details) |
| Known device models | `devices/*.json`, explained in `devices/README.md` |
| Effects that come with the app | `effects/`, explained in `effects/README.md` |
| Your own effects | Folder `Effects` next to the settings. The app opens it with **Open the folder for your own effects** |
| Show the temperatures and the music levels | `TidalPCARGB.Service.exe --probe-signals` (CPU: as administrator) |
| Try the app without real lights | `TidalPCARGB.Tests.exe --demo 600`, then start the Debug app with the environment variable `TIDAL_PIPE=TidalPCARGB-Demo` |

### Check by eye

- [x] All lights move like the picture in the app (2026-12-30)
- [x] Keyboard: the colors match the picture in the app (2026-12-30)
- [ ] D_LED1 and D_LED2: set the number of LEDs. Raise it until the last LED lights up
- [x] Red, green and blue are not mixed up on the strips (2026-12-30)
- [ ] Each zone name is right. The bulb button blinks one zone: Back I/O cover, PCIe area, LED_CPU, LED_C
- [x] No flicker (2026-12-30). If it ever starts: turn off lighting in Armoury Crate. Dynamic Lighting in the Windows settings must stay off, because it makes this keyboard dark

---

## Hardware on this PC

Read from the real devices on 2026-12-30.

| Device | Connection | LEDs | How we control it | Status |
|---|---|---|---|---|
| **Motherboard** Gigabyte X570 AORUS PRO WIFI, chip IT8297 fw 1.0.6.0 | USB `048D:8297`, HID `FF89:00CC` | Onboard zones and 12 V RGB headers, 1 color each | HID feature reports, 64 bytes | Works, zone names not checked yet |
| **ARGB headers** D_LED1 and D_LED2 | Same chip | Per LED. A strip cannot report its length, so you set the count in the app | Same. Color order from the chip: D_LED1 = GRB, D_LED2 = BGR | Works, LED count not set yet |
| **Keyboard** ASUS TUF Gaming K3 Gen II | USB `0B05:1B30`, HID `FF00:0001` for colors, `0059:0001` for key positions | 97 keys, positions reported by the keyboard | ASUS Aura commands | Works |
| **Memory** 4x G.Skill Trident Z RGB `F4-3600C18-16GTZR` | SMBus, ENE controller `DIMM_LED-0103` | 5 per stick | Functions of the motherboard BIOS, no extra driver | Works. Needs the Windows service |
| **Graphics card** Gigabyte RX 7700 XT Gaming OC | PCI `1002:747E` / `1458:2414`, I2C `0x62` | Logo | AMD driver library (ADL) | Works |
| **Mouse** ASUS TUF Gaming M4 Wireless | USB `0B05:19F4` | **None** | Nothing to control: this model has no RGB, only a DPI light | Shown as "Not lit" |

What the colors can follow:

| Source | How we read it | Status |
|---|---|---|
| CPU, chipset and motherboard temperature | Sensor chip IT8688E, through functions of the motherboard BIOS | Works (first values: 50, 39 and 27 °C). Needs the Windows service |
| Graphics card temperature | Windows | Works |
| Temperature of the SSDs (Samsung 990 PRO and 970 EVO Plus) | Windows. NVMe drives only | Works |
| Music | Windows, from the default sound output | Works |

---

## Rules we do not break

- **Never write to flash.** Colors go to temporary memory only. No "save to device" commands, because flash wears out.
- **SMBus uses an allow-list.** Only known LED controller addresses. Never `0x30-0x37` or `0x50-0x57`: that is the SPD chip, and a bad write there can kill a memory stick.
- **BIOS functions: only 98, 103, 104, 105 and 107** (SMBus transfers) **and 110 and 111** (sensor chip), and only on boards whose BIOS code was read first. The same interface can change voltages.
- **The sensor chip is only read.** The same chip runs the fans. Function 111 only writes the register numbers `0x58`, `0x2B`, `0x2E` and `0x29`, and only to port `0xA45`. Nothing is ever written to port `0xA46`.
- **Leave the unknown chips alone.** On this board, `0x3A`, `0x70` and `0x71` are other chips, not memory sticks.
- **GPU I2C only on an exact PCI ID match**, and only at the known LED address.
- **No vulnerable drivers.** No WinRing0, inpout32, gdrv or AsIO. Memory Integrity stays ON.
- **Code from OpenRGB only in the service, never in the app.** Both are GPL-2.0-or-later, so its drivers may be reused. Keep its copyright lines and say where the code is from. The app needs an extra permission that the authors of OpenRGB did not give, see `LICENSE-NOTES.md`. So far nothing is copied.

---

## Architecture

```
WinUI 3 client (C#, normal user)            src/TidalPCARGB.Client
        |  named pipe \\.\pipe\TidalPCARGB, JSON messages
C++ service (LocalSystem, starts with Windows)   src/TidalPCARGB.Service, src/TidalPCARGB.Core
        |- Effect engine: one thread per device, so slow memory never slows the keyboard
        |- Signals: temperatures and music that the colors can follow. Only measured while a light needs them
        |- Device drivers: motherboard | ASUS keyboard | LampArray | memory | GPU
        '- Hardware access: USB HID | SMBus and sensor chip (motherboard BIOS) | GPU I2C (ADL) | Windows sound
```

Effects run in the service, so lights keep working when the client is closed.
All pipe messages are in `src/TidalPCARGB.Core/ipc/Api.cpp`.

---

## Phase 0 - Research
- [x] Identify every RGB device on this PC
- [x] Find out why the old `AorusArgb` project never worked: wrong USB IDs (`0C02`, `239B`), and its Gigabyte SDK needs `gdrv.sys`, which Memory Integrity blocks
- [x] Read info from the motherboard chip and all 97 key positions from the keyboard
- [x] Find a way to the SMBus that works with Memory Integrity: functions of the motherboard BIOS, through the driver that is part of Windows

## Phase 1 - Solution skeleton
- [x] C++ service project builds (C++20, x64)
- [x] WinUI 3 client project builds (C#, .NET 10, Windows App SDK 2.7)
- [x] Test projects build and run: 143 tests for the service, 31 for the client
- [ ] `TidalPCARGB.slnx` opens in Visual Studio 2026 (builds with its MSBuild, not opened in the program yet)

## Phase 2 - Service core
- [x] Runs as a normal program
- [x] Runs as a Windows service
- [ ] Starts with Windows (set up, but the PC was not restarted since)
- [x] Logging
- [x] HID access layer (find, open, read, write)
- [x] Device model: device -> zone -> LED with position
- [x] Settings saved and restored after a restart

## Phase 3 - USB devices
The devices accept all colors: more than 25,000 updates without an error.
- [x] Motherboard onboard zones
- [x] ARGB headers D_LED1 and D_LED2, with LED count setting
- [x] Keyboard, all 97 keys, 30 pictures per second
- [ ] General driver for other keyboards and mice with HID LampArray (written, but no device here shows its colors)
- [x] "Identify" blinks one zone so you can see which one it is
- [ ] **You:** confirm by eye that each zone name matches the real light

## Phase 4 - Effects
- [x] Off, Static, Breathing, Color cycle, Rainbow wave, Tide, Comet, Twinkle
- [x] Custom color per LED
- [x] Speed, brightness, direction, master brightness
- [x] Colors are corrected for LEDs, so the lights look like the picture in the app

## Phase 5 - Pipe API
- [x] Named pipe server, local users only
- [x] Bad or oversized messages cannot crash the service
- [x] Live LED colors for the preview

## Phase 6 - WinUI client
- [x] Device list and live preview (keyboard drawn with its real layout)
- [x] Effect, color, speed and brightness controls
- [x] Paint single LEDs by clicking or dragging
- [x] Apply to one zone, one device or everything
- [x] LED count for ARGB headers
- [x] Opening the app starts the lights
- [x] Clear message when the service is not running, with a Start button
- [x] Warning when other RGB software is fighting for the lights (Armoury Crate, Windows Dynamic Lighting and others)
- [x] Light and dark theme

## Phase 7 - Memory modules
- [x] SMBus layer with the address allow-list (tested against a simulated bus)
- [x] ENE memory driver, tested against a simulated bus first
- [x] No PawnIO: the sticks are reached through the BIOS functions of the motherboard
- [x] Read-only check on the real sticks: `TidalPCARGB.Service.exe --probe-memory` as administrator
- [x] Light the real sticks: red, green, blue and white are right (2026-12-30)
- [x] "Stick 1" in the app is the stick next to the processor (2026-12-30)
- [x] A moving effect on the sticks is smooth (2026-12-30)
- [ ] Use less processor time: about 35% of one core with the memory lights on, 9% without
- [ ] Other motherboards: each one must be added to `GigabyteBios.cpp` after its BIOS code was read. That brings the memory lights and the CPU temperature

## Phase 8 - Graphics card
- [x] ADL I2C access
- [x] Gigabyte GPU driver
- [x] Works from the Windows service too
- [ ] Find out which of the 4 chip zones lights the logo. Now the driver sets all 4, and this card alone needs 11% of one processor core (everything else together needs 1%)

## Phase 9 - Lights that follow the PC
- [x] Every effect with colors can take them from a temperature or from the music, for example Tide by CPU temperature (tested in the demo)
- [x] You choose three colors (cool, warm, hot) and the two temperatures for cool and hot
- [x] New effects: Music bars (low tones on the left, high tones on the right) and Music pulse (lights up with the beat), tested in the demo with a test song
- [x] Temperatures of the graphics card and the SSDs
- [x] Temperatures of the CPU, the chipset and the motherboard, read from the real chip (2026-12-30)
- [x] The music works at any volume. After 30 seconds of silence the app stops listening, and it hears music again within 0.1 seconds
- [x] Music from the Windows service, tested with a test song on the installed version (2026-12-30)
- [x] Processor time: 0.1% of one core for a temperature, 1% for the music
- [ ] **You:** look at both on the real lights
- [ ] **You:** compare the CPU and chipset temperature with HWiNFO

A program that uses the sound output alone ("exclusive mode") cannot be heard.

## Phase 10 - Finish
- [ ] Sleep, wake and unplugging devices (written, not tested on the real PC)
- [ ] Tray icon, profiles, start the app with Windows
- [x] `Installer\BuildAndPackage.ps1` makes `Installer\Output\TidalPCARGB-Setup-<version>.exe` (Inno Setup, like DirIQ). .NET and the Windows App Runtime are inside
- [x] Installer tried on this PC without its windows (silent): install, update, uninstall, and it refuses the same or an older version. The update from 0.1.0 to 0.2.0 kept all settings (2026-12-30)
- [ ] Installer tried by hand with its windows, and on another PC

## Ideas
- [ ] White balance per device, if white looks blue or yellow on some lights
- [ ] Your own names for zones, for example "Front fans" instead of "D_LED1"
- [ ] Give the onboard zones, the graphics card and the keyboard back to their own effect on exit. Now they keep the last color until the PC is off

---

## Open source plan

Agreed on 2026-12-31. The steps are done in this order.

### Step 1 - Device files, "Experimental" and light test
- [x] One small JSON file per device model in `devices/`. A new model with a known chip needs only such a file, no C++. A file with a mistake is skipped, and the tests check every file
- [x] A device that not enough users have confirmed is "Experimental": nothing is sent to it until the user turns it on (tested in the demo)
- [x] The devices of this PC stay on, because the saved settings already have them on. The app shows "Works for 1 user" for them
- [x] Light test in the app: red, green, blue, white, a moving effect, then every zone blinks. After each a question with Yes and No, and "Nothing is connected" for the zones of a motherboard (tested in the demo)
- [x] The result can be copied
- [x] "Send result" opens a filled-in GitHub form. It works for everybody once the repo is public
- [x] Version 0.3.1 from GitHub is installed on this PC, as an update of 0.3.0. All four devices answer, and the settings are unchanged (2026-12-31)
- [x] **You:** do the light test on the real devices: all right (2026-12-31)

### Step 2 - Public GitHub repo and first release
- [x] You are signed in to GitHub on this PC, account `RevSphereDev` (2026-12-31)
- [x] License: GPL-2.0-or-later, like OpenRGB (`LICENSE`). `LICENSE-NOTES.md` has an extra permission for the Windows App SDK of Microsoft, which the app needs
- [x] The installer contains the license and the license texts of all parts from others
- [x] Animated picture of the app in the README (`docs/app.gif`), recorded with the demo devices (2026-12-31)
- [x] README, guide for contributors, forms (device request, test result, bug), checklist for pull requests. Written, not seen on GitHub yet
- [x] GitHub Actions builds and runs all tests, in Debug and Release (`.github/workflows/build.yml`), about 5 minutes (2026-12-31)
- [x] Automatic release (`release.yml`): when the version on `main` is new, GitHub builds, tests and publishes it. First used for 0.4.0 (2026-12-31)
- [x] The repo on GitHub starts with a new first commit that uses the noreply address of GitHub (2026-12-31). Before it became public, all of it was searched for private data
- [x] Public name of the account, the authors and the publisher in the installer: `RevSphereDev`
- [x] The repo is public (2026-12-31)
- [x] The address of the repo is in `src/TidalPCARGB.Client/Services/GitHub.cs`, and the labels for the forms exist
- [x] First release with the setup file: 0.3.1 (2026-12-31). It is not signed, so Windows shows a warning. SignPath signs open source programs for free
- [x] The app tells when there is a new version, with a button to the download page. It asks GitHub when it opens and once a day after that. Can be turned off under **...** (tested in the demo with a pretend release, 2026-12-31). Comes with 0.4.1
- [x] Page with a download link on the website: https://tidal-wave.dev/tidalpcargb. Its download address always leads to the newest installer on GitHub (2026-12-31)
- [ ] Sign the program files, for example through SignPath Foundation (free, but they decide)
- [ ] A script counts the test results per device, one vote per GitHub account, and opens a pull request. You decide by merging it

### Step 3 - Effects from contributors
Two kinds of modules. An **effect** decides how the colors move. A **source** is what lights can follow: a temperature, the music, later the screen.

- [x] Guide for contributors: how to add an effect or a source in C++ (`CONTRIBUTING.md`). Such an effect comes with the next version of the app
- [x] Effects as scripts in Lua, one folder per effect: `effect.lua`, and `effect.json` with name, author and number of colors. They come with the app or lie in the user's own folder. A change is noticed at once (tested in the demo)
- [x] A script gets the place of each LED, the time, the colors and the music, and returns colors. The colors can follow a temperature or the music, as for all other effects
- [x] Scripts run in `TidalPCARGB.EffectHost.exe`, in a Windows sandbox (AppContainer) without any rights. A script that is broken or too slow is stopped, the lights show the Tide, and the app says why (tested in the demo)
- [x] The sandbox also works for the installed service, which runs as the user SYSTEM. It loads all five effects, and notices new files in the user's folder (2026-12-31)
- [x] An effect needs no change in the app: colors, speed and direction come from its JSON file, and its little picture from the script itself
- [x] The tests run every effect in `effects/` on a single light, two strips and a keyboard. So GitHub also does this for every pull request
- [x] Five example effects: Aurora, Beat wave, Fire, Ripple, Scanner
- [x] **You:** look at the new effects on the real lights: all good (2026-12-31)
- [ ] Settings of its own for an effect, for example "size of the flames". Only if somebody needs it

### Step 4 - More sources
Sources are C++ in the service, because they need access to the PC. New ones come with a new version of the app.

- [x] The screen: the effect **Screen colors**, and `screen(x, y)` for scripts. A small helper program with a tray icon (`TidalPCARGB.Screen.exe`) reads the main screen, because a Windows service cannot see it. It runs only while a light uses the screen, and passes on only a grid of 32 x 18 average colors (tested with the demo lights, 2026-12-31: colors as in a screenshot, 10 to 55 ms delay until the service has them, 2% of one processor core)
- [x] The installed service starts the helper for the signed-in user. In 0.5.0 it was not allowed to, because the service had given up the rights for it. Works since 0.5.1 (tested with the logo of the graphics card, 2026-12-31)
- [x] After locking and unlocking the PC, the lights follow the screen again (confirmed by you, 2026-12-31)
- [ ] Not tested, because this PC does not have them: a turned screen, an HDR screen, several screens
- [x] **You:** look at the screen colors on the real lights: all working (2026-12-31)
- [ ] Load of the processor and the graphics card
- [ ] Key presses, for effects that start at the key. To decide first: this must never become a way to read what the user types

### Step 5 - Effects page
- [ ] A page in the app to download effects from GitHub

### Rules for devices from other people
- **Drivers come as source code** in pull requests, never as a DLL to download. A new model with a known chip is a JSON file. A new chip is a C++ driver with tests against a simulated chip.
- **Confirmed** means: 3 different GitHub accounts did the light test and everything was right. For memory and graphics cards it is 5, and you read the code yourself. The test of the developer does not count.
- **One "No"** makes the device experimental again until somebody has looked at it. An important change of the driver needs new confirmations.
- **The safety rules stay in the code.** A device file cannot change which memory, graphics card or BIOS addresses are used.
- **A test result contains** the device, its hardware ID, its firmware, the version of the app and the answers. No serial numbers and no PC name. The user sees everything before sending it.
- **GitHub is the only host**: code, issues, builds and releases. A GitHub account is only needed to send a result.

---

## More devices, by request

Add requests here with the USB ID (Device Manager > Details > Hardware Ids).

- [ ] _nothing requested yet_

### How to add a device

**Known chip:** add a file in `devices/`. `devices/README.md` explains the fields. Start with `"confirmedBy": 0`.

Keyboards and mice that work with Windows Dynamic Lighting should work without a file or new code. Look at the real lights to be sure: the TUF Gaming K3 Gen II accepts these colors without an error, but stays dark.

**New chip:**

1. **Learn the protocol.** OpenRGB is a good place to read about it. Its code may be reused in the service, see [Rules](#rules-we-do-not-break).
2. **Write the driver** in `src/TidalPCARGB.Core/devices/`: a class with `Info`, `Begin`, `Show` and `End` from `LightingDevice.h`. `GigabyteGpu.cpp` is the smallest example. `Show` gets colors that are already corrected for LEDs.
3. **Test it** against a fake chip in `tests/TidalPCARGB.Tests/`, before it touches real hardware.
4. **Add it** to `DeviceModels.cpp` (the fields of its file) and `DeviceCatalog.cpp` (how to find it), matched by its exact ID.
5. **Do the light test in the app** and look at the real lights. A device can accept every color without an error and still stay dark or stand still. This keyboard did both.

The app shows the new device without any change. A device that is there but has no lights gets a file with the driver `none`.

---

## Decisions

| Date | Decision | Why |
|---|---|---|
| 2026-12-30 | Client in C# | Fastest way to build WinUI, and most of your WinUI apps already use it |
| 2026-12-30 | Keyboard colors through the ASUS commands, not HID LampArray | With LampArray the keyboard accepted every color but stayed dark, for this app and for Windows. LampArray still gives the exact key positions |
| 2026-12-30 | The keyboard gets each picture as a whole: every packet says how many keys are still to come | Before, each of the 7 packets counted as its own picture. Still colors worked, but animations stood still |
| 2026-12-30 | Colors are corrected for LEDs just before they go to a device (gamma 2.2) | LEDs show middle colors much brighter than a screen does. Without this the Tide wave lost 40% of its color difference and seemed to stand still |
| 2026-12-30 | Memory through the BIOS functions, not PawnIO | You asked for no PawnIO. The BIOS functions need no extra driver and work with Memory Integrity on. The price: every motherboard model must be checked and added. Before the first try on the real sticks, the BIOS code of this board ran in a simulator with our commands |
| 2026-12-30 | Effects run in the service | Lights keep working with the client closed |
| 2026-12-30 | Opening the app starts the lights, but only once | Before, nothing happened until you pressed Start. After you stop the lights on purpose, they stay off until you press Start or open the app again |
| 2026-12-30 | Memory lighting is off by default | Until it is on, nothing at all is sent to the memory bus. It shares that bus with chips that must not be touched |
| 2026-12-30 | Inno Setup installer like DirIQ, with .NET and the Windows App Runtime inside | Nothing else has to be installed on another PC. It replaced the scripts `install.ps1` and `uninstall.ps1` |
| 2026-12-30 | The service only installs from Program Files | It has high rights. From a normal folder, any program could replace it and get those rights |
| 2026-12-30 | NuGet packages lie in `packages/` in this folder (900 MB, not in git) | Drive C: is nearly full. You can delete the folder, a build downloads it again |
| 2026-12-30 | The color source is a choice next to the effect, not an effect of its own | You wanted Tide with the color of the CPU temperature. This way every effect with colors can do that, also with the music |
| 2026-12-30 | CPU temperature through the BIOS functions | Windows does not offer it to programs, and other tools bring their own driver for it. As for the memory, each motherboard must be added |
| 2026-12-30 | The volume that is set in Windows is calculated out of the music | Windows hands out the music after its volume control. Without this, the lights would stay dark at a low volume |
| 2026-12-30 | The service listens only while a light needs the music, and rests in silence | Windows keeps the PC awake while a program listens. No sound is stored or sent anywhere, and no microphone is used |
| 2026-12-31 | Open source on GitHub, drivers only as source code | You do not have all devices to test. Code can be read before it is merged, a downloaded DLL cannot, and the service has high rights |
| 2026-12-31 | A device file has a number of users, not a status | The app works out "Experimental" or "Confirmed" from it, so the two can never disagree. The limits are in `LightingDevice.h` |
| 2026-12-31 | A device that was already used stays on when its model is experimental | An update must not turn off lights that work |
| 2026-12-31 | Effects are Lua scripts in a sandbox program of their own | Lua is small and made for this. The service has high rights and scripts come from strangers, so the service never runs them itself and does not trust the answers |
| 2026-12-31 | The service reads the user's effects, but no links | A link could make the service with its high rights show a file that the user may not read |
| 2026-12-31 | The screen helper ends when no light uses the screen, and shows an icon while it runs | Nobody should wonder whether the app watches the screen. The picture never leaves the helper, only 576 average colors do |
| 2026-12-31 | The service keeps three more Windows rights, and the sandbox of the scripts loses all of its rights before it runs | Windows requires them to start the screen helper for the signed-in user. The scripts must never get them |
| 2026-12-31 | Not in the Microsoft Store for now | Its rules generally do not allow a Windows service that is not from Microsoft, and all files must be signed. The memory lights need the service |
| 2026-12-31 | Colorful parts of the screen count more than gray ones | A plain average of a colorful picture is a dull gray |
| 2026-12-31 | License GPL-2.0-or-later | Your choice. OpenRGB has the same one, so its drivers can be reused. Other people may use this code too, but must keep their changes open when they give them to others |
