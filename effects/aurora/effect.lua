-- Slow green and violet curtains, like northern lights.

function color(led, now)
  local turn = 2 * math.pi
  local a = math.sin(turn * (led.x * 1.3 - now.cycles * 0.5) + led.y * 2)
  local b = math.sin(turn * (led.x * 0.7 + now.cycles * 0.23) + 1)
  local c = math.sin(turn * (led.x * 2.9 - now.cycles * 0.31) - led.y * 3)
  local hue = 165 + 65 * b + 25 * a
  local light = 0.45 + 0.3 * a + 0.25 * c
  return hsv(hue, 0.9, 0.08 + 0.92 * math.max(light, 0))
end
