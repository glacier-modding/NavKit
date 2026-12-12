#include "../include/NavKit/util/GfxMapAlignment.h"
#include "../include/NavKit/util/GfxMapLayerSwf.h"
#include "../include/NavKit/util/GfxMapStyle.h"
#include "../include/NavKit/util/GfxMapSvg.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <fstream>
#include <iterator>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <glm/geometric.hpp>
#include <pugixml.hpp>

namespace {
    void check(const bool condition, const std::string_view message) {
        if (!condition) {
            throw std::runtime_error(std::string(message));
        }
    }

    // A cut-down map GFX template in FFDec's XML format, laid out like polarbear005.gfx: two frameless map-layer
    // sprites bound to "_Pkg.SLICE_NN_ZMapView" classes, each defined in its own ABC script.
    const std::string templateXml = R"xml(
<swf gfx="true" frameCount="1" hasEndTag="true">
  <tags>
    <item type="ExporterInfo" swfName="_Pkg"/>
    <item type="FileAttributesTag" actionScript3="true"/>
    <item type="FrameLabelTag" name="_Pkg_Main"/>
    <item type="DefineShape3Tag" shapeId="42">
      <shapeBounds Xmin="7600" Ymin="7600" Xmax="10400" Ymax="10400" nbits="15"/>
    </item>
    <item type="DefineSpriteTag" spriteId="43" frameCount="0">
      <subTags>
        <item type="PlaceObject2Tag" characterId="42" depth="1">
          <matrix scaleX="1.0" scaleY="1.0" translateX="160" translateY="320"/>
        </item>
      </subTags>
    </item>
    <item type="DefineShape3Tag" shapeId="44">
      <shapeBounds Xmin="7600" Ymin="7600" Xmax="10400" Ymax="10400" nbits="15"/>
    </item>
    <item type="DefineSpriteTag" spriteId="45" frameCount="0">
      <subTags>
        <item type="PlaceObject2Tag" characterId="44" depth="1">
          <matrix scaleX="1.0" scaleY="1.0" translateX="0" translateY="0"/>
        </item>
      </subTags>
    </item>
    <item type="ExportAssetsTag">
      <tags><item>45</item><item>43</item></tags>
      <names><item>_Pkg.SLICE_01_ZMapView</item><item>_Pkg.SLICE_00_ZMapView</item></names>
    </item>
    <item type="DoABC2Tag" flags="1" name="frame1">
      <abc type="ABC">
        <constants type="AVM2ConstantPool">
          <constant_string>
            <item isNull="true"/>
            <item/>
            <item>_Pkg</item>
            <item>_Pkg_Main</item>
            <item>SLICE_00</item>
            <item>SLICE_00_ZMapView</item>
            <item>SLICE_01</item>
            <item>SLICE_01_ZMapView</item>
            <item>_Pkg:SLICE_00</item>
            <item>SLICE_00 setLayer layer and total </item>
          </constant_string>
          <constant_namespace>
            <item isNull="true"/>
            <item type="Namespace" kind="22" name_index="1"/>
            <item type="Namespace" kind="22" name_index="2"/>
          </constant_namespace>
          <constant_multiname>
            <item isNull="true"/>
            <item type="Multiname" kind="7" name_index="3" namespace_index="1"/>
            <item type="Multiname" kind="7" name_index="4" namespace_index="2"/>
            <item type="Multiname" kind="7" name_index="5" namespace_index="2"/>
            <item type="Multiname" kind="7" name_index="6" namespace_index="2"/>
            <item type="Multiname" kind="7" name_index="7" namespace_index="2"/>
          </constant_multiname>
        </constants>
        <script_info>
          <item type="ScriptInfo" init_index="0"><traits><traits>
            <item type="TraitClass" class_info="0" name_index="1"/>
          </traits></traits></item>
          <item type="ScriptInfo" init_index="1"><traits><traits>
            <item type="TraitClass" class_info="1" name_index="4"/>
          </traits></traits></item>
          <item type="ScriptInfo" init_index="2"><traits><traits>
            <item type="TraitClass" class_info="2" name_index="2"/>
          </traits></traits></item>
          <item type="ScriptInfo" init_index="3"><traits><traits>
            <item type="TraitClass" class_info="3" name_index="5"/>
          </traits></traits></item>
          <item type="ScriptInfo" init_index="4"><traits><traits>
            <item type="TraitClass" class_info="4" name_index="3"/>
          </traits></traits></item>
        </script_info>
      </abc>
    </item>
    <item type="SymbolClassTag">
      <tags><item>43</item><item>45</item><item>0</item></tags>
      <names><item>_Pkg.SLICE_00_ZMapView</item><item>_Pkg.SLICE_01_ZMapView</item><item>_Pkg_Main</item></names>
    </item>
    <item type="ShowFrameTag"/>
  </tags>
</swf>)xml";

    std::string generate(const size_t layerCount) {
        return GfxMapLayerSwf::createMapLayerSwfXml(templateXml, layerCount, 900.0, 900.0);
    }

    pugi::xml_document parse(const std::string& xml) {
        pugi::xml_document document;
        check(static_cast<bool>(document.load_string(xml.c_str())), "generated map-layer XML is invalid");
        return document;
    }

    std::vector<std::pair<unsigned int, std::string>> namePairs(const pugi::xml_node& tag) {
        std::vector<std::pair<unsigned int, std::string>> pairs;
        for (auto id = tag.child("tags").child("item"), name = tag.child("names").child("item"); id && name;
            id = id.next_sibling("item"), name = name.next_sibling("item")) {
            pairs.emplace_back(id.text().as_uint(), name.text().as_string());
        }
        return pairs;
    }

    void testFiveMapLayers() {
        const std::string xml = generate(5);
        pugi::xml_document document = parse(xml);
        const pugi::xml_node tags = document.child("swf").child("tags");
        size_t shapeCount = 0;
        size_t spriteCount = 0;
        size_t abcCount = 0;
        std::set<std::string> clonedClasses;
        pugi::xml_node exportAssets;
        pugi::xml_node symbolClass;
        pugi::xml_node fileAttributes;
        unsigned int previousCharacterId = 0;
        for (pugi::xml_node item : tags.children("item")) {
            const std::string_view type = item.attribute("type").as_string();
            if (type == "DefineShape3Tag") {
                ++shapeCount;
                const unsigned int shapeId = item.attribute("shapeId").as_uint();
                check(shapeId == previousCharacterId + 1, "map-layer shapes must directly precede their sprite");
                previousCharacterId = shapeId;
            } else if (type == "DefineSpriteTag") {
                const size_t layer = spriteCount++;
                const unsigned int spriteId = item.attribute("spriteId").as_uint();
                check(spriteId == GfxMapLayerSwf::spriteId(layer) && spriteId == previousCharacterId + 1,
                    "map-layer sprite IDs must follow their shapes");
                previousCharacterId = spriteId;
                check(item.attribute("frameCount").as_uint(1) == 0,
                    "map-layer sprites must be frameless like the game's map layers");
                size_t placements = 0;
                for (pugi::xml_node subTag : item.child("subTags").children("item")) {
                    check(std::string_view(subTag.attribute("type").as_string()) == "PlaceObject2Tag",
                        "map-layer sprites must only place shapes, with no ShowFrame");
                    const unsigned int expectedShape = placements == 0 ? GfxMapLayerSwf::backgroundShapeId(layer)
                                                                       : GfxMapLayerSwf::layerShapeId(layer);
                    check(subTag.attribute("characterId").as_uint() == expectedShape,
                        "map-layer sprite does not place its own background and map shapes");
                    check(subTag.attribute("depth").as_uint() == ++placements, "map-layer placements have bad depths");
                    const pugi::xml_node matrix = subTag.child("matrix");
                    check(matrix.attribute("scaleX").as_double() == 1.0 &&
                            matrix.attribute("scaleY").as_double() == 1.0 &&
                            matrix.attribute("translateX").as_int() == 0 &&
                            matrix.attribute("translateY").as_int() == 0,
                        "map-layer shapes must be placed with an identity matrix");
                }
                check(placements == 2, "each map-layer sprite must place a background and a map shape");
            } else if (type == "DoABC2Tag") {
                ++abcCount;
                if (abcCount > 1) {
                    std::string strings;
                    for (pugi::xml_node string :
                        item.child("abc").child("constants").child("constant_string").children("item")) {
                        strings += string.text().as_string();
                        strings += '\n';
                    }
                    check(strings.find("SLICE_00") == std::string::npos, "a cloned slice ABC still names SLICE_00");
                    size_t scripts = 0;
                    for ([[maybe_unused]] pugi::xml_node script :
                        item.child("abc").child("script_info").children("item")) {
                        ++scripts;
                    }
                    check(scripts == 2, "a cloned slice ABC must only define its slice and map-view classes");
                    for (size_t layer = 2; layer < 5; ++layer) {
                        const std::string slice = GfxMapLayerSwf::sliceName(layer);
                        if (strings.find(slice + " setLayer") != std::string::npos) {
                            clonedClasses.insert(slice);
                        }
                    }
                }
            } else if (type == "ExportAssetsTag") {
                exportAssets = item;
            } else if (type == "SymbolClassTag") {
                symbolClass = item;
            } else if (type == "FileAttributesTag") {
                fileAttributes = item;
            }
        }
        check(shapeCount == 10 && spriteCount == 5, "five map layers must create five sprites with two shapes each");
        check(abcCount == 4 && clonedClasses.size() == 3,
            "layers beyond the template's slices must get their own ActionScript classes");
        check(fileAttributes && fileAttributes.attribute("actionScript3").as_bool(),
            "the generated GFX must keep the template's ActionScript 3 classes");
        const auto exports = namePairs(exportAssets);
        const auto symbols = namePairs(symbolClass);
        check(exports.size() == 5 && symbols.size() == 6, "every map layer must be exported and bound to a class");
        for (size_t layer = 0; layer < 5; ++layer) {
            const std::string expected = "_Pkg." + GfxMapLayerSwf::sliceName(layer) + "_ZMapView";
            check(exports[layer] == std::make_pair(GfxMapLayerSwf::spriteId(layer), expected),
                "a map layer is not exported under its class name");
            check(symbols[layer] == std::make_pair(GfxMapLayerSwf::spriteId(layer), expected),
                "a map layer is not bound to its class");
        }
        check(symbols.back() == std::make_pair(0u, std::string("_Pkg_Main")),
            "the document class must stay bound to the main timeline");
        const std::string error = GfxMapLayerSwf::validateMapLayerSwfXml(xml, 5);
        check(error.empty(), "the generated GFX shell must validate: " + error);
    }

    void testFewerMapLayers() {
        const std::string xml = generate(1);
        pugi::xml_document document = parse(xml);
        size_t spriteCount = 0;
        size_t abcCount = 0;
        for (pugi::xml_node item : document.child("swf").child("tags").children("item")) {
            spriteCount += std::string_view(item.attribute("type").as_string()) == "DefineSpriteTag";
            abcCount += std::string_view(item.attribute("type").as_string()) == "DoABC2Tag";
        }
        check(spriteCount == 1, "one map layer must create exactly one sprite");
        check(abcCount == 1, "layers covered by the template's classes must not add ActionScript");
        check(GfxMapLayerSwf::validateMapLayerSwfXml(xml, 1).empty(), "a one-layer GFX shell must validate");
        check(!GfxMapLayerSwf::validateMapLayerSwfXml(xml, 2).empty(), "validation must check the layer count");
    }

    void testValidationRejectsOtherFormats() {
        const auto replaceOnce = [](std::string text, const std::string_view from, const std::string_view to) {
            const size_t position = text.find(from);
            check(position != std::string::npos, "test fixture text not found");
            return text.replace(position, from.size(), to);
        };
        const std::string valid = generate(2);
        check(!GfxMapLayerSwf::validateMapLayerSwfXml(
                  replaceOnce(valid, R"(spriteId="6" frameCount="0")", R"(spriteId="6" frameCount="1")"), 2)
                  .empty(),
            "a map layer with its own frame must be rejected");
        check(!GfxMapLayerSwf::validateMapLayerSwfXml(
                  replaceOnce(valid, R"(actionScript3="true")", R"(actionScript3="false")"), 2)
                  .empty(),
            "a GFX without ActionScript 3 must be rejected");
        check(!GfxMapLayerSwf::validateMapLayerSwfXml(
                  replaceOnce(valid, "<item>_Pkg_Main</item>", "<item>Other</item>"), 2)
                  .empty(),
            "a GFX whose document class is not defined must be rejected");
        check(!GfxMapLayerSwf::validateMapLayerSwfXml(replaceOnce(valid, R"(scaleX="1.0")", R"(scaleX="0.5")"), 2)
                  .empty(),
            "a scaled map-layer placement must be rejected");
    }

    void testBackgroundMapSpaceNames() {
        check(GfxMapLayerSwf::isBackgroundMapSpaceName("Map Background"), "background configs must be detected");
        check(GfxMapLayerSwf::isBackgroundMapSpaceName("BACKGROUND_volume"), "detection must ignore case");
        check(!GfxMapLayerSwf::isBackgroundMapSpaceName("Level 01"), "layer configs are not backgrounds");
        check(GfxMapLayerSwf::isBackgroundMapSpaceName("MapSpaceConfig_SAT"), "satellite configs are backgrounds");
        check(GfxMapLayerSwf::isBackgroundMapSpaceName("SAT"), "a config named SAT is a background");
        check(!GfxMapLayerSwf::isBackgroundMapSpaceName("MapSpaceConfig_SATURN"), "SAT must end the name");
        check(!GfxMapLayerSwf::isBackgroundMapSpaceName("MapSpaceConfig_S0"), "slice configs are not backgrounds");
        check(GfxMapLayerSwf::sliceName(3) == "SLICE_03" && GfxMapLayerSwf::sliceName(12) == "SLICE_12",
            "slice names use two-digit layer numbers");
    }

    void testMaterials() {
        using namespace std::string_view_literals;
        check(GfxMapLayerSwf::materialName("\0\x01\0\0blend_dunegrass_sandbeach_pebbles.mi\0\0BANE"sv) ==
                "blend_dunegrass_sandbeach_pebbles.mi",
            "a MATI's name ends in .mi");
        check(GfxMapLayerSwf::materialName("\0\0"sv).empty() && GfxMapLayerSwf::materialName(""sv).empty() &&
                GfxMapLayerSwf::materialName("\0.mi\0"sv).empty(),
            "a MATI without a name has none");
        check(GfxMapLayerSwf::isSurfaceMaterial("wetbeach_a.mi", "sand, WetBeach"), "an extra material is no surface");
        check(!GfxMapLayerSwf::isSurfaceMaterial("wetbeach_a.mi", "sand, "), "an unnamed material is a surface");
        check(!GfxMapLayerSwf::isLandMaterial("mountain_a.mi"), "a mountain is land");
        check(GfxMapLayerSwf::isLandMaterial("mountain_a.mi", true), "a mountain that is shown is no land");
        check(GfxMapLayerSwf::isSurfaceMaterial("blend_dunegrass_sandbeach_pebbles.mi") &&
                GfxMapLayerSwf::isSurfaceMaterial("FX_Mesh_Water_General_a.mi"),
            "roads and water are surfaces");
        check(!GfxMapLayerSwf::isSurfaceMaterial("grass_park_scatter_a.mi") &&
                !GfxMapLayerSwf::isSurfaceMaterial("road_decal_a.mi"),
            "grass and decals are not");
        check(GfxMapLayerSwf::isLandMaterial("backdrop_miami_pavement_a.mi") &&
                GfxMapLayerSwf::isLandMaterial("fx_mesh_water_general_a.mi"),
            "buildings, ground and water are land");
        check(!GfxMapLayerSwf::isLandMaterial("sky_dome_a.mi") && !GfxMapLayerSwf::isLandMaterial("palm_leaves_a.mi") &&
                !GfxMapLayerSwf::isLandMaterial("fx_smoke_a.mi"),
            "skies, plants and effects are not");
    }

    void testMapLayerPackage() {
        check(GfxMapLayerSwf::mapLayerPackage("_Scene_Mission_Polarbear_Module_005.SLICE_00") ==
                "_Scene_Mission_Polarbear_Module_005",
            "the package is the class name before .SLICE_NN");
        check(GfxMapLayerSwf::mapLayerPackage("Map_HUD").empty(), "other UI controls name no map package");
        check(GfxMapLayerSwf::mapLayerPackage("Pkg.SLICE_0").empty(), "slice numbers have two digits");
        check(GfxMapLayerSwf::mapLayerPackage("Pkg.SLICE_00_ZMapView").empty(), "only SLICE_NN names a layer");
        check(GfxMapLayerSwf::mapLayerPackage("scene_skunk.F0") == "scene_skunk", "floors name a layer");
        check(GfxMapLayerSwf::mapLayerPackage("scene_skunk.B1") == "scene_skunk", "basements name a layer");
        check(GfxMapLayerSwf::mapLayerPackage("hud.MapLegend").empty(), "other map controls name no layer");
        check(GfxMapLayerSwf::mapLayerPackage("scene_skunk.F").empty(), "a floor has a number");
        check(GfxMapLayerSwf::mapLayerName("scene_skunk.B1") == "B1" &&
                GfxMapLayerSwf::mapLayerName("Pkg.SLICE_03") == "SLICE_03" && GfxMapLayerSwf::mapLayerName("x").empty(),
            "the layer name follows the package");
        check(GfxMapLayerSwf::orderedLayerNames({"F1", "B1", "F10", "F0", "B2", "F2"}) ==
                std::vector<std::string>{"B2", "B1", "F0", "F1", "F2", "F10"},
            "layers go from the deepest basement up through the floors");
        check(GfxMapLayerSwf::orderedLayerNames({"SLICE_01", "SLICE_00"}) ==
                std::vector<std::string>{"SLICE_00", "SLICE_01"},
            "slices go by number");
        check(GfxMapLayerSwf::isValidMapPackageName("_Scene_Mission_Polarbear_Module_005"), "identifiers are valid");
        check(!GfxMapLayerSwf::isValidMapPackageName("a.b"), "packages with dots are not valid");
        check(!GfxMapLayerSwf::isValidMapPackageName("5abc"), "identifiers do not start with a digit");
    }

    void testSpriteLayerNames() {
        const std::string package = "_Scene_Mission_Polarbear_Module_002";
        check(GfxMapLayerSwf::spriteLayerName(
                  "DefineSprite_6__Scene_Mission_Polarbear_Module_002.SLICE_01_ZMapView_"
                  "_Scene_Mission_Polarbear_Module_002.SLICE_01_ZMapView") == package + ": Level 01",
            "map layers are named after their class package and slice");
        check(GfxMapLayerSwf::spriteLayerName("DefineSprite_3_Generated_Map.SLICE_00_ZMapView_Generated_Map.SLICE_00_"
                                              "ZMapView") == "Generated_Map: Level 00",
            "the template package names its layers too");
        check(GfxMapLayerSwf::spriteLayerName("DefineSprite_4_pkg.F02_ZMapView") == "pkg: Level 02",
            "floor-numbered map layers are named after their package");
        check(GfxMapLayerSwf::spriteLayerName("DefineSprite_3_SLICE_00_ZMapView") == "Level 00",
            "a class without a package is named by its level alone");
        check(GfxMapLayerSwf::spriteLayerName("DefineSprite_5_hud.Compass").empty(), "other sprites are not layers");
        check(GfxMapLayerSwf::spriteLayerName("DefineSprite_7_pkg.SLICE_00").empty(), "layers are ZMapView sprites");

        check(GfxMapLayerSwf::layerSliceNumber(package + ": Level 01") == 1, "the slice follows the package");
        check(GfxMapLayerSwf::layerSliceNumber("Level 03") == 3, "a level without a package has a slice");
        check(GfxMapLayerSwf::layerSliceNumber("Frame 1") == -1, "other layers have no slice");
        check(GfxMapLayerSwf::layerSliceNumber("pkgLevel 01") == -1, "the level must follow \": \"");
    }

    void testFloorNamedLayers() {
        const std::string package = "scene_skunk";
        const std::vector<std::string> names{"B1", "F0", "F1"};
        const std::string xml = GfxMapLayerSwf::createMapLayerSwfXml(templateXml, 3, 900.0, 900.0, package, names);
        check(GfxMapLayerSwf::validateMapLayerSwfXml(xml, 3, names).empty(), "a floor-named GFX must be valid");
        check(!GfxMapLayerSwf::validateMapLayerSwfXml(xml, 3).empty(), "validation must check the layer names");

        const pugi::xml_document document = parse(xml);
        for (const pugi::xml_node item : document.child("swf").child("tags").children("item")) {
            if (std::string_view(item.attribute("type").value()) != "SymbolClassTag") {
                continue;
            }
            const auto pairs = namePairs(item);
            check(pairs.size() == 4, "three layers and the document class are bound");
            for (size_t layer = 0; layer < 3; ++layer) {
                check(pairs[layer].second == package + "." + names[layer] + "_ZMapView",
                    "layer sprites bind the scene's floor classes");
            }
        }

        bool threw = false;
        try {
            GfxMapLayerSwf::createMapLayerSwfXml(templateXml, 2, 900.0, 900.0, package, names);
        } catch (const std::runtime_error&) {
            threw = true;
        }
        check(threw, "the layer names must match the layer count");
    }

    void testLayerOrigins() {
        using GfxMapLayerSwf::Point;
        const auto isAt = [](const Point& point, const double x, const double y) {
            return std::abs(point.x - x) < 1e-9 && std::abs(point.y - y) < 1e-9;
        };
        // Bangkok: the layer's volumes reach further left and up than the satellite volumes that make the canvas.
        const Point satellite{-510.6, 339.4};
        check(isAt(GfxMapLayerSwf::layerCanvasOffset(satellite, Point{-514.35, 350.6}, satellite), 3.75, 11.2),
            "the canvas lies inside a layer that reaches past the background");
        check(isAt(GfxMapLayerSwf::layerCanvasOffset(satellite, Point{-100.0, 100.0}, satellite), 0.0, 0.0),
            "a layer within the background has the background's origin");
        // Another Life has no background volumes: the canvas spans all layers.
        check(isAt(GfxMapLayerSwf::layerCanvasOffset(Point{-298.1, 267.9}, Point{-291.8, 257.5}, std::nullopt), -6.3,
                  -10.4),
            "a layer smaller than the canvas starts inside it");
        check(isAt(GfxMapLayerSwf::layerCanvasOffset(Point{5.0, 6.0}, std::nullopt, std::nullopt), 0.0, 0.0),
            "a layer without volumes has its canvas at the origin");

        const std::vector<std::string> names{"B3", "B2", "B1", "F0"};
        check(GfxMapLayerSwf::layerNamesByHeight(names, {-3.6, -9.5, -14.8, 0.0}) ==
                std::vector<std::string>{"B1", "B2", "B3", "F0"},
            "layers are named by height, whatever the order of the configs");
        check(GfxMapLayerSwf::layerNamesByHeight(names, {-3.6, std::nullopt, -14.8, 0.0}) == names,
            "layers of unknown height keep the order of the names");

        const pugi::xml_document document = parse(
            GfxMapLayerSwf::createMapLayerSwfXml(templateXml, 2, 1100.0, 600.0, {}, {}, {{3.75, 11.2}, {-6.3, -10.4}}));
        std::vector<std::pair<int, int>> corners;
        for (const pugi::xml_node item : document.child("swf").child("tags").children("item")) {
            if (std::string_view(item.attribute("type").value()) == "DefineShape3Tag") {
                const pugi::xml_node bounds = item.child("shapeBounds");
                corners.emplace_back(bounds.attribute("Xmin").as_int(), bounds.attribute("Ymin").as_int());
                check(bounds.attribute("Xmax").as_int() - bounds.attribute("Xmin").as_int() == 22000 &&
                        bounds.attribute("Ymax").as_int() - bounds.attribute("Ymin").as_int() == 12000,
                    "moved map shapes keep the canvas size");
            }
        }
        check(corners == std::vector<std::pair<int, int>>{{75, 224}, {75, 224}, {-126, -208}, {-126, -208}},
            "each layer's shapes are drawn at the layer's own offset");
        bool threw = false;
        try {
            GfxMapLayerSwf::createMapLayerSwfXml(templateXml, 2, 1100.0, 600.0, {}, {}, {{0.0, 0.0}});
        } catch (const std::runtime_error&) {
            threw = true;
        }
        check(threw, "the layer offsets must match the layer count");
    }

    void testRenamedPackage() {
        const std::string package = "_Scene_Mission_Polarbear_Module_005";
        const std::string xml = GfxMapLayerSwf::createMapLayerSwfXml(templateXml, 4, 900.0, 900.0, package);
        check(xml.find("_Pkg") == std::string::npos, "the template package must be renamed everywhere");
        check(GfxMapLayerSwf::validateMapLayerSwfXml(xml, 4).empty(), "the renamed GFX must be valid");

        const pugi::xml_document document = parse(xml);
        const pugi::xml_node tags = document.child("swf").child("tags");
        for (const pugi::xml_node item : tags.children("item")) {
            if (std::string_view(item.attribute("type").value()) != "SymbolClassTag") {
                continue;
            }
            const auto pairs = namePairs(item);
            check(pairs.size() == 5, "four layers and the document class are bound");
            for (size_t layer = 0; layer < 4; ++layer) {
                check(pairs[layer].second == package + "." + GfxMapLayerSwf::sliceName(layer) + "_ZMapView",
                    "layer sprites bind the scene's classes");
            }
            check(pairs.back().first == 0 && pairs.back().second == package + "_Main",
                "the document class is in the scene's package");
        }

        bool threw = false;
        try {
            GfxMapLayerSwf::createMapLayerSwfXml(templateXml, 2, 900.0, 900.0, "bad.package");
        } catch (const std::runtime_error&) {
            threw = true;
        }
        check(threw, "a package that is not an identifier must be rejected");
    }

    // The shipped template must stay a well-formed GFX: a file rewritten as text (bytes above 0x7F turned into
    // U+FFFD) still starts with "GFX" but FFDec can no longer read its tags, and the build fails.
    void testShippedTemplateIsWellFormed() {
        std::ifstream input("src/resource/map_template.gfx", std::ios::binary);
        check(static_cast<bool>(input), "src/resource/map_template.gfx must be readable from the source folder");
        const std::vector<unsigned char> bytes{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
        check(bytes.size() > 8 && bytes[0] == 'G' && bytes[1] == 'F' && bytes[2] == 'X',
            "the template must be an uncompressed GFX");
        const auto readU16 = [&bytes](const size_t at) {
            check(at + 2 <= bytes.size(), "the template ends inside a field");
            return static_cast<unsigned int>(bytes[at] | bytes[at + 1] << 8);
        };
        const auto readU32 = [&](const size_t at) { return readU16(at) | readU16(at + 2) << 16; };
        check(readU32(4) == bytes.size(), "the template's header length must be its file size");
        const std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        check(
            text.find("ï¿½") == std::string_view::npos, "the template must not contain U+FFFD replacement characters");

        const unsigned int rectBits = bytes[8] >> 3;
        size_t position = 8 + (5 + 4 * rectBits + 7) / 8 + 4;
        std::set<unsigned int> tagCodes;
        bool ended = false;
        while (position < bytes.size()) {
            const unsigned int header = readU16(position);
            position += 2;
            size_t length = header & 0x3F;
            if (length == 0x3F) {
                length = readU32(position);
                position += 4;
            }
            check(position + length <= bytes.size(), "a template tag runs past the end of the file");
            position += length;
            if ((header >> 6) == 0) {
                ended = true;
                break;
            }
            tagCodes.insert(header >> 6);
        }
        check(ended && position == bytes.size(), "the template's tags must end with an End tag at the end of file");
        // FileAttributes, DefineShape3, DefineSprite, ShowFrame, ExportAssets, SymbolClass and DoABC2.
        for (const unsigned int code : {69u, 32u, 39u, 1u, 56u, 76u, 82u}) {
            check(tagCodes.contains(code), "the template is missing tag " + std::to_string(code));
        }
        check(text.find("Generated_Map.SLICE_00_ZMapView") != std::string_view::npos &&
                text.find("Generated_Map_Main") != std::string_view::npos,
            "the template binds Generated_Map's SLICE_00 and document class");
    }

    // Wall rectangles (left, top, right, bottom) of a made-up floor plan, in metres on the map plane.
    const std::vector<std::array<float, 4>> planWalls = {
        {10, 10, 70, 11},
        {10, 10, 11, 50},
        {69, 10, 70, 35},
        {10, 49, 45, 50},
        {30, 10, 31, 30},
        {44, 30, 45, 50},
        {50, 35, 70, 36},
        {20, 30, 31, 31},
        {55, 20, 56, 26},
        {80, 5, 95, 18},
    };

    void testCanvasSizedShapes() {
        // FFDec fits imported SVGs into the shapes' bounds, so they must be the canvas, in twips.
        const pugi::xml_document document = parse(GfxMapLayerSwf::createMapLayerSwfXml(templateXml, 2, 1100.0, 600.0));
        size_t shapes = 0;
        for (const pugi::xml_node item : document.child("swf").child("tags").children("item")) {
            if (std::string_view(item.attribute("type").value()) != "DefineShape3Tag") {
                continue;
            }
            const pugi::xml_node bounds = item.child("shapeBounds");
            check(bounds.attribute("Xmin").as_int() == 0 && bounds.attribute("Ymin").as_int() == 0 &&
                    bounds.attribute("Xmax").as_int() == 22000 && bounds.attribute("Ymax").as_int() == 12000,
                "map shapes must span the canvas");
            check(bounds.attribute("nbits").as_int() >= 16, "the bounds must fit their bit width");
            ++shapes;
        }
        check(shapes == 4, "each layer has a background and a map shape");
        const auto size = GfxMapLayerSwf::svgCanvasSize(
            R"(<?xml version="1.0"?><svg xmlns="http://www.w3.org/2000/svg" width="1098.22" height="723.398" )"
            R"(viewBox="0 0 1098.22 723.398"><rect/></svg>)");
        check(size && std::abs(size->first - 1098.22) < 1e-6 && std::abs(size->second - 723.398) < 1e-6,
            "the canvas size comes from the SVG's viewBox");
        check(!GfxMapLayerSwf::svgCanvasSize("<html/>"), "a document without an SVG has no canvas size");
    }

    void testMapLayerPlacement() {
        // Draw the plan into an image at two pixels per metre whose top-left corner lies at (-123.5, 47) on the
        // map plane, then place it on the plan's wall outlines.
        const glm::vec2 corner(-123.5f, 47.0f);
        GfxMapAlignment::LayerImage image;
        image.width = 240;
        image.height = 160;
        image.pixelsPerMetre = 2.0f;
        image.rgba.resize(static_cast<size_t>(image.width) * image.height * 4);
        for (int y = 0; y < image.height; ++y) {
            for (int x = 0; x < image.width; ++x) {
                const float u = (static_cast<float>(x) + 0.5f) / image.pixelsPerMetre;
                const float v = (static_cast<float>(y) + 0.5f) / image.pixelsPerMetre;
                const bool wall = std::ranges::any_of(planWalls, [&](const auto& rectangle) {
                    return u >= rectangle[0] && u <= rectangle[2] && v >= rectangle[1] && v <= rectangle[3];
                });
                unsigned char* pixel = &image.rgba[(static_cast<size_t>(y) * image.width + x) * 4];
                pixel[0] = wall ? 0x76 : 0xbe;
                pixel[1] = wall ? 0x7f : 0xc3;
                pixel[2] = wall ? 0x86 : 0xc6;
                pixel[3] = 255;
            }
        }
        std::vector<GfxMapAlignment::Segment> segments;
        for (const auto& [left, top, right, bottom] : planWalls) {
            const glm::vec2 a = corner + glm::vec2(left, top);
            const glm::vec2 b = corner + glm::vec2(right, top);
            const glm::vec2 c = corner + glm::vec2(right, bottom);
            const glm::vec2 d = corner + glm::vec2(left, bottom);
            segments.insert(segments.end(), {{a, b}, {b, c}, {c, d}, {d, a}});
        }
        const auto placement = GfxMapAlignment::placeLayer(image, segments);
        check(placement.has_value(), "the plan must be placed");
        check(std::abs(placement->topLeft.x - corner.x) <= 0.5f && std::abs(placement->topLeft.y - corner.y) <= 0.5f,
            "the plan must be placed where it was drawn");
        check(placement->confidence > 1.5f, "the placement must stand out from random placements");
    }

    void testSectionsAndFloorLevels() {
        // A 4 x 2 x 3 m box standing on z = 5 (game coordinates), as twelve triangles, and a floor at z = 1.
        const glm::vec3 low(0, 0, 5);
        const glm::vec3 high(4, 2, 8);
        const auto corner = [&](const int x, const int y, const int z) {
            return glm::vec3(x ? high.x : low.x, y ? high.y : low.y, z ? high.z : low.z);
        };
        std::vector<glm::vec3> triangles;
        const auto quad = [&](const glm::vec3 a, const glm::vec3 b, const glm::vec3 c, const glm::vec3 d) {
            triangles.insert(triangles.end(), {a, b, c, a, c, d});
        };
        quad(corner(0, 0, 0), corner(1, 0, 0), corner(1, 0, 1), corner(0, 0, 1));
        quad(corner(1, 0, 0), corner(1, 1, 0), corner(1, 1, 1), corner(1, 0, 1));
        quad(corner(1, 1, 0), corner(0, 1, 0), corner(0, 1, 1), corner(1, 1, 1));
        quad(corner(0, 1, 0), corner(0, 0, 0), corner(0, 0, 1), corner(0, 1, 1));
        quad(corner(0, 0, 1), corner(1, 0, 1), corner(1, 1, 1), corner(0, 1, 1));
        quad(corner(0, 0, 0), corner(0, 1, 0), corner(1, 1, 0), corner(1, 0, 0));
        quad({-10, -10, 1}, {10, -10, 1}, {10, 10, 1}, {-10, 10, 1});
        const auto segments = GfxMapAlignment::sectionSegments(triangles, 6.0f);
        check(segments.size() == 8, "a box cut through its sides gives two segments per side");
        float perimeter = 0.0f;
        for (const auto& [start, end] : segments) {
            perimeter += glm::length(end - start);
            check(start.y <= 0.0f && start.y >= -2.0f, "sections use the map plane's v = -y");
        }
        check(std::abs(perimeter - 12.0f) < 1e-3f, "the cut outlines the box");
        const auto levels = GfxMapAlignment::floorLevels(triangles, -100.0f, 100.0f, 2.0f);
        check(levels.size() == 1 && std::abs(levels.front() - 1.0f) < 0.2f, "the large floor is the level");
    }
} // namespace

