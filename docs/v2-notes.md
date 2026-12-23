# v2 notes

How the scene editor fills the gaps in [its design](design-v2.md) (draft 0.2), where it differs from it, and what
was checked. **Version 0.3 changed how scenes are built**, after 0.2 was tried in practice: voxels are drawn
anywhere and grouped later, and models have no size. Where the design talks about models, resizing or the Models
panel, ADRs [0032](adr/0032-voxels-without-a-size.md), [0033](adr/0033-selecting-and-grouping.md) and
[0034](adr/0034-chunk-pool.md) take precedence. Decisions with consequences for later are in [adr/](adr). If you disagree with a choice here, change
it and move it into the design.

## Differences from the design

| Topic | What is built | Why |
|---|---|---|
| `Esc` | Goes back to Select, then deselects. It no longer quits | It is the key to get out of a tool; quitting is `Ctrl+Q`, the menu or the window's button |
| `.vox` reader (9) | `ogt_vox` only gets files that `io/vox_import.cpp` has checked | It trusts sizes and references, and a damaged file could crash the program and take unsaved work with it |
| Built-in scenes (8.1) | `--scene default`, `test`, `models` or `glass` opens one without the launcher. It cannot be saved | For tests, measurements and trying things out |
| Test scene | Converted to voxels, and one box is no longer rotated | Models have no rotation in v2; its golden images were made again |
| Sun (6.5) | Rings in the middle of the scene turn it. The Inspector shows direction and height instead of a position | It is infinitely far away. Arrows that only moved an icon were misleading |
| Frame rate | Nothing is drawn while the window is hidden, and about 10 fps without the focus | The app used a GPU that nobody was looking at |
| After a crash of the GPU driver | The app writes the automatic copy before it ends | The design only asks for one every three minutes |

## Choices the design left open

**Projects**

- A new project has ground of 128 × 8 × 128 voxels, a sun, a camera, scene settings and 17 materials. The voxel
  size starts at 0.1 m.
- A new group stands on its position: that is the middle of its bottom layer.
- The launcher remembers 30 projects. Its list, the settings and the panel layout are in
  `~/.local/share/voxel-app` (`recent.json`, `settings.json`, `layout.ini`).
- The question about the automatic copy is asked in the launcher, also after `--project`. Choosing the last save
  keeps the copy until the next save or until the project is closed.
- Moving the viewport camera with the mouse is saved with the project, but is neither an undo step nor an unsaved
  change.
- If `materials.json` cannot be read, the project does not open: every model would lose its materials.

**Editing**

- *Place*, *Box fill* and *Box select* use the floor at y = 0 where nothing is under the mouse.
- *Box fill* replaces what is in the box, but only in the grid it draws in: other groups stay as they are.
  *Place* only fills cells in which nothing is seen.
- Groups also snap when they are moved together with a parent.
- Copies are placed next to the original, one voxel apart, because on top of it they could not be seen.
- `Ctrl`+click and double-click go through the arrows of the gizmo to what is behind them.
- Undo keeps up to 512 MiB; the Stats panel shows how much is used.
- Colours are shown and edited as they look on the screen, and stored linear.

**Rendering**

- The light that passes through a surface is `transmission × (1 − Fresnel)`. The rest of its colour is lit like an
  opaque material. Metal lets nothing through.
- When more than 4096 groups are visible, the ones whose boxes are nearest to the camera are drawn.

**`.vox` import**

- The scene becomes one group with the objects in it, with its lowest voxel at y = 0. A file with a single object
  becomes a single group.
- MagicaVoxel's z axis points up and ours is y: (x, y, z) becomes (x, z, −y).
- Metal, glass and emission are converted as far as our materials know them. Hidden objects and layers stay
  hidden. Animations, cameras and render settings are ignored.

## Model files

`.vxm`, format 2, little-endian. Undo uses the same encoding in memory.

| Bytes | Contents |
|---|---|
| 4 | `V` `X` `M` `1A` |
| 4 | Version |
| 4 | Number of palette entries; then for each: slot (1), material `Uuid` (8 + 8, high half first) |
| 4 | Number of chunks; then for each chunk of 32³ that is not empty: its position in chunks (3 × 2, signed; chunk 0 starts at the position of the group), and runs of equal cells until the chunk is full |
| 4 | CRC-32 of everything before it |

A run is a length (variable: 7 bits per byte, lowest first) and a palette slot (1 byte). Cells go along x, then y,
then z.

Format 1 (versions before 0.3) had two more fields after the version: the size in cells (3 × 4) and the pivot (3 ×
4, signed), the cell at the position of the entity. Chunks were counted from the lowest corner. Reading it moves
all cells by the pivot.

## Requirements

"Automatic" means that CTest covers it, on Mesa's lavapipe, a CPU implementation of Vulkan.

| ID | Requirement | How it was checked |
|---|---|---|
| E1 | Graphics settings | Automatic: `app`, `gui.session` |
| E2 | Launcher | Automatic: `editor`, `project`; by hand. The desktop's own folder dialog was not available |
| E3 | Save and load | Automatic: `project` compares the World and the image, and damages files on purpose |
| E4 | Prompt for unsaved changes | By hand; when there are any: `project`, `undo` |
| E5 | Undo for every change | Automatic: `undo` with random commands, `editor` with a mixed session of 50 steps |
| E6 | Several models | Automatic: `golden`, `render`, also with hundreds of overlapping groups |
| E7, E8 | Selecting, move gizmo | Automatic: `editor`, `render`; by hand |
| E9 | Models panel | Replaced by groups (ADR-0033). Automatic: `editor` groups, ungroups, opens, copies and moves with the mouse; by hand |
| E10 | Brushes | Automatic: `editor`; by hand |
| E11 | Material editor, make unique | Automatic: `editor`; by hand |
| E12 | Transparency | Automatic: `render` compares glass with the formula, `golden` |
| E13 | Automatic copy | Automatic: `project`; the question after a crash by hand |
| E14 | Box fill, box erase | Automatic: `editor`; by hand |
| E15 | `.vox` import | Automatic: `vox`, with files built by hand after the format's description; by hand. On the laptop with a file from MagicaVoxel itself, `monu6` |
| E16 | Changeable voxel size | Automatic: `project`, `render` (the image stays the same), `undo` |

**Still open:** the performance target, 30 fps at 1080p with 20 models, has to be measured on the laptop with the
RTX 4080. What speaks for it is in [perf.md](perf.md).

The checks of `.vox` files were also run on 25,000 damaged files for each of four seeds, with AddressSanitizer and
UndefinedBehaviorSanitizer:

```bash
VX_FUZZ_SEED=1 ./build/dev/tests/vx_tests vox.damaged
```
