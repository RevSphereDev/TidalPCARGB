-- Flames that grow from the bottom. On a strip or a single light it flickers.
-- Color 1 is the heart of the fire, color 2 the tips of the flames.

-- A soft random curve: it always gives the same value for the same place and time.
local function noise(place, time)
  local a, b = math.floor(place), math.floor(time)
  local function point(x, y)
    local n = math.sin(x * 127.1 + y * 311.7) * 43758.5453
    return n - math.floor(n)
  end
  local function soft(t) return t * t * (3 - 2 * t) end
  local u, v = soft(place - a), soft(time - b)
  local low = point(a, b) * (1 - u) + point(a + 1, b) * u
  local high = point(a, b + 1) * (1 - u) + point(a + 1, b + 1) * u
  return low * (1 - v) + high * v
end

function color(led, now)
  local place = led.x * now.width / 40
  local time = now.cycles * 12
  local flame = 0.65 * noise(place, time) + 0.35 * noise(place * 2.7 + 50, time * 2.1)
  if now.height == 0 then
    return dim(mix(now.colors[2], now.colors[1], flame), 0.15 + 0.85 * flame)
  end
  local heat = 0.25 + 1.3 * flame - (1 - led.y)
  return dim(mix(now.colors[2], now.colors[1], heat), heat * 1.6)
end
