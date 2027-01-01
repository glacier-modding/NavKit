"""Run with blender -b --factory-startup --python-exit-code 1 -P this_file."""
import contextlib
import importlib.util
import io
import json
import math
from pathlib import Path
import re
import struct
import sys
import tempfile
import unittest

import numpy as np


spec = importlib.util.spec_from_file_location(
    "gfx_map", Path(__file__).resolve().parents[1] / "src/resource/GfxMap.py")
gfx_map = importlib.util.module_from_spec(spec)
spec.loader.exec_module(gfx_map)


def volume(volume_id, minimum, maximum):
    return {"id": volume_id, "rotation": {"w": 1, "x": 0, "y": 0, "z": 0},
            "position": {axis: (minimum[i] + maximum[i]) / 2 for i, axis in enumerate("xyz")},
            "scale": {"data": {axis: maximum[i] - minimum[i] for i, axis in enumerate("xyz")}}}


def box(minimum, maximum):
    """The triangles of a closed box, in game coordinates."""
    corners = np.array([(x, y, z) for z in (minimum[2], maximum[2]) for y in (minimum[1], maximum[1])
                        for x in (minimum[0], maximum[0])], dtype=float)
    quads = ((0, 2, 3, 1), (4, 5, 7, 6), (0, 1, 5, 4), (1, 3, 7, 5), (3, 2, 6, 7), (2, 0, 4, 6))
    return np.array([corners[[a, b, c]] for q in quads for a, b, c in ((q[0], q[1], q[2]), (q[0], q[2], q[3]))])


def write_glb(path, objects):
    """A GLB of (name, triangles in game coordinates, is water) objects."""
    binary, nodes, meshes, accessors, views = b"", [], [], [], []
    for name, triangles, water in objects:
        points = triangles.reshape(-1, 3)
        points = np.stack((points[:, 0], points[:, 2], -points[:, 1]), axis=1).astype("<f4")
        views.append({"buffer": 0, "byteOffset": len(binary), "byteLength": points.nbytes})
        accessors.append({"bufferView": len(views) - 1, "componentType": 5126, "count": len(points), "type": "VEC3"})
        binary += points.tobytes()
        primitive = {"attributes": {"POSITION": len(accessors) - 1}}
        if water:
            primitive["material"] = 0
        meshes.append({"primitives": [primitive]})
        nodes.append({"mesh": len(meshes) - 1, "name": name})
    text = json.dumps({"scenes": [{"nodes": list(range(len(nodes)))}], "nodes": nodes, "meshes": meshes,
                       "accessors": accessors, "bufferViews": views,
                       "materials": [{"name": gfx_map.GFX_WATER_MATERIAL}]}).encode()
    text += b" " * (-len(text) % 4)
    path.write_bytes(struct.pack("<4sII", b"glTF", 2, 28 + len(text) + len(binary)) +
                     struct.pack("<I4s", len(text), b"JSON") + text +
                     struct.pack("<I4s", len(binary), b"BIN\x00") + binary)


def write_navp(path, rectangles):
    """A Navp of flat (minimum x, minimum y, maximum x, maximum y, z) areas, as NavKit's NKTR triangle file."""
    triangles = []
    for x0, y0, x1, y1, z in rectangles:
        corners = [(x0, y0, z), (x1, y0, z), (x1, y1, z), (x0, y1, z)]
        triangles += [corners[0] + corners[1] + corners[2], corners[0] + corners[2] + corners[3]]
    path.write_bytes(struct.pack("<4sII", b"NKTR", 1, len(triangles)) +
                     b"".join(struct.pack("<9f", *triangle) for triangle in triangles) + bytes(len(triangles)))


