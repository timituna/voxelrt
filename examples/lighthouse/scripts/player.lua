-- player.lua: walks, runs, jumps, and digs in the sand.
properties = {
    speed = 26,                                                 -- voxels per second
    run_speed = 60,
    dig_radius = property.number(4, { min = 1, max = 12 }),     -- in voxels
    dust = property.object(),                                   -- its particles show where the ground was hit
}

-- Removes the sand in a ball around a voxel. Everything else stays: nobody digs through rock.
local function dig(self, center)
    local r = math.ceil(self.dig_radius)
    for x = -r, r do
        for y = -r, r do
            for z = -r, r do
                local offset = vec3(x, y, z)
                if offset:length() <= self.dig_radius and voxels.get(center + offset) == "Sand" then
                    voxels.remove(center + offset)
                end
            end
        end
    end
end

function update(self, dt)
    local character = self.object.character
    local direction = camera.ground_direction(input.axis2("move"))
    local speed = input.held("run") and self.run_speed or self.speed
    if character.in_water then
        speed = speed * 0.5
    end
    character:walk(direction * speed)
    character:face(direction, 720)      -- if the direction is zero, nothing happens

    if input.pressed("jump") then
        character:jump()
    end

    if input.pressed("use") then
        -- From the chest towards the ground a few steps ahead.
        local from = self.object.position + vec3(0, 12, 0)
        local hit = scene.raycast(from, self.object.forward * 9 + vec3(0, -12, 0), 40, self.object)
        if hit and voxels.get(hit.cell) == "Sand" then
            dig(self, hit.cell)
            if self.dust then
                self.dust.position = hit.cell + vec3(0.5, 1.5, 0.5)
                self.dust.particles:emit(60)
            end
        end
    end
end
