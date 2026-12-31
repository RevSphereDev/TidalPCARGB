# TidalPCARGB

One Windows app for all RGB lights of a PC. A small service controls the lights in the background, so they keep running when the window is closed.

![The app with moving lights: Tide, Rainbow wave, Comet, a color that follows the CPU temperature, and Music bars](docs/app.gif)

*Tide, Rainbow wave, Comet, Tide with the color of the CPU temperature, and Music bars. Recorded with demo devices.*

- Effects such as Tide, Rainbow wave, Comet and Breathing, or a color for every single LED
- Colors can follow a temperature (graphics card, SSD, and the CPU on supported motherboards) or the music that is playing
- Lights can show the colors of the main screen. Only a grid of 32 x 18 average colors is used. The picture is never saved or sent, and an icon next to the clock shows when the screen is being read
- [Make your own effects](effects/README.md) with a small script. Scripts run in a sandbox, without access to your files or the internet
- No extra kernel driver. Memory Integrity in Windows can stay on
- Colors are never saved in the devices, because their memory wears out

This is a young project. Few devices are supported so far, and most of them were only tested by one person.

## Supported devices

| Device | Works for |
|---|---|
| Motherboard Gigabyte X570 AORUS PRO WIFI, with its RGB and ARGB headers | 1 user |
| Keyboard ASUS TUF Gaming K3 Gen II | 1 user |
| Graphics card Gigabyte RX 7700 XT Gaming OC | 1 user |
| Memory G.Skill Trident Z RGB (`F4-…GTZR`), only on the motherboard above | 1 user |
| Other Gigabyte motherboards with the RGB chip `048D:8297` | Not tested |
| Keyboards and mice that support Windows Dynamic Lighting | Not tested |

A device is **experimental** until enough users have confirmed it: 3, or 5 for memory and graphics cards. The app sends nothing to an experimental device until you turn it on.

Is your device missing? [Request it](../../issues/new/choose), or [add it yourself](CONTRIBUTING.md).

## Install

Windows 10 (2004 or later) or Windows 11, 64 bit.

Download the setup file from [Releases](../../releases) and run it. It is not signed yet, so Windows shows a warning. Only download it from this page.

The app tells you when there is a new version. For that it asks GitHub when you open it, and once a day while it is open. It sends only its own name and version. To turn this off, click **...** at the bottom left.

Turn off the lighting in other RGB programs (Armoury Crate, RGB Fusion, iCUE and others). Two programs that control the same lights make them flicker.

## Test your lights

A device can accept every color without an error and still stay dark. Only you can see that. Open the device in the app and click **Test the lights**. It takes a minute, and the result helps everybody with the same device.

The result contains the device, its hardware ID and firmware, the version of the app and your answers. You see all of it before you send it.

## Build

You need Visual Studio 2026 with the workloads for C++ and .NET desktop, the .NET 10 SDK and Git for Windows.

```
scripts/build.sh
```

This builds everything and runs all tests. They touch no real lights. `Installer\BuildAndPackage.ps1` makes the setup file and also needs Inno Setup 6.

## License

GPL-2.0-or-later, with an additional permission for the Windows App SDK. See [LICENSE](LICENSE) and [LICENSE-NOTES.md](LICENSE-NOTES.md).

This project is not connected to the makers of the devices. It comes without any warranty.
