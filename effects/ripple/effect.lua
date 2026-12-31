-- Rings that spread from the middle, as when a drop falls into water.
-- Color 1 is the water, color 2 the rings.

function color(led, now)
  -- In millimeters, so that the rings are round on a keyboard too.
  local dx = (led.x - 0.5) * now.width
  local dy = (led.y - 0.5) * now.height
  local far = math.sqrt(now.width ^ 2 + now.height ^ 2) / 2
  local distance = far > 0 and math.sqrt(dx * dx + dy * dy) / far or 0

  local wave = (distance * 1.5 - now.cycles) % 1
  local ring = math.exp(-((wave - 0.5) * 7) ^ 2)
  return mix(dim(now.colors[1], 0.35), now.colors[2], ring)
end
