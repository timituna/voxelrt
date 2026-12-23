-- sea.lua: the sea is calm for a while and then rough again. Every setting of water can change while the scene runs.
properties = {
    calm = 1,                           -- how high the waves are, compared to the settings of the water
    rough = 1.8,
    period = 60,                        -- seconds from one storm to the next
}

function start(self)
    self.heights = { self.object.water.wave1_height, self.object.water.wave2_height }
end

function update(self, dt)
    local storm = 0.5 - 0.5 * math.cos(scene.time / self.period * 2 * math.pi)     -- 0 to 1 and back
    local height = self.calm + (self.rough - self.calm) * storm
    self.object.water.wave1_height = self.heights[1] * height
    self.object.water.wave2_height = self.heights[2] * height
end
