# Script reference

Everything that the engine offers to scripts. Made by the engine from its own list (API version 1).

Positions and distances are in voxels, angles in degrees and times in seconds. A `?` marks values that can be left out.

## Events

Functions that a script can have. The engine calls them.

#### `start(self)`

Once, before the first update.

#### `update(self, dt)`

Every frame.

- `dt` (*number*): seconds since the last frame

#### `stop(self)`

When play stops or the object is removed.

#### `on_touch(self, other)`

When a character starts to touch this object, or this character touches another object.

- `other` (*object*): what it touches

#### `on_shore(self, contacts)`

When waves reach the shore; for scripts on water. At most 256 contacts per frame.

- `contacts` (*list*): tables with position (a vec3) and strength (how fast the water rises, in voxels per second)

#### `on_message(self, name, value)`

When a script sends a message to this object.

- `name` (*text*): chosen by the sender
- `value` (*anything*): whatever was sent along

#### `on_timer(self, name)`

When a timer of this script runs out.

- `name` (*text*): as given to timer.start

## object

What every object of the scene has. A script reaches the object it is on through self.object.

#### `object.name`

*text, can only be read* – The name in the Scene panel.

#### `object.exists`

*true/false, can only be read* – Whether the object is still there. Everything else about an object that was removed is an error.

#### `object.position`

*vec3* – Where it stands in the world. For a group this is the origin of its voxels.

#### `object.local_position`

*vec3* – Where it stands in the group it is in. At the top level this is the same as position.

#### `object.rotation`

*vec3* – How it is turned in the world, in degrees: x is up and down, y around the vertical, z is the tilt. To keep something turning, use turn().

#### `object.forward`

*vec3, can only be read* – The direction in which it looks, one voxel long. In the editor this is -z.

#### `object.visible`

*true/false* – Whether it is shown. What is in a hidden group is not shown either. Scripts go on running.

#### `object.parent`

*object, can only be read* – The group it is in, or nothing.

#### `object.children`

*list, can only be read* – What is directly in this group.

#### `object:find(name)`

The first object with this name inside of this group, or nothing. Gives: *object*.

- `name` (*text*): the name in the Scene panel

#### `object:move(offset)`

Moves it.

- `offset` (*vec3*): in voxels, along the axes of the world

#### `object:turn(degrees, axis?)`

Turns it on the spot. A group turns around the origin of its voxels.

- `degrees` (*number*): counterclockwise, seen from the tip of the axis
- `axis` (*vec3, optional*): vec3(0, 1, 0), which is upright, if it is left out

#### `object:rotate_around(point, degrees, axis?)`

Moves it on a circle around a point, and turns it along. A door does this around its hinge.

- `point` (*vec3*): in the world
- `degrees` (*number*): as for turn
- `axis` (*vec3, optional*): upright if it is left out

#### `object:look_at(point)`

Turns it so that it looks towards a point, and stands upright.

- `point` (*vec3*): in the world

#### `object:show()`

The same as visible = true.

#### `object:hide()`

The same as visible = false.

#### `object:remove()`

Removes it and everything in it, when all scripts of this frame have run.

#### `object:send(name, value?)`

Sends a message to the scripts of this object. Their on_message is called in the next frame.

- `name` (*text*): what the message is about
- `value` (*anything, optional*): anything to go with it

## Parts of objects

What an object is made of, as in the inspector: `self.object.spotlight.intensity = 5`. An object without that part gives
nothing: `if other.character then ... end`.

### object.camera

On cameras.

| Field | Type | At first | |
|---|---|---|---|
| `fov_y` | number | 60 | how much it sees from top to bottom; 1.003 to 171.9 degrees |
| `max_distance` | number | 2000 | how far it sees, in voxels; 1 to 100000 |

### object.cameraeffects

On cameras: what an eye or a lens adds to the picture. The graphics settings can turn it off.

