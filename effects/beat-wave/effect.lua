-- Every beat of the music starts at one side and runs over the lights.
-- Color 1 is the quiet color, color 2 the beat.

local steps = 60
local history = {} -- The bass of the last moments, the newest first
local last = 0

for i = 1, steps do history[i] = 0 end

function frame(now)
  -- One cycle is the time from one side to the other.
  local moved = math.floor(now.cycles * steps) - last
  if moved < 0 or moved > steps then moved = 1 end
  last = math.floor(now.cycles * steps)
  for _ = 1, moved do
    table.insert(history, 1, now.sound.bass)
    history[steps + 1] = nil
  end
end

function color(led, now)
  local beat = history[1 + math.floor(led.x * (steps - 1))]
  return mix(dim(now.colors[1], 0.25), now.colors[2], beat)
end
