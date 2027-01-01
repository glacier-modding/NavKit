"""Draws a scene's map layers as SVG floor plans for NavKit's GFX builder.

usage: blender -b --factory-startup --python-exit-code 1 -P GfxMap.py -- <nav.json> <navtris> <glb>
    [resource folder [style file]]

The resource folder has the scatters' <hash>.SCDA files, the names of the scene's materials (materials.json) and the
<hash>.PRIM files of the meshes whose materials matter to the map. The style file is JSON with the choices of GFX_STYLE
that differ from its defaults.

Only numpy is needed, which Blender's Python has: the scene's geometry is read straight from the GLB that the Navp was
built from, so this runs beside the Airg build. Where one can walk comes from the Navp, so the map never shows a wall
where one can walk; what stands between the walkable areas comes from the geometry, the tall grass one can hide in from
the scene's scatters, and roads, fields and water from the materials. The style is that of the official maps.

It writes no files: it prints the background and one layer per map-space config that is not the background, in their
order, each on a line of its own that starts with GFX_LAYER_PREFIX, followed by JSON: {"layer": "background" or the
layer's number, "layers": the number of layers, "width": ..., "height": ..., "paths": [[tone, SVG path data], ...]}.
The paths are in painting order, filled even-odd, and the tones are names of GFX_TONES, so that NavKit can colour them
as its settings say. One unit is one metre.
"""
import concurrent.futures
import json
import math
import os
import struct
import sys
from timeit import default_timer as timer

import numpy as np

# The official map palette: the canvas (also water), outdoor ground, indoor floors, walls and solid objects, and stairs.
GFX_BACKGROUND_COLOR = "#1c1e20"
GFX_EXTERIOR_FLOOR_COLOR = "#bec3c6"
GFX_INTERIOR_FLOOR_COLOR = "#a7adb2"
GFX_WALL_COLOR = "#767f86"
GFX_STAIRS_COLOR = "#d5d8da"
# Rocks and cliffs that nobody walks on, in scenes without a background map space: the official maps of scenes with one
# show them like other solid objects.
GFX_ROCK_COLOR = "#555c61"
# Tall grass, and other ground that stands out such as roads between fields, looks like indoor floor on the official
# maps.
GFX_GRASS_COLOR = GFX_INTERIOR_FLOOR_COLOR
# Without a background map space the canvas reaches this far past the layers' volumes, in metres, as on the official
# maps. Gfxf.cpp has the same margin.
GFX_CANVAS_MARGIN = 150.0
# Like the official map GFX files, the background is drawn as four quadrants with hairline gaps between them.
GFX_CROSSHAIR_GAP = 0.25
# The name of the material Glacier2Glb.py gives to water.
GFX_WATER_MATERIAL = "NavKitWater"
# Objects whose entities are mostly plants or vehicles are left out, as the official maps show neither, except the
# ground tiles named after their surface ("suburban_ground_grass_4x4") and hedges, which are cover.
GFX_VEGETATION_TOKENS = ("plant", "palm", "bamboo", "bush", "banyan", "tree", "flower", "grass", "shrub", "foliage",
                         "vegetation", "fern", "ivy", "leaves", "vine", "reed", "cactus", "plane_bundle")
GFX_GROUND_TOKENS = ("ground", "terrain", "lawn", "turf")
GFX_VEHICLE_TOKENS = ("vehicle", "sedan", "_car_", "car_", "van_", "truck", "_bus_", "wheel", "motorbike", "scooter",
                      "bicycle", "boat", "forklift")
# Rooms that are open spaces rather than indoors.
GFX_OUTDOOR_ROOM_TOKENS = ("outdoor", "outside", "exterior", "terrain", "street", "backdrop", "yard", "garden", "creek",
                           "jungle", "helipad", "harbour", "pier")
# The grid the layers are drawn on, in metres, and the most cells it has along a side.
GFX_RESOLUTION = 0.15
GFX_MAXIMUM_GRID = 4096
# How far past a layer's heights the slice of the Navp it shows reaches, as the Navp does not lie on the floor exactly.
GFX_SLICE_MARGIN = 0.1
# Where volumes of several layers overlap, the floor belongs to one whose volume is less than this much of the others'.
GFX_VOLUME_SHARE = 0.5
# How far the Navp keeps from walls.
GFX_NAVP_RADIUS = 0.25
# Objects are cut at a height above the floor beside them; the floors are grouped into levels of this many metres, and
# reach this far past the walkable areas.
GFX_FLOOR_LEVEL = 0.5
GFX_FLOOR_REACH = 2.0
# What stands this high above the floor is a wall; what reaches only the second height is cover (counters, parapets,
# planters), drawn when it is at least this long and large.
GFX_WALL_HEIGHT = 1.3
GFX_WALL_FLOOR_DISTANCE = 2.5
GFX_COVER_HEIGHT = 0.75
GFX_COVER_LENGTH = 4.0
GFX_COVER_AREA = 3.0
# Walls are drawn this thick on each side of a cut surface, and gaps between surfaces up to twice this are filled.
GFX_WALL_HALF_THICKNESS = 0.3
GFX_WALL_CLOSING = 0.35
# The official maps are sparse: pieces shorter than this are left out, and so are the parts of walls thicker than
# twice GFX_CLUTTER_HALF_THICKNESS that are no longer than GFX_CLUTTER_LENGTH and lower than GFX_CLUTTER_HEIGHT
# (crates, cabinets and furniture).
GFX_MINIMUM_WALL_LENGTH = 2.0
GFX_CLUTTER_LENGTH = 5.0
GFX_CLUTTER_HALF_THICKNESS = 0.45
GFX_CLUTTER_HEIGHT = 2.1
GFX_CLUTTER_HIGH_SHARE = 0.35
# Places closed off by walls on at least this share of their outline are solid, up to this many square metres. Those
# smaller than the minimum must be higher than clutter.
GFX_SOLID_SHARE = 0.6
GFX_MAXIMUM_SOLID_AREA = 6000.0
GFX_MINIMUM_SOLID_AREA = 8.0
# Other gaps in the walkable areas of up to this many square metres are furniture, drawn as floor.
GFX_MAXIMUM_FURNITURE_AREA = 12.0
# Larger gaps are solid too when something reaching GFX_COVER_HEIGHT, plants included, stands along at least this share
# of their outline (hedges, planters, counters). The rest (pools, pits) show the level or
# land below.
GFX_GAP_COVER_SHARE = 0.4
GFX_GAP_COVER_DISTANCE = 0.6
# Larger gaps than furniture are solid too when most of them has something in it that is between these heights above the
# floor, or, up to these many square metres, ground at about its height (a truck without collision), or none (a ship's
# hold) and no walkable floor further down.
GFX_BLOCKED_HEIGHTS = (0.4, 3.0)
GFX_BLOCKED_GROUND_AREA = 100.0
GFX_BLOCKED_PIT_AREA = 1000.0
GFX_BLOCKED_GROUND_DEPTH = 1.0
# Whether plants count as cover, as rows of crops do.
GFX_PLANT_COVER = True
# Floor is indoors where something covers it from at least the first height above it: anything in rooms, and elsewhere
# something below the second height, wider and deeper than GFX_ROOF_WIDTH (not eaves or beams) and not plants. Rooms
# without a roof, such as courtyards, are outdoors. The grid for this is in metres.
GFX_ROOF_HEIGHTS = (1.8, 8.0)
GFX_ROOF_WIDTH = 2.0
GFX_ROOF_AREA = 12.0
GFX_ROOF_RESOLUTION = 0.5
# The Navp's stairs: the floor rises at least this steeply, over at least this many square metres, and they are at
# least this wide (Recast marks any bump as steps).
GFX_STAIRS_SLOPE = 0.22
GFX_STAIRS_AREA = 2.5
GFX_STAIRS_WIDTH = 0.5
# Gaps in them up to twice this many metres (the edges of landings, railings) are closed.
GFX_STAIRS_CLOSING = 0.5
# Stairs, unlike slopes, have risers: triangles this steep (by their normals' height) and high, in metres, of which
# there are at least this many per square metre.
GFX_RISER_NORMAL = 0.3
GFX_RISER_HEIGHTS = (0.08, 0.35)
GFX_RISER_DENSITY = 0.3
# Closed-off areas that mostly reach at most this many metres above the floor beside them are low (flower beds, lawns,
# open courtyards), not buildings.
GFX_LOW_SOLID_HEIGHT = 1.5
# Outdoor floor of a level below is a roof where rooms lie below it, whose walls up to twice this many metres thick count
# too, in pieces of at least this many square metres.
GFX_ROOM_CLOSING = 1.5
GFX_COVER_MINIMUM_AREA = 25.0
# What is on the next level up shows as solid where a level has nothing, in pieces of at least this many square metres.
GFX_UPPER_LEVEL_AREA = 25.0
# The outdoor ground there shows as it is in pieces of at least this many square metres that are mostly less than this
# much higher than the level's nearest floor (hillsides rather than roofs).
GFX_UPPER_GROUND_AREA = 100.0
GFX_UPPER_GROUND_STEP = 4.0
# The land around the walkable areas, on a grid of this many metres: like on the official maps, what is up to this high
# above the nearest walkable floor is ground, what is higher (buildings, cliffs) looks like walls, and what lies deeper
# or under water is left empty.
GFX_LAND_RESOLUTION = 1.0
# Its outlines are found on a finer grid, of this many metres, or as many as make it at most so many cells long.
GFX_LAND_FINE_RESOLUTION = 0.25
GFX_LAND_MAXIMUM_GRID = 3072
GFX_LAND_HEIGHT = 2.5
GFX_LAND_DEPTH = 3.0
GFX_LAND_BOTTOM = 2.0
GFX_ROCK_SHARE = 0.4
GFX_LAND_CLOSING = 2.0
# Where there is no geometry at all, the land is ground or raised when at least these shares of the geometry's dry outer
# rim are. Ground that is walkable up to the rim is an island, though, and one that covers little of the canvas a set.
GFX_LAND_RIM_GROUND = 0.25
GFX_LAND_RIM_RAISED = 0.4
GFX_LAND_RIM_WALKABLE = 0.8
GFX_LAND_MINIMUM_SHARE = 0.03
# What the names of a surface's materials contain; the first three are also in GfxMapLayerSwf.cpp. Outdoors, water is
# left empty, and fields and planks look different from the ground around them. So do roads and paths where at least
# this share of the ground is natural, in scenes without a background map space.
GFX_WATER_MATERIALS = ("fx_mesh_water", "fx_fountain_water")
GFX_FIELD_MATERIALS = ("plowed", "plank", "plywood_normal")
GFX_ROAD_MATERIALS = ("asphalt", "gravel", "pebble", "pavement", "cobble", "curb", "paving", "road", "stone_path",
                      "terrace_stone", "tarmac")
GFX_NATURAL_MATERIALS = ("grass", "dirt", "soil", "mud", "sand", "moss", "ground", "terrain", "field")
GFX_ROCK_MATERIALS = ("rock_", "_rock", "cliff", "boulder")
GFX_IGNORED_MATERIALS = ("decal", "snow")
GFX_NATURAL_SHARE = 0.85
# What around the level is no land: sky, effects, plants and things that hang in the air. GfxMapLayerSwf.cpp has the same.
GFX_WATER_NAMES = ("water", "ocean", "river")
GFX_NO_LAND_MATERIALS = ("decal", "fx_", "sky_", "skyline", "mountain", "occlu", "hyacinth", "hose", "canop", "cloud",
                         "fog", "smoke", "mist", "light", "glow", "flare", "godray", "tree", "leaves", "leaf", "palm",
                         "foliage", "bush", "ivy", "hedge", "scatter", "fur_shader", "glass", "shadow", "invisible",
                         "billboard", "banner", "poster", "_sign", "umbrella", "sunsail", "_net_", "neon", "flag",
                         "wire", "cable")
GFX_NO_WATER_MATERIALS = ("hyacinth", "hose", "watermelon", "decal")
# How far a surface may be below and above the floor, the smallest patch of one in square metres, and the gaps filled.
GFX_SURFACE_HEIGHTS = (0.45, 0.45)
GFX_SURFACE_AREA = 6.0
GFX_SURFACE_CLOSING = 0.6
# Scatter instances of a kind that bends at least this much (in degrees) are tall grass. They mark the ground this far
# around them, gaps up to twice the closing are filled, and smaller patches are left out.
GFX_GRASS_BEND = 45.0
GFX_GRASS_REACH = 0.45
GFX_GRASS_CLOSING = 0.45
GFX_GRASS_AREA = 4.0
# How far the grass may be from the height of the floor of the layer that shows it.
GFX_GRASS_HEIGHT = 1.5
# Outlines are simplified by this many metres, but at least by this many cells: else slanted ones go in steps.
GFX_FLOOR_TOLERANCE = 0.25
GFX_WALL_TOLERANCE = 0.2
GFX_TOLERANCE_CELLS = 1.25
# What is thin is simplified by at most this share of its width, but at least by one cell, or it would become a wedge.
GFX_THIN_TOLERANCE = 0.35
# Their sides are straightened along the directions buildings are laid out in, where that moves them by at most this
# many metres, and meet in corners at most this far from where they did.
GFX_SNAP_DISTANCE = 0.3
# Sides off by at most this angle may move further (the edges of the Navp are slanted beside straight walls), unless
# another direction has this share of what runs along the first one there. The sides of curves, which are longer than this
# and turn one way by less than this angle, may not.
GFX_SLANT = 14.0
GFX_SLANT_DISTANCE = 0.6
GFX_SLANT_SUPPORT = 1.0
GFX_CURVE_SIDE = 1.0
GFX_CURVE = 30.0
GFX_CORNER_DISTANCE = 0.9
# The directions are those of sides at least this long, that at least this many metres and this share of them run in.
# The ones around count, in squares of this many metres.
GFX_DIRECTION_LENGTH = 1.5
GFX_DIRECTION_MINIMUM = 16.0
GFX_DIRECTION_SHARE = 0.01
GFX_DIRECTION_REACH = 16.0
GFX_MAXIMUM_DIRECTIONS = 24
# Outlines that run in none of them are straightened along their longest side, if it is at least this share of them.
GFX_OWN_DIRECTION = 0.15
# So are those of what stands askew: at least this share of them runs along or across its longest side that is this many
# degrees off all directions. Straightened side by side, it would become a wedge.
GFX_ASKEW_SHARE = 0.5
GFX_ASKEW = 3.0
# How many layers are drawn at once.
GFX_MAXIMUM_WORKERS = 4

# Water covers the floor when it is between the second and the first of these heights, in metres, above it.
GFX_WATER_DEPTHS = (6.0, 0.15)
# Floor up to this many metres above water, with no ground up to this many metres below it, is the water itself.
GFX_WATER_SURFACE = 0.3
GFX_WATER_GROUND = 0.5