| Field | Type | At first | |
|---|---|---|---|
| `exposure` | number | 1 | how many times brighter the picture is; 0.01 to 100 |
| `automatic_exposure` | true/false | false | whether it follows the light, as an eye does |
| `exposure_speed` | number | 1 | of the automatic one; 0.1 to 10 |
| `lowest_exposure` | number | 0.25 | of the automatic one; 0.01 to 100 |
| `highest_exposure` | number | 4 | of the automatic one, so that a night stays dark; 0.01 to 100 |
| `glow` | number | 0 | how much light spreads around what is bright; 0 to 1 |
| `glow_size` | number | 0.6 | how far it spreads; 0 to 1 |
| `blur` | number | 0 | of what is nearer or farther than the focus; 0 to 1 |
| `focus_distance` | number | 0 | in voxels; 0: the middle of the picture is sharp; 0 to 10000 |

### object.sunlight

On the sun. It shines along the direction in which the object looks.

| Field | Type | At first | |
|---|---|---|---|
| `color` | vec3 | vec3(1, 1, 1) | red, green and blue, 0 to 1 each |
| `intensity` | number | 3 | how bright it is; 0 to 100 |
| `size` | number | 0.53 | how large it looks in the sky, in degrees; the larger, the softer the shadows; 0 to 45 degrees |

### object.pointlight

On lights that shine in all directions.

| Field | Type | At first | |
|---|---|---|---|
| `color` | vec3 | vec3(1, 1, 1) | red, green and blue, 0 to 1 each |
| `intensity` | number | 1 | how bright it is; 0 to 100 |
| `range` | number | 10 | how far it reaches, in voxels; 0 to 1000 |
| `important` | true/false | false | used before all others when there are more lights than the graphics settings allow |
| `size` | number | 1 | its radius, in voxels; the larger, the softer its shadows; 0 to 100 |
| `falloff` | text | "by range" | whether its light ends at the range, or gets weaker as real light does; "by range", "physical" |

### object.spotlight

On lights that shine as a cone, in the direction in which the object looks.

| Field | Type | At first | |
|---|---|---|---|
| `color` | vec3 | vec3(1, 1, 1) | red, green and blue, 0 to 1 each |
| `intensity` | number | 1 | how bright it is; 0 to 1000 |
| `range` | number | 50 | how far it reaches, in voxels; 0 to 10000 |
| `inner_angle` | number | 20 | from the middle up to this angle the light is even; 0 to 89 degrees |
| `outer_angle` | number | 30 | from this angle on there is no light; 0 to 89 degrees |
| `important` | true/false | false | used before all others when there are more lights than the graphics settings allow |
| `size` | number | 1 | its radius, in voxels; the larger, the softer its shadows; 0 to 100 |
| `falloff` | text | "by range" | whether its light ends at the range, or gets weaker as real light does; "by range", "physical" |

### object.environment

The sky, on the scene settings.

| Field | Type | At first | |
|---|---|---|---|
| `sky` | text | "simple" | simple: two colours; image: a picture or stars; realistic: from the time of day; "simple", "image", "realistic" |
| `sky_top` | vec3 | vec3(0, 0, 0) | colour of the simple sky; red, green and blue, 0 to 1 each |
| `sky_bottom` | vec3 | vec3(0, 0, 0) | its colour at the horizon; red, green and blue, 0 to 1 each |
| `ambient` | number | 0.2 | light that comes from everywhere; 0 to 10 |
| `visibility` | number | 0 | how far one can see through the haze, in voxels; 0: there is none; 0 to 100000 |
| `haze_color` | vec3 | vec3(0.85, 0.9, 1) | colour of haze and fog; red, green and blue, 0 to 1 each |
| `glare` | number | 0.5 | how much brighter haze is towards a light; 0 to 1 |
| `fog_strength` | number | 0 | of fog near the ground; 0: there is none; 0 to 1 |
| `fog_height` | number | 10 | how high it reaches, in the world; -10000 to 10000 |
| `sky_brightness` | number | 1 | of the picture or the stars; 0 to 100 |
| `sky_rotation` | number | 0 | of the picture or the stars, around the vertical axis; -180 to 180 degrees |
| `time_of_day` | number | 12 | of the realistic sky, in hours. After 24 comes 0: use time % 24; 0 to 24 |
| `sun_height` | number | 49.847 | how high the sun of the realistic sky is at noon; 0 to 90 degrees |
| `north` | number | 0 | where that is, clockwise from -z; -180 to 180 degrees |
| `air` | number | 0.2 | of the realistic sky; 0: clear, 1: full of dust; 0 to 1 |

