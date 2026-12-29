# Extracting scenes without the game

NavKit gets a level's scene from the running game: NavKitSDKMod walks the loaded entities and sends what NavKit has a use
for. This document is about reading the same from the game's files instead: what a prototype of it can do, how close its
scenes are to live ones, and what is left before users could have it. It also covers building scene meshes in memory,
which is finished and does not depend on it.

## Summary

- It works for all three games. Hitman: Absolution's files hold the same entity templates as the later games, in a 32-bit
  form.
- A level resolves in 0.2 to 1.6 seconds, once the game's packages are scanned. The game is not needed, nor NavKitSDKMod.
- Placement is right for everything that is still while the level runs. What moves, or is attached to something that does,
  is where the level puts it at first, not where it was when a live scene was taken.
- Live extraction should stay. It is the only way to get what the game decides as it runs, and it is what offline scenes
  are checked against.
- QuickEntity is not needed. NavKit reads the templates itself, in `src/util/TemplateResolver.cpp`.

## What is in NavKit now

| Part | Where | State |
| --- | --- | --- |
| Reading packages into memory | `util/RpkgFile`, `Rpkg::read` | Used by NavKit |
| Scene meshes in memory, from ALOCs or PRIMs | `util/SceneGeometryAssembly`, `module/SceneMeshSource`, `model/SceneGeometry` | Used by NavKit |
| Draw Scene Mesh, Game ALOCs or Game PRIMs | `SceneMesh::setView`, `SceneMesh::updateViews` | Used by NavKit |
| Entities from templates | `util/TemplateResolver` | Prototype |
| Scene files from levels | `module/OfflineScene`, `tests/offline_scene_tool.cpp` | Prototype, not in the menus |

The prototype's tool is built with `-DBUILD_TESTING=ON -DNAVKIT_BUILD_OFFLINE_SCENE_TOOL=ON`:

```
NavKitOfflineScene <HM3 | KNT | HMA> <game folder> <TEMP hash of the level> <output.nav.json>
```

It writes meshes, pathfinding boxes, rooms and the boxes that extend or cut them, gates with the rooms of their sides, and
lights. It does not write materials, terrains, volumes, crowds or seed points.

## How a level is resolved

A level is an entity template (TEMP) with a blueprint (TBLU). Its sub-entities are made from other templates, from sets of
aspects (ASET), or from classes that the game implements (CPPT, named by its CBLU).

1. Read every template that the level is made of, a generation at a time, in parallel.
2. Instantiate them. An entity's children come first, then what its template says of them, so that the outer value wins.
3. Setting a property of a sub-entity follows its aliases. An alias whose target has no such property is passed over. A
   property without an alias goes to the entity itself: a template's root, or each aspect of a set.
4. Bricks (HITMAN 3 and First Light) are there once each, before what is made of them, which then overrides and deletes
   their entities.
5. An entity's place is its `m_mTransform` times that of its `m_eidParent`. A reference to a template means the entity
   that it exposes under that name, or its `ZSpatialEntity`.
6. `m_PrimitiveScale` scales a mesh's own geometry, not its children. Without it, 11 % of a HITMAN 3 level's navmesh areas
   had no collision within 50 cm in the test below, rather than 0.3 %.
7. An entity is reported under the outermost template it is the root of, or that exposes it as its `ZGeomEntity`, as
   NavKitSDKMod names it.

Property IDs are the CRC-32 of the property's name.

### Formats

Offsets are from the end of the 16-byte header. `TemplateResolver.cpp` has them all, in its three `Layout`s.

| | Absolution | HITMAN 3 | First Light |
| --- | --- | --- | --- |
| Pointers | 32-bit, from where they are | 64-bit, from the header's end | as HITMAN 3 |
| Entity reference | 12 bytes | 32 bytes | 40 bytes |
| TEMP sub-entity | 32 bytes | 112 bytes | 120 bytes |
| TBLU sub-entity | 64 bytes | 168 bytes | 176 bytes |
| Bricks, overrides, deletions | none | yes | yes |
| Entity ID | the blueprint's library and the index in it | 64-bit | 64-bit |

First Light's TEMPs and TBLUs also have their path near the start, which moves what follows. Its resource headers in the
packages are 20 bytes, not 24. A layout that doesn't fit is an error: list sizes must be whole numbers of records.

## How close it is

### Hitman: Absolution, against live scenes

| | Level 1 | Level 2 |
| --- | --- | --- |
| Meshes in the live scene | 8,828 | 2,902 |
| Found, by ID and name | 8,828 | 2,902 |
| Within 2 cm of the live one | 8,744 | 2,740 |
| Of those, same PRIM | 8,744 | 2,739 |
| Of those, same collision | 8,744 | 2,740 |
| Of those, same room | 8,744 | 2,740 |
| Of those, same rotation and scale | 8,686 | 2,586 |
| Of those, same visibility | 8,646 | 2,663 |
| Elsewhere, with collision | 3 | 7 |
| Only in the offline scene | 51 | 0 |
| Pathfinding boxes, all matching | 86 of 86 | 24 of 25 |

| Rooms, all fields matching | 36 of 36 | 10 of 10 |
| Gates, all fields matching, with the rooms of their sides | 137 of 137 | 13 of 13 |
| Room volumes, all fields matching | 75 of 75 | 6 of 6 |
| Lights found, by ID and name | 1,110 of 1,110 | 608 of 610 |
| Lights within 2 cm of the live one | 1,040 | 502 |

The lights elsewhere are those that characters, phones and the like carry. Of the others, some differ in power, range or
visibility, which flickering lights and scripts change as the level runs; colors and types are as in the level's
templates. The two that are missing light a character.

