-- day.lua: lets the time of day pass. The sky is realistic, so the sun, its colour and the stars follow by themselves.
properties = {
    length = 240,                       -- seconds that a day takes. 0: the time stands still
}

function update(self, dt)
    if self.length > 0 then
        local sky = self.object.environment
        sky.time_of_day = (sky.time_of_day + dt * 24 / self.length) % 24
    end
end