# The tones of the official maps, by the names the style has for them. "empty" is painted over what is below it, and
# "hidden", which is no tone, lets it show.
GFX_TONES = {"empty": GFX_BACKGROUND_COLOR, "ground": GFX_EXTERIOR_FLOOR_COLOR, "indoor": GFX_INTERIOR_FLOOR_COLOR,
             "middle": "#9ba2a7", "stairs": GFX_STAIRS_COLOR, "dark": "#363a3d", "rock": GFX_ROCK_COLOR,
             "solid": GFX_WALL_COLOR}
# The choices that the artists of the official maps made differently from map to map, and what NavKit does by default.
# NavKit's GFXF Settings dialog has the same (GfxMapStyle.cpp). Tones are names of GFX_TONES or "hidden".
GFX_STYLE = {
    # The level itself.
    "outdoorFloor": "ground", "indoorFloor": "indoor", "stairs": "stairs", "tallGrassTone": "indoor",
    "roadTone": "indoor", "walls": "solid", "solids": "solid", "naturalSolids": "auto",
    # Closed-off areas that are low; "auto" for like the others.
    "lowSolids": "auto",
    # Whether tall grass and roads stand out: "auto", "on" or "off".
    "tallGrass": "auto", "roads": "auto",
    # What else stands out like roads: names (or parts of them) of materials, separated by commas.
    "roadMaterials": "",
    # What counts as natural solids: "rocks", or "ground" for any natural ground that nobody walks on.
    "naturalKind": "rocks",
    # Walls' thickness in metres, and how much of what stands in the way is drawn: "all", "large" or "walls".
    "wallThickness": 2 * GFX_WALL_HALF_THICKNESS, "obstacles": "all",
    # What is indoors: "auto" for rooms and what is under a low roof, "rooms", "roofs", or "enclosed" for auto without
    # what is under roofs with open sides. What has a ceiling higher than this many metres is outdoors (0: nothing is).
    # A roof is low up to roofHeight metres.
    "indoors": "auto", "roofHeight": GFX_ROOF_HEIGHTS[1], "highCeiling": 0.0,
    # The levels below: "all", "next" or "none", and their tones. Openings are rooms one can look down into.
    "lowerLevels": "all", "lowerOutdoor": "ground", "lowerIndoor": "solid", "lowerOpening": "solid",
    "lowerStairs": "stairs", "lowerSecond": "indoor", "lowerSolids": "solid",
    # Outdoor floor of the levels below that is different ("auto" for not): under a roof above this level (halls), under
    # a lower roof, on top of rooms, and more than lowerFarFrom metres below this level (0: none).
    "lowerHalls": "auto", "lowerCovered": "auto", "lowerRoofs": "auto", "lowerFar": "auto", "lowerFarFrom": 0.0,
    # Where the level's floor ends at least this many metres above that of a level below, such as at the edge of a roof,
    # there is a wall between them (0: nowhere).
    "lowerDrop": 2.5,
    # The levels above: "next", "all" or "none". Outdoor floor up to this many metres above the level's is as it is.
    "upperLevels": "next", "upperOutdoor": "ground", "upperOther": "solid", "upperRise": GFX_UPPER_GROUND_STEP,
    # Rooms, and outdoor floor higher up than that, on the levels above; "auto" for like the rest there.
    "upperRooms": "auto", "upperHigh": "auto",
    # The land around: its tones, how high land is raised and how deep land is deep (in metres), what is where there is
    # no geometry ("auto" or a tone), how far the canvas reaches (in metres, without a background map space), the tone
    # and width of the edge of water, and whether distant mountains count.
    "landGround": "ground", "landRaised": "solid", "landNatural": "auto", "landDeep": "hidden", "landWater": "hidden",
    "landRaisedHeight": GFX_LAND_HEIGHT, "landDepth": GFX_LAND_DEPTH, "landWithoutGeometry": "auto",
    "landMargin": GFX_CANVAS_MARGIN, "shoreTone": "dark", "shoreWidth": 0.0, "mountains": "off"}

NONE, EXTERIOR, INTERIOR, STAIRS, WALL, GRASS, ROCK, SOLID, ROAD, LOW = range(10)
# In a composed layer, the kinds that levels below and above show are raised by these, and some are marked apart.
LOWER, UPPER = 20, 40
OPENING, HALL, COVERED, ROOF, FAR, UPPER_ROOM, UPPER_HIGH = range(60, 67)
KINDS = 67

START = timer()

# What starts the lines with the map's layers; NavKit's GfxMapSvg.h has the same.
GFX_LAYER_PREFIX = "NAVKIT_GFX_LAYER "


def progress(message):
    print("Map layers [{:.1f} s]: {}".format(timer() - START, message), flush=True)


# --- Grids ------------------------------------------------------------------------------------------------------------

def dilate(mask, reach):
    """Grow a boolean grid by `reach` cells in every direction (a square window)."""
    if reach <= 0:
        return mask
    for axis in (0, 1):
        # Each cell of `grown` covers the cells up to 2 * reach before it, doubling the span each time.
        grown = np.pad(mask, [(0, reach) if a == axis else (0, 0) for a in (0, 1)])
        covered = 0
        while covered < 2 * reach:
            shift = min(covered + 1, 2 * reach - covered)
            shifted = grown.copy()
            if axis == 0:
                shifted[shift:] |= grown[:-shift]
            else:
                shifted[:, shift:] |= grown[:, :-shift]
            grown = shifted
            covered += shift
        mask = grown[reach:] if axis == 0 else grown[:, reach:]
    return mask


def erode(mask, reach):
    return ~dilate(~mask, reach)


def label_regions(mask):
    """Label the 4-connected regions of a boolean grid: (labels with -1 outside the mask, cells per label)."""
    labels = np.full(mask.shape, -1, dtype=np.int32)
    changes = np.diff(np.pad(mask, ((0, 0), (1, 1))).astype(np.int8), axis=1)
    run_rows, run_starts = np.nonzero(changes == 1)
    _, run_ends = np.nonzero(changes == -1)  # exclusive; nonzero is row-major, so the runs pair up in order
    if len(run_rows) == 0:
        return labels, np.empty(0)
    parents = list(range(len(run_rows)))

    def find(run):
        while parents[run] != run:
            parents[run] = parents[parents[run]]
            run = parents[run]
        return run

    row_bounds = np.searchsorted(run_rows, np.arange(mask.shape[0] + 1)).tolist()
    starts, ends = run_starts.tolist(), run_ends.tolist()
    for row in range(mask.shape[0] - 1):
        a, a_end = row_bounds[row], row_bounds[row + 1]
        b, b_end = a_end, row_bounds[row + 2]
        while a < a_end and b < b_end:
            if starts[a] < ends[b] and starts[b] < ends[a]:
                root_a, root_b = find(a), find(b)
                if root_a != root_b:
                    parents[root_b] = root_a
            if ends[a] < ends[b]:
                a += 1
            else:
                b += 1
    _, run_labels = np.unique([find(run) for run in range(len(parents))], return_inverse=True)
    lengths = run_ends - run_starts
    labels[mask] = np.repeat(run_labels, lengths)
    return labels, np.bincount(run_labels, weights=lengths)


def region_lengths(labels, count):
    """The longer side of the bounds of each labelled region, in cells."""
    result = np.zeros(count)
    if count == 0:
        return result
    rows, columns = np.nonzero(labels >= 0)
    region = labels[rows, columns]
    order = np.argsort(region, kind="stable")
    firsts = np.concatenate(([0], np.cumsum(np.bincount(region, minlength=count))))[:-1]
    for values in (rows[order], columns[order]):
        result = np.maximum(result, np.maximum.reduceat(values, firsts) - np.minimum.reduceat(values, firsts) + 1)
    return result


def keep_regions(labels, keep):
    """The cells of the labelled regions whose entry of `keep` is true."""
    return (labels >= 0) & keep[np.maximum(labels, 0)] if len(keep) else np.zeros(labels.shape, dtype=bool)


def nearest_values(grid):
    """The grid with every negative cell taking the value of about the nearest one that is not (by jump flooding)."""
    far = 1 << 14
    rows, columns = np.indices(grid.shape, dtype=np.int32)
    near_rows, near_columns = np.where(grid >= 0, rows, -far), np.where(grid >= 0, columns, -far)
    distances = (rows - near_rows) ** 2 + (columns - near_columns) ** 2
    step = 1
    while step * 2 < max(grid.shape):
        step *= 2
    while step:
        for down in (-step, 0, step):
            for right in (-step, 0, step):
                to, source = [], []
                for offset, size in ((down, grid.shape[0]), (right, grid.shape[1])):
                    to.append(slice(max(-offset, 0), max(size - max(offset, 0), 0)))
                    source.append(slice(max(offset, 0), max(size - max(-offset, 0), 0)))
                to, source = tuple(to), tuple(source)
                if distances[to].size == 0 or (down == 0 and right == 0):
                    continue
                seed_rows, seed_columns = near_rows[source].copy(), near_columns[source].copy()
                found = (rows[to] - seed_rows) ** 2 + (columns[to] - seed_columns) ** 2
                closer = found < distances[to]
                np.copyto(distances[to], found, where=closer)
                np.copyto(near_rows[to], seed_rows, where=closer)
                np.copyto(near_columns[to], seed_columns, where=closer)
        step //= 2
    return grid[np.maximum(near_rows, 0), np.maximum(near_columns, 0)]


def rasterize_triangles(triangles, priorities, origin, resolution, shape):
    """Return, for each grid cell, the index of the highest-priority triangle covering its centre (or -1)."""
    height, width = shape
    best = np.full(height * width, -1, dtype=np.int32)
    if len(triangles) == 0:
        return best.reshape(shape)
    cells = (triangles - origin) / resolution - 0.5  # cell (i, j) has its centre at (i, j) in this space
    x0 = np.clip(np.ceil(cells[:, :, 0].min(axis=1)), 0, width).astype(np.int64)
    x1 = np.clip(np.floor(cells[:, :, 0].max(axis=1)) + 1, 0, width).astype(np.int64)
    y0 = np.clip(np.ceil(cells[:, :, 1].min(axis=1)), 0, height).astype(np.int64)
    y1 = np.clip(np.floor(cells[:, :, 1].max(axis=1)) + 1, 0, height).astype(np.int64)
    counts = np.maximum(x1 - x0, 0) * np.maximum(y1 - y0, 0)
    order = np.argsort(priorities, kind="stable")
    a, b, c = cells[:, 0], cells[:, 1], cells[:, 2]
    area = (b[:, 0] - a[:, 0]) * (c[:, 1] - a[:, 1]) - (b[:, 1] - a[:, 1]) * (c[:, 0] - a[:, 0])
    # In order of rank: where several triangles cover a cell, the last one written, the highest, stays.
    candidates = order[((counts > 0) & (np.abs(area) > 1e-12))[order]]
    # Small chunks, so that the arrays of a chunk stay in the processor's cache.
    chunk_limit = 250_000
    ends = np.cumsum(counts[candidates])
    signs = np.sign(area)
    start = 0
    while start < len(candidates):
        done = ends[start - 1] if start else 0
        end = max(int(np.searchsorted(ends, done + chunk_limit, side="right")), start + 1)
        chunk = candidates[start:end]
        start = end
        chunk_counts = counts[chunk]
        owner = np.repeat(np.arange(len(chunk)), chunk_counts)
        offsets = np.arange(len(owner)) - np.repeat(np.cumsum(chunk_counts) - chunk_counts, chunk_counts)
        box_width = (x1 - x0)[chunk][owner]
        px = x0[chunk][owner] + offsets % box_width
        py = y0[chunk][owner] + offsets // box_width
        for p, q in ((a, b), (b, c), (c, a)):
            first, second = p[chunk], q[chunk]
            across, down = second[:, 0] - first[:, 0], second[:, 1] - first[:, 1]
            edge = (across[owner] * (py - first[owner, 1]) - down[owner] * (px - first[owner, 0])) * signs[chunk][owner]
            kept = np.nonzero(edge >= 0)[0]
            if len(kept) < len(owner):
                owner, px, py = owner[kept], px[kept], py[kept]
        best[py * width + px] = chunk[owner]
    return best.reshape(shape)


# --- Outlines ---------------------------------------------------------------------------------------------------------

def ring_area(points):
    return 0.5 * float(np.sum(points[:, 0] * np.roll(points[:, 1], -1) - np.roll(points[:, 0], -1) * points[:, 1]))


def ring_width(points):
    """About how wide a long and thin ring is."""
    length = np.hypot(*(np.roll(points, -1, axis=0) - points).T).sum()
    return 2 * abs(ring_area(points)) / max(float(length), 1e-9)


def trace_mask(mask, minimum_cells=4.0):
    """Trace a boolean grid into closed rings (in cell units, y down) that fill the mask with even-odd, in steps of one
    cell."""
    padded = np.pad(mask, 1)
    inside = padded[1:-1, 1:-1]
    edges = []
    # Each boundary edge is oriented clockwise around the inside cells (in y-down grid coordinates).
    ys, xs = np.nonzero(inside & ~padded[:-2, 1:-1])
    edges.append(np.stack((xs, ys, xs + 1, ys), axis=1))
    ys, xs = np.nonzero(inside & ~padded[1:-1, 2:])
    edges.append(np.stack((xs + 1, ys, xs + 1, ys + 1), axis=1))
    ys, xs = np.nonzero(inside & ~padded[2:, 1:-1])
    edges.append(np.stack((xs + 1, ys + 1, xs, ys + 1), axis=1))
    ys, xs = np.nonzero(inside & ~padded[1:-1, :-2])
    edges.append(np.stack((xs, ys + 1, xs, ys), axis=1))
    edges = np.concatenate(edges)
    if len(edges) == 0:
        return []
    edge_list = edges.tolist()
    outgoing = {}
    for index, (sx, sy, _, _) in enumerate(edge_list):
        outgoing.setdefault((sx, sy), []).append(index)
    used = [False] * len(edge_list)
    rings = []
    for first in range(len(edge_list)):
        if used[first]:
            continue
        ring = []
        current = first
        while not used[current]:
            used[current] = True
            sx, sy, ex, ey = edge_list[current]
            ring.append((sx, sy))
            options = [option for option in outgoing[(ex, ey)] if not used[option]]
            if not options:
                break
            if len(options) > 1:
                # At a corner shared by two diagonal cells, turn right to keep the regions separate.
                dx, dy = ex - sx, ey - sy
                options.sort(key=lambda option: (edge_list[option][2] - ex) * dy - (edge_list[option][3] - ey) * dx)
            current = options[0]
        if len(ring) >= 4:
            points = np.array(ring, dtype=np.float64)
            if abs(ring_area(points)) >= minimum_cells:
                rings.append(points)
    return rings


