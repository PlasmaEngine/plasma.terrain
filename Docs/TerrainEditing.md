# Sculpting and painting terrain

The **Terrain** mode edits heightfields (Terrain Heightfield components) directly in the scene views: sculpt the ground, paint the terrain material's layers, cut holes, and import or export heightmaps. Every stroke is one undo step. The first edit can create tile assets. Later strokes remain in memory until you save.

## Starting the mode

- Toolbar: the Terrain button next to the other gizmo modes, or **Shift+T**.
- Menu: **Scene ▸ Terrain** has New Terrain, Import Heightmap and Export Heightmap.
- **Esc** (or **Done** in the strip) leaves the mode.

The mode edits the selected heightfields (and those below selected objects). With nothing selected it edits every heightfield in the scene and its loaded layers.

## The strip

The strip in the top-left corner of each view has the tabs, the brushes of the active tab, and sliders for radius, strength and falloff. The info line under it says what a drag does, how many tiles are edited and how many have unsaved edits, and why a heightfield is skipped.

| Tab | Brushes (keys) | Ctrl inverts | Notes |
| --- | --- | --- | --- |
| Sculpt (Q) | Raise 1, Lower 2, Smooth 3, Flatten 4, Noise 5 | Raise ↔ Lower | Shift smooths while held. Flatten pulls to where the stroke starts; Ctrl+click picks a height instead. Noise has a feature size (− / +). |
| Paint (W) | Paint 1, Erase 2 | Paint ↔ Erase | Paints one of the material's layer slots (◀ ▶, or click a layer already on the tiles). Each vertex keeps its three strongest layers. Erase goes back to the tile's base layer (its Material Index). |
| Holes (E) | Cut 1, Fill 2 | Cut ↔ Fill | A hole removes the ground and its collision. Fill brings back the layers the vertex had. |

- **[** and **]** change the radius, **Shift+[** and **Shift+]** the strength; **Ctrl+wheel** and **Shift+wheel** do the same.
- The ring shows the brush on the ground. A red part of the ring lies over no loaded terrain (an unloaded cell or a gap); that part of a stroke is skipped.

## Tiles and files

A heightfield's heights come from its Height Image (an image data asset) times Height Scale; its layers from its Layer Map. The first edit of a heightfield gives it files of its own, in the same undo step:

- `<Scene>_Terrain/<Object>_<id>_Height.dds`: one 32-bit float per vertex, heights divided by Height Scale.
- `<Scene>_Terrain/<Object>_<id>_Layers.dds`: the three layer slots per vertex, created on the first paint.

The files it used before are left as they are. When the scene (or the layer that owns the tile) is saved, the edited tiles are written and their image data assets transformed. Until then the views show the edits from memory.

Save stages all changed sources for that document before replacing any of them. If replacement or transformation fails, the editor attempts to restore the previous files. A recovery error identifies the retained backup. Keep the document open, correct the file or asset problem and save again. Do not discard unsaved changes on close.

The dependent-save hook in ToolsFoundation lets Save and Save All report tile failures and keep the document modified. A transform failure can occur after the scene file has been written. Older SDKs report problems in the log after the scene is saved. On those builds, make another edit before retrying a normal save.

Tiles that meet edge to edge with the same size, resolution and orientation share their edge vertices: brushes change both copies the same way, and the runtime reads the neighbouring tile for the normals at the edge, so there is no seam.

The tools edit tiles that are not rotated and are scaled evenly. Brush components (Terrain Brush 2D and 3D) still apply on top of the sculpted ground.

## New Terrain

Adds a grid of flat tiles: the first tile's grid position, the number of tiles, the tile size (16 to 256 m), the cells per tile (32 to 512) and the height. In a world partition every tile is one cell of the active partition, sized to its cells, and is created in that cell.

## Import Heightmap

Reads a 16-bit PNG, TIFF, DDS, EXR (first channel) or RAW r16 file, maps black and white to the lowest and highest height, resamples it to *tiles × cells + 1* samples and splits it into tiles. A heightfield already at a tile's position (same size and resolution) gets the new heights as an edit; the others are created with their own DDS files. The whole import is one undo step. For float images already in metres, set the range to 0 and 1.

## Export Heightmap

Stitches the heightfields on the grid of the first one into one map: `.r16` (16 bit over the heights' range, which the report gives) or `.dds` (32-bit float metres). Positions without a tile export at height 0.

## World partitions

In a partitioned scene a stroke edits the tiles of every loaded cell; the parts in different cells are one linked undo step, and the cells of the newest edits stay loaded so the step stays linked. Tiles stream with their cells at run time like any other object.

## Automation

With the plasma.mcp package, the MCP tools `terrain_stroke`, `terrain_sample`, `terrain_new`, `terrain_import` and `terrain_export` do the same as the mode and the dialogs. In C++, `plTerrainEditContext::PaintStroke()` applies a stroke along world points.