### object.collision

Whether characters collide with a group.

| Field | Type | At first | |
|---|---|---|---|
| `solid` | true/false | true | characters collide with it |

### object.character

On groups that walk around. The engine handles gravity, walls, steps and moving platforms.

| Field | Type | At first | |
|---|---|---|---|
| `width` | number | 6 | of the box that bumps into things, in voxels; 0.5 to 256 |
| `height` | number | 18 | of that box; 0.5 to 256 |
| `jump_height` | number | 12 | in voxels; 0 to 1000 |
| `step_height` | number | 1 | it walks up steps that are not higher, in voxels; 0 to 64 |

#### `character:walk(velocity)`

Walks from now on. It goes on until walk is called again; walk(vec3(0, 0, 0)) stands still.

- `velocity` (*vec3*): in voxels per second, along the axes of the world. Up and down do not count

#### `character:jump()`

Jumps as high as jump_height says. In the air nothing happens.

#### `character:push(velocity)`

Adds to its speed, once: for wind, or something that throws it into the air. On the ground this ends soon.

- `velocity` (*vec3*): in voxels per second

#### `character:face(direction, speed?)`

Turns it around its middle until it looks in this direction. If the direction is zero, nothing happens.

- `direction` (*vec3*): along the axes of the world. Up and down do not count
- `speed` (*number, optional*): in degrees per second; at once if it is left out

#### `character.on_ground`

*true/false, can only be read* – Whether it stands on something.

#### `character.in_water`

*true/false, can only be read* – Whether its feet are in water. The engine does nothing about that: it sinks and walks on the ground.

#### `character.standing_on`

*object, can only be read* – The group that it stands on, or nothing: then it is in the air or on loose voxels.

#### `character.velocity`

*vec3, can only be read* – How fast it really moves, in voxels per second, also through what it stands on.

### object.followcamera

On cameras that stay with an object. The action "look" turns them while they are the active camera.

| Field | Type | At first | |
|---|---|---|---|
| `target` | object | nothing | what it follows; nothing: the camera stays where it is |
| `distance` | number | 40 | in voxels; 0: through its eyes; 0 to 10000 |
| `height` | number | 16 | of the point it looks at, above the feet of the target; -1000 to 1000 |
| `turn_speed` | number | 90 | per second at a normal movement of the mouse; 0 to 720 degrees |
| `lowest_angle` | number | -80 | how far it can look down; -89 to 89 degrees |
| `highest_angle` | number | 80 | how far it can look up; -89 to 89 degrees |

### object.water

On water. Every setting can change while the scene runs, for example to begin a storm.