void testMapStyles() {
    GfxMapStyle::Style style;
    std::set<std::string> keys;
    for (const GfxMapStyle::Option& option : GfxMapStyle::options()) {
        check(keys.insert(option.key).second, "option " + option.key + " is there twice");
        check(GfxMapStyle::isValidValue(option, option.defaultValue), option.key + "'s default is not valid");
        check(!option.group.empty() && !option.label.empty() && !option.help.empty(), option.key + " has no texts");
        check(GfxMapStyle::value(style, option.key) == option.defaultValue, option.key + " is not its default");
    }
    check(GfxMapStyle::toJson(style) == "{}", "the default style is not empty");
    check(GfxMapStyle::setValue(style, "lowerOutdoor", "solid"), "a tone was not accepted");
    check(GfxMapStyle::setValue(style, "landMargin", "500"), "a number was not accepted");
    check(GfxMapStyle::setValue(style, "roadMaterials", "wet\"beach"), "a text was not accepted");
    check(!GfxMapStyle::setValue(style, "lowerOutdoor", "pink"), "an unknown tone was accepted");
    check(!GfxMapStyle::setValue(style, "landMargin", "-1"), "a number that is too low was accepted");
    check(!GfxMapStyle::setValue(style, "landMargin", "far"), "a text was accepted as a number");
    check(!GfxMapStyle::setValue(style, "sparkle", "on"), "an unknown option was accepted");
    check(GfxMapStyle::numberValue(style, "landMargin") == 500.0, "the number is wrong");
    check(
        GfxMapStyle::toJson(style) == R"({"roadMaterials": "wet\"beach", "lowerOutdoor": "solid", "landMargin": 500})",
        "the style file is wrong: " + GfxMapStyle::toJson(style));
    check(GfxMapStyle::setValue(style, "landMargin", "150.0"), "the default was not accepted");
    check(!style.contains("landMargin"), "the default was kept");

    const std::vector<GfxMapStyle::Preset> presets =
        GfxMapStyle::readPresets(NAVKIT_TEST_SOURCE_DIR "/src/resource/gfx_map_styles.json");
    check(presets.size() > 10, "there are too few styles of official maps");
    const GfxMapStyle::Preset* paris =
        GfxMapStyle::findPreset(presets, "assembly:/_pro/scenes/missions/paris/_scene_fashionshowhit_01.entity");
    check(paris != nullptr && paris->name.find("Paris") != std::string::npos, "Paris's style was not found");
    check(GfxMapStyle::findPreset(presets, "assembly:/_pro/scenes/missions/other.entity") == nullptr,
        "a style was found for an unknown scene");
}

