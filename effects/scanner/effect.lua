-- A light that runs from one side to the other and back, with a tail.

local place, direction

function frame(now)
  local step = now.cycles * 2 % 2
  direction = step < 1 and 1 or -1
  place = step < 1 and step or 2 - step
end

function color(led, now)
  if led.count == 1 then return dim(now.colors[1], 1 - place) end
  local behind = (place - led.x) * direction
  if behind < 0 then return dim(now.colors[1], 1 + behind * 12) end
  return dim(now.colors[1], math.exp(-behind * 7))
end