def simplify_ring(points, tolerance):
    """The points of a closed ring that Douglas-Peucker keeps, as sorted indices."""
    direction = np.roll(points, -1, axis=0) - points
    previous = np.roll(direction, 1, axis=0)
    turns = np.abs(direction[:, 0] * previous[:, 1] - direction[:, 1] * previous[:, 0])
    corners = np.nonzero(turns > 1e-9)[0]
    points = points[corners]
    if len(points) <= 4:
        return corners
    split = int(np.argmax(np.linalg.norm(points - points[0], axis=1)))
    keep = np.zeros(len(points), dtype=bool)
    keep[0] = keep[split] = True
    closed = np.vstack((points, points[:1]))
    stack = [(0, split), (split, len(points))]
    while stack:
        start, end = stack.pop()
        if end - start < 2:
            continue
        a, b = closed[start], closed[end]
        segment = b - a
        length = np.hypot(*segment)
        between = closed[start + 1:end]
        if length < 1e-12:
            offsets = np.linalg.norm(between - a, axis=1)
        else:
            # To the segment rather than the line, or a spur along the line would be lost.
            offsets = np.abs(segment[0] * (between[:, 1] - a[1]) - segment[1] * (between[:, 0] - a[0])) / length
            along = (between - a) @ segment / length
            offsets = np.hypot(offsets, np.maximum(np.maximum(-along, along - length), 0.0))
        index = int(np.argmax(offsets))
        if offsets[index] > tolerance:
            middle = start + 1 + index
            keep[middle % len(points)] = True
            stack.append((start, middle))
            stack.append((middle, end))
    return corners[keep]


def fit_sides(ring, kept):
    """The straight sides between the kept points of a ring that goes in steps: the middle, direction (in radians) and
    length of the line through the middles of the steps of each."""
    count = len(ring)
    steps = np.roll(ring, -1, axis=0) - ring
    middles = np.roll(ring + 0.5 * steps, -kept[0], axis=0)
    first = kept - kept[0]
    last = np.append(first[1:], count)
    # The steps around a corner belong to either side.
    trim = np.where(last - first >= 8, 1, 0)
    first, last = first + trim, last - trim
    x, y = (middles - middles[0]).T
    sums = np.zeros((count + 1, 5))
    np.cumsum(np.stack((x, y, x * x, y * y, x * y), axis=1), axis=0, out=sums[1:])
    x, y, xx, yy, xy = ((sums[last] - sums[first]) / (last - first)[:, None]).T
    chords = ring[np.roll(kept, -1)] - ring[kept]
    angles = np.arctan2(chords[:, 1], chords[:, 0])
    fitted = 0.5 * np.arctan2(2 * (xy - x * y), (xx - x * x) - (yy - y * y))
    fitted += np.pi * np.round((angles - fitted) / np.pi)
    angles = np.where(last - first >= 6, fitted, angles)
    return np.stack((x, y), axis=1) + middles[0], angles, np.hypot(*chords.T)


def right_angle_difference(angles):
    """Angles (in radians) as the smallest difference to a multiple of a right angle."""
    return (angles + 0.25 * np.pi) % (0.5 * np.pi) - 0.25 * np.pi


class Directions:
    """The directions that buildings are laid out in, found from the sides of outlines."""

    def __init__(self, middles, angles, lengths):
        self.angles = np.zeros(1)
        self.support = None
        used = lengths >= GFX_DIRECTION_LENGTH
        middles, angles, lengths = middles[used], angles[used], lengths[used]
        if len(angles) == 0:
            return
        bins = 360
        position = (angles % (0.5 * np.pi)) / (0.5 * np.pi) * bins
        weights = np.bincount(position.astype(np.int64) % bins, lengths ** 2, bins)
        total = lengths.sum()
        found = []
        for _ in range(GFX_MAXIMUM_DIRECTIONS):
            smooth = sum(np.roll(weights, shift) for shift in range(-4, 5))
            index = int(np.argmax(smooth + 1e-6 * weights))
            if smooth[index] <= 0:
                break
            peak = (index + 0.5) / bins * 0.5 * np.pi
            offsets = right_angle_difference(angles - peak)
            near = np.abs(offsets) < np.radians(1.25)
            weights[np.arange(index - 6, index + 7) % bins] = 0.0
            if lengths[near].sum() < max(GFX_DIRECTION_MINIMUM, GFX_DIRECTION_SHARE * total):
                continue
            angle = peak + np.average(offsets[near], weights=lengths[near] ** 2)
            if abs(right_angle_difference(angle)) < np.radians(1.0):
                angle = 0.0
            if not found or np.abs(right_angle_difference(np.array(found) - angle)).min() > np.radians(1.5):
                found.append(angle)
        if found:
            self.angles = np.array(found)
        # How much runs in each direction, in squares of the map.
        self.low = middles.min(axis=0)
        cells = ((middles - self.low) / GFX_DIRECTION_REACH).astype(np.int64)
        shape = cells.max(axis=0) + 1
        offsets = np.abs(right_angle_difference(angles[None, :] - self.angles[:, None]))
        support = np.zeros((len(self.angles), shape[0] + 2, shape[1] + 2))
        for index in range(len(self.angles)):
            mine = (offsets.argmin(axis=0) == index) & (offsets[index] < np.radians(3.0))
            np.add.at(support[index], (cells[mine, 0] + 1, cells[mine, 1] + 1), lengths[mine] ** 2)
        for axis in (1, 2):
            support = support + 0.5 * (np.roll(support, 1, axis=axis) + np.roll(support, -1, axis=axis))
        self.support = support[:, 1:-1, 1:-1].copy()
        # What is a little off what most runs in there is slanted, not another direction.
        for index, angle in enumerate(self.angles):
            offsets = np.abs(right_angle_difference(self.angles - angle))
            close = (offsets > 0) & (offsets < np.radians(GFX_SLANT))
            if close.any():
                strongest = support[close, 1:-1, 1:-1].max(axis=0)
                self.support[index][support[index, 1:-1, 1:-1] < GFX_SLANT_SUPPORT * strongest] = 0.0

    def snap(self, middles, angles, lengths):
        """The angles of sides, along one of the directions where that moves them little, and which ones that are."""
        allowed = np.arcsin(np.minimum(2 * GFX_SNAP_DISTANCE / np.maximum(lengths, 1e-9), 1.0))
        slanted = np.arcsin(np.minimum(2 * GFX_SLANT_DISTANCE / np.maximum(lengths, 1e-9), 1.0))
        allowed = np.maximum(allowed, np.minimum(slanted, np.radians(GFX_SLANT)))
        allowed = np.clip(allowed, np.radians(1.5), 0.25 * np.pi + 1e-6)
        turns = (angles - np.roll(angles, 1) + np.pi) % (2 * np.pi) - np.pi
        following = np.roll(turns, -1)
        curved = (turns * following > 0) & (np.abs(turns) < np.radians(GFX_CURVE)) & \
            (np.abs(following) < np.radians(GFX_CURVE)) & \
            (np.minimum(lengths, np.minimum(np.roll(lengths, 1), np.roll(lengths, -1))) > GFX_CURVE_SIDE)
        allowed[curved] = np.radians(1.5)
        offsets = right_angle_difference(angles[None, :] - self.angles[:, None])
        support = np.ones(offsets.shape)
        if self.support is not None:
            cells = ((middles - self.low) / GFX_DIRECTION_REACH).astype(np.int64)
            cells = np.clip(cells, 0, np.array(self.support.shape[1:]) - 1)
            support = self.support[:, cells[:, 0], cells[:, 1]]
            support[0] += 1e-3
        scores = np.where(np.abs(offsets) <= allowed, support * (1.05 - (offsets / allowed) ** 2), 0.0)
        best = scores.argmax(axis=0)
        chosen = np.arange(len(angles))
        snapped = scores[best, chosen] > 0
        return np.where(snapped, angles - offsets[best, chosen], angles), snapped


def square_ring(ring, kept, sides, directions):
    """A closed ring with the sides fit_sides found, straightened along the directions, so that what is rectangular but
    for the grid it was drawn on is."""
    middles, angles, lengths = sides
    straight, snapped = directions.snap(middles, angles, lengths)
    longest = -1
    if lengths[~snapped].sum() > 0.5 * lengths.sum() and lengths.max() >= GFX_OWN_DIRECTION * lengths.sum():
        # Something small that stands askew.
        longest = int(lengths.argmax())
    else:
        off = np.abs(right_angle_difference(angles[None, :] - directions.angles[:, None])).min(axis=0)
        askew = np.where((off > np.radians(GFX_ASKEW)) & (lengths >= GFX_DIRECTION_LENGTH), lengths, 0.0)
        along_it = np.abs(right_angle_difference(angles - angles[askew.argmax()])) < np.radians(GFX_ASKEW)
        if askew.any() and lengths[along_it].sum() >= GFX_ASKEW_SHARE * lengths.sum() and along_it.sum() > 1:
            longest = int(askew.argmax())
    if longest >= 0:
        own = Directions(np.zeros((0, 2)), np.zeros(0), np.zeros(0))
        own.angles = angles[[longest]]
        straight, snapped = own.snap(middles, angles, lengths)
    angles = straight
    # Each side: its middle, direction, length, whether it runs along one of the directions, and where it starts.
    items = [[middle[0], middle[1], math.cos(angle), math.sin(angle), length, snap, start[0], start[1]]
             for middle, angle, length, snap, start in zip(middles.tolist(), angles.tolist(), lengths.tolist(),
                                                           snapped.tolist(), ring[kept].tolist())]

    def offset(one, other):
        return abs((other[0] - one[0]) * one[3] - (other[1] - one[1]) * one[2])

    def along(one, other):
        return one[5] and other[5] and one[2] * other[2] + one[3] * other[3] > 0.9998

    def join(one, other):
        total = one[4] + other[4]
        one[0] += (other[0] - one[0]) * other[4] / total
        one[1] += (other[1] - one[1]) * other[4] / total
        one[4] = total

    changed = True
    while changed and len(items) > 4:
        changed = False
        index = 0
        while index < len(items) and len(items) > 4:
            one, middle = items[index], items[(index + 1) % len(items)]
            other = items[(index + 2) % len(items)]
            if along(one, middle) and offset(one, middle) < GFX_SNAP_DISTANCE:
                join(one, middle)
                del items[(index + 1) % len(items)]
                changed = True
            elif len(items) > 5 and middle[4] < GFX_SNAP_DISTANCE and along(one, other) and \
                    offset(one, other) < GFX_SNAP_DISTANCE:
                join(one, other)
                for gone in sorted(((index + 1) % len(items), (index + 2) % len(items)), reverse=True):
                    del items[gone]
                changed = True
            else:
                index += 1
    points = []
    for index, other in enumerate(items):
        one = items[index - 1]
        x, y = other[6], other[7]

        def project(side):
            t = (x - side[0]) * side[2] + (y - side[1]) * side[3]
            return side[0] + t * side[2], side[1] + t * side[3]

        cross = one[2] * other[3] - one[3] * other[2]
        first, second = project(one), project(other)
        if abs(cross) > 0.25:
            t = ((other[0] - one[0]) * other[3] - (other[1] - one[1]) * other[2]) / cross
            corner = one[0] + t * one[2], one[1] + t * one[3]
            if math.hypot(corner[0] - x, corner[1] - y) <= GFX_CORNER_DISTANCE:
                points.append(corner)
                continue
        elif not along(one, other) and math.hypot(first[0] - second[0], first[1] - second[1]) < GFX_SNAP_DISTANCE:
            if one[5] != other[5]:
                points.append(first if one[5] else second)
            else:
                points.append((0.5 * (first[0] + second[0]), 0.5 * (first[1] + second[1])))
            continue
        points += [first, second]
    return np.array(points)


class Outlines:
    """The outlines of a mask, in metres."""

    def __init__(self, mask, origin, resolution, tolerance):
        tolerance = max(tolerance, GFX_TOLERANCE_CELLS * resolution)
        self.rings = [ring * resolution + origin for ring in trace_mask(mask)]
        self.kept = [simplify_ring(ring, max(min(tolerance, GFX_THIN_TOLERANCE * ring_width(ring)), resolution))
                     for ring in self.rings]
        self.sides = [fit_sides(ring, kept) for ring, kept in zip(self.rings, self.kept)]

    def path(self, directions):
        parts = []
        for ring, kept, sides in zip(self.rings, self.kept, self.sides):
            if len(kept) < 3:
                continue
            points = square_ring(ring, kept, sides, directions)
            area = ring_area(ring)
            if len(points) < 3 or abs(ring_area(points) - area) > 0.4 * abs(area):
                points = ring[kept]
            parts.append("M" + " ".join("{:.2f} {:.2f}".format(*point) for point in points) + "Z")
        return "".join(parts)


def find_directions(outlines):
    sides = [sides for one in outlines for sides in one.sides]
    if not sides:
        return Directions(np.zeros((0, 2)), np.zeros(0), np.zeros(0))
    return Directions(*(np.concatenate([one[part] for one in sides]) for part in range(3)))


def mask_path(mask, origin, resolution, tolerance):
    outlines = Outlines(mask, origin, resolution, tolerance)
    return outlines.path(find_directions([outlines]))


def slice_triangles(triangles, lowest, highest):
    """The parts of triangles between two heights, as (triangles, index of the triangle each is part of)."""
    heights = triangles[:, :, 2]
    within = (heights.min(axis=1) >= lowest) & (heights.max(axis=1) <= highest)
    crossing = np.nonzero(~within & (heights.max(axis=1) > lowest) & (heights.min(axis=1) < highest))[0]
    parts, owners = [], []
    for index in crossing:
        polygon = list(triangles[index])
        for limit, sign in ((lowest, 1.0), (highest, -1.0)):
            clipped = []
            for start, end in zip(polygon, polygon[1:] + polygon[:1]):
                above, next_above = (start[2] - limit) * sign, (end[2] - limit) * sign
                if above >= 0:
                    clipped.append(start)
                if (above > 0 > next_above) or (above < 0 < next_above):
                    clipped.append(start + (end - start) * (above / (above - next_above)))
            polygon = clipped
        for corner in range(1, len(polygon) - 1):
            parts.append((polygon[0], polygon[corner], polygon[corner + 1]))
            owners.append(index)
    kept = np.nonzero(within)[0]
    if not parts:
        return triangles[kept], kept
    return np.concatenate((triangles[kept], np.array(parts))), np.concatenate((kept, owners)).astype(np.int64)


# --- Input ------------------------------------------------------------------------------------------------------------