| Field | Type | At first | |
|---|---|---|---|
| `width` | number | 256 | along x, in voxels; 1 to 2048 |
| `length` | number | 256 | along z, in voxels; 1 to 2048 |
| `depth` | number | 32 | from the surface at rest down, in voxels; 1 to 1024 |
| `material` | text | "Default" | what it looks like; a name in the Materials panel |
| `wave1_height` | number | 3 | of the first wave, from its lowest to its highest point, in voxels; 0: there is none; 0 to 256 |
| `wave1_length` | number | 90 | from one to the next, in voxels; 2 to 10000 |
| `wave1_speed` | number | 14 | in voxels per second; 0 to 1000 |
| `wave1_direction` | number | 20 | where it goes, seen from above: 0 is towards -z, 90 towards +x; -360 to 360 degrees |
| `wave2_height` | number | 2 | of the second wave; 0 to 256 |
| `wave2_length` | number | 47 | likewise; 2 to 10000 |
| `wave2_speed` | number | 10 | likewise; 0 to 1000 |
| `wave2_direction` | number | 65 | likewise; -360 to 360 degrees |
| `wave3_height` | number | 1 | of the third wave; 0 to 256 |
| `wave3_length` | number | 23 | likewise; 2 to 10000 |
| `wave3_speed` | number | 7 | likewise; 0 to 1000 |
| `wave3_direction` | number | 330 | likewise; -360 to 360 degrees |
| `wave4_height` | number | 0 | of the fourth wave; 0 to 256 |
| `wave4_length` | number | 32 | likewise; 2 to 10000 |
| `wave4_speed` | number | 8 | likewise; 0 to 1000 |
| `wave4_direction` | number | 0 | likewise; -360 to 360 degrees |
| `ripple_strength` | number | 0 | of small waves that only bend and mirror light; 0: there are none; 0 to 1 |
| `ripple_size` | number | 16 | from one of the largest to the next, in voxels; 4 to 64 |
| `ripple_speed` | number | 1 | 1: as fast as real water; 0 to 10 |

### object.particles

On whatever makes particles: small coloured cubes for smoke, sparks or spray. At most 16384 of them exist at once.

| Field | Type | At first | |
|---|---|---|---|
| `source` | text | "point" | where they begin: at the object, in a box around it, or where waves of some water meet the land; "point", "box", "shore" |
| `box_size` | vec3 | vec3(20, 20, 20) | of the box, in voxels |
| `water` | object | nothing | whose shore it is; nothing: that of all water |
| `emitting` | true/false | true | whether new ones appear; the others live on |
| `rate` | number | 40 | how many per second; from the shore, how many for each contact of a wave; 0 to 100000 |
| `burst` | number | 0 | how many appear at once when it begins; 0 to 16384 |
| `lifetime` | number | 2 | in seconds; 0.02 to 1000 |
| `size` | number | 1 | of the cubes, in voxels; 0.05 to 64 |
| `speed` | number | 40 | at the beginning, in voxels per second. From the shore, the speed of the rising water is added; 0 to 10000 |
| `direction` | vec3 | vec3(0, 1, 0) | in which they fly, as the object sees it |
| `spread` | number | 20 | how far they stray from that direction; 0 to 180 degrees |
| `gravity` | number | 1 | 1: they fall like everything else, 0: not at all, -1: upwards; -100 to 100 |
| `start_color` | vec3 | vec3(1, 1, 1) | when they appear; red, green and blue, 0 to 1 each |
| `end_color` | vec3 | vec3(0.6, 0.6, 0.6) | at the end of their life; red, green and blue, 0 to 1 each |
| `contact` | text | "pass through" | what happens at voxels. What disappears also does so when it falls into water; "pass through", "stop", "disappear" |

#### `particles:start()`

New ones appear from now on, beginning with a burst. If it is running already, nothing happens.

#### `particles:stop()`

No new ones appear. Those that exist live on.

#### `particles:emit(count?)`

Makes some at once, whether it is running or not. This does not work with the shore as the source.

- `count` (*number, optional*): how many; as many as a burst has if it is left out

## scene

The scene as a whole.

#### `scene.find(name)`

The first object with this name, also inside of groups; or nothing. Gives: *object*.

- `name` (*text*): the name in the Scene panel

#### `scene.create(blueprint, position, degrees?)`

Places a copy of a blueprint. Its scripts start in the next frame. Gives: *object*.

- `blueprint` (*text*): the name of a group with "Keep as a blueprint"
- `position` (*vec3*): in the world
- `degrees` (*number, optional*): how far it is turned around the vertical

#### `scene.raycast(from, direction, distance?, without?)`