The meshes elsewhere are mostly characters, items they carry, and props that physics moved. The one box is
0.7 m from where it was live.

### HITMAN 3 and First Light, against the games' navmeshes

There was no live scene of an unmodified level of either to compare with. The games' own navmeshes are an independent
check: their areas must lie on collision. The figures are the share of areas whose centre has offline collision within
25 cm above or below it. Navmeshes are rasterized, so an exact fit is not expected. As a control, the same after moving
the navmesh up by 1 m.

| Navmesh | Areas | Within 25 cm | Moved up 1 m |
| --- | --- | --- | --- |
| HITMAN 3 `0095A61465474618` | 9,320 | 98.4 % | 0.4 % |
| HITMAN 3 `00ED1C611761DFA9` | 9,178 | 97.9 % | 0.9 % |
| First Light `011C29A1DFD3D5EC` | 1,890 | 99.9 % | 0.3 % |
| First Light `01F64BD716CFA38A` | 1,200 | 99.9 % | 0.0 % |
| First Light `015A77BDF41AC9EE` | 608 | 99.5 % | 0.0 % |
| First Light `01D3628CF2419BD4` | 55,760 | 81.3 % | 0.0 % |

The last is of a level whose ground is a terrain, which the prototype doesn't read. First Light's navmeshes are placed by
the `ZPathfinderConfiguration` that names them.

All of the gates of a level of each game have the rooms that they name, and all of those rooms are in the level. The
classes and properties of rooms, gates and lights have the same names as in Absolution.

This checks where collision is. It doesn't check names, PRIMs, lights or visibility, which want a live scene of each game.

## Speed

On an Apple silicon Mac, with the games on an external drive.

| | Time |
| --- | --- |
| Absolution level, 77,763 entities, including indexing the install | 1.3 s |
| HITMAN 3 mission, 1,485,521 entities in 8,647 templates | 1.6 s |
| First Light levels, 130,000 to 1,490,000 entities | 0.2 to 1.0 s |
| The HITMAN 3 mission from nothing to a scene file, scanning the packages included | 3.8 s |

How long loading the same level in the game and extracting it takes was not measured. Peak memory for the HITMAN 3
mission was 1.5 GB. Most of its entities have no mesh, and could be left out while instantiating.

### Scene meshes in memory

For Absolution level 1, against Blender with the same scene:

| | Blender | In memory |
| --- | --- | --- |
| ALOCs, 301,475 triangles | 25 s (instance), 40 s (copy) | 0.3 s; 0.5 s until drawn and in Recast |
| PRIMs with textures, 3.3 million triangles | not measured | 0.5 s, and 1 s for 199 textures |
| Saving that PRIM GLB, 103 MB | | 1.1 s |

The triangles are the same as Blender's, with the same winding and the same stairs and collision materials: all 301,475 of
Absolution level 1, also with the include box filter (272,030) and with copy builds. Of 5,333 HITMAN 3 ALOCs, the
differences are:

- **Boxes** no longer differ. `Glacier2Glb.py` made the top and three sides of box colliders face in, so Recast didn't take
  the tops for walkable. Now all sides face out, as in memory, so a navmesh of a rebuilt GLB can have ground on boxes that
  it didn't have before.
- **Capsules and spheres** have other triangles for the same shape.

In 139 of 689 PRIMs, Blender drops faces that repeat another's corners, such as the backs of leaves. In memory they stay.

GLBs built in memory have the color textures of their materials, but not the normal and specular maps that Blender's have.
Blender is still needed for .blend files, and for First Light scenes with terrain.

## navkit-rpkg-lib

Everything here is in C++, over two calls of the library: `scan_packages`, and `get_resource_info_json` for the package
that has the version of a resource that the game uses. If this moves to the library, or the library is to serve it better:

1. **Read into memory.** `extract_resources_from_rpkg` only writes files. A call that hands out a buffer, and one that
   frees it, would let NavKit drop `RpkgFile`.
2. **Winning package and references without JSON**, for many resources per call.
3. **References by index.** `get_all_referenced_hashes_by_hash_from_rpkg_files` goes through every resource of the game on
   each call, tens of milliseconds, where a lookup would do.

The C++ and Rust boundary itself costs little, as a call takes nanoseconds. What costs is what crosses it: JSON text, a
string per hash, and files on disk. Resolving in Rust and handing over flat arrays of finished meshes would be as fast as
the C++ prototype; making a call per entity or property would not.

`quickentity-rs` is LGPL-3.0-only, which would have to be weighed before linking it. It also does another thing: it
converts one template to an editable form, and doesn't resolve a whole level.

## What is left

1. **Everything else in a scene**: volumes, crowds, seed points and materials. Each is a class and some properties;
   Absolution's can be checked against live scenes.
2. **First Light's terrains**, which `TerrainData` reads once the scene names them.
3. **Live scenes of HITMAN 3 and First Light** to compare with, by ID, as for Absolution.
4. **Picking a level.** The bulk tool lists HITMAN 3's scenes. A mission is several bricks, and which of them are loaded
   depends on the contract, so users need a choice of mission rather than of file.
5. **The menu**: Extract Scene from Game Files, beside the live one, for the same `.nav.json`.

## Risks

- **Game updates** can change a layout. The checks above turn that into an error, not into a wrong scene.
- **Platform-specific properties** of HITMAN 3's templates are not applied. Nothing in the tests needed them.
- **What the level does as it starts** is not known offline: entities that scripts hide, move or spawn. Visibility differs
  for 1 to 3 % of Absolution's meshes for this reason.
- **Mods.** A live scene has what the user's mods changed. Offline, that is so only for mods that are deployed as packages.
