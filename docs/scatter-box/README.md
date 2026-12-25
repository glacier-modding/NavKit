# NavKit scatter boxes

A scatter box spreads a small mesh, such as tall grass, over the ground inside a box. The game draws it with its own
scatter system (`ZScatterContainerEntity`), and NavKit builds the `SCDA` resource that holds where each plant is.

## Adding one

1. Copy `navkit_scatter_box.entity.json` to a content folder of your Simple Mod Framework 3 mod. It is the template:
   `[assembly:/navkit/templates/navkit_scatter_box.template?/navkit_scatter_box.entitytemplate].pc_entitytype`.
2. Add an entity of that type to your scene. Its position is the middle of the box. Set:

   | Property | Meaning |
   |---|---|
   | `m_vSize` | Half of the box's size, in metres |
   | `m_vGlobalSize` | The box's whole size, twice `m_vSize`: the volume that shows in the editor |
   | `Primitive` | The PRIM to scatter |
   | `m_fDensity` | Plants per metre along each side, times two: 3.3 is 2.7 plants per square metre |
   | `m_fMinSize`, `m_fMaxSize` | The plants' scale, up to 5 |
   | `m_vBaseRotation`, `m_vRandomRotation` | The rotation in degrees, and up to how much is added to it |
   | `m_fSurfaceAdherence` | How far plants lean with the slope, from 0 (upright) to 1 |
   | `m_bBend`, `m_fBendContraint` | Whether plants bend away from characters, and how far in degrees. NavKit's maps show plants that bend 45 or more as tall grass |
   | `m_fCutoffDistance`, `m_fScaleBeginDistance` | Where plants disappear, and where they start to shrink |
   | `m_nRandomSeed` | Change it for another arrangement |

   Set `m_eidParent` to the room the box is in (such as `000_Outside`), with `"postInit": true`. Plants of a box that is in no
   room are not drawn. Leave `m_ScatterData` out for now.
3. Deploy the mod, start the mission and extract the scene and GLB with NavKit.
4. Choose **Build > Build SCDAs from Scene and GLB**. **Settings > Scda Settings** chooses which boxes are built, the
   steepest ground, and whether water is skipped. The log names each box's `m_ScatterData`, and the output folder's
   `scda` folder has the `.SCDA` and `.SCDA.metadata.json` files. The Bulk Generation Tool does steps 3 to 5 for missions with
   **SCDA** ticked, except for setting `m_ScatterData`.
5. Copy both files to the same content folder, set the box's `m_ScatterData` to the path in the log
   (`"type": "ZRuntimeResourceID"`, as in `example_sheep.entity.patch.json`), and deploy again.

Repeat steps 3 to 5 (without setting `m_ScatterData` again) after moving a box or changing its settings or the ground
below it. Nothing is placed on slopes steeper than 60 degrees and on water (by default), or where something lies over the ground inside
the box.

## The game's own scatter

When NavKit extracts a scene, each of the game's scatter containers that links to an SCDA is converted to NavKit
scatter data: nav.json marks it `"convertedFromScda": true` and keeps the materials it has in the game. **Build SCDAs
from Scene and GLB** (and the Bulk Generation Tool's **SCDA**) then rebuild its SCDA from those materials and the GLB,
under the game's own hash, so the rebuilt file replaces the official one and the container needs no change. The game
paints its scatter over only part of the box, so a rebuilt container only gets plants in the cells of its grid where
the official SCDA has one, which NavKit extracts from the game; it keeps the official SCDA when that can't be read, as
does a container without materials. **Settings > Scda Settings** can leave any of them out.

## Hiding in it

Scattered plants are only drawn. To let characters hide in them, add box volumes over them to a `ZAIAreaEntity`
(`m_aAreaVolumes`), and that area to the scene's `ZVegetationLVAContextEntity` (`m_Areas`).