void testMapColors() {
    GfxMapStyle::Style style;
    const GfxMapSvg::Palette palette = GfxMapStyle::palette(style);
    check(palette.size() == GfxMapStyle::tones().size(), "every tone has a colour");
    check(palette.at("empty") == "#1c1e20" && palette.at("ground") == "#bec3c6", "the default colours are wrong");
    check(GfxMapStyle::setValue(style, GfxMapStyle::colorKey("ground"), "#FF8000"), "a colour was not accepted");
    check(GfxMapStyle::value(style, "groundColor") == "#ff8000", "the colour is not kept in lower case");
    check(GfxMapStyle::palette(style).at("ground") == "#ff8000", "the palette does not have the new colour");
    check(!GfxMapStyle::setValue(style, "groundColor", "orange"), "a colour name was accepted");
    check(!GfxMapStyle::setValue(style, "groundColor", "#ff80"), "a short colour was accepted");
    check(GfxMapStyle::toJson(style) == "{}", "the colours went to GfxMap.py's style file");
    check(GfxMapStyle::toneColor(style, "ground") == "#ff8000", "the tone's colour is wrong");
    check(GfxMapStyle::toneColor(style, "auto").empty() && GfxMapStyle::toneColor(style, "hidden").empty(),
        "a choice that is not a tone has a colour");
    bool choosesTones = false;
    for (const GfxMapStyle::Option& option : GfxMapStyle::options()) {
        if (option.kind == GfxMapStyle::Kind::Color) {
            check(!GfxMapStyle::choosesTone(option), option.key + " is a colour, not a tone choice");
        }
        choosesTones = choosesTones || GfxMapStyle::choosesTone(option);
    }
    check(choosesTones, "no option chooses a tone");
    check(GfxMapStyle::choosesTone(
              *std::ranges::find(GfxMapStyle::options(), std::string("lowerOutdoor"), &GfxMapStyle::Option::key)),
        "lowerOutdoor does not choose a tone");
}

