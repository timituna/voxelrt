-- lift.lua: takes whoever steps onto it to the other end. After a while at the top it comes back by itself.
-- The engine moves the characters that stand on it.
properties = {
    height = 120,                       -- how far it goes up, in voxels
    speed = 40,                         -- voxels per second
    wait = 0.7,                         -- seconds between stepping onto it and the start
}

function start(self)
    self.bottom = self.object.local_position
    self.way = 0                        -- where it is now: 0 to height
    self.target = 0
end

function on_touch(self, other)
    if other.character and self.way == self.target then
        timer.start("go", self.wait)
    end
end

function on_timer(self, name)
    if name == "go" then
        timer.stop("home")
        self.target = self.way == 0 and self.height or 0
    elseif name == "home" then
        self.target = 0
    end
end

function update(self, dt)
    if self.way == self.target then
        return
    end
    local step = self.speed * dt
    if self.way < self.target then
        self.way = math.min(self.way + step, self.target)
    else
        self.way = math.max(self.way - step, self.target)
    end
    self.object.local_position = self.bottom + vec3(0, self.way, 0)
    if self.way == self.height then
        timer.start("home", 20)
    end
end
