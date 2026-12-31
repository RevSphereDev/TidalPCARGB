# Device files

One file per device model. A new model with a chip that TidalPCARGB already knows needs only such a file. A new chip needs a driver in C++.

The name of the file does not matter to the program. Use the maker and the model, in small letters. A file with a mistake is skipped, and the log says why. The tests check every file here.

| Field | For | What it is |
|---|---|---|
| `driver` | all | `ite8297`, `asus-keyboard`, `gigabyte-gpu` or `none` |
| `name` | all | Name shown in the app |
| `confirmedBy` | all except `none` | How many users did the light test with everything right. **Start with 0** |
| `problem` | all except `none` | Only if a user reported something wrong: what it is. The device is then experimental again |
| `usb` | `asus-keyboard`, `none` | USB ID, for example `0B05:1B30` (Device Manager > Details > Hardware Ids) |
| `board` | `ite8297` | Name of the motherboard, exactly as `TidalPCARGB.Service.exe --list` shows it |
| `zones` | `ite8297` | The lights on the board: `id` (small letters, digits and `-`), `name`, and `output` of the chip (0 to 4). Each output only once |
| `pci` | `gigabyte-gpu` | All four PCI IDs: vendor, device, subvendor, subdevice |
| `i2cAddress` | `gigabyte-gpu` | Address of the LED controller. Only addresses that the program allows (`62`) |
| `kind` | `none` | `mouse`, `keyboard` or `other` |
| `title`, `message` | `none` | Why the device cannot be lit |

Drivers:

- `ite8297`: Gigabyte motherboards with the chip USB `048D:8297`. The ARGB headers are always there, so they are not in the file.
- `asus-keyboard`: ASUS keyboards that stay dark with Windows Dynamic Lighting.
- `gigabyte-gpu`: AMD graphics cards of Gigabyte with an RGB Fusion 2 controller.
- `none`: a device without lights that can be controlled. The app then says so.

A device is **experimental** until 3 different users have confirmed it (5 for graphics cards). Until then, nothing is sent to it before the user turns it on in the app.

Memory sticks and the BIOS functions of motherboards are not here on purpose. A mistake there can damage hardware, so they stay in the code.
