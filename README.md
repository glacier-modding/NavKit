# NavKit

_A tool to generate Navp and Airg files for Hitman: World of Assassination Scenes in the Glacier 2 Engine_

# How to Use

The [NavKit Guide](https://glaciermodding.org/docs/modding/hitman/guides/customcampaigns/using_navkit) is available on the [Glacier Modding Wiki](https://glaciermodding.org/) and provides more detailed step-by-step instructions on how to use NavKit.

You can run NavKit by opening `NavKit.exe`. To use the **Scene Extraction** feature, you will need ZHMModSDK and the [NavKitSDKMod](https://github.com/glacier-modding/NavKitSDKMod) mod installed. NavKitSDKMod also has builds for 007 First Light (ZKntSDK) and Hitman: Absolution (HitmanAbsolutionSDK), which extract their scenes the same way; NavKit builds the GLB of an Absolution scene from the PRIMs in the Absolution install set in NavKit Settings; it cannot build one from First Light's game files yet, so for First Light you need a GLB of the scene made another way. NavKit's reading of Absolution's PRIMs is adapted from [HitmanAbsolutionEditor](https://github.com/pavledev/HitmanAbsolutionEditor) by pavledev, which is licensed under the GNU General Public License v3.0. For the **Build Obj** and **Build Blend file** feature, you will also need to have Blender installed.

You will also need to install the latest Visual C++ Redistributable from https://learn.microsoft.com/en-us/cpp/windows/latest-supported-vc-redist?view=msvc-140. Make sure you get the X64 version.

Functions available are loading and saving Navp and Navp.json, loading Airg and Airg.json, loading and saving Obj, scene extraction, building Obj, building blend files, building Navp, and building Airg.

# Full generation of Navp and Airg (Scene Extraction, Navp generation, Airg generation)

1. Download the latest release of NavKit (https://github.com/glacier-modding/NavKit/releases/latest) and run the installer
1. Install the latest ZHMModSDK release from https://github.com/OrfeasZ/ZHMModSDK/releases/latest
1. Copy `NavKitSDKMod.dll` from the [NavKitSDKMod release](https://github.com/glacier-modding/NavKitSDKMod/releases) named in the NavKit release notes to the ZHMModSDK `mods` folder (for example `HITMAN 3\Retail\mods`) and enable `NavKitSDKMod` in the ZHMModSDK menu. Each NavKit version pins the NavKitSDKMod version it works with (`NAVKIT_SDK_MOD_VERSION` in `CMakeLists.txt`), and when an update needs a different one, the NavKit updater links to its release page
1. Install Blender (tested with 3.4, 4.1, 4.3 and 5.1 https://download.blender.org/release/)
1. Install the latest Visual C++ Redistributable from https://learn.microsoft.com/en-us/cpp/windows/latest-supported-vc-redist?view=msvc-140. Make sure you get the X64 version.
1. Start Hitman and enter a mission
1. Open NavKit
1. On the "Settings > NavKit" menu of NavKit, set your file paths:
   1. Hitman 3 directory (e.g., C:\Program Files (x86)\Steam\steamapps\common\HITMAN 3)
   1. Output directory (e.g., C:\NavKit\Output)
   1. Blender Executable (e.g. C:\Program Files\Blender Foundation\Blender 4.3\blender.exe, or `Blender.app` on macOS)
1. On the "Extract menu" of NavKit, click the "Extract scene from game and build all" button. It may take up to around 10 minutes depending on the complexity of the mission being extracted, and whether the alocs have already been extracted from the rpkg files.
1. When the GLB finishes generating, you can save it as a GLB file so you can load it later if you'd like by clicking "File > Save GLB" on the menu bar.
1. When the NAVP finishes generating, click on "File > Save Navmesh" on the menu bar
1. When the AIRG finishes generating, click on "File > Save Airg" on the menu bar

# Adding navp and airg to a new scene

1. Include the .navp and .airg files in the chunk folder for your brick
1. Choose an IOI string for it (for instance, [assembly:/_pro/scenes/missions/trapped/scene_wolverine_modified.navp].pc_navp)
1. In GlacierKit, search the original scene file for "navp" and it should take you to the Pathfinder Configuration (usually at Scene\Scenario\_[scene name]\Global\Pathfinder\PathfinderConfiguration
1. Copy the entity id (in this example screenshot it is 0f374e8c1e033807) and put it somewhere easily accessible
1. Open your new brick file in GlacierKit in the Editor
1. In the Property overrides for your new brick, add this to add the navp:

```
    {
        "entities": [
            {
                "ref": "[pathfinder entity id]",
                "externalScene": "[original scene file]"
            }
        ],
        "properties": {
                "m_NavpowerResourceID": {
                    "type": "ZRuntimeResourceID",
                    "value": {
                        "resource": "[new navp ioi string]",
                        "flag": "5F"
                    }
                }
        }
    }
```

7. Where [pathfinder entity id] is the id you copied earlier for the pathfinder, [original scene file] is the ioi string of the original scene (e.g. [assembly:/_pro/scenes/missions/snug/mission_vanilla.brick].pc_entitytype), and [new navp ioi string] is your new ioi string for the navp.
1. In GlacierKit, search the original scene file for "airg" and it should take you to the Pathfinder Configuration (usually at Scene\Scenario\_[scene name]\Global\Pathfinder\ReasoningGridConfig
1. Copy the entity id (in the other example screenshot it is 6c6e6c3217bf058e) and put it somewhere easily accessible
1. In the Property overrides for your new brick, add this to add the airg:

```
    {
        "entities": [
            {
                "ref": "[reasoning grid entity id]",
                "externalScene": "[original scene file]"
            }
        ],
        "properties": {
                "m_pGrid": {
                    "type": "ZRuntimeResourceID",
                    "value": {
                        "resource": "[new airg ioi string]",
                        "flag": "5F"
                    }
                }
        }
    }
```

11. Where [reasoning grid entity id] is the id you copied earlier for the pathfinder, [original scene file] is the ioi string of the original scene (e.g. [assembly:/_pro/scenes/missions/snug/mission_vanilla.brick].pc_entitytype), and [new airg ioi string] is your new ioi string for the navp.
1. Save your brick file
1. In GlacierKit, under the Text Tools, paste your navp ioi string into the Hash Calculator
1. Copy the Hex value, and rename your navp to [hex value].navp Where [hex value] is the Hex value you calculated
1. Paste your airg ioi string into the Hash Calculator
1. Copy the Hex value, and rename your airg to [hex value].airg Where [hex value] is the Hex value you calculated
1. Deploy the mod

# Generating files for many missions (NavKit Bulk Generation Tool)

The installer also includes the NavKit Bulk Generation Tool (`NavKitBulkGenerationTool.exe`, in the Start menu as "NavKit Bulk Generation Tool"). It generates NAVP, AIRG, CRMD, GFXF, SCDA and VOXL files for a queue of vanilla or brand-new missions without any manual steps, and can deploy them with Simple Mod Framework (SMF) and check the result. It uses the Hitman and Blender paths set in NavKit's settings, and needs ZHMModSDK with NavKitSDKMod installed, like scene extraction in NavKit; GFXF also needs Java, which FFDec runs on. While the queue runs, the tool launches and closes HITMAN itself, so don't play the game or run a second copy of the tool at the same time. Its **Help > Help Contents** describes each step.

1. In **Settings > Bulk Tool Settings**, choose the **Game files output directory**. Files are written as `<game files output directory>\<chunk>\<mission>\<hash>.<type>`, under the official resource hashes, which a mod's `content` folder can hold. Before a mission starts, its old folders are removed, and a mission that fails is left with none, so it keeps its official files.
1. Tick the **File types** to write. **CRMD** builds a crowd map for each of the scene's crowds and writes it over the official crowd map it matches. **GFXF** builds the mission's map from the scene, NAVP and GLB, like NavKit's Build GFX from Scene, Navp and GLB, and replaces the scene's own map (`<location>\maps\<scene>`); a scene without one gets no GFXF, and if rendering the map fails, the mission keeps its official map. The map has the style of the official one (see GFXF Settings, Map Style), or NavKit's defaults for missions without a style. Tall grass, and a map background defined by map markers (Paris), need a scene extracted with the latest NavKitSDKMod. **SCDA** builds the scatter data, such as tall grass, of the scene's own scatter containers, which replaces their official SCDAs and has plants only where those have them, and of the [NavKit scatter boxes](docs/scatter-box/README.md) that a deployed mod adds to the scene, like NavKit's Build SCDAs from Scene and GLB; it is off by default. **VOXL** builds the voxel space of each of the scene's voxel space boxes, which flying agents such as drones find their way through, from the GLB, like NavKit's Build Voxls from Scene and GLB, and writes it over the official VOXL. A voxel space that a deployed mod adds gets a new VOXL, named after the scene and the entity as the game names its own (the box "Underground" of `scene_greentini.entity` has `[assembly:/_pro/scenes/missions/opulent/scene_greentini_underground.voxelspace].pc_voxl`), with a `.metadata.json` for SMF; the log names the m_pVoxelDataResource it needs. A scene without voxel spaces gets none.
1. The first time the tool opens, it scans the game's RPKG files for every mission scene that uses a NAVP or AIRG and lists them in the **Mission Selector** (and later the **Queue**) by scene IOI path, such as `assembly:/_pro/scenes/missions/skunk/scene_skunk.entity`. It saves the list in `NavKitBulkGenerationMissions.json` beside the tool and loads it after that; press **Scan RPKG files for missions** to scan again, for example after a game update. Select missions (Ctrl and Shift select several) and press **Add to Queue >**, or double-click a mission. **Remove from Queue <** takes them out again. **Move Up** and **Move Down** change the order of the selected queued missions. **Select All** and **Deselect All** act on the list you last clicked.

   For a brand-new mission, such as one a mod adds, deploy the mod, then press **Add New Mission...** and give its scene path. It stays listed, marked "(new mission)", until you select it and press Delete. Its files go in its scene's chunk; if the scene references no NAVP or AIRG, NavKit makes new ones named after the scene (`[<scene>.navp].pc_navp` and `[<scene>_scene.airg].pc_airg`), writes the `.metadata.json` that SMF needs for them (`.meta.json` for SMF 2), and logs which property to point at each.
1. Press **Start**. For each mission in the queue, the tool removes it from the queue and sets `auto_load_scene` in HITMAN's `Retail\mods.ini` to the scene, putting your own setting back afterwards. It launches HITMAN and checks once a second until the mission is running, logging every 5 seconds while it waits, and makes sure HITMAN loaded that mission and not another scene. Then it extracts the scene, closes the game, builds the GLB with Blender, builds the NAVP, AIRG and a CRMD for each crowd, and saves the selected file types. If launching or extracting fails, the mission is tried once more in a new game, which waits 120 seconds before asking for the scene. **Pause** stops after the mission in progress; **Start** continues the queue. The window can't be closed while a mission or a scan is running.
1. When the queue is finished and the game files output directory is an SMF mod's `content` folder (`<SMF folder>\Mods\<mod>\content`), the tool deploys and checks the files. Pausing doesn't deploy; the files from every mission since the last deploy are deployed when the queue is finished.
   - **Deploy with SMF v3** in **Settings > Bulk Tool Settings** is for mods of [Simple Mod Framework 3](https://github.com/hitman-rs/simple-mod-framework), and is on when the tool finds SMF 3 in the HITMAN folder. The output directory must then be a content folder (listed in the mod's `manifest.json`) in `<SMF v3 folder>\Mods\<mod>`, and the chunk folders are named after the game's partitions (`super`, `sheep`).
   - If that mod is not enabled in SMF, the tool enables it first, as SMF does: it adds the mod's ID from its `manifest.json` last in the `deployOrder` of SMF's `config.json`.
   - It closes HITMAN and runs SMF's `deploy` command, which deploys every enabled mod. An error in SMF's `Deploy.log`, such as a game version it doesn't know, fails the deployment.
   - For a mod of SMF 2, untick **Deploy with SMF v3**. The tool then adds the mod to the `loadOrder` of `Simple Mod Framework\config.json`, with the options its manifest turns on by default, and runs SMF 2's `Deploy.exe`.
   - It reads the deployed RPKG files and checks that the game will load each generated file. A mission whose file was replaced, for example by a mod later in SMF's load order, fails. When two missions share a file, one of them is deployed and the other gets a warning.

   When the directory is not an SMF mod's `content` folder, the files are only written.

A variant scene, such as an escalation, also uses its base mission's NAVP, AIRG or crowd maps; the tool leaves those files to the base mission and only writes the variant's own. A scene without a pathfinding include box is built over its own geometry.

The **Log level** sets how much the log shows: **Basic** lists the operations for each mission and their results, **Full** adds everything NavKit normally logs, and **Debug** adds NavKit's debug messages and slows the run down. Warnings (orange) mean a mission was written with something left out; errors (red) mean it failed. The log is also saved in `NavKitBulkGeneration.log` beside the tool, with every step at any log level; it starts again each time the tool opens. Each run works in `%TEMP%\NavKitBulkGeneration\run-<number>`; a mission's work folder is deleted when it succeeds and kept when it fails, and the log names it.

Tick **Keep .nav.json, .glb, .gfx and .blend source files** to also save each mission's scene, geometry, map and Blender file to `<source files directory>\<mission>`. The .gfx is the map before it is packed into the GFXF, and is kept when the map is built. Building the .blend adds a second Blender run per mission, and if it fails the other files are still kept, with Blender's log beside them. The **Source files directory** defaults to a `navkit-source` folder beside the game files output directory and cannot be inside it.

Tick **Save a project for each mission** to also save `<mission>.nvproj.json` there, a NavKit project that opens the mission's kept scene and geometry and the files generated for it. It keeps the source files too.

The output directories, file types, the Keep source files option, the log level and the new missions are saved in `NavKitBulkGeneration.ini` beside the tool. **File > Exit** closes the tool, **Settings > NavKit Settings** changes the paths it shares with NavKit, **Settings > Bulk Tool Settings** sets the output directories, **Tools > Fill Downloaded Mods** makes the models, textures and collision that HITMAN 3 mods of 007 First Light and Hitman: Absolution levels were shared without, from the mods' NavKit scenes (`.nav.json`) and your own copy of those games, **Tools > Open NavKit** starts NavKit, and the **Help** menu has Help Contents and About. NavKit's **Tools > Open Bulk Generation Tool** opens this tool.

The tool can also run unattended: `NavKitBulkGenerationTool.exe --output <game files folder> [--source-output <source files folder>] --queue <scene path or part of one>... [--keep-scene-files] [--save-projects] --start --close-when-done`. Without `--source-output`, the source files go in `navkit-source` beside the `--output` folder. Missions are queued in the order of the `--queue` arguments; a whole scene path queues just that scene, and part of one queues every scene whose path contains it. A whole scene path that no listed mission matches is queued as a new mission. `--fill-mod <scene .nav.json> <mod folder>` fills in a downloaded mod instead.

# How NavKit generates Navp and Airg files

NavKit performs the following series of steps to be able to generate Navp files.

1. Connect to the NavKitSDKMod server of the running Hitman game (`ws://localhost:62858`), and send it the `sendNavKitScene` message: the mod rebuilds the entity tree, finds the scene's ZGeomEntities, PFBox entities, PFSeedPoint entities and the other entities NavKit uses, and sends their data back to NavKit, where they are saved to `output.nav.json` in the specified output folder.
1. Extract all the necessary Aloc or Prim files from the rpkg files to the `aloc` or `prim` folder of the specified output folder using navkit-rpkg-lib (A rust library included in the installer). The heights of 007 First Light's terrains, which are no meshes, go to the `terrain` folder, and its textures to the `knt-textures` folder.
1. Open the Blender CLI and run the `Glacier2Glb.py` script to generate a GLB by importing the ALOC or PRIM files, copying and transforming them as specified by the game, then save it to `output.glb` and/or `output.blend` in the specified output folder. The GLB references its texture files, written beside it, by absolute path instead of embedding them, so textures are shared rather than duplicated.
1. Load `output.glb` from the specified output folder or another GLB file.
1. At this point, the build Navp section of the menu will be available. You can customize the parameters with "Settings > Recast Settings" on the menu bar, then press "Build > Build Navmesh" on the menu bar to call Recast to generate the Navmesh. Then you can save the Navmesh as a Navp or Navp.json file by pressing the Save Navp button.
1. At this point, the build Airg section of the menu will be available, and you can customize the parameters, then press build to generate the Airg.

# Disclaimer

_NavKit is still a work in progress, and there may be glitches or issues with Obj, Blend, Navp, or Airg generation in the current version. If you encounter any problems while running NavKit, please create an issue on this GitHub repo._

# Future enhancements

- Faster Scene generation
- More planned features are on the Issues tab

# 🛠️ Building instructions on Windows (CLion or Visual Studio)

1. Clone this repository with the `--recurse-submodules` option
1. Open in Visual Studio or CLion
1. Cmake should load
1. Load presets
1. Run x64-debug or x64-release preset.

# 🧪 Manually running the integration test

`NavKitIntegrationTests` is an opt-in end-to-end test and is not registered with CTest, so it does not run in the release test gate. It connects to the live NavKitSDKMod socket in HITMAN, scans and extracts ALOC resources from the installed RPKG files with `navkit-rpkg-lib`, invokes the repository's `Glacier2Glb.py` script using Blender to create a separate GLB, then builds and validates a NAVP and AIRG.
The test logs each NavKitSDKMod socket open, scene request, and close call. On Windows it also attempts to widen a real console window to 240 columns to reduce line wrapping.

Before running it:

1. Configure and build the opt-in target from the repository root:
   ```powershell
   cmake --preset x64-debug-integration
   cmake --build --preset x64-debug-integration --target NavKitIntegrationTests
   ```
1. Install ZHMModSDK and NavKitSDKMod into a supported HITMAN installation containing its `Retail` and `Runtime` directories and RPKG files. The test sets `Retail\mods.ini` `[sdk]` `auto_load_scene` to the HITMAN intro mission entity, launches HITMAN through Steam, then retries the NavKitSDKMod socket connection and scene extraction every 5 seconds within one 2-minute timeout. It continues extracting while the mission has no mesh entities, allowing time for the map to finish loading. Once the scene is extracted and the NavKitSDKMod socket is closed, the test requests a normal close of HITMAN and waits up to 30 seconds for it to exit. The `mods.ini` change is retained after the test.
1. Install Blender and note the path to `blender.exe`.

The executable reads `hitman`, `blender`, and `output` from the `[NavKit]` section in the repository's default `src\resource\NavKit.ini`. If a `NavKit.ini` is present beside `NavKitIntegrationTests.exe`, its values override the default INI values. Command-line arguments override those settings positionally. `--gameversion` defaults to `steam`; the test launches the registered Steam client with `-applaunch 1659040` rather than starting `HITMAN3.exe` directly. It preserves the current environment and sets `SteamGameId`, `SteamAppId`, and `SteamOverlayGameId` to `1659040`. Steam is currently the only supported game version. `--interactivemode` defaults to `false`, so the executable exits immediately after displaying the result. Set it to `true` to wait at “Press any key to close”. To use the configured defaults, run this from the repository root:

```powershell
.\build\x64-debug-integration\tests\Debug\NavKitIntegrationTests.exe --gameversion steam
```

To keep the results visible until a key is pressed:

```powershell
.\build\x64-debug-integration\tests\Debug\NavKitIntegrationTests.exe --gameversion steam --interactivemode true
```

To override all three paths at the command line:

```powershell
.\build\x64-debug-integration\tests\Debug\NavKitIntegrationTests.exe "C:\Program Files (x86)\Steam\steamapps\common\HITMAN 3" "C:\Program Files\Blender Foundation\Blender 4.3\blender.exe" "C:\NavKit\IntegrationOutput" --gameversion steam
```

The test keeps each run's extracted scene, assets, GLB, NAVP, and AIRG in a uniquely named `integration-*` directory under the output directory. A nonzero exit code or `[fail]` message indicates that a stage failed.

# 🎮 Regenerating the NavKit Demo Mod

The `generate-demo-mod` target regenerates the [NavKit Demo Mod](https://github.com/dbierek/NavKitDemoMod), a mod of Simple Mod Framework (SMF) 2 that replaces vanilla missions' NAVP, AIRG and CRMD files with NavKit-generated ones for smoke testing. It builds `NavKitDemoModGenerator` and runs it. For each mission in the mod's `navkit-demo-missions.json`, the generator:

1. Walks the scene's entity templates with `navkit-rpkg-lib` to find its official NAVP, AIRG and CRMD hashes and the chunk that holds them.
2. Launches HITMAN on the scene (using the same steps as the integration test) and extracts it, then closes the game.
3. Builds the GLB, NAVP and AIRG, and a CRMD for each crowd in the scene. Each CRMD replaces the official CRMD of the template that holds the crowd.
4. Writes the files to `content/<chunk>/<mission>/<hash>.<type>` in the mod and records them in `navkit-demo-mod.generated.json`.

Then it enables the mod in SMF's `config.json` if it is not enabled, runs SMF's `Deploy.exe`, checks that the deployed RPKGs hold the generated files, and loads each mission in game with the deployed mod as a smoke test. A mission that fails keeps its official files, and the target reports failure.

```powershell
cmake --preset x64-release-demo-mod
cmake --build --preset generate-demo-mod
```

The Hitman and Blender paths come from `NavKit.ini`, the same as for the integration test. Work files go to `build/x64-release-demo-mod/tests/demo-mod-work` unless you pass `--output`. By default the mod is `<Hitman folder>\Simple Mod Framework\Mods\NavKitDemoMod`; set `NAVKIT_DEMO_MOD_DIR` to use another folder. Set `NAVKIT_DEMO_MOD_ARGS` to pass more arguments, for example `--mission;Arrival` to regenerate one mission. Run `NavKitDemoModGenerator.exe --help` for all options. `--dryrun true` only lists each mission's official resources.

# 🛠️ Pre-commit Hooks

This repository uses local pre-commit hooks located in the `scripts/` directory. To activate them, run the following command in your terminal from the project root:

```bat
git config core.hooksPath scripts
```

Once run, Git will automatically execute the `scripts/pre-commit` script every time you make a local commit.

# 🛠️ MSI Building instructions

You shouldn't need to build the MSI yourself, but here are the instructions:

1. Install WiX 6.0 and add its bin/x64 folder to your PATH
1. Run the installer target. For CLion there is an included run configuration that should automatically be added called Build MSI that runs this command:  
   `cmake --build . --target installer --config Release`  
   in this working directory:  
   `build\x64-release`

To try NavKit against a local navkit-rpkg-lib change, build it with `cargo build` and `cargo build --release` and configure NavKit with `-DNAVKIT_RPKG_LIB_LOCAL_DIR=<navkit-rpkg-lib checkout>`.

# 🛠️ Building instructions (Rider)

See [Rider Instructions](docs/rider_instructions.md)

# Building on macOS

Configure and build with `cmake --preset macos-release` and `cmake --build --preset macos-release`. To stage the app bundle, run `cmake --install build/macos-release --prefix "$PWD/build/macos-stage"`; the resulting `NavKit.app` is in `build/macos-stage`.

The macOS build links the native `navkit-rpkg-lib` library for RPKG scene and resource extraction. AIRG files are read and written directly by NavKit. Scene extraction also requires a compatible HITMAN installation with ZHMModSDK and NavKitSDKMod on the Mac. For Blender mesh generation, choose `Blender.app` as the Blender executable in NavKit settings.

Tagged releases are packaged as a universal DMG with an Applications shortcut for drag-and-drop installation. NavKit checks for updates on startup and can download and install a newer release automatically. These CI-built app bundles are not code-signed or notarized, so macOS may ask users to approve opening them.

# Building on Linux

## With Nix

`flake.nix` provides a dev shell with every build dependency and bootstraps vcpkg on first entry.:

```sh
nix develop
cmake --preset linux-debug
cmake --build --preset linux-debug
nix develop --command ./build/linux-debug/src/NavKit
```

## Building the AppImage

Download [linuxdeploy](https://github.com/linuxdeploy/linuxdeploy/releases/tag/continuous), make it executable, and either put it on your `PATH` or point `LINUXDEPLOY_DIR` at its folder. Then:

```sh
cmake --preset linux-release -D BUILD_INSTALLER=ON
cmake --build build/linux-release --target installer
```

# Credits

2kpr
Anthony Fuller
Atampy26
Dafitius
Dog
Dribbleondo
Invalid
IOI
Jojje
Kercyx
Kevin Rudd
LaNombre
xiuliu⅃
Luka
Lyssa
Mark2580
NoFate
Notex
Pavle
Piepieonline
Rdil
Recast team
Someone Else
Voodoo Hillbilly
And everyone at the [Glacier 2 discord](https://discord.gg/86c3DP3WR)!
