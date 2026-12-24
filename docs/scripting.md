# Scripts

A script is a text file in the language [Lua](https://www.lua.org/manual/5.4/) that makes an object do something while
the scene is played: a lamp turns, a door opens, a character walks. This page explains how to write one. Every function
is described in the [script reference](script-reference.md).

- [A lamp that turns](#a-lamp-that-turns)
- [A character that walks](#a-character-that-walks)
- [How scripts work](#how-scripts-work)
- [While the scene is played](#while-the-scene-is-played)
- [When something goes wrong](#when-something-goes-wrong)
- [Recipes](#recipes): door, lift, digging, water, particles, graphics settings

All of this together is in the example project `examples/lighthouse`. Its scripts are short and have comments.

## A lamp that turns

About five minutes, beginning with a new project.

**1. Build the lamp.** Choose the material *Stone* in the **Materials** panel, then **Box fill** above the image. Drag a
small rectangle on the ground, release the button, move the mouse up until the tower is about 30 voxels high, and click.
The size is shown next to the mouse. Choose the material *Lamp* and put a box of about 8 × 6 × 4 on top of the tower in
the same way.

**2. Make it an object.** Choose **Connected** and click the lamp: it is selected without the tower, because *Only the
same material* is on. Press `Ctrl+G`, then `F2`, and call it `Lamp`. Scripts can only be on objects, not on loose voxels.

**3. Give it light.** Double-click the lamp to open the group. In the **Scene** panel, choose **Add → Spotlight**. In the
**Inspector**, set its *Position* to 0, 3, -6 and its *Rotation* to -25, 0, 0: now it is in front of the lamp and shines
down. The position counts from the middle of the lamp's bottom. Press `Esc` twice: the light is deselected, and the group is
closed again.

**4. Add a script.** Click the lamp. In the Inspector, choose **Add component → Script → New script...**, enter `lamp`
and press Enter. This creates the file `scripts/lamp.lua` in the project and opens it in the program that your desktop
uses for such files. A new script already does what we want:

```lua
-- What the inspector shows. The values here are the defaults.
properties = {
    speed = 30,
}

function start(self)
end

function update(self, dt)
    self.object:turn(self.speed * dt)
end
```

**5. Play.** Press **Play** or `F5`. The lamp and its light turn. In the Inspector, change *Speed*: the lamp follows at
once. **Stop** or `F5` ends the game, and everything is as it was before.

For more of a mood, select *Scene settings* in the Scene panel and lower *Ambient*, and do the same with the *Intensity*
of the *Sun*.

What the script means:

- The table `properties` lists what the Inspector shows. *Speed* is 30 unless you change it there, for each object.
- The engine calls `update` in every frame. `dt` is the time since the last frame in seconds, so the lamp turns by 30
  degrees per second, however fast the computer is.
- `self.object` is the object that the script is on. `self.speed` is the property.

## A character that walks

This goes on in the same project.

**1. Build a figure.** With **Box fill**, draw a box of about 6 × 16 × 4 voxels on the ground, away from the tower. Select
it with **Connected**, press `Ctrl+G`, then `F2`, and call it `Walker`. Later you can open the group and give it a face:
it looks towards -z, which is *N* on the compass.

**2. Make it a character.** In the Inspector, choose **Add component → Character**. The engine now takes care of gravity,
walls, steps and moving ground. The box in the image is what bumps into things. *Step height* says how high a step can be
that it walks up without jumping.

**3. Add a script** with the name `player`, as for the lamp. Replace everything in the file with this, and save it:

```lua
-- player.lua: walks, runs and jumps
properties = {
    speed = 20,                         -- voxels per second
    run_speed = 45,
}

function update(self, dt)
    local character = self.object.character
    local direction = camera.ground_direction(input.axis2("move"))
    local speed = input.held("run") and self.run_speed or self.speed
    character:walk(direction * speed)
    character:face(direction, 720)      -- turns towards it, by 720 degrees per second

    if input.pressed("jump") then
        character:jump()
    end
end
```

**4. Let the camera follow.** Click *Camera* in the Scene panel and choose **Add component → Follow camera**. It follows
the walker already, because that is the only character. A *Distance* of 0 shows the world through its eyes.

**5. Play,** and click the image: now the keyboard and the mouse belong to the game. Walk with `W` `A` `S` `D`, look
around with the mouse, jump with `Space` and run with `Shift`. `Esc` gives the mouse back.

A script asks for *actions* such as "move" and never for keys. The **Input** panel says which keys belong to which action,
and you can add actions of your own there. `camera.ground_direction` turns "forward" into the direction in which the
camera looks.

## How scripts work

**Files.** Scripts are in the folder `scripts` of the project. Create them in the Inspector or put them there yourself. An
object can have several scripts, and many objects can have the same one. A change in a file takes effect at the next Play.

**Help in your editor.** The engine writes the reference for exactly this version into the folder `.api` of the project,
together with definitions for the Lua language server. In VS Code, install the extension *Lua* by sumneko and open the
project's folder: it completes names and shows what they do. Neither needs to be under version control.

**Properties** get their type from the default value: a number, `true` or `false`, a text, or a `vec3`. Three helpers say
more:

```lua
properties = {
    height = property.number(120, { min = 0, max = 500 }),
    target = property.object(),         -- chosen from the objects of the scene
    glow = property.color(vec3(1, 0.8, 0.5)),
    label = "north",
    is_open = false,
}
```

**`self`** belongs to one script on one object. Besides the object and the properties it keeps whatever you store in it,
as `self.count = 0`. Create such values in `start`. Variables outside of `self` are shared by all objects with this
script.

**The engine calls these functions** if a script has them:

| Function | When |
|---|---|
| `start(self)` | Once, before the first update |
| `update(self, dt)` | In every frame |
| `stop(self)` | When play stops or the object is removed |
| `on_touch(self, other)` | When a character begins to touch the object, and the other way round |
| `on_timer(self, name)` | When a timer runs out that the script has started |
| `on_message(self, name, value)` | When a script has sent something to the object |
| `on_shore(self, contacts)` | On water, when waves reach the shore |

Scripts run in the order of the Scene panel. Messages, touches and new objects arrive in the next frame.

**Units.** Positions and distances are in voxels, angles in degrees, times in seconds, colours from 0 to 1.

**Vectors.** `vec3(x, y, z)` and `vec2(x, y)` can be added, subtracted, and multiplied with a number. y is up. Their
numbers cannot be changed one by one, so make a new vector:

```lua
function start(self)
    local here = self.object.position
    self.object.position = vec3(here.x, 0, here.z)
    local other = scene.find("Lamp")
    if other then
        local way = other.position - here
        print("The lamp is this many voxels away:", way:length(), "Its direction is", way:normalized())
    end
end
```

**Parts of objects.** Everything that the Inspector shows can be read and changed: `self.object.spotlight.intensity = 5`.
An object without that part gives nothing, so a script can ask: `if other.character then`.

**Groups.** What is in a group moves with it. `position` is where an object is in the world, and `local_position` where it
is in its group. A group that you made with `Ctrl+G` has its position in the middle of its bottom.

**Linked copies** each run their own scripts. If one of them changes its voxels, the others stay as they are.

**Several files.** `local tools = require("tools")` loads `scripts/tools.lua` and gives what that file returns. Lua's
functions for text, tables and mathematics are there. Files, the network and other programs are out of reach.

## While the scene is played

- The game runs in a copy of the scene. Whatever happens there, **Stop** brings back the scene exactly as it was, with
  its undo history.
- **Pause** (`F6`) stops the time. Then you can fly around with the right mouse button and select things in the image.
  **Step** (`F7`) goes on by one frame.
- The Inspector and the materials can be used, too. Those changes are also lost on Stop, so note a good value and enter it
  afterwards. If a script sets a value in every frame, the script wins as soon as you let go.
- Drawing, moving things with the arrows, undo and saving wait until you stop.

## When something goes wrong

A mistake in a script never harms the project. The script stops on that object, everything else goes on, and the
**Console** panel shows the file and the line. Click it to open the file. To find out what a script does, let it write
there: `print("open:", self.open)`.

A call that takes longer than 0.1 seconds is ended with an error, so an endless loop cannot block the editor. All scripts
together can use 256 MiB of memory. The messages of one frame can take 64 MiB together. A scene with more than 200,000
objects cannot be played, and `scene.create` makes no more when there would be over 100,000. Every copy of a group counts,
with everything in it.

These limits protect you from accidents. They reduce the risk of playing somebody else's project, but they are no
guarantee against an attacker. Treat projects from people that you do not know like programs from them.

## Recipes

### A door

A group turns around its position. A door has to turn around its hinges, which are at its edge. This one opens when
the object *Who* is near:

```lua
properties = {
    who = property.object(),
    hinge = vec3(-6, 0, 0),             -- seen from the position of the door
    angle = 100,
    speed = 150,                        -- degrees per second
}

function start(self)
    self.closed = self.object.position
    self.open = 0                       -- in degrees
end

function update(self, dt)
    local is_near = self.who and self.who.position:distance(self.closed) < 34
    local wanted = is_near and self.angle or 0
    local most = self.speed * dt
    local step = math.max(-most, math.min(most, wanted - self.open))
    self.object:rotate_around(self.closed + self.hinge, step)
    self.open = self.open + step
end
```

### A lift

Characters move with the ground that they stand on, so a lift is a group that changes its position. This one goes up when
somebody steps onto it:

```lua
properties = { height = 120, speed = 40 }

function start(self)
    self.bottom = self.object.position
    self.goes_up = false
end

function on_touch(self, other)
    if other.character then
        self.goes_up = true
    end
end

function update(self, dt)
    if self.goes_up and self.object.position.y < self.bottom.y + self.height then
        self.object:move(vec3(0, self.speed * dt, 0))
    end
end
```

### Digging

A ray finds the voxel in front of the camera, and `voxels` changes it. `hit.object` is the group that was hit, or the
entry *Loose voxels*:

```lua
function update(self, dt)
    if input.pressed("use") then
        local hit = scene.raycast(self.object.position + vec3(0, 12, 0), camera.direction, 60, self.object)
        if hit and voxels.get(hit.cell, hit.object) == "Dirt" then
            voxels.remove(hit.cell, hit.object)
        end
    end
end
```

To move many voxels, make them a group and move that. It costs almost nothing. To change many, use `voxels.fill` and
`voxels.clear`, which are much faster than one voxel after another.

### Water

Add it with **Add → Water**. Voxels are always in front of it, so it fits any shore. Everything about its waves can change
while the scene runs. `water.height` says how high it is somewhere, and lets things float:

```lua
function update(self, dt)
    local here = self.object.position
    local surface = water.height(here)
    if surface then
        self.object.position = vec3(here.x, surface, here.z)
    end
end
```

### Particles

Add them with **Add → Particles**: small cubes for smoke, sparks or dust. For spray at a beach, set *Source* to *Shore*.
They need no script, but one can start and stop them, or make some at a certain moment:

```lua
function on_touch(self, other)
    local dust = self.object:find("Dust")
    if dust then
        dust.particles:emit(40)
    end
end
```

### Several scripts that work together

One sends a message, and the other one receives it in the next frame:

```lua
function on_touch(self, other)
    local lamp = scene.find("Lamp")
    if lamp then
        lamp:send("off", 3)             -- a name, and anything to go with it
    end
end

function on_message(self, name, value)
    if name == "off" then
        self.object:hide()
        timer.start("on again", value)
    end
end

function on_timer(self, name)
    if name == "on again" then
        self.object:show()
    end
end
```

### Graphics settings

Scripts can change what is in the **Settings** tab, for example to keep the game fast in a large hall. Your own settings
return on Stop. The reference says which of them take a moment to change.

```lua
function start(self)
    graphics.samples_per_pixel = 2
    graphics.reflections = false
end
```
