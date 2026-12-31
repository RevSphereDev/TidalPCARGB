# Light effects

Every folder here is one light effect: a small script and a file that describes it. No C++ and no build is needed to make one.

## Make your own

1. In the app, click **Open the folder for your own effects**.
2. Make a folder there, for example `my-effect`. Its name may have small letters, digits and `-`.
3. Put the two files below into it. The effect appears in the app at once.
4. Change the script and save it. The lights follow within a second. If there is a mistake, select the effect in the app: it names the line.

To change an effect that comes with the app, copy its folder and keep the name. Your copy then replaces it.

`effect.json`

```json
{
  "name": "My effect",
  "author": "Your name",
  "colors": 2,
  "directional": true
}
```

| Field | What it is |
|---|---|
| `name`, `author` | Shown in the app, up to 60 letters |
| `colors` | How many colors the user picks: 0, 1 or 2. With 1 or 2, the color can also follow a temperature or the music |
| `animated` | `false` if it does not move by itself. Then there is no speed. Normally `true` |
| `directional` | `true` if it can run the other way. Normally `false` |
| `sound` | `true` if it uses `now.sound`. Normally `false` |
| `screen` | `true` if it uses `screen(x, y)`. Normally `false` |

`effect.lua`

```lua
-- A wave between the two colors of the user.
function color(led, now)
  local wave = 0.5 + 0.5 * math.sin(2 * math.pi * (led.x - now.cycles))
  return mix(now.colors[1], now.colors[2], wave)
end
```

The language is [Lua 5.4](https://www.lua.org/manual/5.4/). `color` is called for every LED of every picture, and returns its color. If there is a function `frame(now)`, it is called once before each picture, for example to remember something. Every zone (a strip, a keyboard, a memory stick) has its own copy of the script with its own variables.

| `led` | What it is |
|---|---|
| `led.x` | Place from left (0) to right (1). Turned around by itself when the user wants the other way |
| `led.y` | Place from top (0) to bottom (1). Always 0 on a strip |
| `led.index`, `led.count` | Number of this LED, from 1, and of all LEDs in the zone |
| `led.name` | Name of the key on a keyboard, otherwise mostly empty |

| `now` | What it is |
|---|---|
| `now.cycles` | Goes up by 1 each time the effect should repeat. Use this for movement: it follows the speed that the user sets |
| `now.seconds` | Time in seconds, whatever the speed is |
| `now.colors` | The colors of the user, `now.colors[1]` and `now.colors[2]` |
| `now.sound.bass`, `now.sound.loudness` | From 0 to 1. `bass` jumps with every beat |
| `now.sound.tones` | 24 numbers from 0 to 1, from the lowest tone to the highest |
| `now.width`, `now.height` | Size of the zone in millimeters. Both are 0 for a single light |

| Function | What it does |
|---|---|
| `rgb(r, g, b)` | A color, each part from 0 to 255 |
| `hsv(hue, saturation, value)` | A color. `hue` from 0 to 360, the other two from 0 to 1 and not required |
| `mix(a, b, part)` | A color between two others: 0 is `a`, 1 is `b` |
| `dim(color, level)` | Darker: 1 leaves it, 0 is black |
| `screen(x, y)` | The color of the main screen at a place: `x` from left (0) to right (1), `y` from top (0) to bottom (1) |

A script never gets the picture of the screen, only a grid of 32 x 18 average colors. That is too little to read anything.

You also have `math`, `string`, `table` and `utf8` of Lua. The brightness is applied after the script.

## Limits

A script can only calculate. It has no functions for files, programs or the internet, and it runs in a Windows sandbox that does not allow them either. A picture may take 50 milliseconds, but aim for less than 1. A script that is too slow three times or makes a mistake is stopped, and the lights show the Tide until its file changes.

## Share it

Open a pull request that adds your folder here. The tests run every effect on a single light, two strips and a keyboard, in both directions. It then comes with the next version of the app. By sharing it, you give it the [license of this project](../LICENSE).
