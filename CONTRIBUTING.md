# Contributing

The best help is a device that we do not have. You do not have to write code for that: do the light test in the app and send the result.

## Add a device

**With a chip that is already supported:** add one JSON file in `devices/`. [devices/README.md](devices/README.md) explains the fields. Start with `"confirmedBy": 0`.

**With a new chip:** write a driver in C++.

1. Add a class in `src/TidalPCARGB.Core/devices/` that implements `LightingDevice.h`. `GigabyteGpu.cpp` is the smallest example.
2. Test it in `tests/TidalPCARGB.Tests/` against a simulated chip, **before** it touches real hardware.
3. Add the fields of its device file in `DeviceModels.cpp`, and how to find it in `DeviceCatalog.cpp`.
4. Do the light test in the app on the real device, and put the result into the pull request.

## Add an effect

An effect is a small function: it gets the place of each LED, the time, the colors of the user and the music, and returns a color. It works on every device at once and never talks to the hardware.

1. Add the effect to `EffectId` in `src/TidalPCARGB.Core/engine/Effects.h`, and to `kEffects` and `RenderZone` in `Effects.cpp`. `Cycle` is the smallest example.
2. Add its small picture in `src/TidalPCARGB.Client/ViewModels/LightingViewModel.cs`.
3. Add tests in `tests/TidalPCARGB.Tests/EffectsTests.cpp`.

Try it without real lights: start `TidalPCARGB.Tests.exe --demo 600`, then the Debug app with the environment variable `TIDAL_PIPE=TidalPCARGB-Demo`.

Later, effects will be scripts that need no C++ and no new version of the app.

## Add something that lights can follow

Lights can follow temperatures and the music. A new temperature goes into `src/TidalPCARGB.Core/devices/TemperatureSensors.cpp`. For anything else, open an issue first, because the app needs a place for it too. It must only measure while a light uses it, and it must not store or send what it measures.

## Safety rules

A mistake here can damage hardware. A pull request that breaks one of these rules is not merged.

- **Never write to flash.** No "save to device" commands. Colors go to temporary memory only.
- **SMBus:** only the addresses that `SmBus` allows. Never `0x30-0x37` and `0x50-0x57`: a bad write there can kill a memory stick.
- **Graphics cards:** only an exact match of all four PCI IDs, and only the I2C addresses that `AdlLibrary` allows. The same wires can reach a voltage controller.
- **BIOS functions:** only those already in use, and only on boards whose BIOS code was read first.
- **No kernel drivers** such as WinRing0, inpout32, gdrv or AsIO, and no DLL files in the repository.
- A new address in one of the lists above needs an explanation of how you know that it is right.

## When is a device confirmed?

When 3 different users did the light test and everything was right, or 5 for memory and graphics cards. The author of the driver does not count. If somebody reports a problem, the device is experimental again until it is solved. An important change of a driver starts the count again.

## Pull requests

- `scripts/build.sh` must succeed. It builds everything and runs all tests. GitHub runs it again for every pull request.
- One device or one topic per pull request.
- Say where your knowledge of the protocol comes from.
- Code from other projects needs a license that fits GPL-2.0-or-later. Keep its copyright lines. It may only go into the service, not into the app. [LICENSE-NOTES.md](LICENSE-NOTES.md) says why.
- Your contribution gets the license of this project, including the additional permission for the app.
