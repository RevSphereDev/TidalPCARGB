#pragma once

// Pretends to be the service of a PC like this one, on a pipe of its own. No light, no sensor chip and no memory
// bus is touched. The CPU temperature is made up, the music and all other temperatures are real.
// To see it, start the Debug build of the app with the environment variable TIDAL_PIPE=TidalPCARGB-Demo.
int RunDemo(int seconds);