class GfxMapTests(unittest.TestCase):
    def render(self, objects, rectangles, volumes=None, configs=None, resource_directory=None, background=True,
               style=None, **scene):
        """The SVG of the background and of each layer, by the names of the files GfxMap.py once wrote. The canvas
        is x and y from -20 to 20, of the background's bounds."""
        data = {"volumeBoxes": volumes or [volume("a", (-20, -20, -1), (20, 20, 4))],
                "mapSpaceConfigs": (configs or [{"name": "F0", "inclusions": {"data": ["a"]}}]) + ([
                    {"name": "SAT", "inclusions": {"data": []},
                     "bounds": {"min": {"x": -20, "y": -20}, "max": {"x": 20, "y": 20}}}] if background else []), **scene}
        with tempfile.TemporaryDirectory() as directory:
            directory = Path(directory)
            (directory / "nav.json").write_text(json.dumps(data), encoding="utf-8")
            write_navp(directory / "navp.json", rectangles)
            write_glb(directory / "scene.glb", objects)
            (directory / "style.json").write_text(json.dumps(style or {}), encoding="utf-8")
            scene_map = gfx_map.render_map(str(directory / "nav.json"), str(directory / "navp.json"),
                                           str(directory / "scene.glb"), resource_directory,
                                           str(directory / "style.json"))
        width, height = scene_map["width"], scene_map["height"]
        svgs = {"output_background.svg": gfx_map.svg_document(width, height, scene_map["background"])}
        for index, paths in enumerate(scene_map["layers"]):
            svgs["output_" + str(index).zfill(2) + ".svg"] = gfx_map.svg_document(width, height, paths,
                                                                                transparent=True)
        return svgs

    def paints(self, svg, x, y, margin=0):
        """The colour a map shows at a world position: of the last path with the point inside (even-odd)."""
        px, py = x + 20 + margin, 20 - y + margin
        shown = None
        for color, path in re.findall(r'<path fill="(#\w+)" fill-rule="evenodd" d="([^"]*)"', svg):
            inside = False
            for ring in path.split("Z"):
                points = np.array(ring.replace("M", "").split(), dtype=float).reshape(-1, 2)
                for (ax, ay), (bx, by) in zip(points, np.roll(points, -1, axis=0)):
                    if (ay > py) != (by > py) and px < (bx - ax) * (py - ay) / (by - ay) + ax:
                        inside = not inside
            if inside:
                shown = color
        return shown

    # The background shows its empty canvas, or the hairline gaps of its quadrants, where there is no land.
    NO_LAND = (None, gfx_map.GFX_BACKGROUND_COLOR)

    FLOOR = ("floor", box((-10, -10, -0.2), (10, 10, 0)), False)

    def test_wall_between_walkable_areas(self):
        wall = ("wall", box((-0.3, -10, 0), (0.3, 10, 3)), False)
        svg = self.render([self.FLOOR, wall], [(-9.7, -9.7, -0.6, 9.7, 0), (0.6, -9.7, 9.7, 9.7, 0)])["output_00.svg"]
        self.assertEqual(self.paints(svg, 0, 1), gfx_map.GFX_WALL_COLOR)
        self.assertEqual(self.paints(svg, 5, 1), gfx_map.GFX_EXTERIOR_FLOOR_COLOR)
        self.assertEqual(self.paints(svg, -5, 1), gfx_map.GFX_EXTERIOR_FLOOR_COLOR)
        self.assertIsNone(self.paints(svg, 15, 1))

    def test_nothing_is_drawn_over_the_navp(self):
        # A door, say, stands in the way but can be walked through.
        door = ("door", box((-0.3, -10, 0), (0.3, 10, 3)), False)
        svg = self.render([self.FLOOR, door], [(-9.7, -9.7, 9.7, 9.7, 0)])["output_00.svg"]
        self.assertEqual(self.paints(svg, 0, 1), gfx_map.GFX_EXTERIOR_FLOOR_COLOR)

    def test_furniture_is_floor(self):
        crate = ("crate", box((-1, -1, 0), (1, 1, 1.5)), False)
        svg = self.render([self.FLOOR, crate], [(-9.7, -9.7, 9.7, -1.3, 0), (-9.7, 1.3, 9.7, 9.7, 0),
                                                (-9.7, -1.3, -1.3, 1.3, 0), (1.3, -1.3, 9.7, 1.3, 0)])["output_00.svg"]
        self.assertEqual(self.paints(svg, 0.1, 0.1), gfx_map.GFX_EXTERIOR_FLOOR_COLOR)

    def test_clutter_against_a_wall_leaves_no_gap(self):
        # A building with a walkable roof. In front of the chest, the roof is the nearest floor to the wall, and the gap
        # in the wall looked like a door.
        building = ("building", box((0, -9, 0), (9, 9, 3)), False)
        chest = ("chest", box((-1.5, -1, 0), (0, 1, 0.9)), False)
        svg = self.render([self.FLOOR, building, chest], [
            (-9.7, -9.7, -1.8, 9.7, 0), (-1.8, -9.7, -0.3, -1.3, 0), (-1.8, 1.3, -0.3, 9.7, 0),
            (0.3, -8.7, 8.7, 8.7, 3)])["output_00.svg"]
        for y in (-5, -0.5, 0, 0.5, 5):
            self.assertEqual(self.paints(svg, 0, y), gfx_map.GFX_WALL_COLOR, y)
        self.assertEqual(self.paints(svg, -5, 0), gfx_map.GFX_EXTERIOR_FLOOR_COLOR)

    def test_beam_overhead_is_no_wall(self):
        beam = ("beam", box((-0.3, -10, 2.6), (0.3, 10, 3)), False)
        svg = self.render([self.FLOOR, beam], [(-9.7, -9.7, 9.7, 9.7, 0)])["output_00.svg"]
        self.assertNotIn(gfx_map.GFX_WALL_COLOR, svg)

    def test_rooms_are_indoors(self):
        room = {"name": "Kitchen", "position": {"x": -5, "y": 0, "z": 1}, "rotation": {"w": 1, "x": 0, "y": 0, "z": 0},
                "roomExtentMin": {"data": {"x": -5, "y": -10, "z": -1.5}},
                "roomExtentMax": {"data": {"x": 5, "y": 10, "z": 2}}}
        # A high roof covers the front half, and the room the left half.
        roof = ("roof", box((-10, -10, 11), (10, 0, 11.3)), False)
        svg = self.render([self.FLOOR, roof], [(-9.7, -9.7, 9.7, 9.7, 0)], rooms=[room])["output_00.svg"]
        self.assertEqual(self.paints(svg, -5, -5), gfx_map.GFX_INTERIOR_FLOOR_COLOR)
        self.assertEqual(self.paints(svg, -5, 5), gfx_map.GFX_EXTERIOR_FLOOR_COLOR)
        self.assertEqual(self.paints(svg, 5, -5), gfx_map.GFX_EXTERIOR_FLOOR_COLOR)

    def test_low_roofs_are_indoors_without_rooms(self):
        roof = ("roof", box((-10, -10, 3), (0, 10, 3.3)), False)
        eaves = ("eaves", box((5, -10, 3), (6, 10, 3.3)), False)
        svg = self.render([self.FLOOR, roof, eaves], [(-9.7, -9.7, 9.7, 9.7, 0)])["output_00.svg"]
        self.assertEqual(self.paints(svg, -5, 1), gfx_map.GFX_INTERIOR_FLOOR_COLOR)
        self.assertEqual(self.paints(svg, 5.5, 1), gfx_map.GFX_EXTERIOR_FLOOR_COLOR)

    def test_layers_follow_their_heights(self):
        # The configs go from the top down.
        volumes = [volume("up", (-20, -20, 3), (20, 20, 8)), volume("down", (-20, -20, -1), (20, 20, 3)),
                   volume("empty", (-20, -20, 20), (20, 20, 25))]
        configs = [{"name": name, "inclusions": {"data": [name]}} for name in ("up", "down", "empty")]
        svgs = self.render([self.FLOOR], [(-9.7, -9.7, -5, 9.7, 0), (2, 2, 9.7, 9.7, 4)], volumes, configs)
        self.assertEqual(self.paints(svgs["output_00.svg"], 5, 5), gfx_map.GFX_EXTERIOR_FLOOR_COLOR)
        # The ground below shows on the upper level.
        self.assertEqual(self.paints(svgs["output_00.svg"], -7, 0), gfx_map.GFX_EXTERIOR_FLOOR_COLOR)
        self.assertEqual(self.paints(svgs["output_01.svg"], -7, 0), gfx_map.GFX_EXTERIOR_FLOOR_COLOR)
        self.assertIn('fill-opacity="0"', svgs["output_02.svg"])
        self.assertEqual(len(svgs), 4)

    def test_water_is_not_land(self):
        water = ("sea", box((10, -20, -0.3), (20, 20, 0.1))[2:4], True)
        svgs = self.render([self.FLOOR, water], [(-9.7, -9.7, 9.7, 9.7, 0)])
        self.assertEqual(self.paints(svgs["output_background.svg"], 0, 0), gfx_map.GFX_EXTERIOR_FLOOR_COLOR)
        self.assertIn(self.paints(svgs["output_background.svg"], 15, 0), self.NO_LAND)

    def test_land_follows_the_height_of_the_floor(self):
        house = ("house", box((10, -10, 0), (20, 0, 6)), False)
        lawn = ("lawn", box((10, 0, -0.2), (20, 10, 1)), False)
        pit = ("pit", box((-20, -20, -8), (20, -10, -6)), False)
        svg = self.render([self.FLOOR, house, lawn, pit], [(-9.7, -9.7, 9.7, 9.7, 0)])["output_background.svg"]
        self.assertEqual(self.paints(svg, 15, -5), gfx_map.GFX_WALL_COLOR)
        self.assertEqual(self.paints(svg, 15, 5), gfx_map.GFX_EXTERIOR_FLOOR_COLOR)
        self.assertIn(self.paints(svg, 5, -15.5), self.NO_LAND)

    def test_tall_grass(self):
        # Grass over x from -8 to 0 and y from 0 to 8, and a lawn right of it, as (x, y, z) from 0 to 1 of their box.
        def scda(points, bend):
            packed = b"".join((int(x * 8191) << 27 | int(z * 8191) << 14 | int(y * 8191) << 1).to_bytes(5, "big") + bytes(6) for x, y, z in points)
            return struct.pack("<IIIIfff", 2, 1, len(points), 1, bend, 60, 40) + packed
        points = [(x / 20, y / 20, 0.5) for x in range(21) for y in range(21)]
        def scatter(name, x):
            return {"name": name, "scatterData": name, "halfSize": {"x": 4, "y": 4, "z": 2}, "transform": {
                "x": {"x": 0, "y": 1, "z": 0}, "y": {"x": -1, "y": 0, "z": 0}, "z": {"x": 0, "y": 0, "z": 1},
                "t": {"x": x, "y": 4, "z": 0}}}
        with tempfile.TemporaryDirectory() as directory:
            (Path(directory) / "grass.SCDA").write_bytes(scda(points, 90.0))
            (Path(directory) / "lawn.SCDA").write_bytes(scda(points, 1.0))
            svg = self.render([self.FLOOR], [(-9.7, -9.7, 9.7, 9.7, 0)], resource_directory=directory, background=False,
                              scatters=[
                scatter("grass", -4), scatter("lawn", 4), scatter("missing", 4)])["output_00.svg"]
        self.assertEqual(self.paints(svg, -4, 4, gfx_map.GFX_CANVAS_MARGIN), gfx_map.GFX_GRASS_COLOR)
        self.assertEqual(self.paints(svg, 4, 4, gfx_map.GFX_CANVAS_MARGIN), gfx_map.GFX_EXTERIOR_FLOOR_COLOR)
        self.assertEqual(self.paints(svg, -4, -4, gfx_map.GFX_CANVAS_MARGIN), gfx_map.GFX_EXTERIOR_FLOOR_COLOR)

    def test_volumes_decide_which_layer_shows_a_floor(self):
        # The upper layer also has the left half of what lies at the lower layer's height.
        volumes = [volume("down", (-20, -20, -1), (20, 20, 3)), volume("up", (-20, -20, 3), (20, 20, 8)),
                   volume("part", (-20, -20, -1), (0, 20, 3))]
        configs = [{"name": "down", "inclusions": {"data": ["down"]}},
                   {"name": "up", "inclusions": {"data": ["up", "part"]}}]
        wall = ("wall", box((-10, -1, 0), (10, 1, 3)), False)
        svgs = self.render([self.FLOOR, wall], [(-9.7, -9.7, 9.7, -1.3, 0), (-9.7, 1.3, 9.7, 9.7, 0)], volumes, configs)
        self.assertEqual(self.paints(svgs["output_00.svg"], 5, 0), gfx_map.GFX_WALL_COLOR)
        # Only the layer that has the floor draws walls from the geometry beside it.
        self.assertEqual(self.paints(svgs["output_01.svg"], -5, 0), gfx_map.GFX_WALL_COLOR)
        scene_volumes = gfx_map.read_map_spaces({"volumeBoxes": volumes, "mapSpaceConfigs": configs})[0]
        self.assertEqual([len(part) for part in scene_volumes], [1, 2])

    def test_canvas_reaches_past_the_layers_without_a_background(self):
        svgs = self.render([self.FLOOR], [(-9.7, -9.7, 9.7, 9.7, 0)], background=False)
        margin = gfx_map.GFX_CANVAS_MARGIN
        self.assertIn('width="{0:g}" height="{0:g}"'.format(40 + 2 * margin), svgs["output_00.svg"])
        self.assertEqual(self.paints(svgs["output_00.svg"], 0, 0, margin), gfx_map.GFX_EXTERIOR_FLOOR_COLOR)

    def prim(self, triangles, material):
        """A PRIM of one mesh."""
        points = triangles.reshape(-1, 3).astype("<f4")
        # Offsets: header at 8, table at 48, mesh at 56, submesh table at 144, submesh at 152, vertices at 232.
        body = struct.pack("<II", 8, 0) + struct.pack("<IIIII", 0, 0, 0, 1, 48) + bytes(20) + struct.pack("<II", 56, 0)
        mesh = bytes([0, 0, 2, 0, 0, 8, 1, 0, 0, 0]) + struct.pack("<H", material) + bytes(32)
        mesh += struct.pack("<I", 144) + struct.pack("<8f", 1, 1, 1, 1, 0, 0, 0, 0)
        body += mesh + bytes(144 - 56 - len(mesh))
        body += struct.pack("<II", 152, 0)
        part = bytes(44) + struct.pack("<5I", len(points), 232, len(points), 0, 232 + 12 * len(points))
        body += part + bytes(232 - 152 - len(part))
        return body + points.tobytes() + np.arange(len(points), dtype="<u2").tobytes()

    def test_surfaces(self):
        margin = gfx_map.GFX_CANVAS_MARGIN

        def quad(x0, y0, x1, y1):
            corners = np.array([(x0, y0, 0), (x1, y0, 0), (x1, y1, 0), (x0, y1, 0)], dtype=float)
            return corners[np.array([[0, 1, 2], [0, 2, 3]])]

        def mesh(name):
            return {"alocHash": "ALOC" + name, "primHash": name, "entity": {
                "id": "1", "name": name, "position": {"x": 0, "y": 0, "z": 0}, "rotation": {"x": 0, "y": 0, "z": 0, "w": 1}}}
        with tempfile.TemporaryDirectory() as directory:
            folder = Path(directory)
            (folder / "materials.json").write_text(json.dumps({"M0": "grass_a.mi", "M1": "gravel_a.mi",
                                                               "M2": "fx_mesh_water_a.mi", "M3": "plowed_a.mi"}))
            # The second material of the ground is the road's.
            (folder / "GROUND.PRIM").write_bytes(self.prim(quad(-9, -2, 9, 2), 1))
            (folder / "POND.PRIM").write_bytes(self.prim(quad(-9, 4, 9, 8), 0))
            (folder / "FIELD.PRIM").write_bytes(self.prim(quad(-9, -9, 9, -5), 0))
            ground = ("ALOCGROUND_1", box((-10, -10, -0.2), (10, 10, 0)), False)
            scene = dict(meshes=[mesh("GROUND"), mesh("POND"), mesh("FIELD")], primMatis=[
                {"primHash": "GROUND", "matiHashes": ["M0", "M1"]}, {"primHash": "POND", "matiHashes": ["M2"]},
                {"primHash": "FIELD", "matiHashes": ["M3"]}])
            svg = self.render([ground], [(-9.7, -9.7, 9.7, 9.7, 0)], resource_directory=directory, background=False, **scene)["output_00.svg"]
            self.assertEqual(self.paints(svg, 0, 0, margin), gfx_map.GFX_GRASS_COLOR)
            self.assertEqual(self.paints(svg, 0, -7, margin), gfx_map.GFX_GRASS_COLOR)
            self.assertEqual(self.paints(svg, 0, 3, margin), gfx_map.GFX_EXTERIOR_FLOOR_COLOR)
            self.assertIsNone(self.paints(svg, 0, 6, margin))
            # Between buildings, roads look like the ground.
            (folder / "materials.json").write_text(json.dumps({"M0": "tiles_a.mi", "M1": "gravel_a.mi"}))
            svg = self.render([ground], [(-9.7, -9.7, 9.7, 9.7, 0)], resource_directory=directory, background=False, **scene)["output_00.svg"]
            self.assertEqual(self.paints(svg, 0, 0, margin), gfx_map.GFX_EXTERIOR_FLOOR_COLOR)

    def test_backdrops(self):
        def quad(x0, y0, x1, y1, z):
            corners = np.array([(x0, y0, z), (x1, y0, z), (x1, y1, z), (x0, y1, z)], dtype=float)
            return corners[np.array([[0, 1, 2], [0, 2, 3]])]

        def mesh(name):
            return {"alocHash": "", "primHash": name, "entity": {
                "id": "1", "name": name, "position": {"x": 0, "y": 0, "z": 0}, "rotation": {"x": 0, "y": 0, "z": 0, "w": 1}}}
        parts = {"HOUSE": ("backdrop_building_a.mi", quad(11, 11, 19, 19, 9)),
                 "HILL": ("terrain_backdrop_a.mi", quad(-19, 11, -11, 19, 9)),
                 "RIVER": ("fx_mesh_water_a.mi", quad(-19, -19, -11, -11, -0.5)),
                 "SKY": ("sky_dome_a.mi", quad(11, -19, 19, -11, 50))}
        with tempfile.TemporaryDirectory() as directory:
            folder = Path(directory)
            (folder / "materials.json").write_text(json.dumps({name: part[0] for name, part in parts.items()}))
            for name, (_, triangles) in parts.items():
                (folder / (name + ".PRIM")).write_bytes(self.prim(triangles, 0))
            svg = self.render([self.FLOOR], [(-9.7, -9.7, 9.7, 9.7, 0)], resource_directory=directory,
                              backdrops=[mesh(name) for name in parts],
                              primMatis=[{"primHash": name, "matiHashes": [name]} for name in parts])
        land = svg["output_background.svg"]
        self.assertEqual(self.paints(land, 15, 15), gfx_map.GFX_WALL_COLOR)
        self.assertNotEqual(self.paints(land, -15, 15), gfx_map.GFX_WALL_COLOR)
        self.assertIn(self.paints(land, -15, -15), self.NO_LAND)
        self.assertNotEqual(self.paints(land, 15, -15), gfx_map.GFX_WALL_COLOR)

    UP_AND_DOWN = dict(volumes=[volume("up", (-20, -20, 3), (20, 20, 8)), volume("down", (-20, -20, -1), (20, 20, 3))],
                       configs=[{"name": name, "inclusions": {"data": [name]}} for name in ("up", "down")])

    def test_style_tones(self):
        wall = ("wall", box((-0.3, -10, 0), (0.3, 10, 3)), False)
        floors = [(-9.7, -9.7, -0.6, 9.7, 0), (0.6, -9.7, 9.7, 9.7, 0), (14, 14, 18, 18, 4)]
        svgs = self.render([self.FLOOR, wall], floors, **self.UP_AND_DOWN, style={
            "outdoorFloor": "middle", "walls": "dark", "lowerOutdoor": "solid", "upperLevels": "none"})
        self.assertEqual(self.paints(svgs["output_01.svg"], 5, 1), gfx_map.GFX_TONES["middle"])
        self.assertEqual(self.paints(svgs["output_01.svg"], 0, 1), gfx_map.GFX_TONES["dark"])
        self.assertEqual(self.paints(svgs["output_00.svg"], 5, 1), gfx_map.GFX_TONES["solid"])
        self.assertIsNone(self.paints(svgs["output_01.svg"], 16, 16))
        # A hidden level shows what is behind it, an empty one covers it.
        for tone, shown in (("hidden", None), ("empty", gfx_map.GFX_BACKGROUND_COLOR)):
            svgs = self.render([self.FLOOR], floors, **self.UP_AND_DOWN, style={"lowerOutdoor": tone})
            self.assertEqual(self.paints(svgs["output_00.svg"], 5, 1), shown)

    def test_style_openings(self):
        # A room with a ceiling, and one that is open up to the roof of the upper level, which is around it.
        parts = [self.FLOOR, ("ceiling", box((-10, -10, 2.8), (0, 10, 3)), False),
                 ("roof", box((-10, -10, 6.5), (10, 10, 7)), False)]
        svgs = self.render(parts, [(-9.7, -9.7, 9.7, 9.7, 0), (12, -9.7, 15, 9.7, 4)], **self.UP_AND_DOWN, style={
            "lowerOpening": "ground"})
        self.assertEqual(self.paints(svgs["output_01.svg"], 5, 0), gfx_map.GFX_INTERIOR_FLOOR_COLOR)
        self.assertEqual(self.paints(svgs["output_00.svg"], 5, 0), gfx_map.GFX_EXTERIOR_FLOOR_COLOR)
        self.assertEqual(self.paints(svgs["output_00.svg"], -5, 0), gfx_map.GFX_WALL_COLOR)

    def test_style_outdoor_floor_of_the_levels_below(self):
        # From the left: a terrace on top of a room, a hall that is open up to a roof above the upper level, a porch
        # whose roof is below that level, and a garden.
        volumes = [volume(name, (-20, -20, low), (20, 20, high)) for name, low, high in (
            ("cellar", -5, -1), ("down", -1, 3), ("up", 8, 14))]
        configs = [{"name": name, "inclusions": {"data": [name]}} for name in ("cellar", "down", "up")]
        parts = [("ground", box((-18, -18, -0.2), (18, 18, 0)), False), ("cellar", box((-18, -18, -4.2), (-9, 18, -4)), False),
                 ("hall", box((-8, -18, 12), (0, 18, 12.3)), False), ("porch", box((2, -18, 5), (9, 18, 5.3)), False)]
        floors = [(-17, -17, -10, 17, -4), (-17.5, -17, 17.5, 17, 0), (17.6, -17, 19, 17, 10)]
        style = {"lowerRoofs": "solid", "lowerHalls": "middle", "lowerCovered": "dark"}
        rooms = [{"name": "Cellar", "position": {"x": -13.5, "y": 0, "z": -3},
                  "rotation": {"w": 1, "x": 0, "y": 0, "z": 0}, "roomExtentMin": {"data": {"x": -5, "y": -18, "z": -1.5}},
                  "roomExtentMax": {"data": {"x": 5, "y": 18, "z": 2}}}]
        for options, expected in ((style, ("solid", "middle", "dark", "ground")), ({}, ("ground",) * 4)):
            # Nothing is indoors but the cellar.
            options = dict(options, indoors="rooms")
            svg = self.render(parts, floors, volumes, configs, rooms=rooms, style=options)["output_02.svg"]
            self.assertEqual([self.paints(svg, x, 0) for x in (-13, -4, 5, 13)],
                             [gfx_map.GFX_TONES[tone] for tone in expected])
        svg = self.render(parts, floors, volumes, configs, rooms=rooms, style={
            "indoors": "rooms", "lowerFar": "rock", "lowerFarFrom": 5})["output_02.svg"]
        self.assertEqual(self.paints(svg, 13, 0), gfx_map.GFX_TONES["rock"])

    def test_style_levels_above(self):
        # A room and a high terrace on the upper level, seen from the lower one.
        parts = [self.FLOOR, ("roof", box((12, -20, 7), (20, -2, 7.2)), False)]
        floors = [(-9.7, -9.7, 9.7, 9.7, 0), (12, -19, 19, -2, 4.6), (12, 2, 19, 19, 4.6)]
        svg = self.render(parts, floors, **self.UP_AND_DOWN)["output_01.svg"]
        self.assertEqual(self.paints(svg, 15, -10), gfx_map.GFX_WALL_COLOR)
        self.assertEqual(self.paints(svg, 15, 10), gfx_map.GFX_WALL_COLOR)
        svg = self.render(parts, floors, **self.UP_AND_DOWN, style={
            "upperRooms": "indoor", "upperHigh": "dark"})["output_01.svg"]
        self.assertEqual(self.paints(svg, 15, -10), gfx_map.GFX_INTERIOR_FLOOR_COLOR)
        self.assertEqual(self.paints(svg, 15, 10), gfx_map.GFX_TONES["dark"])

    def test_style_low_solids(self):
        def around(left, right):
            return [(-9.7, -9.7, left, 9.7, 0), (right, -9.7, 9.7, 9.7, 0), (left, -9.7, right, -4, 0), (left, 4, right, 9.7, 0)]
        for height, tone in ((1.2, "empty"), (4, "solid")):
            # A low hedge around a lawn, or a building.
            block = ("block", box((-3.6, -3.6, 0), (3.6, 3.6, height)), False)
            svg = self.render([self.FLOOR, block], around(-4, 4), style={"lowSolids": "empty"})["output_00.svg"]
            self.assertEqual(self.paints(svg, 0.1, 0.1), gfx_map.GFX_TONES[tone], height)

    def test_style_roof_height(self):
        roof = ("roof", box((-10, -10, 12), (0, 10, 12.3)), False)
        for height, tone in ((8, "ground"), (15, "indoor")):
            svg = self.render([self.FLOOR, roof], [(-9.7, -9.7, 9.7, 9.7, 0)], style={"roofHeight": height})["output_00.svg"]
            self.assertEqual(self.paints(svg, -5, 1), gfx_map.GFX_TONES[tone])

    @staticmethod
    def outline(mask, tolerance=0.2):
        path = gfx_map.mask_path(mask, np.zeros(2), 0.15, tolerance)
        return [np.array(part.rstrip("Z").split(" "), dtype=np.float64).reshape(-1, 2) for part in path.split("M")[1:]]

    @staticmethod
    def turned(points, degrees):
        angle = math.radians(degrees)
        return points @ np.array(((math.cos(angle), -math.sin(angle)), (math.sin(angle), math.cos(angle))))

    def test_walls_are_rectangular(self):
        y, x = np.mgrid[0:400, 0:400] * 0.15
        for degrees in (0, 20, 45):
            across = self.turned(np.stack((x - 30, y - 30), axis=-1), degrees)
            # One side of it is slanted, and an end is cut off, as beside the edges of the Navp.
            mask = (np.abs(across[..., 0]) < 15) & (across[..., 1] > -0.5) & (across[..., 1] < 0.5 + across[..., 0] * 0.012)
            mask &= across[..., 0] + across[..., 1] < 15.3
            rings = self.outline(mask)
            self.assertEqual(len(rings), 1)
            sides = np.roll(rings[0], -1, axis=0) - rings[0]
            self.assertEqual(len(sides), 4, rings[0])
            angles = np.degrees(np.arctan2(sides[:, 1], sides[:, 0]))
            turns = (np.roll(angles, -1) - angles) % 180
            self.assertTrue((np.abs(turns - 90) < 1.5).all(), (degrees, turns))

    def test_what_stands_askew_does_not_become_a_wedge(self):
        # Beside a straight wall, a thin bar that is a little off its direction.
        rows, columns = np.indices((300, 300))
        x, y = (columns + 0.5) * 0.15, (rows + 0.5) * 0.15
        angle = math.radians(8)
        along, across = (x - 20) * math.sin(angle) + (y - 20) * math.cos(angle), \
            (x - 20) * math.cos(angle) - (y - 20) * math.sin(angle)
        mask = ((np.abs(along) < 3) & (np.abs(across) < 0.3)) | ((x > 25) & (x < 26) & (y > 5) & (y < 40))
        outlines = gfx_map.Outlines(mask, np.zeros(2), 0.15, 0.2)
        directions = gfx_map.find_directions([outlines])
        bar = next(index for index, ring in enumerate(outlines.rings) if ring[:, 0].max() < 24)
        points = gfx_map.square_ring(outlines.rings[bar], outlines.kept[bar], outlines.sides[bar], directions)
        self.assertEqual(len(points), 4)
        lengths = np.sort(np.hypot(*(np.roll(points, -1, axis=0) - points).T))
        np.testing.assert_allclose(lengths, (0.6, 0.6, 6, 6), atol=0.25)

    def test_spurs_along_a_side_are_kept(self):
        ring = np.array(((0, 0), (10, 0), (10, 0.2), (4, 0.2), (4, 5), (3, 5), (3, 0.2), (0, 0.2)), dtype=float)
        kept = ring[gfx_map.simplify_ring(ring, 0.25)]
        self.assertGreater(kept[:, 0].max(), 9.9)
        self.assertGreater(kept[:, 1].max(), 4.9)

    def test_slanted_land_has_straight_edges(self):
        rows, columns = np.indices((200, 200))
        for degrees in (20, 35, 45):
            angle = math.radians(degrees)
            x, y = (columns - 100) * 0.25, (rows - 100) * 0.25
            mask = (np.abs(x * math.cos(angle) + y * math.sin(angle)) < 10) & \
                (np.abs(y * math.cos(angle) - x * math.sin(angle)) < 4)
            path = gfx_map.mask_path(mask, np.zeros(2), 0.25, gfx_map.GFX_FLOOR_TOLERANCE)
            self.assertLessEqual(len(path.strip("MZ").split()) // 2, 6, degrees)

    def test_blocked_gaps_without_collision_are_solid(self):
        # A truck without collision stands on the ground, and beside it is a deep pit.
        parts = [("ground", box((-10, -10, -0.2), (2, 10, 0)), False), ("ground", box((8, -10, -0.2), (10, 10, 0)), False),
                 ("pit", box((2, -10, -12.2), (8, 10, -12)), False)]
        floors = [(-9.7, -9.7, -7, 9.7, 0), (-7, -9.7, -3, -3, 0), (-7, 3, -3, 9.7, 0), (-3, -9.7, 2, 9.7, 0),
                  (2, -9.7, 8, -3, 0), (2, 3, 8, 9.7, 0), (8, -9.7, 9.7, 9.7, 0)]
        svg = self.render(parts, floors)["output_00.svg"]
        self.assertEqual(self.paints(svg, -5, 0), gfx_map.GFX_WALL_COLOR)
        self.assertEqual(self.paints(svg, 5, 0), gfx_map.GFX_WALL_COLOR)

    def test_edges_of_roofs(self):
        # A roof above the ground, and one that is only a step higher.
        volumes = [volume("down", (-20, -20, -1), (20, 20, 0.5)), volume("up", (-20, -20, 0.6), (20, 20, 9))]
        configs = [{"name": name, "inclusions": {"data": [name]}} for name in ("down", "up")]
        parts = [("ground", box((-19, -19, -0.2), (19, 19, 0)), False)]
        floors = [(-19, -19, 19, 19, 0), (-12, -5, -4, 5, 6), (4, -5, 12, 5, 1)]
        wall, ground = gfx_map.GFX_WALL_COLOR, gfx_map.GFX_EXTERIOR_FLOOR_COLOR
        for style, expected in ((None, (wall, ground)), ({"lowerDrop": 0}, (ground, ground)),
                                ({"lowerDrop": 0.5}, (wall, wall))):
            svg = self.render(parts, floors, volumes, configs, style=style)["output_01.svg"]
            self.assertEqual(tuple(self.paints(svg, x, 0) for x in (-12.6, 12.6)), expected, style)
            self.assertEqual(self.paints(svg, -8, 0), ground)
            self.assertEqual(self.paints(svg, 0, 0), ground)

    def test_curves_stay_curved(self):
        y, x = np.mgrid[0:400, 0:400] * 0.15
        rings = self.outline(((x - 30) / 25) ** 2 + ((y - 30) / 20) ** 2 < 1)
        self.assertEqual(len(rings), 1)
        self.assertGreater(len(rings[0]), 12)
        radius = np.sqrt(((rings[0][:, 0] - 30) / 25) ** 2 + ((rings[0][:, 1] - 30) / 20) ** 2)
        self.assertTrue((np.abs(radius - 1) < 0.02).all(), radius)

    def test_style_indoors(self):
        hall = ("hall", box((-10, -10, 7), (0, 10, 7.3)), False)
        posts = [("post", box((x, y, 0), (x + 0.2, y + 0.2, 3)), False) for x in (3, 7) for y in (3, 7)]
        canopy = ("canopy", box((3, 3, 3), (8, 8, 3.2)), False)
        objects, floor = [self.FLOOR, hall, canopy] + posts, [(-9.7, -9.7, 9.7, 9.7, 0)]
        svg = self.render(objects, floor)["output_00.svg"]
        self.assertEqual(self.paints(svg, -5, 1), gfx_map.GFX_INTERIOR_FLOOR_COLOR)
        self.assertEqual(self.paints(svg, 5.5, 5.5), gfx_map.GFX_INTERIOR_FLOOR_COLOR)
        svg = self.render(objects, floor, style={"highCeiling": 6})["output_00.svg"]
        self.assertEqual(self.paints(svg, -5, 1), gfx_map.GFX_EXTERIOR_FLOOR_COLOR)
        self.assertEqual(self.paints(svg, 5.5, 5.5), gfx_map.GFX_INTERIOR_FLOOR_COLOR)
        svg = self.render(objects, floor, style={"indoors": "enclosed"})["output_00.svg"]
        self.assertEqual(self.paints(svg, 5.5, 5.5), gfx_map.GFX_EXTERIOR_FLOOR_COLOR)

    def test_water_over_the_floor_is_not_walkable(self):
        water = ("sea", box((0, -20, 0.5), (20, 20, 1))[2:4], True)
        svgs = self.render([self.FLOOR, water], [(-9.7, -9.7, 9.7, 9.7, 0)])
        self.assertEqual(self.paints(svgs["output_00.svg"], -5, 1), gfx_map.GFX_EXTERIOR_FLOOR_COLOR)
        self.assertIsNone(self.paints(svgs["output_00.svg"], 5, 1))

    def test_floor_on_the_surface_of_deep_water_is_not_walkable(self):
        water = ("sea", box((10, -20, -0.1), (20, 20, 0))[2:4], True)
        svgs = self.render([self.FLOOR, water], [(-9.7, -9.7, 19, 9.7, 0.05)])
        self.assertEqual(self.paints(svgs["output_00.svg"], 5, 1), gfx_map.GFX_EXTERIOR_FLOOR_COLOR)
        self.assertIsNone(self.paints(svgs["output_00.svg"], 15, 1))

    def test_style_land(self):
        house = ("house", box((10, -10, 0), (20, 0, 6)), False)
        pit = ("pit", box((-20, -20, -8), (20, -10, -6)), False)
        style = {"landGround": "rock", "landRaised": "ground", "landDeep": "dark", "landWithoutGeometry": "solid",
                 "shoreWidth": 2}
        land = self.render([self.FLOOR, house, pit], [(-9.7, -9.7, 9.7, 9.7, 0)], style=style)["output_background.svg"]
        self.assertEqual(self.paints(land, 0, 0), gfx_map.GFX_TONES["rock"])
        self.assertEqual(self.paints(land, 15, -5), gfx_map.GFX_TONES["ground"])
        self.assertEqual(self.paints(land, 5, -15.5), gfx_map.GFX_TONES["dark"])
        self.assertEqual(self.paints(land, -16, 10), gfx_map.GFX_TONES["solid"])
        self.assertEqual(self.paints(land, -11.2, 3), gfx_map.GFX_TONES["dark"])

    def test_style_margin(self):
        svgs = self.render([self.FLOOR], [(-9.7, -9.7, 9.7, 9.7, 0)], background=False, style={"landMargin": 30})
        self.assertIn('width="100" height="100"', svgs["output_00.svg"])

    def test_options_are_the_same_as_in_the_settings_dialog(self):
        source = (Path(__file__).resolve().parents[1] / "src/util/GfxMapStyle.cpp").read_text(encoding="utf-8")
        options = dict(re.findall(r'(?:tone|choice|number)\("(\w+)", \w+, "[^"]*", "([^"]*)"', source))
        options.update((key, default) for key, default in re.findall(
            r'\{"(\w+)", \w+, "[^"]*",\s*(?:"[^"]*"\s*)+,\s*Kind::Text, "([^"]*)"', source))
        options.update((key, "auto") for key in re.findall(r'otherTone\("(\w+)", \w+,', source))
        self.assertEqual(set(options), set(gfx_map.GFX_STYLE))
        for key, default in gfx_map.GFX_STYLE.items():
            self.assertEqual(options[key] if isinstance(default, str) else float(options[key]), default, key)
        for tone, color in gfx_map.GFX_TONES.items():
            # The colour options' defaults are the official maps' tones.
            self.assertRegex(source, r'\{"%s", "[^"]*", "%s",' % (tone, color))

    def test_styles_of_the_official_maps(self):
        path = Path(__file__).resolve().parents[1] / "src/resource/gfx_map_styles.json"
        presets = json.loads(path.read_text(encoding="utf-8"))
        self.assertGreater(len(presets), 10)
        for preset in presets:
            for key, value in preset["style"].items():
                self.assertIn(key, gfx_map.GFX_STYLE, preset["name"])
                self.assertEqual(isinstance(value, str), isinstance(gfx_map.GFX_STYLE[key], str), key)
                if isinstance(value, str) and (gfx_map.GFX_STYLE[key] in gfx_map.GFX_TONES or key.endswith("Tone")):
                    self.assertIn(value, list(gfx_map.GFX_TONES) + ["hidden"], key)

    def test_prints_each_layer_for_navkit(self):
        data = {"volumeBoxes": [volume("a", (-20, -20, -1), (20, 20, 4))],
                "mapSpaceConfigs": [{"name": "F0", "inclusions": {"data": ["a"]}},
                                    {"name": "F1", "inclusions": {"data": ["a"]}}]}
        with tempfile.TemporaryDirectory() as directory:
            directory = Path(directory)
            (directory / "nav.json").write_text(json.dumps(data), encoding="utf-8")
            write_navp(directory / "navp", [(-9.7, -9.7, 9.7, 9.7, 0)])
            write_glb(directory / "scene.glb", [self.FLOOR])
            output = io.StringIO()
            arguments = sys.argv
            sys.argv = ["blender", "--", str(directory / "nav.json"), str(directory / "navp"),
                        str(directory / "scene.glb")]
            try:
                with contextlib.redirect_stdout(output):
                    gfx_map.main()
            finally:
                sys.argv = arguments
            # Only the layers are printed, each a line, and nothing is written beside the inputs.
            self.assertEqual(sorted(path.name for path in directory.iterdir()), ["nav.json", "navp", "scene.glb"])
        lines = [line for line in output.getvalue().splitlines() if line.startswith(gfx_map.GFX_LAYER_PREFIX)]
        layers = [json.loads(line[len(gfx_map.GFX_LAYER_PREFIX):]) for line in lines]
        self.assertEqual([layer["layer"] for layer in layers], ["background", 0, 1])
        for layer in layers:
            self.assertEqual((layer["layers"], layer["width"], layer["height"]), (2, layers[0]["width"],
                                                                                 layers[0]["height"]))
            for tone, path in layer["paths"]:
                self.assertIn(tone, gfx_map.GFX_TONES)
                self.assertTrue(path.startswith("M"))
        self.assertIn("ground", [tone for tone, _ in layers[1]["paths"]])

    def test_scene_without_walkable_areas_still_has_every_file(self):
        svgs = self.render([self.FLOOR], [])
        self.assertEqual(sorted(svgs), ["output_00.svg", "output_background.svg"])


if __name__ == "__main__":
    suite = unittest.defaultTestLoader.loadTestsFromTestCase(GfxMapTests)
    result = unittest.TextTestRunner(verbosity=2).run(suite)
    if not result.wasSuccessful():
        raise SystemExit(1)
