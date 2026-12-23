-- lamp.lua: turns the lamp of the lighthouse. The two spotlights are in the same group, so they turn with it.
properties = {
    speed = 30,                         -- degrees per second
}

function update(self, dt)
    self.object:turn(self.speed * dt)
end