void testMapSvg() {
    const auto line = [](const std::string& layer, const std::string& paths) {
        return std::string(GfxMapSvg::LINE_PREFIX) + R"({"layer":)" + layer +
            R"(,"layers":2,"width":100,"height":50,"paths":)" + paths + "}";
    };
    GfxMapSvg::Reader reader;
    check(!reader.read("Blender 5.1 (hash 123)"), "a log line was read as a layer");
    check(reader.read(line("1", R"([["solid","M60 10H70V20H60Z"]])")), "layer 1 was not read");
    check(reader.read(line(R"("background")", R"([["empty","M0 0H100V50H0Z"],["ground","M0 0H10V10H0Z"]])")),
        "the background was not read");
    bool threw = false;
    try {
        static_cast<void>(GfxMapSvg::Reader(reader).finish());
    } catch (const std::runtime_error&) {
        threw = true;
    }
    check(threw, "a map without layer 0 was finished");
    check(reader.read(line("0", R"([["ground","M20 20H40V40H20Z"]])")), "layer 0 was not read");
    threw = false;
    try {
        static_cast<void>(reader.read(line("0", R"([["ground"]])")));
    } catch (const std::runtime_error&) {
        threw = true;
    }
    check(threw, "a path without data was read");
    const GfxMapSvg::Map map = reader.finish();
    check(map.width == 100.0 && map.height == 50.0 && map.layers.size() == 2, "the map's size is wrong");
    check(map.background.size() == 2 && map.layers[1].front().tone == "solid", "the map's paths are wrong");

    GfxMapStyle::Style style;
    GfxMapStyle::setValue(style, "groundColor", "#ff0000");
    const GfxMapSvg::Palette palette = GfxMapStyle::palette(style);
    const std::string layerSvg = GfxMapSvg::layerDocument(map, 0, palette);
    check(layerSvg.find(R"(viewBox="0 0 100 50")") != std::string::npos, "the SVG is not the canvas's size");
    check(layerSvg.find(R"(fill-opacity="0")") != std::string::npos, "a layer's SVG does not fill the canvas");
    check(layerSvg.find(R"(<path fill="#ff0000" fill-rule="evenodd" d="M20 20H40V40H20Z"/>)") != std::string::npos,
        "the layer is not in its tone's colour");
    check(GfxMapSvg::backgroundDocument(map, palette).find("fill-opacity") == std::string::npos,
        "the background's SVG has a transparent canvas");
    check(GfxMapSvg::document(map, {{"sparkle", "M0 0H1V1Z"}}, palette, false).find("<path") == std::string::npos,
        "a path of an unknown tone was drawn");

    // Layer 0 draws 20..40 m with a 1 m margin, at 4 pixels a metre.
    const GfxMapSvg::Raster raster = GfxMapSvg::rasterizeLayer(map, 0, palette, 4.0f, 4096, 1u << 20);
    check(raster.left == 19.0 && raster.top == 19.0, "the layer is not cropped to what it draws");
    check(raster.pixelsPerMetre == 4.0f && raster.width == 88 && raster.height == 88, "the raster's size is wrong");
    const auto pixel = [&raster](const double x, const double y) {
        const size_t offset = (static_cast<size_t>((y - raster.top) * raster.pixelsPerMetre) * raster.width +
                                  static_cast<size_t>((x - raster.left) * raster.pixelsPerMetre)) *
            4;
        return std::array<int, 4>{
            raster.rgba[offset], raster.rgba[offset + 1], raster.rgba[offset + 2], raster.rgba[offset + 3]};
    };
    check(pixel(30, 30) == std::array<int, 4>{255, 0, 0, 255}, "the layer is not drawn in its colour");
    check(pixel(19.5, 19.5)[3] == 0, "the empty canvas is not transparent");

    // A layer that draws nothing shows the whole canvas, within the limits.
    GfxMapSvg::Map emptyLayer = map;
    emptyLayer.layers[1].clear();
    const GfxMapSvg::Raster small = GfxMapSvg::rasterizeLayer(emptyLayer, 1, palette, 100.0f, 50, 1u << 20);
    check(small.left == 0.0 && small.top == 0.0, "an empty layer is not the whole canvas");
    check(small.width == 50 && small.height == 25 && small.pixelsPerMetre == 0.5f, "the side limit is not kept");
    const GfxMapSvg::Raster budget = GfxMapSvg::rasterizeLayer(emptyLayer, 1, palette, 100.0f, 4096, 400);
    check(static_cast<size_t>(budget.width) * budget.height <= 450, "the pixel limit is not kept");
}

void testFfdecSvg() {
    // As FFDec exports a sprite: shapes in <defs>, placed with <use>, one inside another.
    const std::string ffdecSvg =
        R"svg(<?xml version="1.0" encoding="UTF-8" standalone="no"?>
<svg xmlns:ffdec="https://www.free-decompiler.com/flash" xmlns:xlink="http://www.w3.org/1999/xlink" height="20.0px" width="40.0px" xmlns="http://www.w3.org/2000/svg">
  <g transform="matrix(1.0, 0.0, 0.0, 1.0, 0.0, 0.0)">
    <use ffdec:characterId="1" height="20.0" width="40.0" xlink:href="#shape0"/>
    <use ffdec:characterId="2" transform="matrix(1.0, 0.0, 0.0, 1.0, 20.0, 0.0)" xlink:href="#sprite1"/>
  </g>
  <defs>
    <g id="shape0"><path d="M0.0 20.0 L40.0 20.0 40.0 0.0 0.0 0.0 0.0 20.0" fill="#1c1e20" fill-rule="evenodd" stroke="none"/></g>
    <g id="shape1"><path d="M0.0 0.0 L10.0 0.0 10.0 10.0 0.0 10.0 0.0 0.0" fill="#bec3c6" fill-rule="evenodd" stroke="none"/></g>
    <g id="sprite1"><use transform="matrix(1.0, 0.0, 0.0, 1.0, 5.0, 5.0)" xlink:href="#shape1"/></g>
  </defs>
</svg>)svg";
    const std::string svg = GfxMapSvg::inlineUses(ffdecSvg);
    check(svg.find("<use") == std::string::npos && svg.find("<defs") == std::string::npos, "a <use> was kept");
    const auto [width, height] = GfxMapSvg::size(svg);
    check(width == 40.0 && height == 20.0, "the SVG's size is wrong");
    const GfxMapSvg::Raster raster = GfxMapSvg::rasterize(svg, 0.0, 0.0, width, height, 2.0, 4096);
    check(raster.width == 80 && raster.height == 40, "the raster's size is wrong");
    const auto red = [&raster](const int x, const int y) { return raster.rgba[(static_cast<size_t>(y) * 80 + x) * 4]; };
    // The nested shape is at 20 + 5 = 25 .. 35 m across and 5 .. 15 m down.
    check(red(60, 20) == 0xbe, "the nested shape is not where its transforms put it");
    check(red(45, 20) == 0x1c && red(72, 20) == 0x1c, "the nested shape is too large");
    check(red(10, 10) == 0x1c, "the background shape is missing");

    bool threw = false;
    try {
        static_cast<void>(GfxMapSvg::inlineUses(
            R"(<svg xmlns="http://www.w3.org/2000/svg" width="1" height="1"><image href="a.png"/></svg>)"));
    } catch (const std::runtime_error&) {
        threw = true;
    }
    check(threw, "an SVG with an image was accepted");
}

int main(const int argc, char** argv) {
    try {
        // --generate <template XML> <output XML> <layer count> [<canvas width> <canvas height> [<package>]]
        if ((argc == 5 || argc == 7 || argc == 8) && std::string_view(argv[1]) == "--generate") {
            std::ifstream input(argv[2], std::ios::binary);
            const std::string source{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
            if (!input && source.empty()) {
                throw std::runtime_error("could not read input XML");
            }
            const std::string generated = GfxMapLayerSwf::createMapLayerSwfXml(source,
                static_cast<size_t>(std::stoull(argv[4])), argc >= 7 ? std::stod(argv[5]) : 900.0,
                argc >= 7 ? std::stod(argv[6]) : 900.0, argc == 8 ? std::string_view(argv[7]) : std::string_view{});
            std::ofstream output(argv[3], std::ios::binary | std::ios::trunc);
            output.write(generated.data(), static_cast<std::streamsize>(generated.size()));
            if (!output) {
                throw std::runtime_error("could not write generated XML");
            }
            return 0;
        }
        if (argc == 4 && std::string_view(argv[1]) == "--validate") {
            std::ifstream input(argv[2], std::ios::binary);
            const std::string source{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
            const std::string error =
                GfxMapLayerSwf::validateMapLayerSwfXml(source, static_cast<size_t>(std::stoull(argv[3])));
            if (!error.empty()) {
                throw std::runtime_error(error);
            }
            std::cout << "GFX map layers are valid\n";
            return 0;
        }
        if (argc == 5 && std::string_view(argv[1]) == "--rasterize-svg") {
            // --rasterize-svg <FFDec SVG> <pixels per unit> <raw RGBA output>: prints the width and height
            std::ifstream input(argv[2], std::ios::binary);
            const std::string svg = GfxMapSvg::inlineUses(
                std::string{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()});
            const auto [width, height] = GfxMapSvg::size(svg);
            const GfxMapSvg::Raster raster =
                GfxMapSvg::rasterize(svg, 0.0, 0.0, width, height, std::stod(argv[3]), 1 << 15);
            std::ofstream output(argv[4], std::ios::binary | std::ios::trunc);
            output.write(
                reinterpret_cast<const char*>(raster.rgba.data()), static_cast<std::streamsize>(raster.rgba.size()));
            std::cout << raster.width << ' ' << raster.height << '\n';
            return 0;
        }
        if (argc == 6 && std::string_view(argv[1]) == "--place") {
            // --place <raw RGBA file> <width> <height> <segments file: "u0 v0 u1 v1" per line, map plane metres>
            GfxMapAlignment::LayerImage image;
            image.width = std::stoi(argv[3]);
            image.height = std::stoi(argv[4]);
            std::ifstream pixels(argv[2], std::ios::binary);
            image.rgba.assign(std::istreambuf_iterator<char>(pixels), std::istreambuf_iterator<char>());
            check(image.rgba.size() == static_cast<size_t>(image.width) * image.height * 4, "RGBA size mismatch");
            std::ifstream lines(argv[5]);
            std::vector<GfxMapAlignment::Segment> segments;
            for (GfxMapAlignment::Segment segment;
                lines >> segment[0].x >> segment[0].y >> segment[1].x >> segment[1].y;) {
                segments.push_back(segment);
            }
            const auto placement = GfxMapAlignment::placeLayer(image, segments);
            check(placement.has_value(), "nothing to place");
            std::cout << placement->topLeft.x << ' ' << placement->topLeft.y << ' ' << placement->score << ' '
                      << placement->confidence << '\n';
            return 0;
        }
        testFiveMapLayers();
        testFewerMapLayers();
        testValidationRejectsOtherFormats();
        testBackgroundMapSpaceNames();
        testMaterials();
        testMapLayerPackage();
        testRenamedPackage();
        testFloorNamedLayers();
        testLayerOrigins();
        testMapStyles();
        testMapColors();
        testMapSvg();
        testFfdecSvg();
        testSpriteLayerNames();
        testShippedTemplateIsWellFormed();
        testCanvasSizedShapes();
        testMapLayerPlacement();
        testSectionsAndFloorLevels();
        std::cout << "GFX builder tests passed\n";
        return 0;
    } catch (const std::exception& exception) {
        std::cerr << "GFX builder tests failed: " << exception.what() << '\n';
        return 1;
    }
}