def read_glb(path):
    """The GLB's triangles in game coordinates: (triangles (N, 3, 3), object of each, object names, water triangles)."""
    with open(path, "rb") as glb_file:
        data = glb_file.read()
    json_length = struct.unpack_from("<I", data, 12)[0]
    gltf = json.loads(data[20:20 + json_length])
    binary = memoryview(data)[20 + json_length + 8:]
    component_types = {5121: np.uint8, 5123: np.uint16, 5125: np.uint32, 5126: np.float32}

    def read_accessor(index):
        accessor = gltf["accessors"][index]
        view = gltf["bufferViews"][accessor["bufferView"]]
        kind = component_types[accessor["componentType"]]
        width = 3 if accessor["type"] == "VEC3" else 1
        offset = view.get("byteOffset", 0) + accessor.get("byteOffset", 0)
        stride = view.get("byteStride", 0)
        if stride and stride != width * np.dtype(kind).itemsize:
            rows = np.ndarray((accessor["count"], width), kind, binary, offset, (stride, np.dtype(kind).itemsize))
            return np.array(rows)
        return np.frombuffer(binary, kind, accessor["count"] * width, offset).reshape(-1, width)

    materials = [material.get("name", "") for material in gltf.get("materials", [])]
    meshes = []
    for mesh in gltf.get("meshes", []):
        parts = []
        for primitive in mesh["primitives"]:
            if primitive.get("mode", 4) != 4 or "POSITION" not in primitive["attributes"]:
                continue
            positions = read_accessor(primitive["attributes"]["POSITION"]).astype(np.float64)
            indices = read_accessor(primitive["indices"]).reshape(-1) if "indices" in primitive else \
                np.arange(len(positions))
            material = primitive.get("material")
            water = material is not None and materials[material].split(".")[0] == GFX_WATER_MATERIAL
            parts.append((positions[indices.astype(np.int64)].reshape(-1, 3, 3), water))
        meshes.append(parts)

    def local_matrix(node):
        if "matrix" in node:
            return np.array(node["matrix"], dtype=np.float64).reshape(4, 4).T
        matrix = np.eye(4)
        if "rotation" in node:
            x, y, z, w = node["rotation"]
            matrix[:3, :3] = [[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                              [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                              [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]]
        if "scale" in node:
            matrix[:3, :3] *= np.array(node["scale"])
        if "translation" in node:
            matrix[:3, 3] = node["translation"]
        return matrix

    triangles, counts, names, water_triangles = [], [], [], []
    roots = gltf["scenes"][gltf.get("scene", 0)]["nodes"]
    pending = [(root, np.eye(4)) for root in roots]
    while pending:
        index, parent = pending.pop()
        node = gltf["nodes"][index]
        matrix = parent @ local_matrix(node)
        pending.extend((child, matrix) for child in node.get("children", ()))
        if "mesh" not in node:
            continue
        for local, water in meshes[node["mesh"]]:
            world = local @ matrix[:3, :3].T + matrix[:3, 3]
            # The GLB is y-up: the game's (x, y, z) is the GLB's (x, -z, y).
            world = np.stack((world[..., 0], -world[..., 2], world[..., 1]), axis=-1).astype(np.float32)
            if water:
                water_triangles.append(world)
            else:
                triangles.append(world)
                counts.append(len(world))
                names.append(node.get("name", ""))
    empty = np.empty((0, 3, 3), dtype=np.float32)
    return (np.concatenate(triangles) if triangles else empty, np.repeat(np.arange(len(counts)), counts), names,
            np.concatenate(water_triangles) if water_triangles else empty)


def read_navp(path):
    """The Navp's areas as triangles in game coordinates, and which of them are stairs, from NavKit's NKTR file: the
    magic, a version, the triangle count, the triangles' float32 corners and a uint8 stairs flag per triangle."""
    with open(path, "rb") as navp_file:
        data = navp_file.read()
    if data[:4] != b"NKTR":
        raise ValueError("{} is not a NavKit Navp triangle file".format(path))
    version, count = struct.unpack_from("<II", data, 4)
    if version != 1:
        raise ValueError("{} has unsupported Navp triangle version {}".format(path, version))
    triangles = np.frombuffer(data, dtype="<f4", count=count * 9, offset=12).reshape(-1, 3, 3)
    stairs = np.frombuffer(data, dtype=np.uint8, count=count, offset=12 + count * 36)
    return triangles.astype(np.float64), stairs.astype(bool)


def rotation_matrix(rotation):
    x, y, z, w = (rotation[axis] for axis in ("x", "y", "z", "w"))
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                     [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                     [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])


def box_bounds(position, rotation, minimum, maximum):
    centre = np.array([position[axis] for axis in ("x", "y", "z")])
    matrix = rotation_matrix(rotation)
    corners = np.array([centre + matrix @ np.array((x, y, z)) for x in (minimum[0], maximum[0])
                        for y in (minimum[1], maximum[1]) for z in (minimum[2], maximum[2])])
    return corners.min(axis=0), corners.max(axis=0), matrix, centre


def is_background_map_space_config(map_space_config):
    """The background (satellite) map space: named "...Background" or "..._SAT" in the game's scenes."""
    name = map_space_config.get("name", "").lower()
    return "background" in name or name == "sat" or name.endswith("_sat")


def has_background(scene):
    """Whether the scene has a background map space, as those of the first of the games do: their official maps show
    roads and rocks like the other ground and solid objects."""
    return any(map(is_background_map_space_config, scene.get("mapSpaceConfigs", [])))


def read_style(path=None):
    """The style of a style file, with the defaults for what it leaves out."""
    style = dict(GFX_STYLE)
    if path:
        with open(path, encoding="utf-8") as style_file:
            for name, value in json.load(style_file).items():
                if name not in style:
                    progress("the style's {} is unknown.".format(name))
                elif isinstance(style[name], str):
                    style[name] = str(value)
                else:
                    style[name] = float(value)
    return style


def read_map_spaces(scene, canvas_margin=GFX_CANVAS_MARGIN):
    """The layers' volumes as (world to volume matrix, centre, half extents, lower, upper), the bounds of each layer's
    (None for a layer without any), and the bounds of the canvas, as (lower, upper)."""
    volumes = {volume["id"]: volume for volume in scene.get("volumeBoxes", [])}

    def find_volume(volume_id):
        if volume_id in volumes:
            return volumes[volume_id]
        # Some exports drop the leading digit of entity IDs in references; accept an unambiguous match.
        matches = [volume for candidate, volume in volumes.items()
                   if volume_id and len(candidate) > len(volume_id) and candidate.endswith(volume_id)]
        return matches[0] if len(matches) == 1 else None

    def join(bounds):
        return np.min([low for low, _ in bounds], axis=0), np.max([high for _, high in bounds], axis=0)

    layer_volumes, layers, background = [], [], []
    for config in scene.get("mapSpaceConfigs", []):
        found, bounds = [], []
        for volume in filter(None, map(find_volume, config["inclusions"]["data"])):
            half = np.array([abs(volume["scale"]["data"][axis]) / 2 for axis in ("x", "y", "z")])
            lower, upper, matrix, centre = box_bounds(volume["position"], volume["rotation"], -half, half)
            found.append((matrix, centre, half, lower, upper))
            bounds.append((lower, upper))
        # The extent the editor exports includes the map markers that the config force-includes.
        exported = config.get("bounds")
        if exported and (bounds or is_background_map_space_config(config)):
            low, high = join(bounds) if bounds else (np.zeros(3), np.zeros(3))
            bounds.append(tuple(np.array((exported[end]["x"], exported[end]["y"], height))
                                for end, height in (("min", low[2]), ("max", high[2]))))
        if is_background_map_space_config(config):
            background.extend(bounds)
        else:
            layer_volumes.append(found)
            layers.append(join(bounds) if bounds else None)
    known = background or [bounds for bounds in layers if bounds is not None]
    canvas = join(known) if known else (np.full(3, -50.0), np.full(3, 50.0))
    if not background:
        margin = np.array((canvas_margin, canvas_margin, 0.0))
        canvas = canvas[0] - margin, canvas[1] + margin
    return layer_volumes, layers, (canvas[0], np.maximum(canvas[1], canvas[0] + 1.0))


def read_rooms(scene):
    """The indoor rooms, as (world to room matrix, centre, minimum, maximum, world lower, world upper)."""
    rooms = []
    for room in scene.get("rooms", []):
        if any(token in room.get("name", "").lower() for token in GFX_OUTDOOR_ROOM_TOKENS):
            continue
        try:
            minimum = np.array([room["roomExtentMin"]["data"][axis] for axis in ("x", "y", "z")])
            maximum = np.array([room["roomExtentMax"]["data"][axis] for axis in ("x", "y", "z")])
            lower, upper, matrix, centre = box_bounds(room["position"], room["rotation"], minimum, maximum)
        except (KeyError, TypeError):
            continue
        rooms.append((matrix, centre, minimum, maximum, lower, upper))
    return rooms


def read_scatter_data(path):
    """An SCDA's instances, as (positions from 0 to 1 along x, y and z, the bend of each one's kind)."""
    with open(path, "rb") as scatter_file:
        data = scatter_file.read()
    _, kind_count = struct.unpack_from("<II", data, 0)
    # A kind is its instance count, a 1, its bend, and the distances at which it is cut off and starts to shrink.
    kinds = [struct.unpack_from("<IIfff", data, 8 + 20 * kind) for kind in range(kind_count)]
    counts = [kind[0] for kind in kinds]
    # An instance is 11 bytes: 13 bits each for x, z and y, then its rotation and scale.
    packed = np.frombuffer(data, np.uint8, sum(counts) * 11, 8 + 20 * kind_count).reshape(-1, 11)
    bits = np.zeros(len(packed), dtype=np.uint64)
    for byte in range(5):
        bits = (bits << np.uint64(8)) | packed[:, byte]
    x, z, y = (((bits >> np.uint64(27 - 13 * field)) & np.uint64(0x1fff)).astype(np.float64) / 0x2000
               for field in range(3))
    return np.stack((x, y, z), axis=1), np.repeat(np.array([kind[2] for kind in kinds], dtype=np.float64), counts)


def read_tall_grass(scene, directory):
    """The world positions of the tall grass of the scene's scatters."""
    positions = [np.empty((0, 3))]
    for scatter in scene.get("scatters", []):
        path = os.path.join(directory or "", scatter.get("scatterData", "") + ".SCDA")
        if not directory or not os.path.isfile(path) or not scatter.get("transform") or not scatter.get("halfSize"):
            continue
        try:
            local, bend = read_scatter_data(path)
        except (struct.error, ValueError) as error:
            progress("could not read {}: {}".format(path, error))
            continue
        axes = np.array([[scatter["transform"][row][axis] for axis in "xyz"] for row in "xyzt"])
        local = (2 * local[bend >= GFX_GRASS_BEND] - 1) * [scatter["halfSize"][axis] for axis in "xyz"]
        positions.append(local @ axes[:3] + axes[3])
    return np.concatenate(positions)


def read_prim(path):
    """A PRIM's meshes of the first level of detail, as (index of the material, triangles)."""
    with open(path, "rb") as prim_file:
        data = prim_file.read()

    def read_uint(offset):
        return struct.unpack_from("<I", data, offset)[0]

    header = read_uint(0)
    count, table = struct.unpack_from("<II", data, header + 12)
    meshes = []
    for index in range(count):
        mesh = read_uint(table + 4 * index)
        flags, levels = data[mesh + 5], data[mesh + 6]
        if not levels & 1:
            continue
        material = struct.unpack_from("<H", data, mesh + 10)[0]
        scale = np.frombuffer(data, "<f4", 3, mesh + 48)
        bias = np.frombuffer(data, "<f4", 3, mesh + 64)
        part = read_uint(read_uint(mesh + 44))
        vertex_count, vertex_offset, index_count, _, index_offset = struct.unpack_from("<5I", data, part + 44)
        if flags & 8:  # high resolution
            vertices = np.frombuffer(data, "<f4", vertex_count * 3, vertex_offset).reshape(-1, 3)
        else:
            vertices = np.frombuffer(data, "<i2", vertex_count * 4, vertex_offset).reshape(-1, 4)[:, :3] / 32767.0
        indices = np.frombuffer(data, "<u2", index_count // 3 * 3, index_offset).astype(np.int64)
        meshes.append((material, (vertices * scale + bias)[indices].reshape(-1, 3, 3)))
    return meshes


def is_material(name, tokens):
    return any(token in name for token in tokens) and not any(token in name for token in GFX_IGNORED_MATERIALS)


def read_materials(scene, directory):
    """The names of each PRIM's materials, in their order."""
    path = os.path.join(directory or "", "materials.json")
    if not directory or not os.path.isfile(path):
        return {}
    with open(path, encoding="utf-8") as materials_file:
        names = json.load(materials_file)
    return {prim["primHash"]: [names.get(material, "").lower() for material in prim["matiHashes"]]
            for prim in scene.get("primMatis", [])}


def read_mesh_parts(meshes, materials, directory, kind_of, steepest):
    """The world triangles no steeper than `steepest` (the height of their normals) of the meshes, by the kind that
    kind_of(material name, mesh) gives each of their parts (None for parts to leave out)."""
    found, prims = {}, {}
    for mesh in meshes:
        prim_hash = mesh.get("primHash", "")
        names = materials.get(prim_hash, [])
        kinds = [kind_of(name, mesh) for name in names]
        if all(kind is None for kind in kinds):
            continue
        if prim_hash not in prims:
            path = os.path.join(directory, prim_hash + ".PRIM")
            try:
                prims[prim_hash] = read_prim(path) if os.path.isfile(path) else []
            except (struct.error, ValueError, IndexError) as error:
                progress("could not read {}: {}".format(path, error))
                prims[prim_hash] = []
        entity = mesh["entity"]
        scale = entity.get("scale", {}).get("data", {"x": 1.0, "y": 1.0, "z": 1.0})
        for material, triangles in prims[prim_hash]:
            kind = kinds[material] if material < len(kinds) else None
            if kind is None:
                continue
            world = (triangles * [scale[axis] for axis in "xyz"]) @ rotation_matrix(entity["rotation"]).T + \
                [entity["position"][axis] for axis in "xyz"]
            normals = np.cross(world[:, 1] - world[:, 0], world[:, 2] - world[:, 0])
            found.setdefault(kind, []).append(
                world[np.abs(normals[:, 2]) > steepest * np.linalg.norm(normals, axis=1)])
    return {kind: np.concatenate(triangles) for kind, triangles in found.items()}


def read_surfaces(scene, materials, directory, field_materials=()):
    """The world triangles, not too steep, of water, of fields and of roads."""
    kinds = (GFX_WATER_MATERIALS, GFX_FIELD_MATERIALS + tuple(field_materials), GFX_ROAD_MATERIALS)

    def kind_of(name, _):
        return next((index for index, tokens in enumerate(kinds) if is_material(name, tokens)), None)

    found = read_mesh_parts(scene.get("meshes", []), materials, directory, kind_of, 0.5)
    return [found.get(kind, np.empty((0, 3, 3))) for kind in range(len(kinds))]


def read_backdrops(scene, materials, directory, mountains=False):
    """The world triangles of the natural ground, of buildings and other land, and of the water, around the level."""
    def kind_of(name, mesh):
        if mesh.get("isWater") or any(token in name for token in GFX_WATER_NAMES) and \
                not any(token in name for token in GFX_NO_WATER_MATERIALS):
            return "water"
        is_mountain = "mountain" in name
        if any(token in name for token in GFX_NO_LAND_MATERIALS if not (mountains and is_mountain)):
            return None
        natural = any(token in name for token in GFX_NATURAL_MATERIALS)
        return "ground" if (mountains and is_mountain) or natural else "building"

    found = read_mesh_parts(scene.get("backdrops", []), materials, directory, kind_of, 0.3)
    return [found.get(kind, np.empty((0, 3, 3))) for kind in ("ground", "building", "water")]


def left_out_objects(scene, names):
    """Which objects are mostly plants or vehicles, by the ALOC or PRIM hash their names start with."""
    entities = {}
    for mesh in scene.get("meshes", []):
        name = (mesh.get("entity") or {}).get("name", "").lower()
        for key in ("alocHash", "primHash"):
            if mesh.get(key):
                entities.setdefault(mesh[key].upper(), []).append(name)

    def left_out(name):
        return (any(token in name for token in GFX_VEGETATION_TOKENS) and
                not any(token in name for token in GFX_GROUND_TOKENS)) or \
            any(token in name for token in GFX_VEHICLE_TOKENS)

    hashes = {mesh_hash: sum(map(left_out, found)) * 2 > len(found) for mesh_hash, found in entities.items()}
    return np.array([hashes.get(name.split("_")[0].upper(), False) for name in names], dtype=bool)


# --- Layers -----------------------------------------------------------------------------------------------------------

class Map:
    def __init__(self, scene_path, navp_path, glb_path, resource_directory=None, style=None):
        progress("reading the scene, Navp and GLB.")
        self.style = style = dict(GFX_STYLE, **(style or {}))
        with open(scene_path, encoding="utf-8") as scene_file:
            scene = json.load(scene_file)
        self.volumes, self.layers, (self.canvas_min, self.canvas_max) = \
            read_map_spaces(scene, style["landMargin"])
        self.width, self.height = (float(value) for value in (self.canvas_max - self.canvas_min)[:2])
        self.rooms = read_rooms(scene)
        self.navp, self.stairs = read_navp(navp_path)
        # The official maps of the first of the games show no tall grass.
        show_grass = style["tallGrass"] == "on" or (style["tallGrass"] == "auto" and not has_background(scene))
        self.grass = read_tall_grass(scene, resource_directory) if show_grass else np.empty((0, 3))
        materials = read_materials(scene, resource_directory)
        self.ponds, self.fields, roads = read_surfaces(
            scene, materials, resource_directory,
            [name.strip().lower() for name in style["roadMaterials"].split(",") if name.strip()])
        ground, buildings, backdrop_water = read_backdrops(
            scene, materials, resource_directory, style["mountains"] == "on")
        self.backdrops, self.backdrop_ground_count = np.concatenate((ground, buildings)), len(ground)
        triangles, owner, names, self.water = read_glb(glb_path)
        self.water = np.concatenate((self.water, backdrop_water.astype(np.float32)))
        kept = ~left_out_objects(scene, names)[owner] if len(names) else np.zeros(0, dtype=bool)
        # Plants and vehicles come last.
        self.triangles = np.concatenate((triangles[kept], triangles[~kept]))
        self.kept_count = int(kept.sum())
        owners = np.concatenate((owner[kept], owner[~kept]))[:self.kept_count]
        # The materials of the objects, whose names are an ALOC's hash and an entity's ID.
        prims = {mesh["alocHash"] + "_" + mesh["entity"]["id"]: mesh["primHash"] for mesh in scene.get("meshes", [])
                 if mesh.get("alocHash") and mesh.get("primHash")}
        object_materials = [materials.get(prims.get(name.split(".")[0], ""), []) for name in names]
        # Natural solids that stand out: rocks, or any natural ground.
        natural = GFX_ROCK_MATERIALS + (GFX_NATURAL_MATERIALS if style["naturalKind"] == "ground" else ())
        automatic = "solid" if has_background(scene) else "rock"
        self.natural_tones = {name: automatic if style[name] == "auto" else style[name]
                              for name in ("naturalSolids", "landNatural")}
        if style["landNatural"] == "auto" and has_background(scene):
            self.natural_tones["landNatural"] = None  # like other land
        self.rocks = np.array([any(is_material(name, natural) for name in found) for found in object_materials],
                              dtype=bool)[owners]
        self.lowest, self.highest = self.triangles[:, :, 2].min(axis=1), self.triangles[:, :, 2].max(axis=1)
        self.left, self.right = self.triangles[:, :, 0].min(axis=1), self.triangles[:, :, 0].max(axis=1)
        self.front, self.back = self.triangles[:, :, 1].min(axis=1), self.triangles[:, :, 1].max(axis=1)
        navp_canvas = self.to_canvas(self.navp[:, :, :2])
        lower = navp_canvas.reshape(-1, 2).min(axis=0) if len(self.navp) else np.zeros(2)
        upper = navp_canvas.reshape(-1, 2).max(axis=0) if len(self.navp) else np.ones(2)
        # What lies past the canvas is not drawn, however far away it is.
        extent = np.minimum(upper, (self.width, self.height)) - np.maximum(lower, 0.0)
        self.resolution = max(GFX_RESOLUTION, float(extent.max()) / GFX_MAXIMUM_GRID)
        if len(roads) and (style["roads"] == "on" or (
                style["roads"] == "auto" and not has_background(scene) and
                self.natural_share(object_materials, owners) >= GFX_NATURAL_SHARE)):
            self.fields = np.concatenate((self.fields, roads))
            progress("roads stand out from the ground.")
        progress("{} map layers, canvas {:.0f} x {:.0f} m, {} triangles, {} Navp triangles, "
                 "{} tall grass plants, {:.2f} m grid.".format(
            len(self.layers), self.width, self.height, len(triangles), len(self.navp),
            len(self.grass), self.resolution))

    def natural_share(self, object_materials, owners):
        """The share of natural ground on the walkable floor that has nothing above it."""
        is_natural = np.array([any(
            any(token in name for token in GFX_NATURAL_MATERIALS) and "decal" not in name and
            not any(token in name for token in GFX_ROAD_MATERIALS) for name in found) for found in object_materials],
            dtype=bool)
        resolution, shape = GFX_LAND_RESOLUTION, self.land_shape(GFX_LAND_RESOLUTION)
        navp = rasterize_triangles(self.to_canvas(self.navp[:, :, :2]), self.navp[:, :, 2].mean(axis=1), np.zeros(2),
                                   resolution, shape)
        heights = self.triangles[:self.kept_count, :, 2].mean(axis=1)
        top = rasterize_triangles(self.to_canvas(self.triangles[:self.kept_count, :, :2].astype(np.float64)), heights,
                                  np.zeros(2), resolution, shape)
        floor = (navp >= 0) & (top >= 0)
        open_floor = floor & (np.abs(heights[top] - self.navp[:, :, 2].mean(axis=1)[navp]) < 1.0)
        return float(is_natural[owners[top[open_floor]]].mean()) if open_floor.any() else 0.0

    def land_shape(self, resolution):
        return int(np.ceil(self.height / resolution)), int(np.ceil(self.width / resolution))

    def to_canvas(self, points):
        return np.stack((points[..., 0] - self.canvas_min[0], self.canvas_max[1] - points[..., 1]), axis=-1)

    def cells(self, metres):
        return int(round(metres / self.resolution))

    def draw_layer(self, index):
        """What a layer shows by itself: (grid of kinds, row and column of its corner on the map's grid,
        heights of its floor, heights of its ceiling), or None."""
        bounds = self.layers[index]
        if bounds is None:
            return None
        # The slices of the Navp between the heights of each of the layer's volumes.
        slices = [slice_triangles(self.navp, lower[2] - GFX_SLICE_MARGIN, upper[2] + GFX_SLICE_MARGIN)
                  for _, _, _, lower, upper in self.volumes[index]]
        ends = np.cumsum([0] + [len(triangles) for triangles, _ in slices])
        if ends[-1] == 0:
            return None
        navp = np.concatenate([triangles for triangles, _ in slices])
        stairs = self.stairs[np.concatenate([owners for _, owners in slices])]
        resolution, cells = self.resolution, self.cells
        canvas = self.to_canvas(navp[:, :, :2])
        # All layers' grids lie on the cells of one grid over the canvas.
        first = np.floor((canvas.reshape(-1, 2).min(axis=0) - 6.0) / resolution).astype(np.int64)
        last = np.ceil((canvas.reshape(-1, 2).max(axis=0) + 6.0) / resolution).astype(np.int64)
        shape = (int(last[1] - first[1]), int(last[0] - first[0]))
        corner = first * resolution
        heights = navp[:, :, 2].mean(axis=1)
        winners = np.full(shape, -1, dtype=np.int32)
        for volume, start, end in zip(self.volumes[index], ends, ends[1:]):
            found = rasterize_triangles(canvas[start:end], heights[start:end], corner, resolution, shape)
            found[found >= 0] += start
            found[~self.in_volume(volume, shape, corner)] = -1
            self.leave_to_other_layers(index, volume, found, heights, corner)
            higher = (found >= 0) & ((winners < 0) | (heights[found] > heights[winners]))
            winners[higher] = found[higher]
        walkable = winners >= 0
        if not walkable.any():
            return None
        floor = self.floor_heights(navp, winners, corner)
        ceiling = self.ceiling(floor, corner)
        indoors = self.indoors(floor, ceiling, corner)
        water = self.under_water(floor, corner)
        ponds = (self.surface(self.ponds, floor, corner) | water) & walkable & ~indoors
        if ponds.any():
            # Recast walks through water, but the game does not let one.
            winners[ponds], walkable = -1, walkable & ~ponds
            if not walkable.any():
                return None
            floor = self.floor_heights(navp, winners, corner)
        levels = np.full(shape, np.iinfo(np.int32).min, dtype=np.int32)
        known = ~np.isnan(floor)
        levels[known] = np.floor(floor[known] / GFX_FLOOR_LEVEL).astype(np.int32)

        low = np.array((corner[0] + self.canvas_min[0], self.canvas_max[1] - corner[1] - shape[0] * resolution))
        high = np.array((corner[0] + self.canvas_min[0] + shape[1] * resolution, self.canvas_max[1] - corner[1]))
        near = np.nonzero((self.highest > bounds[0][2]) & (self.lowest < bounds[1][2] + 3.0) &
                          (self.right > low[0]) & (self.left < high[0]) & (self.back > low[1]) &
                          (self.front < high[1]) & (self.highest > self.lowest))[0]
        triangles = self.triangles[near].astype(np.float64)
        lowest, highest = self.lowest[near], self.highest[near]
        kept_count = int(np.searchsorted(near, self.kept_count))
        shown_levels = np.unique(levels[walkable])

        def cut(height, with_plants=False):
            count = len(near) if with_plants else kept_count
            return self.cut(triangles[:count], lowest[:count], highest[:count], levels, shown_levels, corner, height)

        radius = cells(GFX_NAVP_RADIUS)
        ground = dilate(walkable, radius)
        free = ~walkable  # where a wall may be drawn
        half = cells(self.style["wallThickness"] / 2)
        obstacles = self.style["obstacles"]
        # Where clutter stands against a wall, the nearest known floor can be the roof. The wall is measured from the
        # lowest ground next to it, too.
        highest_level = np.iinfo(np.int32).max
        beside = np.where(walkable, levels, highest_level)
        for _ in range(cells(GFX_WALL_FLOOR_DISTANCE)):
            lowest_level = beside.copy()
            for axis, step in ((0, 1), (0, -1), (1, 1), (1, -1)):
                np.minimum(lowest_level, np.roll(beside, step, axis=axis), out=lowest_level)
            beside = np.where(walkable, levels, lowest_level)
        from_ground = self.cut(triangles[:kept_count], lowest[:kept_count], highest[:kept_count], beside, shown_levels,
                               corner, GFX_WALL_HEIGHT)
        from_ground &= self.cut(triangles[:kept_count], lowest[:kept_count], highest[:kept_count], beside,
                                shown_levels, corner, GFX_CLUTTER_HEIGHT)
        wall = dilate((cut(GFX_WALL_HEIGHT) | from_ground) & ~walkable, half) & free
        closing = cells(GFX_WALL_CLOSING)
        wall = erode(dilate(wall, closing), closing) & free
        any_cover = cut(GFX_COVER_HEIGHT, True) & ~walkable
        cover = any_cover if GFX_PLANT_COVER else cut(GFX_COVER_HEIGHT) & ~walkable
        cover = dilate(cover, half) & free & ~wall
        # Short pieces, counting the cover that continues a wall.
        labels, sizes = label_regions(cover | wall)
        wall &= ~keep_regions(labels, region_lengths(labels, len(sizes)) * resolution < GFX_MINIMUM_WALL_LENGTH)
        labels, sizes = label_regions(cover)
        if obstacles != "walls":
            larger = 2.0 if obstacles == "large" else 1.0
            wall |= keep_regions(labels, (region_lengths(labels, len(sizes)) * resolution >= larger * GFX_COVER_LENGTH) &
                                 (sizes * resolution ** 2 >= larger * GFX_COVER_AREA))
        # Clutter: the thick, short and low parts of what is left.
        high_up = dilate(cut(GFX_CLUTTER_HEIGHT) | from_ground, half)
        thickness = cells(GFX_CLUTTER_HALF_THICKNESS)
        labels, sizes = label_regions(dilate(erode(wall, thickness), thickness + 1) & wall)
        if len(sizes):
            share = np.bincount(labels[(labels >= 0) & high_up], minlength=len(sizes)) / sizes
            lengths = region_lengths(labels, len(sizes)) * resolution
            clutter = (lengths < GFX_CLUTTER_LENGTH) & (share < GFX_CLUTTER_HIGH_SHARE)
            if obstacles != "all":
                clutter = share < GFX_CLUTTER_HIGH_SHARE
                if obstacles == "large":
                    clutter &= lengths < 2 * GFX_CLUTTER_LENGTH
            # A wall stays when low clutter stands against it.
            wall &= ~(keep_regions(labels, clutter) & ~high_up)
            labels, sizes = label_regions(wall)
            wall &= keep_regions(labels, region_lengths(labels, len(sizes)) * resolution >= GFX_MINIMUM_WALL_LENGTH)
        ground &= ~ponds
        # What is neither walkable nor a wall: closed-off masses are solid, and small gaps are furniture.
        rest = ~ground & ~wall
        labels, sizes = label_regions(rest)
        solid = furniture = np.zeros(shape, dtype=bool)
        if len(sizes):
            edge = rest & ~erode(rest, 1)
            beside_wall = np.bincount(labels[edge & dilate(wall, 1)], minlength=len(sizes))
            beside_ground = np.bincount(labels[edge & dilate(ground, 1)], minlength=len(sizes))
            outermost = np.concatenate((labels[0], labels[-1], labels[:, 0], labels[:, -1]))
            enclosed = np.ones(len(sizes), dtype=bool)
            enclosed[np.unique(outermost[outermost >= 0])] = False
            areas = sizes * resolution ** 2
            is_high = np.bincount(labels[(labels >= 0) & high_up], minlength=len(sizes)) > 0
            is_solid = enclosed & (beside_wall >= GFX_SOLID_SHARE * np.maximum(beside_wall + beside_ground, 1)) & \
                (areas <= GFX_MAXIMUM_SOLID_AREA) & ((areas >= GFX_MINIMUM_SOLID_AREA) | is_high)
            outlines = np.bincount(labels[edge], minlength=len(sizes))
            beside_cover = np.bincount(labels[edge & dilate(any_cover, cells(GFX_GAP_COVER_DISTANCE))],
                                       minlength=len(sizes))
            is_solid |= enclosed & (areas > GFX_MAXIMUM_FURNITURE_AREA) & (areas <= GFX_MAXIMUM_SOLID_AREA) & \
                (beside_cover + beside_wall >= GFX_GAP_COVER_SHARE * np.maximum(outlines, 1))
            if obstacles == "walls":
                is_solid &= areas > GFX_MAXIMUM_FURNITURE_AREA
            blocked = enclosed & ~is_solid & (areas > GFX_MAXIMUM_FURNITURE_AREA) & (areas <= GFX_MAXIMUM_SOLID_AREA)
            if blocked.any():
                rise = self.rise(keep_regions(labels, blocked), floor, corner)
                for lowest_rise, largest in ((GFX_BLOCKED_HEIGHTS[0], GFX_MAXIMUM_SOLID_AREA),
                                             (-GFX_BLOCKED_GROUND_DEPTH, GFX_BLOCKED_GROUND_AREA)):
                    covered = np.bincount(labels[(labels >= 0) & (rise >= lowest_rise)], minlength=len(sizes))
                    is_solid |= blocked & (areas <= largest) & (covered > 0.5 * sizes)
                deep = np.bincount(labels[(labels >= 0) & (rise < -GFX_BLOCKED_GROUND_DEPTH)], minlength=len(sizes))
                pits = blocked & (areas <= GFX_BLOCKED_PIT_AREA) & (deep > 0.5 * sizes)
                if pits.any():
                    lower = self.navp[self.navp[:, :, 2].min(axis=1) < bounds[0][2]]
                    found = rasterize_triangles(self.to_canvas(lower[:, :, :2]), lower[:, :, 2].mean(axis=1), corner,
                                                resolution, shape)
                    is_solid |= pits & (np.bincount(labels[(labels >= 0) & (found >= 0)], minlength=len(sizes)) <
                                        0.05 * sizes)
            solid = keep_regions(labels, is_solid)
            furniture = keep_regions(labels, enclosed & ~is_solid & (areas <= GFX_MAXIMUM_FURNITURE_AREA)) & ~ponds
            # Pools, ponds and the sea are no solids.
            solid &= ~ponds & ~(water & ~indoors)
            # Solids end where the walls around them do, or their outlines go in and out between pieces of wall.
            solid |= dilate(solid, 2 * (half + radius) + 1) & dilate(walkable, half + 2 * radius) & free & ~wall & ~ponds

        kinds = np.zeros(shape, dtype=np.uint8)
        floors = ground | furniture
        kinds[floors] = EXTERIOR
        kinds[self.surface(self.fields, floor, corner) & floors] = ROAD
        kinds[self.tall_grass(floor, corner) & floors] = GRASS
        if self.style["indoors"] == "enclosed":
            indoors = self.enclosed_indoors(indoors, floors, wall | solid, floor, corner)
        kinds[floors & indoors] = INTERIOR
        stair_cells = np.zeros(shape, dtype=bool)
        stair_cells[walkable] = stairs[winners[walkable]]
        steep = self.steep_stairs(stair_cells, floor, triangles[:kept_count], bounds, corner)
        kinds[dilate(steep, radius) & floors] = STAIRS
        kinds[wall] = WALL
        kinds[solid] = SOLID
        if self.style["lowSolids"] != "auto":
            kinds[self.low_solids(solid, floor, corner)] = LOW
        natural = self.rock_cells(shape, corner)
        if self.style["naturalKind"] == "ground":
            # Walls beside natural solids are their edges.
            kinds[wall & natural & dilate(solid & natural, 2 * half + 1)] = ROCK
        kinds[solid & natural & (kinds == SOLID)] = ROCK
        return kinds, int(first[1]), int(first[0]), floor, ceiling

    def rise(self, mask, floor, corner):
        """How far the highest thing that starts below GFX_BLOCKED_HEIGHTS is above the floor beside each cell of a mask,
        or -infinity."""
        rows, columns = np.nonzero(mask)
        result = np.full(mask.shape, -np.inf, dtype=np.float32)
        low = np.array((columns.min(), rows.min()))
        shape = (int(rows.max() - low[1]) + 1, int(columns.max() - low[0]) + 1)
        part = np.s_[low[1]:low[1] + shape[0], low[0]:low[0] + shape[1]]
        # The floor's height is only known near it.
        heights = floor[part]
        known = np.arange(heights.size, dtype=np.int64).reshape(heights.shape)
        known[np.isnan(heights)] = -1
        if (known < 0).all():
            return result
        heights = heights.ravel()[nearest_values(known)]
        triangles = self.triangles[:self.kept_count]
        near = (self.highest[:self.kept_count] > heights.min() - GFX_BLOCKED_GROUND_DEPTH) & \
            (self.lowest[:self.kept_count] < heights.max() + GFX_BLOCKED_HEIGHTS[1])
        triangles = triangles[near].astype(np.float64)
        normals = np.cross(triangles[:, 1] - triangles[:, 0], triangles[:, 2] - triangles[:, 0])
        triangles = triangles[np.abs(normals[:, 2]) > 0.7 * np.linalg.norm(normals, axis=1)]
        if len(triangles) == 0:
            return result
        middles, canvas = triangles[:, :, 2].mean(axis=1), self.to_canvas(triangles[:, :, :2])
        # Floors of the level are at different heights: what is above one is below another.
        steps = np.floor(heights / GFX_FLOOR_LEVEL)
        for step in np.unique(steps[mask[part]]):
            cells = mask[part] & (steps == step)
            below = middles < (step + 1) * GFX_FLOOR_LEVEL + GFX_BLOCKED_HEIGHTS[1]
            found = rasterize_triangles(canvas[below], middles[below], corner + low * self.resolution, self.resolution,
                                        shape)
            cells &= found >= 0
            result[part][cells] = middles[below][found[cells]] - heights[cells]
        return result

    def enclosed_indoors(self, indoors, floors, walls, floor, corner):
        """The indoor cells without those outside rooms under roofs whose sides are mostly open."""
        outside_rooms = indoors & floors & ~self.in_rooms(floor, corner)
        labels, sizes = label_regions(indoors & floors)
        edge = (labels >= 0) & ~erode(indoors & floors, 1)
        closed = np.bincount(labels[edge & dilate(walls, 2)], minlength=len(sizes))
        outline = np.maximum(np.bincount(labels[edge], minlength=len(sizes)), 1)
        outside = np.bincount(labels[outside_rooms], minlength=len(sizes)) > 0.5 * sizes
        return indoors & ~keep_regions(labels, outside & (closed < 0.5 * outline))

    def under_water(self, floor, corner):
        """The cells where water covers the floor, or is at about its height where there is none, under the open sky."""
        result = np.zeros(floor.shape, dtype=bool)
        if len(self.water) == 0 and len(self.ponds) == 0:
            return result
        step = max(int(round(GFX_ROOF_RESOLUTION / self.resolution)), 1)
        resolution, coarse_floor = step * self.resolution, floor[step // 2::step, step // 2::step]
        low = np.array((corner[0] + self.canvas_min[0], self.canvas_max[1] - corner[1] - floor.shape[0] *
                        self.resolution))
        high = np.array((corner[0] + self.canvas_min[0] + floor.shape[1] * self.resolution,
                         self.canvas_max[1] - corner[1]))
        water = np.concatenate((self.water, self.ponds)).astype(np.float64)
        count = self.kept_count
        near = (self.right[:count] > low[0]) & (self.left[:count] < high[0]) & (self.back[:count] > low[1]) & \
            (self.front[:count] < high[1])
        dry = self.triangles[:count][near].astype(np.float64)
        dry_heights, water_heights = dry[:, :, 2].mean(axis=1), water[:, :, 2].mean(axis=1)
        wet = rasterize_triangles(self.to_canvas(water[:, :, :2]), water_heights, corner, resolution,
                                  coarse_floor.shape)
        surface = np.where(wet >= 0, water_heights[wet], np.nan)
        open_water = wet >= 0
        bottomless = wet >= 0
        if len(dry):
            top = rasterize_triangles(self.to_canvas(dry[:, :, :2]), dry_heights, corner, resolution,
                                      coarse_floor.shape)
            open_water &= ~((top >= 0) & (dry_heights[top] > surface))
            bottomless &= ~((top >= 0) & (dry_heights[top] > surface - GFX_WATER_GROUND))
        over = surface - coarse_floor
        coarse = open_water & (over <= GFX_WATER_DEPTHS[0]) & (over >= GFX_WATER_DEPTHS[1])
        coarse |= bottomless & (over < GFX_WATER_DEPTHS[1]) & (over >= -GFX_WATER_SURFACE)
        coarse |= open_water & np.isnan(coarse_floor)
        rows = np.minimum(np.arange(floor.shape[0]) // step, coarse.shape[0] - 1)
        columns = np.minimum(np.arange(floor.shape[1]) // step, coarse.shape[1] - 1)
        return coarse[rows][:, columns]

    def in_volume(self, volume, shape, corner):
        """The cells inside a volume's outline."""
        matrix, centre, half, _, _ = volume
        x = corner[0] + (np.arange(shape[1]) + 0.5) * self.resolution + self.canvas_min[0] - centre[0]
        y = self.canvas_max[1] - corner[1] - (np.arange(shape[0])[:, None] + 0.5) * self.resolution - centre[1]
        return (np.abs(x * matrix[0, 0] + y * matrix[1, 0]) <= half[0]) & \
            (np.abs(x * matrix[0, 1] + y * matrix[1, 1]) <= half[1])

    def leave_to_other_layers(self, index, volume, winners, heights, corner):
        """Clear the cells whose floor is in a much smaller volume of another layer."""
        for other, volumes in enumerate(self.volumes):
            for inner in volumes:
                if other == index or np.prod(inner[2]) >= GFX_VOLUME_SHARE * np.prod(volume[2]):
                    continue
                cells = np.nonzero((winners >= 0) & self.in_volume(inner, winners.shape, corner))
                floors = heights[winners[cells]]
                taken = (floors >= inner[3][2]) & (floors <= inner[4][2])
                winners[cells[0][taken], cells[1][taken]] = -1

    def low_solids(self, solid, floor, corner):
        """The closed-off areas that are mostly low."""
        step = max(int(round(GFX_ROOF_RESOLUTION / self.resolution)), 1)
        shape = floor.shape
        low = np.array((corner[0] + self.canvas_min[0], self.canvas_max[1] - corner[1] - shape[0] * self.resolution))
        high = np.array((corner[0] + self.canvas_min[0] + shape[1] * self.resolution, self.canvas_max[1] - corner[1]))
        count = self.kept_count
        found = np.nonzero((self.right[:count] > low[0]) & (self.left[:count] < high[0]) &
                           (self.back[:count] > low[1]) & (self.front[:count] < high[1]))[0]
        labels, sizes = label_regions(solid)
        if len(found) == 0 or len(sizes) == 0 or np.isnan(floor).all():
            return np.zeros(shape, dtype=bool)
        heights = self.triangles[found][:, :, 2].mean(axis=1)
        winners = rasterize_triangles(self.to_canvas(self.triangles[found][:, :, :2].astype(np.float64)), heights,
                                      corner, step * self.resolution, (shape[0] // step + 1, shape[1] // step + 1))
        top = np.where(winners >= 0, heights[winners], np.inf)
        values = np.full(winners.shape, np.nan)
        coarse = floor[::step, ::step]
        values[:coarse.shape[0], :coarse.shape[1]] = coarse
        known = np.where(np.isnan(values), -1, np.arange(values.size).reshape(values.shape))
        is_low = top < values.ravel()[nearest_values(known)] + GFX_LOW_SOLID_HEIGHT
        is_low = is_low[np.arange(shape[0]) // step][:, np.arange(shape[1]) // step]
        share = np.bincount(labels[solid & is_low], minlength=len(sizes)) / sizes
        return keep_regions(labels, share > 0.5)

    def rock_cells(self, shape, corner):
        """The cells whose highest object is a rock."""
        if not self.rocks.any():
            return np.zeros(shape, dtype=bool)
        step = max(int(round(GFX_ROOF_RESOLUTION / self.resolution)), 1)
        low = np.array((corner[0] + self.canvas_min[0], self.canvas_max[1] - corner[1] - shape[0] * self.resolution))
        high = np.array((corner[0] + self.canvas_min[0] + shape[1] * self.resolution, self.canvas_max[1] - corner[1]))
        count = self.kept_count
        found = np.nonzero((self.right[:count] > low[0]) & (self.left[:count] < high[0]) &
                           (self.back[:count] > low[1]) & (self.front[:count] < high[1]))[0]
        winners = rasterize_triangles(self.to_canvas(self.triangles[found][:, :, :2].astype(np.float64)),
                                      self.highest[found], corner, step * self.resolution,
                                      (shape[0] // step + 1, shape[1] // step + 1))
        rocks = (winners >= 0) & self.rocks[found][winners]
        return rocks[np.arange(shape[0]) // step][:, np.arange(shape[1]) // step]

    def floor_heights(self, navp, winners, corner):
        """The height of the floor of each walkable cell, carried GFX_FLOOR_REACH past the walkable area (else NaN)."""
        rows, columns = np.nonzero(winners >= 0)
        owners = winners[rows, columns]
        normals = np.cross(navp[:, 1] - navp[:, 0], navp[:, 2] - navp[:, 0])
        normals[np.abs(normals[:, 2]) < 1e-9, 2] = 1e-9
        x = corner[0] + (columns + 0.5) * self.resolution + self.canvas_min[0] - navp[owners, 0, 0]
        y = self.canvas_max[1] - corner[1] - (rows + 0.5) * self.resolution - navp[owners, 0, 1]
        z = navp[owners, 0, 2] - (normals[owners, 0] * x + normals[owners, 1] * y) / normals[owners, 2]
        floor = np.full(winners.shape, np.nan, dtype=np.float32)
        floor[rows, columns] = np.clip(z, navp[owners, :, 2].min(axis=1), navp[owners, :, 2].max(axis=1))
        known = winners >= 0
        for _ in range(self.cells(GFX_FLOOR_REACH)):
            for to, source in ((np.s_[1:, :], np.s_[:-1, :]), (np.s_[:-1, :], np.s_[1:, :]),
                               (np.s_[:, 1:], np.s_[:, :-1]), (np.s_[:, :-1], np.s_[:, 1:])):
                reached = known[source] & ~known[to]
                np.copyto(floor[to], floor[source], where=reached)
                known[to] |= reached
        return floor

    def tall_grass(self, floor, corner):
        """The cells of patches of tall grass on the floor."""
        marked = np.zeros(floor.shape, dtype=bool)
        if len(self.grass) == 0:
            return marked
        cells = np.floor((self.to_canvas(self.grass[:, :2]) - corner) / self.resolution).astype(np.int64)
        inside = np.nonzero(((cells >= 0) & (cells < (floor.shape[1], floor.shape[0]))).all(axis=1))[0]
        columns, rows = cells[inside].T
        # NaN, and so left out, where there is no floor.
        near = np.abs(self.grass[inside, 2] - floor[rows, columns]) <= GFX_GRASS_HEIGHT
        marked[rows[near], columns[near]] = True
        closing = self.cells(GFX_GRASS_CLOSING)
        marked = erode(dilate(marked, self.cells(GFX_GRASS_REACH) + closing), closing)
        labels, sizes = label_regions(marked)
        return keep_regions(labels, sizes * self.resolution ** 2 >= GFX_GRASS_AREA)

    def surface(self, triangles, floor, corner):
        """The cells of patches of a surface that the floor lies on."""
        step = max(int(round(GFX_ROOF_RESOLUTION / self.resolution)), 1)
        coarse_floor = floor[step // 2::step, step // 2::step]
        marked = np.zeros(coarse_floor.shape, dtype=bool)
        if len(triangles) == 0 or np.isnan(coarse_floor).all():
            return np.zeros(floor.shape, dtype=bool)
        lowest, highest = triangles[:, :, 2].min(axis=1), triangles[:, :, 2].max(axis=1)
        canvas, heights = self.to_canvas(triangles[:, :, :2]), triangles[:, :, 2].mean(axis=1)
        storeys = np.floor(coarse_floor * 2)
        for storey in np.unique(storeys[~np.isnan(storeys)]):
            near = np.nonzero((highest > storey / 2 - GFX_SURFACE_HEIGHTS[0]) &
                              (lowest < storey / 2 + 0.5 + GFX_SURFACE_HEIGHTS[1]))[0]
            if len(near):
                winners = rasterize_triangles(canvas[near], heights[near], corner, step * self.resolution,
                                              coarse_floor.shape)
                marked |= (storeys == storey) & (winners >= 0)
        rows = np.minimum(np.arange(floor.shape[0]) // step, coarse_floor.shape[0] - 1)
        columns = np.minimum(np.arange(floor.shape[1]) // step, coarse_floor.shape[1] - 1)
        marked = marked[rows][:, columns]
        closing = self.cells(GFX_SURFACE_CLOSING)
        marked = erode(dilate(marked, closing), closing)
        labels, sizes = label_regions(marked)
        return keep_regions(labels, sizes * self.resolution ** 2 >= GFX_SURFACE_AREA)

    def steep_stairs(self, stairs, floor, triangles, bounds, corner):
        """The stairs that really rise in steps, without specks and slivers."""
        reach = max(self.cells(0.45), 1)
        slope = np.zeros(floor.shape, dtype=np.float32)
        for axis in (0, 1):
            before, after = np.roll(floor, reach, axis), np.roll(floor, -reach, axis)
            slope = np.maximum(slope, np.nan_to_num(np.abs(after - before)) / (2 * reach * self.resolution))
        half_width = max(self.cells(GFX_STAIRS_WIDTH / 2), 1)
        steep = stairs & (slope >= GFX_STAIRS_SLOPE)
        steep = erode(dilate(steep, 1), 1)
        steep = dilate(erode(steep, half_width), half_width) & steep
        closing = self.cells(GFX_STAIRS_CLOSING)
        steep = erode(dilate(steep, closing), closing) & ~np.isnan(floor)
        labels, sizes = label_regions(steep)
        areas = sizes * self.resolution ** 2
        normals = np.cross(triangles[:, 1] - triangles[:, 0], triangles[:, 2] - triangles[:, 0])
        heights = np.ptp(triangles[:, :, 2], axis=1)
        centres = triangles.mean(axis=1)[(np.abs(normals[:, 2]) < GFX_RISER_NORMAL * np.linalg.norm(normals, axis=1)) &
                                         (heights > GFX_RISER_HEIGHTS[0]) & (heights < GFX_RISER_HEIGHTS[1])]
        cells = np.floor((self.to_canvas(centres[:, :2]) - corner) / self.resolution).astype(np.int64)
        inside = ((cells >= 0) & (cells < (floor.shape[1], floor.shape[0]))).all(axis=1) & \
            (centres[:, 2] > bounds[0][2] - GFX_FLOOR_LEVEL) & (centres[:, 2] < bounds[1][2] + GFX_FLOOR_LEVEL)
        found = labels[cells[inside, 1], cells[inside, 0]]
        risers = np.bincount(found[found >= 0], minlength=len(sizes))
        return keep_regions(labels, (areas >= GFX_STAIRS_AREA) & (risers >= GFX_RISER_DENSITY * areas))

    def cut(self, triangles, lowest, highest, levels, shown_levels, corner, height):
        """The cells where objects cross the given height above the floor beside them."""
        shape = levels.shape
        crossed = np.zeros(shape, dtype=bool)
        for level in shown_levels:
            plane = (level + 0.5) * GFX_FLOOR_LEVEL + height + 1e-4
            found = np.nonzero((lowest < plane) & (highest > plane))[0]
            if len(found) == 0:
                continue
            crossing = triangles[found]
            above = crossing[:, :, 2] > plane
            points = []
            for start, end in ((0, 1), (1, 2), (2, 0)):
                crosses = above[:, start] != above[:, end]
                rise = np.where(crosses, crossing[:, end, 2] - crossing[:, start, 2], 1.0)
                share = np.where(crosses, (plane - crossing[:, start, 2]) / rise, np.nan)
                points.append(crossing[:, start, :2] +
                              (crossing[:, end, :2] - crossing[:, start, :2]) * share[:, None])
            points = np.stack(points, axis=1)
            # Every crossing triangle has exactly two crossing edges; a stable sort brings them to the front.
            order = np.argsort(np.isnan(points[:, :, 0]), axis=1, kind="stable")[:, :2]
            segments = np.take_along_axis(points, order[:, :, None], axis=1)
            segments = (self.to_canvas(segments) - corner) / self.resolution - 0.5
            # Sampled every half cell.
            lengths = np.linalg.norm(segments[:, 1] - segments[:, 0], axis=1)
            samples = np.maximum(np.ceil(lengths * 2).astype(np.int64), 1) + 1
            owners = np.repeat(np.arange(len(segments)), samples)
            share = (np.arange(int(samples.sum())) - np.repeat(np.cumsum(samples) - samples, samples)) / \
                np.repeat(samples - 1, samples)
            cells = np.round(segments[owners, 0] + (segments[owners, 1] - segments[owners, 0]) * share[:, None])
            cells = cells[(cells[:, 0] >= 0) & (cells[:, 0] < shape[1]) & (cells[:, 1] >= 0) &
                          (cells[:, 1] < shape[0])].astype(np.int64)
            cells = cells[levels[cells[:, 1], cells[:, 0]] == level]
            crossed[cells[:, 1], cells[:, 0]] = True
        return crossed

    def indoors(self, floor, ceiling, corner):
        """The cells whose floor is under a roof."""
        covered = ~np.isnan(ceiling)
        roofed = covered & (ceiling < np.floor(floor) + self.style["roofHeight"])
        half_width = self.cells(GFX_ROOF_WIDTH / 2)
        roofed = dilate(erode(roofed, half_width), half_width)
        in_rooms = self.in_rooms(floor, corner) & covered
        kind = self.style["indoors"]
        result = in_rooms if kind == "rooms" else roofed if kind == "roofs" else in_rooms | roofed
        if self.style["highCeiling"] > 0:
            result = result & (ceiling - floor < self.style["highCeiling"])
        # Without the specks of either kind.
        for _ in range(2):
            labels, sizes = label_regions(result & ~np.isnan(floor))
            result = keep_regions(labels, sizes * self.resolution ** 2 >= GFX_ROOF_AREA)
            result = ~result
        return result

    def ceiling(self, floor, corner):
        """The height of the lowest thing well above the floor of each cell (NaN where there is nothing)."""
        step = max(int(round(GFX_ROOF_RESOLUTION / self.resolution)), 1)
        coarse_floor = floor[step // 2::step, step // 2::step]
        resolution = step * self.resolution
        low = np.array((corner[0] + self.canvas_min[0], self.canvas_max[1] - corner[1] - floor.shape[0] *
                        self.resolution))
        high = np.array((corner[0] + self.canvas_min[0] + floor.shape[1] * self.resolution,
                         self.canvas_max[1] - corner[1]))
        count = self.kept_count
        found = (self.right[:count] > low[0]) & (self.left[:count] < high[0]) & (self.back[:count] > low[1]) & \
            (self.front[:count] < high[1]) & (self.highest[:count] > np.nanmin(floor) + GFX_ROOF_HEIGHTS[0])
        triangles = self.triangles[:count][found].astype(np.float64)
        normals = np.cross(triangles[:, 1] - triangles[:, 0], triangles[:, 2] - triangles[:, 0])
        triangles = triangles[np.abs(normals[:, 2]) > 0.3 * np.linalg.norm(normals, axis=1)]
        heights = triangles[:, :, 2].mean(axis=1)
        canvas = self.to_canvas(triangles[:, :, :2])
        result = np.full(coarse_floor.shape, np.nan, dtype=np.float32)

        def rasterize(which, priorities):
            return rasterize_triangles(canvas[which], priorities[which], corner, resolution, coarse_floor.shape)

        top = rasterize(np.ones(len(heights), dtype=bool), heights)
        covered = np.zeros(coarse_floor.shape, dtype=bool)
        covered[top >= 0] = heights[top[top >= 0]] > coarse_floor[top >= 0] + GFX_ROOF_HEIGHTS[0]
        result[covered] = heights[top[covered]]
        storeys = np.floor(coarse_floor)
        for storey in np.unique(storeys[~np.isnan(storeys) & covered]):
            near = heights > storey + 0.5 + GFX_ROOF_HEIGHTS[0]
            if near.any():
                lowest = rasterize(near, -heights)
                cells = covered & (storeys == storey) & (lowest >= 0)
                result[cells] = heights[near][lowest[cells]]
        rows = np.minimum(np.arange(floor.shape[0]) // step, coarse_floor.shape[0] - 1)
        columns = np.minimum(np.arange(floor.shape[1]) // step, coarse_floor.shape[1] - 1)
        return result[rows][:, columns]

    def in_rooms(self, floor, corner):
        """The cells whose floor is in an indoor room."""
        result = np.zeros(floor.shape, dtype=bool)
        for matrix, centre, minimum, maximum, lower, upper in self.rooms:
            x0, y0 = (np.array((lower[0] - self.canvas_min[0], self.canvas_max[1] - upper[1])) - corner) / \
                self.resolution
            x1, y1 = (np.array((upper[0] - self.canvas_min[0], self.canvas_max[1] - lower[1])) - corner) / \
                self.resolution
            x0, y0 = max(int(x0), 0), max(int(y0), 0)
            x1, y1 = min(int(x1) + 1, floor.shape[1]), min(int(y1) + 1, floor.shape[0])
            if x1 <= x0 or y1 <= y0:
                continue
            part = floor[y0:y1, x0:x1]
            rows, columns = np.nonzero((part >= lower[2] - 0.8) & (part <= upper[2]) & ~result[y0:y1, x0:x1])
            if len(rows) == 0:
                continue
            points = np.stack((corner[0] + (columns + x0 + 0.5) * self.resolution + self.canvas_min[0],
                               self.canvas_max[1] - corner[1] - (rows + y0 + 0.5) * self.resolution,
                               part[rows, columns] + 0.5), axis=1)
            local = (points - centre) @ matrix
            found = ((local >= minimum - (0.0, 0.0, 0.3)) & (local <= maximum)).all(axis=1)
            result[y0 + rows[found], x0 + columns[found]] = True
        return result

    def compose(self, drawn, index, order):
        """A layer with the levels below and the next one above showing where it has nothing itself: (grid, row,
        column) over the part of the map's grid that any layer covers."""
        present = [layer for layer in drawn if layer is not None]
        row0, column0 = min(layer[1] for layer in present), min(layer[2] for layer in present)
        rows = max(layer[1] + layer[0].shape[0] for layer in present) - row0
        columns = max(layer[2] + layer[0].shape[1] for layer in present) - column0

        def place(layer, part=0, empty=NONE):
            result = np.full((rows, columns), empty, dtype=layer[part].dtype)
            row, column = layer[1] - row0, layer[2] - column0
            result[row:row + layer[0].shape[0], column:column + layer[0].shape[1]] = layer[part]
            return result

        rank = order.index(index)
        result = place(drawn[index]) if drawn[index] is not None else np.zeros((rows, columns), dtype=np.uint8)
        shown = {"next": 1, "none": 0}.get(self.style["lowerLevels"], rank)
        bottom = self.layers[index][0][2] if self.layers[index] is not None else np.inf
        floors = (EXTERIOR, INTERIOR, GRASS, ROAD)
        beside, heights = None, None
        if self.style["lowerDrop"] > 0 and drawn[index] is not None:
            beside = dilate(np.isin(result, floors), 2 * self.cells(self.style["wallThickness"] / 2) + 1)
            heights = place(drawn[index], 3, np.nan)
        for lower in order[:rank][::-1][:shown]:
            if drawn[lower] is None:
                continue
            below = place(drawn[lower])
            # Rooms with nothing above them up to this level are seen from inside, the others from above.
            ceiling = place(drawn[lower], 4, np.nan)
            opening = (below == INTERIOR) & ~(ceiling <= bottom + 1.0)
            outdoor = np.isin(below, (EXTERIOR, GRASS, ROAD))
            marks = []
            if beside is not None:
                drop = heights - place(drawn[lower], 3, np.nan) >= self.style["lowerDrop"]
                edge = (result == NONE) & beside & np.isin(below, floors) & drop
            if self.style["lowerFar"] != "auto" and self.style["lowerFarFrom"] > 0:
                marks.append((FAR, outdoor & (place(drawn[lower], 3, np.nan) < bottom - self.style["lowerFarFrom"])))
            if self.style["lowerRoofs"] != "auto":
                rooms = np.zeros((rows, columns), dtype=bool)
                for other in order[:order.index(lower)]:
                    if drawn[other] is not None:
                        rooms |= place(drawn[other]) == INTERIOR
                reach = self.cells(GFX_ROOM_CLOSING)
                marks.append((ROOF, self.large(outdoor & erode(dilate(rooms, reach), reach))))
            if self.style["lowerCovered"] != "auto":
                marks.append((COVERED, self.large(outdoor & (ceiling <= bottom + 1.0))))
            if self.style["lowerHalls"] != "auto":
                marks.append((HALL, self.large(outdoor & (ceiling > bottom + 1.0))))
            below[below != NONE] += LOWER
            below[opening] = OPENING
            for kind, mask in marks:
                below[mask] = kind
            result = np.where(result == NONE, below, result)
            if beside is not None:
                result[edge] = WALL
        shown = {"all": len(order), "none": 0}.get(self.style["upperLevels"], 1)
        for upper in order[rank + 1:]:
            if drawn[upper] is None or shown == 0:
                continue
            shown -= 1
            above = place(drawn[upper])
            empty = result == NONE
            labels, sizes = label_regions((above != NONE) & empty)
            other = keep_regions(labels, sizes >= GFX_UPPER_LEVEL_AREA / self.resolution ** 2)
            result[other] = np.where(above == ROCK, ROCK, WALL)[other] + UPPER
            if self.style["upperRooms"] != "auto":
                result[other & (above == INTERIOR)] = UPPER_ROOM
            if self.style["upperHigh"] != "auto":
                result[other & np.isin(above, (EXTERIOR, GRASS, ROAD))] = UPPER_HIGH
            ground = np.isin(above, (EXTERIOR, STAIRS, GRASS, ROAD)) & empty
            labels, sizes = label_regions(ground)
            if drawn[index] is not None and len(sizes):
                # On a coarser grid, as the nearest floor need not be exact.
                step = max(self.cells(GFX_LAND_RESOLUTION), 1)
                own = place(drawn[index], 3, np.nan)[::step, ::step]
                known = np.arange(own.size).reshape(own.shape)
                known[np.isnan(own) | (place(drawn[index])[::step, ::step] == NONE)] = -1
                if (known >= 0).any():
                    rise = place(drawn[upper], 3, np.nan)[::step, ::step] - own.ravel()[nearest_values(known)]
                    coarse = labels[::step, ::step]
                    cells = np.bincount(coarse[coarse >= 0], minlength=len(sizes))
                    close = np.bincount(coarse[(coarse >= 0) & (rise < self.style["upperRise"])], minlength=len(sizes))
                    near = keep_regions(labels, (close * 2 > cells) &
                                        (sizes >= GFX_UPPER_GROUND_AREA / self.resolution ** 2))
                    result[near] = above[near] + UPPER
        return result, row0, column0

    def large(self, mask):
        """The regions of a mask that are no specks."""
        labels, sizes = label_regions(mask)
        return keep_regions(labels, sizes * self.resolution ** 2 >= GFX_COVER_MINIMUM_AREA)

    def tones(self):
        """The tone of each kind of a composed layer."""
        style = self.style
        natural, outdoor = self.natural_tones["naturalSolids"], style["upperOutdoor"]
        own = {EXTERIOR: style["outdoorFloor"], INTERIOR: style["indoorFloor"], STAIRS: style["stairs"],
               WALL: style["walls"], GRASS: style["tallGrassTone"], ROAD: style["roadTone"], ROCK: natural,
               SOLID: style["solids"], LOW: style["solids"] if style["lowSolids"] == "auto" else style["lowSolids"]}
        lower = {EXTERIOR: style["lowerOutdoor"], INTERIOR: style["lowerIndoor"], STAIRS: style["lowerStairs"],
                 GRASS: style["lowerSecond"], ROAD: style["lowerSecond"], ROCK: natural,
                 LOW: style["lowerSolids"] if style["lowSolids"] == "auto" else style["lowSolids"]}
        upper = {EXTERIOR: outdoor, ROCK: natural}
        for kind in (STAIRS, GRASS, ROAD):
            upper[kind] = own[kind] if outdoor == "ground" else outdoor
        result = {OPENING: style["lowerOpening"]}
        for kind, name, like in ((HALL, "lowerHalls", "lowerOutdoor"), (COVERED, "lowerCovered", "lowerOutdoor"),
                                 (ROOF, "lowerRoofs", "lowerOutdoor"), (FAR, "lowerFar", "lowerOutdoor"),
                                 (UPPER_ROOM, "upperRooms", "upperOther"), (UPPER_HIGH, "upperHigh", "upperOther")):
            result[kind] = style[like if style[name] == "auto" else name]
        for kind in own:
            result[kind] = own[kind]
            result[kind + LOWER] = lower.get(kind, style["lowerSolids"])
            result[kind + UPPER] = upper.get(kind, style["upperOther"])
        return result

    def paths(self, kinds, row, column):
        """The coloured paths of a composed layer, in painting order."""
        origin = np.array((column, row)) * self.resolution
        tones, names = self.tones(), list(GFX_TONES)
        # What tone each cell has, as the number of its name.
        numbers = np.array([names.index(tones[kind]) + 1 if tones.get(kind) in GFX_TONES else 0
                            for kind in range(KINDS)], dtype=np.uint8)
        grid = numbers[kinds]
        raised = np.isin(grid, [names.index(tone) + 1 for tone in ("solid", "rock")])
        floors = (grid > 0) & ~raised
        # Floor continues a little under the walls beside it, so that no seam shows between their outlines.
        under = floors | (raised & dilate(floors, self.cells(GFX_WALL_HALF_THICKNESS)))
        result = []
        reach = self.cells(GFX_WALL_HALF_THICKNESS)
        # Every floor is painted as ground first, so that the outlines of the others never leave seams.
        outlines = {}
        for tone in ("ground", "empty", "indoor", "middle", "stairs", "dark", "rock", "solid"):
            mask = under if tone == "ground" else grid == names.index(tone) + 1
            if tone in ("indoor", "middle", "stairs"):
                mask = mask | (raised & dilate(mask, reach))
            outlines[tone] = Outlines(mask, origin, self.resolution,
                                      GFX_WALL_TOLERANCE if tone == "solid" else GFX_FLOOR_TOLERANCE)
        directions = find_directions(list(outlines.values()))
        for tone, outline in outlines.items():
            path = outline.path(directions)
            if path:
                result.append((tone, path))
        return result

    def land_paths(self):
        """The coloured paths of the land of the canvas, in painting order."""
        style = self.style
        resolution = max(GFX_LAND_FINE_RESOLUTION, max(self.width, self.height) / GFX_LAND_MAXIMUM_GRID)
        shape, metre = self.land_shape(resolution), max(int(round(1.0 / resolution)), 1)
        large = 400.0 / resolution ** 2
        triangles = self.triangles[:self.kept_count]
        normals = np.cross(triangles[:, 1] - triangles[:, 0], triangles[:, 2] - triangles[:, 0])
        from_up = np.nonzero(normals[:, 2] > 0.3 * np.linalg.norm(normals, axis=1))[0]
        up = np.concatenate((triangles[from_up], self.backdrops))
        rocks = np.concatenate((self.rocks[from_up], np.zeros(len(self.backdrops), dtype=bool)))
        both = np.concatenate((up, self.water)).astype(np.float64)
        # The lowest walkable floor nearest to each cell.
        floors = self.navp[:, :, 2].mean(axis=1)
        lowest = rasterize_triangles(self.to_canvas(self.navp[:, :, :2]), -floors, np.zeros(2), resolution, shape)
        if len(both) == 0 or not (lowest >= 0).any():
            return []
        heights = both[:, :, 2].mean(axis=1)
        winners = rasterize_triangles(self.to_canvas(both[:, :, :2]), heights, np.zeros(2), resolution, shape)
        dry = (winners >= 0) & (winners < len(up))
        water = winners >= len(up)
        above = heights[winners] - floors[nearest_values(lowest)]
        ponds = rasterize_triangles(self.to_canvas(self.ponds[:, :, :2]), self.ponds[:, :, 2].mean(axis=1), np.zeros(2),
                                    resolution, shape)
        if len(self.ponds):
            pond = (ponds >= 0) & (self.ponds[:, :, 2].mean(axis=1)[ponds] > heights[winners] - 1.0)
            dry, water = dry & ~pond, water | pond
        closing = int(round(GFX_LAND_CLOSING / resolution))
        # Distant natural ground is no building, however high it is.
        hills = dry & (winners >= len(from_up)) & (winners < len(from_up) + self.backdrop_ground_count)
        # Lamp posts, signs and the like are no buildings.
        raised = dilate(erode(dry & (above > style["landRaisedHeight"]) & ~hills, metre), metre)
        nothing = winners < 0
        # The edge of the level's own geometry decides what is past it.
        backdrop = (winners >= len(from_up)) & dry
        fill_tone = style["landWithoutGeometry"]
        fill = NONE if fill_tone != "auto" else self.fill_kind((nothing | backdrop) & ~water, dry & ~backdrop,
                                                                     above, lowest >= 0, metre)
        depth = style["landDepth"]
        high = above >= -depth
        if fill == EXTERIOR:
            # In open country, ground that falls away from the nearest floor is still ground.
            high |= hills | (heights[winners] >= np.percentile(floors, GFX_LAND_BOTTOM) - depth)
        land = erode(dilate(dry & high, closing), closing) & ~water
        if fill != NONE:
            far = nothing & ~water & ~land
            labels, sizes = label_regions(far)
            far = keep_regions(labels, sizes >= large)
            land |= far
            # No seam between the two.
            land = erode(dilate(land, closing), closing) & ~water
            if fill == WALL:
                raised |= dilate(far | backdrop, closing)
        road = np.zeros(shape, dtype=bool)
        if len(self.fields):
            found = rasterize_triangles(self.to_canvas(self.fields[:, :, :2]), self.fields[:, :, 2].mean(axis=1),
                                        np.zeros(2), resolution, shape)
            road = (found >= 0) & (np.abs(self.fields[:, :, 2].mean(axis=1)[found] - heights[winners]) < 1.0) & dry
        rock = np.zeros(shape, dtype=bool)
        # Where rocks look like other land, they are what their height makes them.
        if rocks.any() and self.natural_tones["landNatural"] not in (None, style["landRaised"]):
            rock = dry & rocks[np.minimum(winners, len(up) - 1)]
            rock = erode(dilate(rock, closing), closing) & ~water
            # Flat ones are ground.
            labels, sizes = label_regions(rock)
            steep = np.bincount(labels[rock & ((above > GFX_LAND_HEIGHT) | (above < -GFX_LAND_DEPTH))],
                                minlength=len(sizes))
            rock = keep_regions(labels, steep >= GFX_ROCK_SHARE * sizes)
        masks = [(style["landDeep"], dry & ~land), (style["landWater"], water)]
        if fill_tone in GFX_TONES:
            labels, sizes = label_regions(nothing & ~water & ~land)
            masks.append((fill_tone, dilate(keep_regions(labels, sizes >= large), metre)))
        width = int(round(style["shoreWidth"] / resolution))
        if width:
            labels, sizes = label_regions(~land)
            masks.append((style["shoreTone"], keep_regions(labels, sizes >= large) & dilate(land, width)))
        # The ground continues under what is raised, so that no seam shows between their outlines.
        masks += [(style["landGround"], land), (style["roadTone"], road & land), (style["landRaised"], raised & land),
                  (self.natural_tones["landNatural"], rock)]
        return [(tone, mask_path(mask, np.zeros(2), resolution, GFX_FLOOR_TOLERANCE)) for tone, mask in masks
                if tone in GFX_TONES]

    def fill_kind(self, nothing, dry, above, walkable, metre):
        """What the land looks like where there is no geometry: NONE, EXTERIOR or WALL. A metre has that many cells."""
        rim = dry & dilate(nothing & ~dilate(~nothing, metre), 3 * metre)
        count = int(rim.sum())
        if count == 0:
            return NONE
        ground = (rim & (np.abs(above) <= GFX_LAND_HEIGHT)).sum() / count
        if ground >= GFX_LAND_RIM_GROUND:
            island = (rim & dilate(walkable, 2 * metre)).sum() > GFX_LAND_RIM_WALKABLE * count
            return NONE if island or (~nothing).mean() < GFX_LAND_MINIMUM_SHARE else EXTERIOR
        return WALL if (rim & (above > GFX_LAND_HEIGHT)).sum() / count >= GFX_LAND_RIM_RAISED else NONE


def svg_document(width, height, paths, palette=None, transparent=False):
    """An SVG of tone and path pairs, in the colours of @p palette (GFX_TONES by default). A transparent
    canvas-sized rectangle keeps an empty layer importable and pins the shape's bounds."""
    palette = palette or GFX_TONES
    text = ('<?xml version="1.0" encoding="UTF-8"?>\n'
            '<svg xmlns="http://www.w3.org/2000/svg" width="{0:g}" height="{1:g}" viewBox="0 0 {0:g} {1:g}">\n'
            .format(width, height))
    if transparent:
        text += '<rect width="{:g}" height="{:g}" fill="#000000" fill-opacity="0"/>\n'.format(width, height)
    text += "".join('<path fill="' + palette[tone] + '" fill-rule="evenodd" d="' + path + '"/>\n'
                    for tone, path in paths)
    return text + "</svg>\n"


def rectangle_path(left, top, right, bottom):
    return "M{:g} {:g} {:g} {:g} {:g} {:g} {:g} {:g}Z".format(left, top, right, top, right, bottom, left, bottom)


def render_map(scene_path, navp_path, glb_path, resource_directory=None, style_path=None):
    """Draws the map in memory: {"width", "height", "background": paths, "layers": [paths, ...]}, where paths are
    (tone, SVG path data) pairs in painting order."""
    scene_map = Map(scene_path, navp_path, glb_path, resource_directory, read_style(style_path))
    width, height = scene_map.width, scene_map.height
    count = len(scene_map.layers)
    result = {"width": width, "height": height, "background": [], "layers": [[] for _ in range(count)]}

    def draw_background():
        # Like the official map GFX files, the background is drawn as four quadrants with hairline gaps between them.
        centre_x, centre_y, half_gap = width / 2, height / 2, GFX_CROSSHAIR_GAP / 2
        paths = [("empty", rectangle_path(left, top, right, bottom))
                 for left, top, right, bottom in ((0.0, 0.0, centre_x - half_gap, centre_y - half_gap),
                                                  (centre_x + half_gap, 0.0, width, centre_y - half_gap),
                                                  (0.0, centre_y + half_gap, centre_x - half_gap, height),
                                                  (centre_x + half_gap, centre_y + half_gap, width, height))]
        paths += [(tone, path) for tone, path in scene_map.land_paths() if path]
        result["background"] = paths
        progress("drew the background.")

    # From the lowest level up, whatever the order of the configs.
    order = sorted(range(count), key=lambda index: (
        scene_map.layers[index] is None, 0.0 if scene_map.layers[index] is None else scene_map.layers[index][0][2]))

    def draw(index):
        progress("layer {} of {}: finding floors and walls.".format(index + 1, count))
        layer = scene_map.draw_layer(index)
        progress("layer {} of {}: found floors and walls.".format(index + 1, count))
        return layer

    with concurrent.futures.ThreadPoolExecutor(max_workers=GFX_MAXIMUM_WORKERS) as pool:
        background = pool.submit(draw_background)
        drawn = list(pool.map(draw, range(count)))

        def outline(index):
            paths = scene_map.paths(*scene_map.compose(drawn, index, order)) \
                if any(layer is not None for layer in drawn) else []
            result["layers"][index] = paths
            progress("layer {} of {}: done.".format(index + 1, count))

        list(pool.map(outline, range(count)))
        background.result()
    progress("all map layers done.")
    return result


def main():
    arguments = sys.argv[sys.argv.index("--") + 1:]
    if len(arguments) < 3:
        raise SystemExit("usage: GfxMap.py -- <nav.json> <navtris> <glb> [resource folder [style file]]")
    scene_map = render_map(*arguments[:5])
    count = len(scene_map["layers"])
    for name, paths in [("background", scene_map["background"])] + list(enumerate(scene_map["layers"])):
        print(GFX_LAYER_PREFIX + json.dumps(
            {"layer": name, "layers": count, "width": scene_map["width"], "height": scene_map["height"],
             "paths": [list(pair) for pair in paths]}, separators=(",", ":")), flush=True)


if __name__ == "__main__":
    main()