The first voxel in a direction, or nothing. Water does not count. The table has: object, the group or the entry of the loose voxels; cell, in the voxels of that group; distance; and normal, the direction in which the side looks that was hit. Gives: *table*.

- `from` (*vec3*): in the world
- `direction` (*vec3*): of any length
- `distance` (*number, optional*): how far it goes, in voxels; 1000 if it is left out
- `without` (*object, optional*): a group that it passes through, usually the one that looks

#### `scene.time`

*number, can only be read* – Seconds since play started, without pauses.

## voxels

The voxels of the scene. A cell is named by whole numbers; others are rounded down. Without a group, cells are those of the world, and the loose voxels are meant. With a group, they are its own, as scene.raycast gives them. If several linked copies share their contents, only this one changes.

#### `voxels.get(cell, group?)`

The material of a voxel, or nothing if there is none. Gives: *text*.

- `cell` (*vec3*): where it is
- `group` (*object, optional*): whose voxels; the loose ones of the scene if it is left out

#### `voxels.place(cell, material, group?)`

Puts a voxel there, also in the place of another one.

- `cell` (*vec3*): where it is
- `material` (*text*): a name in the Materials panel
- `group` (*object, optional*): whose voxels; the loose ones of the scene if it is left out

#### `voxels.remove(cell, group?)`

Takes a voxel away, if there is one.

- `cell` (*vec3*): where it is
- `group` (*object, optional*): whose voxels; the loose ones of the scene if it is left out

#### `voxels.fill(from, to, material, group?)`

Fills a box with voxels. This is much faster than one after another.

- `from` (*vec3*): one corner of a box
- `to` (*vec3*): the opposite corner, which belongs to the box, too
- `material` (*text*): a name in the Materials panel
- `group` (*object, optional*): whose voxels; the loose ones of the scene if it is left out

#### `voxels.clear(from, to, group?)`

Takes all voxels in a box away.

- `from` (*vec3*): one corner of a box
- `to` (*vec3*): the opposite corner, which belongs to the box, too
- `group` (*object, optional*): whose voxels; the loose ones of the scene if it is left out

## water

All water of the scene. Its settings are part of the water object: scene.find("Water").water.wave1_height = 5.

#### `water.height(position)`

How high the surface of the water is there, with its waves, or nothing if there is no water. Gives: *number*.

- `position` (*vec3*): in the world; its height does not count

## input

What the user does. The Input panel says which keys belong to which action; the keyboard and the mouse belong to the game after a click on the image.

#### `input.axis2(action)`

Where an action with two directions points: x to the right, y forward or up. With keys it is one long at most. With the mouse it is its speed, and about 1 in a normal movement; so multiply it by dt to turn something. Gives: *vec2*.

- `action` (*text*): its name in the Input panel

#### `input.held(action)`

Whether a button is down. Gives: *true/false*.

- `action` (*text*): its name in the Input panel

#### `input.pressed(action)`

Whether a button has gone down in this frame. Gives: *true/false*.

- `action` (*text*): its name in the Input panel

#### `input.released(action)`

Whether a button has gone up in this frame. Gives: *true/false*.

- `action` (*text*): its name in the Input panel

## camera

The camera through which the scene is seen.

#### `camera.active`

*object* – The camera through which the scene is seen. It can be moved like every object, and another one can take its place.

#### `camera.direction`

*vec3, can only be read* – The direction in which the active camera looks, one voxel long.

#### `camera.ground_direction(input)`

Turns a direction on the screen into one along the ground, as the active camera sees it. Gives: *vec3*.

- `input` (*vec2*): x is to the right, y is forward; as from input.axis2("move")

## timer

Calls on_timer of this script after some time.

#### `timer.start(name, seconds)`

Calls on_timer(self, name) of this script once, after this time.

- `name` (*text*): given to on_timer; a timer of this script with the same name starts again
- `seconds` (*number*): until then

#### `timer.stop(name)`

