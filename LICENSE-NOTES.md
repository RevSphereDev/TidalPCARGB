# License of TidalPCARGB

Copyright (C) 2026 RevSphereDev and the contributors of TidalPCARGB

TidalPCARGB is free software. You can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, either version 2 of the License, or (at your option) any later version. The full text is in the file `LICENSE`.

TidalPCARGB is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.

SPDX-License-Identifier: GPL-2.0-or-later

## Additional permission for the app

The app (`src/TidalPCARGB.Client`) uses the Windows App SDK of Microsoft, which has its own license. Therefore the authors give this additional permission:

> As a special exception, the copyright holders of the code in `src/TidalPCARGB.Client` give you permission to combine it with the Microsoft Windows App SDK, WebView2 and .NET, and to distribute the result. You must follow the GNU General Public License for all parts that are not from Microsoft.

This permission is only for the app. It does not cover the lighting service (`src/TidalPCARGB.Service` and `src/TidalPCARGB.Core`), which does not use these libraries.

## Code from other GPL projects

Code from a project with a compatible license, such as OpenRGB (GPL-2.0-or-later), may only go into the **service**, never into the app, because its authors did not give the permission above. Keep the original copyright and license lines, and say where the code comes from.

## Lua

The service contains the script language [Lua](https://www.lua.org/) 5.4.9, Copyright (C) 1994-2026 Lua.org, PUC-Rio, under the MIT license. The text is in `src/TidalPCARGB.Core/third_party/lua/LICENSE.txt`.
