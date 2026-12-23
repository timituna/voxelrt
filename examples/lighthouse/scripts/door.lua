-- door.lua: opens when somebody comes close, and closes behind them. A group turns around its position, so that has to
-- be where the hinges are.
properties = {
    who = property.object(),
    distance = 34,                      -- in voxels
    angle = 100,                        -- how far it opens, in degrees
    speed = 150,                        -- degrees per second
}

function start(self)
    self.open = 0                       -- in degrees
end

function update(self, dt)
    local wanted = 0
    if self.who and (self.who.position - self.object.position):length() < self.distance then
        wanted = self.angle
    end
    local step = math.max(-self.speed * dt, math.min(self.speed * dt, wanted - self.open))
    if step ~= 0 then
        self.object:turn(step)
        self.open = self.open + step
    end
end