Stops a timer of this script, if there is one with this name.

- `name` (*text*): of the timer

## random

Random numbers.

#### `random.number(min?, max?)`

A number between the two. Gives: *number*.

- `min` (*number, optional*): 0 if it is left out
- `max` (*number, optional*): 1 if it is left out

#### `random.whole(min, max)`

A whole number from min to max, both included. Gives: *number*.

- `min` (*number*): the smallest one
- `max` (*number*): the largest one

## console

Messages for whoever makes the scene.

#### `console.print(text)`

Writes something into the console.

- `text` (*text*): one or more lines

#### `console.warn(text)`

Writes a warning into the console.

- `text` (*text*): what is wrong

## graphics

The settings of the Graphics tab. Changes are gone when play stops.

| Field | Type | At first | |
|---|---|---|---|
| `resolution` | text | "1080p" | The size of the picture in pixels. Independent of the size of the window: the picture is scaled to fit.; "720p", "1080p", "1440p", "4k", "match viewport" |
| `automatic_scale` | true/false | true | Computes fewer pixels when the graphics card is too slow for the chosen frame rate, and more when it has time left. It changes nothing but the render scale, so a heavy scene can still run slower than that. |
| `render_scale` | number | 100 | How many pixels are computed before the upscaler makes the picture out of them, in percent of its width and height.; 33 to 100 |
| `target_fps` | number | 60 | What the automatic scale aims for, in frames per second.; 10 to 500 |
| `match_refresh_rate` | true/false | false | Aims for the refresh rate of the display instead. |
| `lowest_scale` | number | 67 | The automatic scale does not go below this, in percent.; 33 to 100 |
| `highest_scale` | number | 100 | The automatic scale does not go above this, in percent.; 33 to 100 |
| `upscaler` | text | "temporal" | Simple: uses only the current frame. Temporal: also uses the frames before it, so that edges are smooth and details stay sharp.; "simple", "temporal" |
| `sharpness` | number | 0.3 | Sharpens the picture after the upscaler.; 0 to 1 |
| `samples_per_pixel` | number | 1 | How many rays each pixel gets in every frame. The cost rises in proportion. A picture that stands still becomes smooth by itself.; 1, 2, 4, 8 or 16 |
| `shadows` | text | "hard" | Hard: one ray for each light. Soft: they get wider with the distance, depending on the size of the light. In Fast mode that is grainy. Off: light goes through walls.; "off", "hard", "soft" |
| `main_lamps` | number | 3 | How many of the lamps that are marked as important get a shadow of their own, which is never grainy or late, and show their beam in haze. Each one costs a ray per pixel.; 0 to 16 |
| `other_lights` | text | "all, up to a limit" | All, up to a limit: each one costs a ray per pixel. Chosen at random: the cost is the same with ten lamps and with a thousand.; "all, up to a limit", "chosen at random" |
| `max_lights` | number | 8 | How many point lights and spotlights are used: first those that are marked as important, then the ones nearest to the camera. Each one costs a ray per pixel.; 1 to 64 |
| `light_samples` | number | 1 | How many of the other lights are chosen for each pixel. More means less grain.; 1 to 8 |
| `bounces` | number | 0 | How often light goes on from one surface to the next. 0: light from the sky is only guessed. Each bounce costs about two rays per pixel.; 0 to 8 |
| `guess_bounces` | true/false | true | Adds a little light in place of the bounces that are not followed. Off: closed rooms are darker. |
| `glow_lights` | true/false | false | Voxels that glow light their surroundings, if their material says so. |
| `ambient_occlusion` | true/false | true | Corners and narrow places get less light from the sky. One ray per pixel. |
| `ao_distance` | number | 48 | How far away something can still darken a place, in voxels.; 1 to 512 |
| `ao_strength` | number | 1 | How dark closed in places become.; 0 to 1 |
| `limit_dots` | true/false | true | Cuts off very bright light that random paths find now and then. It loses a little light. |
| `filter_light` | true/false | true | Smooths the grain of ambient occlusion and bounced light across faces, without touching edges and textures. |
| `filter_reflections` | true/false | true | Smooths the grain of blurry reflections. |
| `filter_shadows` | true/false | true | Smooths the grain of soft shadows. |
| `filter_strength` | number | 2 | Each step reaches twice as far.; 1 to 5 |
| `history_frames` | number | 0 | How many earlier frames are used again at most. More means less grain, and light that changes more slowly.; 0 to 64 |
| `extra_paths` | number | 0 | How many more paths a pixel gets where no earlier frame can help, such as behind something that has moved.; 0 to 3 |
| `bending` | true/false | false | Light changes its direction in glass and water, if the material says so. |
| `frosting` | true/false | false | Glass with frosting blurs what is behind it. |
| `ripples` | true/false | false | Small waves on the surface of water. |
| `glass_ways` | text | "one" | One: each pixel shows either what is reflected or what is behind the glass, in turns, and the filter joins them. Both: slower, with less grain.; "one", "both" |
| `water_shadows` | text | "none" | Shadows of highlights on the surface of glass and water. Light that falls through them has shadows in any case.; "none", "one light", "all lights" |
| `caustics` | true/false | false | Ripples gather the light of the sun and of main lamps into bright patterns on what is under water. |
| `caustic_size` | number | 256 | How sharp these patterns can be.; 128, 256 or 512 |
| `glass_caustics` | true/false | false | Experimental: glass and shiny metal throw bright patterns, too. Clear lines need a bump image on the material. It can be grainy while something moves. |
| `photons` | number | 2.5e+05 | How many bits of light are sent to glass and metal in every frame. More means less grain.; 50000, 100000, 250000, 500000 or 1000000 |
| `photon_distance` | number | 128 | How far away from the camera glass and metal still throw patterns, in voxels. Nearby ones get clearer if it is small.; 16 to 1024 |
| `max_transparent_surfaces` | number | 8 | How many transparent surfaces a ray passes through. Behind that, glass is drawn as opaque.; 1 to 32 |
| `reflections` | true/false | false | Surfaces show what is around them. Without it, they reflect only the colour of the sky. |
| `blurry_reflections` | true/false | false | Rough surfaces reflect in many directions. It looks grainy while something moves. |
| `reflection_roughness` | number | 0.5 | Surfaces that are rougher reflect only the colour of the sky.; 0 to 1 |
| `haze` | true/false | true | Shows the haze and fog of the scene settings. |
| `beams` | true/false | true | The sun and main lamps show their beams in haze. |
| `haze_grid` | text | "coarse" | How exactly things throw shadows into beams.; "coarse", "medium", "fine" |
| `haze_frames` | number | 8 | After how many frames every part of the grid has been looked at again. More is faster, but shadows in beams are later.; 1, 2, 4, 8 or 16 |
| `automatic_exposure` | true/false | true | The picture gets brighter in the dark and darker in bright light, if the camera of the scene wants that. |
| `fixed_exposure` | number | 1 | How bright the picture is instead.; 0.05 to 20 |
| `glow` | true/false | true | Light spreads around what is very bright, if the camera of the scene wants that. |
| `background_blur` | true/false | true | What is nearer or farther than the focus gets blurred, if the camera of the scene wants that. |
| `colour_images` | true/false | true | Draws the images of materials. |
| `bump_images` | true/false | true | Light falls on fine relief that materials have as an image. |
| `roughness_images` | true/false | true | Materials can have shiny and dull places. |
| `glow_images` | true/false | true | Parts of a material can glow. Off: it glows everywhere in the colour of its image. |
| `max_steps` | number | 512 | How many cells a ray may visit before it gives up. Lower is faster, but distant voxels disappear.; 16 to 4096 |
| `light_cutoff` | text | "medium" | How much light behind glass and water may be left out because it is hard to see. Higher is faster.; "low", "medium", "high" |

