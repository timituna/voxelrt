-- door.lua: opens when somebody comes close, and closes behind them.
properties = {
    who = property.object(),
    hinge = vec3(-6, 0, 0),             -- it turns around this place, seen from the position of the door
    angle = 100,                        -- how far it opens, in degrees
    speed = 150,                        -- degrees per second
    distance = 34,                      -- it opens when `who` is closer than this, in voxels
}

function start(self)
    self.closed = self.object.position
    self.open = 0                       -- in degrees
end

function update(self, dt)
    local wanted = 0
    if self.who and self.who.position:distance(self.closed) < self.distance then
        wanted = self.angle
    end
    local step = math.max(-self.speed * dt, math.min(self.speed * dt, wanted - self.open))
    if step ~= 0 then
        self.object:rotate_around(self.closed + self.hinge, step)
        self.open = self.open + step
    end
end
