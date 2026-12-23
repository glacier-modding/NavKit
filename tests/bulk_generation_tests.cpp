// Tests for the NavKit Bulk Generation Tool's logic that runs without HITMAN or Blender: mission names and folders,
// the mission list and queue, the saved mission scan, the launch check, auto_load_scene in mods.ini, and enabling the
// mod in Simple Mod Framework.
#include "../include/NavKit/bulk/BulkGenerator.h"
#include "../include/NavKit/bulk/LivePipeline.h"
#include "../include/NavKit/bulk/MissionList.h"
#include "../include/NavKit/bulk/ModResources.h"
#include "../include/NavKit/module/Gfxf.h"
#include "../include/NavKit/module/Project.h"
#include "../include/NavKit/module/Scene.h"
#include "../include/NavKit/util/GlacierBrick.h"

#include <cstdint>
#include <cstring>
#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {
    using namespace NavKit::Bulk;
    using NavKit::LivePipeline::MissionLaunchTracker;
    using NavKit::LivePipeline::ScopedAutoLoadScene;
    namespace fs = std::filesystem;

    int failures = 0;

    void check(const bool condition, const std::string_view message) {
        if (!condition) {
            throw std::runtime_error(std::string(message));
        }
    }

    template <typename T> void checkEqual(const T& actual, const T& expected, const std::string_view what) {
        if (!(actual == expected)) {
            std::ostringstream message;
            message << what << ": expected '" << expected << "', got '" << actual << "'";
            throw std::runtime_error(message.str());
        }
    }

    void checkEqual(const std::string& actual, const char* expected, const std::string_view what) {
        checkEqual(actual, std::string(expected), what);
    }

    /// Whether @p action throws an exception whose message contains @p text.
    bool throwsWith(const std::function<void()>& action, const std::string_view text) {
        try {
            action();
        } catch (const std::exception& error) {
            return std::string_view(error.what()).find(text) != std::string_view::npos;
        }
        return false;
    }

    void runTest(const std::string_view name, const std::function<void()>& test) {
        try {
            test();
            std::cout << "[pass] " << name << '\n';
        } catch (const std::exception& error) {
            ++failures;
            std::cout << "[fail] " << name << ": " << error.what() << '\n';
        }
    }

    fs::path freshDirectory(const std::string& name) {
        const auto unique = std::chrono::steady_clock::now().time_since_epoch().count();
        const fs::path directory = fs::temp_directory_path() / ("navkit-bulk-tests-" + std::to_string(unique)) / name;
        fs::create_directories(directory);
        return directory;
    }

    void writeFile(const fs::path& file, const std::string& text) {
        fs::create_directories(file.parent_path());
        std::ofstream(file, std::ios::binary) << text;
    }

    std::string readFile(const fs::path& file) {
        std::ifstream stream(file, std::ios::binary);
        std::ostringstream text;
        text << stream.rdbuf();
        return text.str();
    }

    std::vector<std::string> scenesOf(const std::vector<Mission>& missions) {
        std::vector<std::string> scenes;
        for (const Mission& mission : missions) {
            scenes.push_back(mission.scene);
        }
        return scenes;
    }

    std::string joined(const std::vector<std::string>& values) {
        std::string text;
        for (const std::string& value : values) {
            text += (text.empty() ? "" : ", ") + value;
        }
        return text;
    }

    const std::string arrival =
        "assembly:/_pro/scenes/missions/thefacility/_scene_mission_polarbear_intro_firsttime.entity";
    const std::string guidedTraining =
        "assembly:/_pro/scenes/missions/thefacility/_scene_mission_polarbear_module_002.entity";
    const std::string freeformTraining =
        "assembly:/_pro/scenes/missions/thefacility/_scene_mission_polarbear_module_002_b.entity";
    const std::string mendoza = "assembly:/_pro/scenes/missions/elegant/scene_llama.entity";

    std::vector<Mission> sampleMissions() {
        return {{"Arrival", arrival}, {"Guided Training", guidedTraining}, {"Freeform Training", freeformTraining},
            {"The Farewell", mendoza}};
    }

    // ------------------------------------------------------------------------------------- names and folders

    void testTextHelpers() {
        checkEqual(toLower("Assembly:/_PRO/Scenes"), "assembly:/_pro/scenes", "toLower");
        checkEqual(toUpper("00a02a0f"), "00A02A0F", "toUpper");
        checkEqual(withoutTrailingSeparator(fs::path("C:/Mods/Demo/content/")).generic_string(), "C:/Mods/Demo/content",
            "a trailing separator is dropped");
        checkEqual(withoutTrailingSeparator(fs::path("C:/Mods/./Demo/x/../content")).generic_string(),
            "C:/Mods/Demo/content", "the path is normalized");
        checkEqual(slugify("The Farewell"), "the-farewell", "slugify spaces");
        checkEqual(slugify("Siberia (sniper): A House Built on Sand!"), "siberia-sniper-a-house-built-on-sand",
            "slugify punctuation");
        checkEqual(slugify("  ---  "), "mission", "slugify with nothing left");
        checkEqual(normalizeHash("a02a0f55ca9088"), "00A02A0F55CA9088", "normalizeHash pads and upper-cases");
        checkEqual(normalizeHash("00A02A0F55CA9088"), "00A02A0F55CA9088", "normalizeHash keeps a full hash");
    }

    void testSceneTemplateHash() {
        // The scene template hashes the tool logged for these missions in HITMAN.
        checkEqual(sceneTempHash(mendoza), "00A02A0F55CA9088", "Mendoza's scene template");
        checkEqual(sceneTempHash(arrival), "00891597BD81CC36", "Arrival's scene template");
    }

    void testMissionDisplayName() {
        checkEqual(missionDisplayName(arrival), "Arrival", "a story mission");
        checkEqual(missionDisplayName(guidedTraining), "Guided Training", "Guided Training");
        checkEqual(
            missionDisplayName("ASSEMBLY:/_PRO/Scenes/Missions/TheFacility/_Scene_Mission_Polarbear_Module_002.entity"),
            "Guided Training", "a path in another case");
        checkEqual(missionDisplayName("assembly:/_pro/scenes/missions/elegant/scene_unknown.entity"),
            "Mendoza: scene_unknown", "an unnamed scene in a known location");
        checkEqual(missionDisplayName("assembly:/_pro/scenes/missions/nowhere/scene_x.entity"), "nowhere: scene_x",
            "an unknown location");
    }

    void testNamedScene() {
        checkEqual(namedScene({"00F1BA373CABEEE1", "NAVP", "", {}}),
            "assembly:/_pro/scenes/missions/thefacility/_scene_mission_polarbear_intro.entity", "a NAVP");
        checkEqual(namedScene({"00AAEE8FBE8F706E", "AIRG", "", {}}),
            "assembly:/_pro/scenes/missions/thefacility/_scene_mission_polarbear_intro.entity", "an AIRG drops _scene");
        checkEqual(namedScene({"008CF834C206C9C5", "GFXF", "", {}}), mendoza, "a scene's map");
        checkEqual(namedScene({"008F5EA722594A16", "GFXF", "", {}}), guidedTraining, "Guided Training's map");
        checkEqual(namedScene({"009B0505AF2DDE51", "GFXF", "", {}}), "", "a UI GFXF names no scene");
        checkEqual(namedScene({"0123456789ABCDEF", "NAVP", "", {}}), "", "an unknown hash");
    }

    void testOutputFolders() {
        const fs::path content = fs::path("C:/SMF/Mods/Demo/content");
        checkEqual(defaultSourceDirectory(content).generic_string(), "C:/SMF/Mods/Demo/navkit-source",
            "the default source files directory");
        checkEqual(defaultSourceDirectory(fs::path("C:/SMF/Mods/Demo/content/")).generic_string(),
            "C:/SMF/Mods/Demo/navkit-source", "with a trailing separator");
        checkEqual(sceneFilesDirectory(fs::path("C:/source"), {"The Farewell", mendoza}).generic_string(),
            "C:/source/the-farewell", "a mission's source files folder");
    }

    void testClearMissionFolders() {
        const fs::path content = freshDirectory("content");
        writeFile(content / "chunk5" / "the-farewell" / "old.NAVP", "old");
        writeFile(content / "chunk0" / "the-farewell" / "old.AIRG", "old");
        writeFile(content / "chunk5" / "another-mission" / "keep.NAVP", "keep");
        writeFile(content / "readme.txt", "keep");
        clearMissionFolders(content, {"The Farewell", mendoza});
        check(!fs::exists(content / "chunk5" / "the-farewell"), "the mission's folder in chunk5 was removed");
        check(!fs::exists(content / "chunk0" / "the-farewell"), "the mission's folder in chunk0 was removed");
        check(fs::exists(content / "chunk5" / "another-mission" / "keep.NAVP"), "another mission's files stay");
        check(fs::exists(content / "readme.txt"), "other files stay");
        clearMissionFolders(content / "missing", {"The Farewell", mendoza});
    }

    void testIsInsideDirectory() {
        const fs::path root = freshDirectory("inside");
        check(isInsideDirectory(root / "content" / "navkit-source", root / "content"), "a subfolder is inside");
        check(isInsideDirectory(root / "content", root / "content"), "a folder is inside itself");
        check(!isInsideDirectory(root / "navkit-source", root / "content"), "a sibling is not inside");
        check(!isInsideDirectory(root / "content-2", root / "content"), "a folder with a longer name is not inside");
        check(isInsideDirectory(root / "content" / ".." / "content" / "x", root / "content"), "'..' is resolved");
    }

    void testFileHelpers() {
        const fs::path directory = freshDirectory("files");
        writeFile(directory / "data.bin", std::string("a\0b", 3));
        const std::vector<char> bytes = readBinaryFile(directory / "data.bin");
        check(bytes == std::vector<char>{'a', '\0', 'b'}, "readBinaryFile keeps every byte");
        check(throwsWith([&] { readBinaryFile(directory / "missing.bin"); }, "Could not open"),
            "readBinaryFile reports a missing file");
        writeFile(directory / "empty.bin", "");
        check(throwsWith([&] { NavKit::LivePipeline::requireNonEmptyFile(directory / "empty.bin", "The file"); },
                  "The file is empty."),
            "requireNonEmptyFile reports an empty file");
        check(throwsWith([&] { NavKit::LivePipeline::requireNonEmptyFile(directory / "none.bin", "The file"); },
                  "The file was not created."),
            "requireNonEmptyFile reports a missing file");
        NavKit::LivePipeline::requireNonEmptyFile(directory / "data.bin", "The file");
    }

    void testKeepSourceFiles() {
        const fs::path work = freshDirectory("work");
        const fs::path kept = work.parent_path() / "source" / "the-farewell";
        writeFile(work / "output.nav.json", "scene");
        writeFile(work / "output.glb", "geometry");
        writeFile(work / "output.gfx", "map");
        writeFile(work / "output.gfxf", "packed map");
        const std::vector<std::string> first =
            keepSourceFiles(work, kept, "the-farewell", {".nav.json", ".glb", ".gfx"});
        checkEqual(joined(first), ".nav.json, .glb, .gfx", "the kept files, in order");
        checkEqual(readFile(kept / "the-farewell.gfx"), "map", "the map is kept as <mission>.gfx");
        checkEqual(readFile(kept / "the-farewell.nav.json"), "scene", "the scene is kept");
        check(!fs::exists(kept / "the-farewell.gfxf"), "the GFXF is not a source file");
        check(keepSourceFiles(work, kept, "the-farewell", {".blend"}).empty(), "a .blend not built is skipped");
        writeFile(work / "output.blend", "blender");
        checkEqual(joined(keepSourceFiles(work, kept, "the-farewell", {".blend"})), ".blend", "a built .blend");

        const fs::path noMap = freshDirectory("work-no-map");
        writeFile(noMap / "output.nav.json", "scene");
        writeFile(noMap / "output.glb", "geometry");
        checkEqual(joined(keepSourceFiles(noMap, noMap / "kept", "arrival", {".nav.json", ".glb", ".gfx"})),
            ".nav.json, .glb", "without a built map there is no .gfx");
    }

    void testMissionProject() {
        const fs::path root = freshDirectory("mission-project");
        const fs::path content = root / "Mods" / "demo" / "content";
        const fs::path kept = root / "navkit-source" / "the-farewell";
        MissionResult result;
        result.files = {{"00A1", "NAVP", "content/chunk0/the-farewell/00A1.NAVP", ""},
            {"00A2", "NAVP", "content/chunk0/the-farewell/00A2.NAVP", ""},
            {"00B1", "AIRG", "content/chunk0/the-farewell/00B1.AIRG", ""},
            {"00C1", "CRMD", "content/chunk0/the-farewell/00C1.CRMD", "Crowd A"},
            {"00D1", "VOXL", "content/chunk0/the-farewell/00D1.VOXL", ""},
            {"00E1", "SCDA", "content/chunk0/the-farewell/00E1.SCDA", ""}};
        const ProjectFile project = missionProject(result, content, kept, "the-farewell", {{"00D1", "abcdef"}});
        const auto path = [](const FileSource& source) { return fs::path(source.path); };
        check(project.scene.kind == FileSource::Kind::Disk, "the scene is on disk");
        check(path(project.scene) == fs::absolute(kept / "the-farewell.nav.json").lexically_normal(),
            "the scene is the kept .nav.json");
        check(path(project.sceneMesh) == fs::absolute(kept / "the-farewell.glb").lexically_normal(),
            "the geometry is the kept .glb");
        check(path(project.navp) == fs::absolute(content / "chunk0/the-farewell/00A1.NAVP").lexically_normal(),
            "the project opens the first NAVP");
        check(path(project.airg).filename() == "00B1.AIRG", "the AIRG");
        check(project.gfxf.kind == FileSource::Kind::None, "no GFXF was written");
        checkEqual(project.crmds.size(), size_t{1}, "one CRMD");
        checkEqual(project.crmds[0].crowdKey, "Crowd A", "the CRMD's crowd");
        checkEqual(project.voxls.size(), size_t{1}, "one VOXL");
        checkEqual(project.voxls[0].resourceHash, "00D1", "the VOXL's hash");
        checkEqual(project.voxls[0].entityId, "abcdef", "the VOXL's voxel space entity");

        const std::string json = Project::toJson(project, kept);
        check(json.find(R"("path":"the-farewell.nav.json")") != std::string::npos,
            "the kept scene is stored relative to the project");
        const ProjectFile reopened = Project::fromJson(json, kept);
        check(reopened.scene == project.scene && reopened.navp == project.navp && reopened.crmds == project.crmds &&
                reopened.voxls == project.voxls,
            "the project reads back");
    }

    void testMissionBrickResources() {
        GlacierBrick::Scene scene;
        Json::Crowd crowdA;
        crowdA.name = "Crowd A";
        Json::Crowd crowdB;
        crowdB.name = "Crowd B";
        scene.crowds = {crowdA, crowdB};
        Json::VoxelSpace official;
        official.id = "aaaa";
        official.voxelData = "00d1000000000001";
        Json::VoxelSpace added;
        added.id = "bbbb";
        scene.voxelSpaces = {official, added};
        Json::Scatter scatter;
        scatter.scatterData = "00e1000000000001";
        scene.scatters = {scatter, Json::Scatter{}};
        const std::vector<SceneResource> resources = {
            {"00A1", "NAVP", "chunk0", {}}, {"00A2", "NAVP", "chunk0", {}}, {"00B1", "AIRG", "chunk0", {}}};
        const std::vector<GeneratedFile> files = {{"00C1", "CRMD", "content/chunk0/the-farewell/00C1.CRMD", "Crowd A"}};
        const GlacierBrick::Resources brick =
            missionBrickResources(scene, resources, files, {{"bbbb", "00D2000000000001"}});
        checkEqual(brick.navp, "00A1", "the brick uses the scene's first NAVP");
        checkEqual(brick.airg, "00B1", "the brick uses the scene's AIRG");
        check(brick.crowdMaps == std::vector<std::string>{"00C1", ""}, "each crowd uses the CRMD written for it");
        check(brick.voxelData == std::vector<std::string>{"00D1000000000001", "00D2000000000001"},
            "each voxel space uses its VOXL, or the one built for it");
        check(brick.scatterData == std::vector<std::string>{"00E1000000000001", ""}, "each scatter uses its SCDA");
    }

    void testListOfFiles() {
        checkEqual(listOfFiles({".nav.json"}), ".nav.json", "one file");
        checkEqual(listOfFiles({".nav.json", ".glb"}), ".nav.json and .glb", "two files");
        checkEqual(
            listOfFiles({".nav.json", ".glb", ".gfx", ".blend"}), ".nav.json, .glb, .gfx and .blend", "four files");
        checkEqual(listOfFiles({}), "", "none");
    }

    void testWriteScatterData() {
        const fs::path directory = fs::temp_directory_path() / "navkit-bulk-scda-test";
        fs::remove_all(directory);
        fs::create_directories(directory / "work");
        writeFile(directory / "work" / "00AB.SCDA", "plants");
        writeFile(directory / "work" / "00AB.SCDA.meta.json", "{}");
        GenerationOptions options;
        options.contentDirectory = directory / "content";
        MissionResult result;
        writeScatterData(options, {"Nightcall", "assembly:/_pro/scenes/missions/sheep/scene_sheep.entity"}, "chunk20",
            {{"path", "00AB", "Meadow", directory / "work" / "00AB.SCDA", directory / "work" / "00AB.SCDA.meta.json",
                directory / "work" / "00AB.SCDA.metadata.json", 1, false}},
            result);
        const fs::path written = options.contentDirectory / "chunk20" / "nightcall";
        check(fs::is_regular_file(written / "00AB.SCDA") && fs::is_regular_file(written / "00AB.SCDA.meta.json"),
            "an SCDA is written with the meta that SMF needs");
        check(result.files.size() == 1 && result.files[0].type == "SCDA" &&
                result.files[0].relativePath.generic_string() == "content/chunk20/nightcall/00AB.SCDA",
            "only the SCDA is checked after deploying");

        writeFile(directory / "work" / "00AB.SCDA.metadata.json", "{}");
        options.smfV3Directory = directory;
        options.partitionNames = {"super", "base"};
        writeScatterData(options, {"Nightcall", "assembly:/_pro/scenes/missions/sheep/scene_sheep.entity"}, "chunk1",
            {{"path", "00AB", "Meadow", directory / "work" / "00AB.SCDA", directory / "work" / "00AB.SCDA.meta.json",
                directory / "work" / "00AB.SCDA.metadata.json", 1, false}},
            result);
        const fs::path writtenV3 = options.contentDirectory / "base" / "nightcall";
        check(fs::is_regular_file(writtenV3 / "00AB.SCDA") &&
                fs::is_regular_file(writtenV3 / "00AB.SCDA.metadata.json") &&
                !fs::exists(writtenV3 / "00AB.SCDA.meta.json"),
            "SMF v3 has its own metadata and partition folders");
        fs::remove_all(directory);
    }

    void testPartitionNames() {
        const std::vector<std::string> names = partitionNamesIn(
            "// --- Chunk 0\r\n@partition name=super parent=none type=standard patchlevel=3\r\n[assembly:/a.b].c\r\n"
            "@partition name=base parent=super type=standard patchlevel=3\r\n");
        check(names == std::vector<std::string>{"super", "base"}, "partitions in chunk order");
        GenerationOptions options;
        checkEqual(contentChunkFolder(options, "chunk1"), "chunk1", "SMF v2 uses the chunk");
        options.smfV3Directory = "SMFv3";
        options.partitionNames = names;
        checkEqual(contentChunkFolder(options, "chunk1"), "base", "SMF v3 uses the partition");
        check(throwsWith([&] { contentChunkFolder(options, "chunk7"); }, "no partition"), "an unknown chunk");
        check(throwsWith([] { decryptPackageDefinition({'a', 'b'}); }, "not encrypted"), "another file");
        // "@partition name=super " encrypted as the game does.
        const std::string text = "@partition name=super parent=none       ";
        constexpr std::array<uint32_t, 4> key{0x30F95282, 0x1F48C419, 0x295F8548, 0x2A78366D};
        std::vector<char> encrypted{0x22, 0x3d, 0x6f, '\x9a', '\xb3', '\xf8', '\xfe', '\xb6', 0x61, '\xd9', '\xcc',
            0x1c, 0x62, '\xde', '\x83', 0x41, 0, 0, 0, 0};
        for (size_t offset = 0; offset + 8 <= text.size(); offset += 8) {
            std::array<uint32_t, 2> block;
            std::memcpy(block.data(), text.data() + offset, 8);
            uint32_t sum = 0;
            for (int round = 0; round < 32; ++round) {
                block[0] += ((block[1] << 4 ^ block[1] >> 5) + block[1]) ^ (sum + key[sum & 3]);
                sum -= 0x61C88647;
                block[1] += ((block[0] << 4 ^ block[0] >> 5) + block[0]) ^ (sum + key[sum >> 11 & 3]);
            }
            const char* bytes = reinterpret_cast<const char*>(block.data());
            encrypted.insert(encrypted.end(), bytes, bytes + 8);
        }
        checkEqual(decryptPackageDefinition(encrypted), text, "the packagedefinition is decrypted");
    }

    void testSmfV3Mod() {
        const fs::path smf = freshDirectory("smfv3");
        const fs::path content = smf / "Mods" / "NavKit.Demo" / "content";
        fs::create_directories(content);
        check(smfV3Problem(smf, content).find("SMF v3 folder") != std::string::npos, "a folder without SMF v3");
        writeFile(smf / "Simple Mod Framework.exe", "");
        const std::string config =
            "{\n\t\"deployOrder\": [],\n\t\"modOptions\": {},\n\t\"useAlternativeOutputDirectory\": null\n}";
        writeFile(smf / "config.json", config);
        check(smfV3Problem(smf, smf / "Elsewhere" / "content").find("output directory") != std::string::npos,
            "an output directory outside its mods");
        check(smfV3Problem(smf, content).find("manifest.json") != std::string::npos, "a mod without a manifest");
        writeFile(smf / "Mods" / "NavKit.Demo" / "manifest.json",
            R"({"id":"NavKit.DemoMod","name":"Demo","frameworkVersion":"2.1.5","contentFolders":["content"]})");
        check(smfV3Problem(smf, content).find("not an SMF v3 mod") != std::string::npos, "an SMF v2 mod");
        writeFile(smf / "Mods" / "NavKit.Demo" / "manifest.json",
            R"({"id":"NavKit.DemoMod","name":"Demo","frameworkVersion":"3.0.0","data":{"contentFolders":["other"]}})");
        check(smfV3Problem(smf, content).find("contentFolders") != std::string::npos, "a folder the mod does not use");
        writeFile(smf / "Mods" / "NavKit.Demo" / "manifest.json",
            R"({"id":"NavKit.DemoMod","name":"Demo","frameworkVersion":"3.0.0","data":{"contentFolders":["content"]}})");
        checkEqual(smfV3Problem(smf, content), "", "a content folder of a v3 mod");
        checkEqual(smfV3Problem(smf, content / ""), "", "with a trailing separator");
        const SmfMod mod = smfV3ModForContent(smf, content);
        checkEqual(mod.id, "NavKit.DemoMod", "the mod's ID");
        check(enableSmfV3Mod(smf, mod), "the mod was enabled");
        checkEqual(readFile(smf / "config.json"),
            "{\n\t\"deployOrder\": [\"NavKit.DemoMod\"],\n\t\"modOptions\": {},\n\t"
            "\"useAlternativeOutputDirectory\": null\n}",
            "only the deploy order changes");
        check(!enableSmfV3Mod(smf, mod), "an enabled mod is left alone");
    }

    void testSmfV3DeployLog() {
        const std::string started = "1795925869297\tINFO\tsimple_mod_framework::run\trun.rs:330\tStarted deployment\n";
        checkEqual(smfV3DeployError(started), "", "a log without errors");
        checkEqual(smfV3DeployError(started +
                       "1795925870485\tERROR\tsimple_mod_framework::run\trun.rs:833\tUnrecognised game version.\r\n"),
            "Unrecognised game version.", "the logged error");
        checkEqual(smfV3DeployError(started + "1\tWARN\ta\tb\tERROR in a message\n"), "", "a warning");
    }

    void testExtractedFileName() {
        checkEqual(extractedFileName("00E43DDBEDBBECB2", "NAVP"), "00E43DDBEDBBECB2.NAVP", "a NAVP");
        checkEqual(extractedFileName("004179543C750BA5", "CRMD"), "004179543C750BA5.CRMD", "a CRMD");
        checkEqual(
            extractedFileName("008F5EA722594A16", "GFXF"), "008F5EA722594A16.GFX", "a GFXF is unpacked to its GFX");
        checkEqual(extractedFileName("0020B17C0EBA6362", "SCDA"), "0020B17C0EBA6362.CRMD", "an SCDA is written raw");
    }

    /// A GFX header: the signature, a version byte and four bytes for the file length.
    std::string gfxHeader() {
        return std::string("GFX\x0a", 4) + std::string(4, '\0');
    }

    void testDeployedContents() {
        const fs::path directory = freshDirectory("deployed");
        writeFile(directory / "a.NAVP", "navp bytes");
        check(deployedContents("NAVP", directory / "a.NAVP") ==
                std::vector<char>{'n', 'a', 'v', 'p', ' ', 'b', 'y', 't', 'e', 's'},
            "other types compare their bytes");
        // A GFX: the signature, a version byte and the file length, then the movie.
        std::string gfx = gfxHeader() + "movie data";
        gfx[4] = static_cast<char>(gfx.size());
        writeFile(directory / "map.GFX", gfx);
        const std::vector<unsigned char> gfxBytes(gfx.begin(), gfx.end());
        check(Gfxf::packGfxToGfxfFile(gfxBytes, (directory / "map.GFXF").string()), "packed the GFX into a GFXF");
        const std::vector<char> fromGfx = deployedContents("GFXF", directory / "map.GFX");
        check(fromGfx == std::vector<char>(gfx.begin(), gfx.end()), "an extracted GFX is read as it is");
        check(deployedContents("GFXF", directory / "map.GFXF") == fromGfx,
            "a generated GFXF and the deployed GFX it holds compare equal");
        writeFile(directory / "other.GFX", gfxHeader() + "other movie");
        check(deployedContents("GFXF", directory / "other.GFX") != fromGfx, "a different map does not");
    }

    // ------------------------------------------------------------------------------------- mission list and queue

    void testSortMissionsByScene() {
        std::vector<Mission> missions = {{"b", "assembly:/b.entity"}, {"A", "ASSEMBLY:/A.entity"},
            {"c", "assembly:/c.entity"}, {"a2", "assembly:/a2.entity"}};
        sortMissionsByScene(missions);
        checkEqual(joined(scenesOf(missions)),
            "ASSEMBLY:/A.entity, assembly:/a2.entity, assembly:/b.entity, assembly:/c.entity", "sorted ignoring case");
    }

    void testAppendToQueue() {
        std::vector<Mission> queue = {{"Arrival", arrival}};
        const size_t added = appendToQueue(queue,
            {{"The Farewell", mendoza}, {"Arrival", arrival}, {"Guided Training", guidedTraining},
                {"The Farewell", mendoza}});
        checkEqual(added, size_t{2}, "missions added");
        checkEqual(joined(scenesOf(queue)), joined({arrival, mendoza, guidedTraining}), "queue order");
    }

    void testMoveQueued() {
        const std::vector<Mission> missions = sampleMissions();
        std::vector<Mission> queue = missions;
        moveQueued(queue, {mendoza}, true);
        checkEqual(joined(scenesOf(queue)), joined({arrival, guidedTraining, mendoza, freeformTraining}),
            "the last mission moved up one place");
        moveQueued(queue, {mendoza}, true);
        moveQueued(queue, {mendoza}, true);
        checkEqual(joined(scenesOf(queue)), joined({mendoza, arrival, guidedTraining, freeformTraining}),
            "at the top it stays there");
        moveQueued(queue, {mendoza}, false);
        checkEqual(joined(scenesOf(queue)), joined({arrival, mendoza, guidedTraining, freeformTraining}),
            "moved down one place");

        queue = missions;
        moveQueued(queue, {arrival, freeformTraining}, true);
        checkEqual(joined(scenesOf(queue)), joined({arrival, freeformTraining, guidedTraining, mendoza}),
            "the selected mission at the top stays, the other moves up");
        queue = missions;
        moveQueued(queue, {guidedTraining, freeformTraining}, false);
        checkEqual(joined(scenesOf(queue)), joined({arrival, mendoza, guidedTraining, freeformTraining}),
            "two neighbours move down together");
        queue = missions;
        moveQueued(queue, {freeformTraining, mendoza}, false);
        checkEqual(joined(scenesOf(queue)), joined(scenesOf(missions)), "the selected missions at the bottom stay");
        moveQueued(queue, {}, true);
        checkEqual(joined(scenesOf(queue)), joined(scenesOf(missions)), "nothing selected changes nothing");
    }

    void testMissionsForQueueArguments() {
        const std::vector<Mission> missions = sampleMissions();
        std::vector<std::string> unmatched;
        std::vector<Mission> named = missionsForQueueArguments(missions, {mendoza, arrival}, unmatched);
        checkEqual(joined(scenesOf(named)), joined({mendoza, arrival}), "missions follow the order of the arguments");
        check(unmatched.empty(), "every argument matched");

        named = missionsForQueueArguments(missions, {guidedTraining}, unmatched);
        checkEqual(joined(scenesOf(named)), guidedTraining,
            "a whole scene path names only that scene, not the longer path it starts");

        named = missionsForQueueArguments(missions, {"POLARBEAR_MODULE"}, unmatched);
        checkEqual(joined(scenesOf(named)), joined({guidedTraining, freeformTraining}),
            "part of a path, in another case, names every scene containing it");

        named = missionsForQueueArguments(missions, {"no_such_scene", "llama", ""}, unmatched);
        checkEqual(joined(scenesOf(named)), mendoza, "unmatched arguments add nothing");
        checkEqual(joined(unmatched), "no_such_scene, ", "the arguments that matched nothing");
    }

    void testScenePathFromInput() {
        const std::string scene = "assembly:/_pro/scenes/missions/mymod/scene_mymission.entity";
        checkEqual(scenePathFromInput(scene).value_or("-"), scene, "a scene path is kept");
        checkEqual(scenePathFromInput("  ASSEMBLY:/_pro/scenes/missions/MyMod/scene_mymission \n").value_or("-"), scene,
            "without .entity, in another case and with spaces");
        checkEqual(scenePathFromInput("\"[" + scene + "].pc_entitytemplate\"").value_or("-"), scene,
            "as a quoted IOI path with its brackets and extension");
        check(!scenePathFromInput("").has_value(), "nothing is no scene");
        check(!scenePathFromInput("skunk").has_value(), "part of a path is no scene");
        check(!scenePathFromInput("assembly:/").has_value(), "the prefix alone is no scene");
        check(!scenePathFromInput("[" + scene + "].pc_navp").has_value(), "another resource type is no scene");
        check(!scenePathFromInput("assembly:/a|b.entity").has_value(), "a path with the list separator is refused");
    }

    void testNewMissions() {
        const std::string mine = "assembly:/_pro/scenes/missions/mymod/scene_mymission.entity";
        const std::vector<std::string> scenes = splitScenePaths(" " + mine + "||bad|" + arrival + "|" + mine);
        checkEqual(joined(scenes), joined({mine, arrival}), "split keeps each scene path once and skips bad ones");
        checkEqual(joinScenePaths(scenes), mine + "|" + arrival, "joined with |");
        check(splitScenePaths("").empty(), "an empty setting has no scenes");

        const std::vector<Mission> listed = withNewMissions(sampleMissions(), {mine, toUpper(arrival)});
        checkEqual(listed.size(), sampleMissions().size() + 1, "a scene the scan lists is not added again");
        const auto added =
            std::ranges::find_if(listed, [&mine](const Mission& mission) { return mission.scene == mine; });
        check(added != listed.end(), "the new mission is listed");
        checkEqual(added->name, "mymod: scene_mymission", "named as a mission of an unknown location");
        std::vector<Mission> sorted = listed;
        sortMissionsByScene(sorted);
        checkEqual(joined(scenesOf(listed)), joined(scenesOf(sorted)), "the list stays sorted by scene");
    }

    void testNewSceneResourcePath() {
        const std::string scene = "assembly:/_pro/scenes/missions/MyMod/scene_mymission.entity";
        checkEqual(newSceneResourcePath(scene, "NAVP"),
            "[assembly:/_pro/scenes/missions/mymod/scene_mymission.navp].pc_navp", "a new NAVP");
        checkEqual(newSceneResourcePath(scene, "AIRG"),
            "[assembly:/_pro/scenes/missions/mymod/scene_mymission_scene.airg].pc_airg", "a new AIRG");
        // The game names its own NAVPs and AIRGs this way; NavKit's hash list has Arrival's.
        const std::string arrivalNavp = newSceneResourcePath(arrival, "NAVP");
        check(arrivalNavp.starts_with("[assembly:/_pro/scenes/missions/") && arrivalNavp.ends_with(".navp].pc_navp"),
            "named like the game's");
        bool threw = false;
        try {
            (void)newSceneResourcePath(scene, "CRMD");
        } catch (const std::exception&) {
            threw = true;
        }
        check(threw, "no other type is named after a scene");
    }

    // ------------------------------------------------------------------------------------- saved mission scan

    void testMissionScanRoundTrip() {
        const MissionScan scan{R"(C:\Program Files (x86)\Steam\steamapps\common\HITMAN 3)", "2026-11-28 20:48",
            {arrival, mendoza, "assembly:/odd \"quoted\"\tpath.entity"}};
        const std::string json = writeMissionScanJson(scan);
        check(json.find("\"version\": 1") != std::string::npos, "the file has its format version");
        check(json.find("\"name\"") == std::string::npos && json.find("Arrival") == std::string::npos,
            "the file has no mission names");
        const std::optional<MissionScan> read = readMissionScanJson(json);
        check(read.has_value(), "the written scan reads back");
        checkEqual(read->hitmanDirectory, scan.hitmanDirectory, "the Hitman folder");
        checkEqual(read->scanned, scan.scanned, "the scan time");
        checkEqual(joined(read->scenes), joined(scan.scenes), "the scenes");
    }

    void testMissionScanRejects() {
        check(!readMissionScanJson("").has_value(), "an empty file");
        check(!readMissionScanJson("hitman\tC:\\HITMAN 3\nscanned\t2026-11-28 14:50\n").has_value(),
            "the old text format");
        check(
            !readMissionScanJson(R"({"version": 2, "hitman": "C:\\H", "scanned": "x", "missions": ["a"]})").has_value(),
            "another format version");
        check(!readMissionScanJson(R"({"hitman": "C:\\H", "scanned": "x", "missions": ["a"]})").has_value(),
            "no version");
        check(!readMissionScanJson(R"({"version": 1, "hitman": "C:\\H", "scanned": "x", "missions": []})").has_value(),
            "no missions");
        check(!readMissionScanJson(R"({"version": 1, "hitman": "C:\\H", "scanned": "x", "missions": [1]})").has_value(),
            "a mission that is not a scene path");
        const std::optional<MissionScan> reordered =
            readMissionScanJson(R"({"missions": ["a", ""], "scanned": "x", "hitman": "C:\\H", "version": 1})");
        check(reordered.has_value(), "keys in any order");
        checkEqual(joined(reordered->scenes), "a", "empty scene paths are left out");
    }

    // ------------------------------------------------------------------------------------- launch check

    std::string sceneLoading(const std::string& scene) {
        return R"({"type":"sceneLoading","scene":")" + scene + R"(","bricks":[]})";
    }

    const std::string playerReply = R"({"type":"hitmanEntity","entity":{"id":"0000000000000001"}})";
    const std::string noPlayerReply = R"({"type":"error","message":"Failed to get local hitman entity."})";

    void testLaunchThroughMainMenu() {
        // ZHMModSDK reports the main menu, then loads auto_load_scene in its place.
        MissionLaunchTracker tracker(guidedTraining);
        tracker.onNavKitSDKModMessage(R"({"type":"welcome"})");
        tracker.onNavKitSDKModMessage(noPlayerReply);
        check(!tracker.launched(), "not launched before the player exists");
        tracker.onNavKitSDKModMessage(sceneLoading("assembly:/_PRO/Scenes/Frontend/MainMenu.entity"));
        tracker.onNavKitSDKModMessage(noPlayerReply);
        check(!tracker.launched(), "not launched while the mission loads");
        tracker.onNavKitSDKModMessage(playerReply);
        check(tracker.launched(), "launched once the player exists");
    }

    void testLaunchThroughBoot() {
        MissionLaunchTracker tracker(mendoza);
        tracker.onNavKitSDKModMessage(sceneLoading("assembly:/_PRO/Scenes/Frontend/Boot.entity"));
        tracker.onNavKitSDKModMessage(playerReply);
        check(tracker.launched(), "the boot load is the mission too");
    }

    void testLaunchReportedDirectly() {
        MissionLaunchTracker tracker(guidedTraining);
        tracker.onNavKitSDKModMessage(
            sceneLoading("ASSEMBLY:/_PRO/Scenes/Missions/TheFacility/_Scene_Mission_Polarbear_Module_002.entity"));
        tracker.onNavKitSDKModMessage(playerReply);
        check(tracker.launched(), "the scene itself, in another case");
    }

    void testLaunchOfAnotherScene() {
        MissionLaunchTracker tracker(guidedTraining);
        tracker.onNavKitSDKModMessage(sceneLoading(mendoza));
        check(throwsWith([&] { (void)tracker.launched(); }, "HITMAN loaded " + mendoza + " instead of"),
            "another scene fails the launch, even before the player exists");
    }

    void testLaunchToMainMenuAfterTheMission() {
        // A second front-end load is the game going back to the menu, not the swapped first load.
        MissionLaunchTracker tracker(guidedTraining);
        tracker.onNavKitSDKModMessage(sceneLoading("assembly:/_PRO/Scenes/Frontend/MainMenu.entity"));
        tracker.onNavKitSDKModMessage(sceneLoading("assembly:/_PRO/Scenes/Frontend/MainMenu.entity"));
        check(throwsWith([&] { (void)tracker.launched(); }, "instead of"), "the second menu load fails");
    }

    void testLaunchNotConfirmed() {
        MissionLaunchTracker tracker(guidedTraining);
        tracker.onNavKitSDKModMessage(playerReply);
        check(throwsWith([&] { (void)tracker.launched(); }, "before the NavKitSDKMod connection could confirm"),
            "a running mission whose load was never reported fails");
    }

    void testLaunchIgnoresOtherMessages() {
        MissionLaunchTracker tracker(guidedTraining);
        for (const std::string& message : {std::string("Done sending entities."), std::string("not json {"),
                 std::string(R"({"type":"entitySelected","entity":{}})"), std::string(R"(["a"])"),
                 std::string(R"({"type":"sceneLoading"})")}) {
            tracker.onNavKitSDKModMessage(message);
        }
        check(!tracker.launched(), "nothing launched");
        tracker.onNavKitSDKModMessage(sceneLoading(guidedTraining));
        tracker.onNavKitSDKModMessage(playerReply);
        check(tracker.launched(), "still launches afterwards");
    }

    // ------------------------------------------------------------------------------------- auto_load_scene

    void testAutoLoadSceneAddedAndRestored() {
        const fs::path modsIni = freshDirectory("retail") / "mods.ini";
        const std::string original = "[sdk]\r\ncrash_reporting = true\r\n\r\n[player]\r\n\r\n[editor]\r\n";
        writeFile(modsIni, original);
        {
            ScopedAutoLoadScene autoLoad(modsIni, mendoza);
            const std::string during = readFile(modsIni);
            check(during.find("auto_load_scene = " + mendoza) != std::string::npos, "the scene is set");
            check(during.find("auto_load_scene") < during.find("[player]"), "it is in the [sdk] section");
        }
        checkEqual(readFile(modsIni), original, "mods.ini is restored when the scope ends");
    }

    void testAutoLoadSceneReplacesAndRestoresExisting() {
        const fs::path modsIni = freshDirectory("retail") / "mods.ini";
        const std::string original = "[sdk]\r\nauto_load_scene = assembly:/mine.entity\r\n[world]\r\n";
        writeFile(modsIni, original);
        ScopedAutoLoadScene autoLoad(modsIni, arrival);
        const std::string during = readFile(modsIni);
        check(during.find("assembly:/mine.entity") == std::string::npos, "the user's scene is replaced");
        check(during.find("auto_load_scene = " + arrival) != std::string::npos, "the mission is set");
        autoLoad.restore();
        checkEqual(readFile(modsIni), original, "the user's scene is put back");
    }

    void testAutoLoadSceneWithoutSdkSection() {
        const fs::path modsIni = freshDirectory("retail") / "mods.ini";
        writeFile(modsIni, "[world]\r\n");
        {
            ScopedAutoLoadScene autoLoad(modsIni, arrival);
            const std::string during = readFile(modsIni);
            check(during.find("[sdk]\r\nauto_load_scene = " + arrival) != std::string::npos,
                "an [sdk] section is added with the scene");
        }
        check(readFile(modsIni).find("auto_load_scene") == std::string::npos, "the scene is removed afterwards");
        check(throwsWith([&] { ScopedAutoLoadScene missing(modsIni.parent_path() / "none.ini", arrival); },
                  "Could not find Retail\\mods.ini."),
            "a missing mods.ini is reported");
    }

    // ------------------------------------------------------------------------------------- Simple Mod Framework

    void testSmfDirectoryForContent() {
        const fs::path smf = freshDirectory("Simple Mod Framework");
        fs::create_directories(smf / "Mods" / "Demo" / "content");
        check(!smfDirectoryForContent(smf / "Mods" / "Demo" / "content").has_value(), "no Deploy.exe, no SMF");
        writeFile(smf / "Deploy.exe", "");
        check(smfDirectoryForContent(smf / "Mods" / "Demo" / "content") == smf, "SMF's folder");
        check(smfDirectoryForContent(smf / "Mods" / "Demo" / "Content" / "") == smf, "any case, trailing separator");
        check(!smfDirectoryForContent(smf / "Mods" / "Demo" / "other").has_value(), "not a content folder");
        check(!smfDirectoryForContent(smf / "Elsewhere" / "Demo" / "content").has_value(), "not under Mods");
    }

    void testSmfModFromManifest() {
        const fs::path smf = freshDirectory("smf");
        writeFile(smf / "Mods" / "NavKitDemoMod" / "manifest.json",
            R"({"$schema": "x", "version": "0.1.0", "id": "AtomicForce.NavKitDemoMod", "name": "NavKit Demo Mod",
                "contentFolders": ["content"]})");
        const SmfMod mod = smfModForContent(smf / "Mods" / "NavKitDemoMod" / "content");
        checkEqual(mod.id, "AtomicForce.NavKitDemoMod", "the manifest's id");
        checkEqual(mod.name, "NavKit Demo Mod", "the manifest's name");
        check(!mod.hasOptions && mod.defaultOptions.empty(), "no options");

        writeFile(smf / "Mods" / "Opt" / "manifest.json",
            "// JSON5\n{ id: 'Test.Options', name: \"Options Mod\", options: [\n"
            "  {type: 'checkbox', name: 'On', enabledByDefault: true},\n"
            "  {type: 'checkbox', name: 'Off', enabledByDefault: false},\n"
            "  {type: 'select', group: 'Colour', name: 'Red', enabledByDefault: true},\n"
            "  {type: 'select', group: 'Colour', name: 'Blue'},\n"
            "  {type: 'requirement', name: 'Req', mods: [], enabledByDefault: true},\n] }\n");
        const SmfMod options = smfModForContent(smf / "Mods" / "Opt" / "content");
        checkEqual(options.id, "Test.Options", "a JSON5 manifest's id");
        check(options.hasOptions, "the manifest has options");
        checkEqual(joined(options.defaultOptions), "On, Colour:Red", "the options on by default, as SMF writes them");

        fs::create_directories(smf / "Mods" / "Plain" / "content");
        const SmfMod plain = smfModForContent(smf / "Mods" / "Plain" / "content");
        checkEqual(plain.id, "Plain", "a mod without a manifest is its folder name");
        checkEqual(smfModForContent(smf / "Mods" / "NavKitDemoMod" / "content" / "").id, "AtomicForce.NavKitDemoMod",
            "a content folder with a trailing separator");
    }

    void testEnableSmfModInSmfConfig() {
        const fs::path smf = freshDirectory("smf");
        // As SMF writes config.json: JSON5 with unquoted keys and single quotes.
        const std::string config =
            R"({runtimePath:'..\\Runtime',loadOrder:['Other.Mod'],modOptions:{'Other.Mod':['A']},developerMode:true})";
        writeFile(smf / "config.json", config);
        const SmfMod mod{"AtomicForce.NavKitDemoMod", "NavKit Demo Mod", false, {}};
        check(enableSmfMod(smf, mod), "the mod was enabled");
        checkEqual(readFile(smf / "config.json"),
            R"({runtimePath:'..\\Runtime',loadOrder:['Other.Mod','AtomicForce.NavKitDemoMod'],modOptions:{'Other.Mod':['A']},developerMode:true})",
            "the mod is added last and nothing else changes");
        check(!enableSmfMod(smf, mod), "an enabled mod is left alone");
    }

    void testEnableSmfModWithOptionsAndComments() {
        const fs::path smf = freshDirectory("smf");
        writeFile(smf / "config.json",
            "// SMF config\n{\n  \"loadOrder\": [\"Other.Mod\", /* first */],\n  modOptions: {'Other.Mod': "
            "['A'],},\n}\n");
        const SmfMod mod{"Test.Options", "Options Mod", true, {"On", "Colour:Red"}};
        check(enableSmfMod(smf, mod), "the mod was enabled");
        checkEqual(readFile(smf / "config.json"),
            "// SMF config\n{\n  \"loadOrder\": [\"Other.Mod\", /* first */'Test.Options'],\n"
            "  modOptions: {'Other.Mod': ['A'],'Test.Options':['On','Colour:Red']},\n}\n",
            "trailing commas and comments are kept, and the default options are added");
    }

    void testEnableSmfModKeepsChosenOptions() {
        const fs::path smf = freshDirectory("smf");
        const std::string config = "{loadOrder:[],modOptions:{'Test.Options':['Off']}}";
        writeFile(smf / "config.json", config);
        check(enableSmfMod(smf, {"Test.Options", "Options Mod", true, {"On"}}), "the mod was enabled");
        checkEqual(readFile(smf / "config.json"), "{loadOrder:['Test.Options'],modOptions:{'Test.Options':['Off']}}",
            "options already chosen for the mod are kept");
    }

    void testEnableSmfModErrors() {
        const fs::path smf = freshDirectory("smf");
        const SmfMod mod{"A.B", "AB", false, {}};
        check(throwsWith([&] { enableSmfMod(smf, mod); }, "Could not open"), "a missing config.json");
        writeFile(smf / "config.json", "{modOptions:{}}");
        check(throwsWith([&] { enableSmfMod(smf, mod); }, "no loadOrder"), "a config.json without loadOrder");
        writeFile(smf / "config.json", "{loadOrder:['x',}");
        check(throwsWith([&] { enableSmfMod(smf, mod); }, "Could not read"), "a broken config.json");
        checkEqual(readFile(smf / "config.json"), "{loadOrder:['x',}", "a file that could not be read is unchanged");
    }
    void testFillMods() {
        using namespace NavKit::ModResources;
        const fs::path folder = fs::temp_directory_path() / "navkit-fill-mods-test";
        fs::remove_all(folder);
        const fs::path mod = folder / "mod";
        const fs::path content = mod / "content" / "chunk1";
        fs::create_directories(content);
        const auto write = [](const fs::path& file, const std::string& text) { std::ofstream(file) << text; };
        const std::string prim = "[assembly:/_pro/scenes/navkit/hma/prims/8000.prim].pc_prim";
        const std::string material = "[assembly:/_pro/scenes/navkit/knt/materials/a.mi].pc_mi";
        write(content / "brick.entity.json",
            "\"" + prim + "\" \"" + material + "\" \"" + prim + "\" \"[assembly:/_pro/a.prim].pc_prim\"");
        Check check = checkContent(content);
        checkEqual(check.references, size_t{3}, "references to converted files");
        ::check(check.missing == std::vector<std::string>{prim, material}, "the missing files should be named once");
        const std::string file = GlacierBrick::pathHash(prim, Scene::GAME_HM3) + ".PRIM";
        write(content / file, "x");
        check = checkContent(content);
        checkEqual(check.missing.size(), size_t{2}, "a PRIM without its .meta.json is missing");
        write(content / (file + ".meta.json"), "{}");
        check = checkContent(content);
        ::check(check.missing == std::vector<std::string>{material}, "the PRIM should be found");
        fs::rename(content, mod / "content" / "base");
        check = checkContent(mod / "content" / "base");
        checkEqual(check.missing.size(), size_t{2}, "an SMF v3 mod needs the PRIM's .metadata.json");
        write(mod / "content" / "base" / (file + ".metadata.json"), "{}");
        check = checkContent(mod / "content" / "base");
        ::check(check.missing == std::vector<std::string>{material}, "the PRIM of an SMF v3 mod should be found");

        const fs::path scene = mod / "scene" / "output.nav.json";
        fs::create_directories(scene.parent_path());
        write(scene, "{}");
        ::check(!modOfScene(scene), "a folder without manifest.json is no mod");
        Installs installs{folder, {}, folder / "blender.exe"};
        ::check(problem({scene, mod}, installs).find("manifest.json") != std::string::npos, "no mod folder");
        write(mod / "manifest.json", "{}");
        ::check(modOfScene(scene) == mod, "the scene is in the mod");
        ::check(problem({scene, mod}, installs).find("Blender") != std::string::npos, "no Blender");
        write(installs.blender, "");
        checkEqual(problem({scene, mod}, installs), "", "nothing in the way");
        ::check(problem({folder / "other.nav.json", mod}, installs).find("no scene") != std::string::npos, "no scene");
        installs.absolution.clear();
        ::check(problem({scene, mod}, installs).find("Absolution") != std::string::npos, "no game folder");
        fs::remove_all(folder);
    }

    void testCancel() {
        namespace live = NavKit::LivePipeline;
        live::resetCancel();
        check(!live::cancelRequested(), "no cancel at first");
        live::throwIfCancelled();
        check(live::sleepUnlessCancelled(std::chrono::milliseconds(10)), "a sleep without a cancel finishes");
        live::cancel();
        check(live::cancelRequested(), "cancel is requested");
        const auto start = std::chrono::steady_clock::now();
        check(!live::sleepUnlessCancelled(std::chrono::seconds(30)), "a sleep after a cancel reports it");
        check(
            std::chrono::steady_clock::now() - start < std::chrono::seconds(1), "a sleep after a cancel ends at once");
        check(throwsWith([] { live::throwIfCancelled(); }, "closing"), "throwIfCancelled throws after a cancel");
        bool cancelledType = false;
        try {
            live::throwIfCancelled();
        } catch (const live::Cancelled&) {
            cancelledType = true;
        }
        check(cancelledType, "throwIfCancelled throws Cancelled");
#ifdef _WIN32
        bool runThrew = false;
        try {
            unsigned long exitCode = 0;
            live::runLoggedCommand("cmd.exe", {}, fs::temp_directory_path(), freshDirectory("cancel") / "log.txt",
                std::chrono::minutes(1), exitCode);
        } catch (const live::Cancelled&) {
            runThrew = true;
        }
        check(runThrew, "runLoggedCommand starts nothing after a cancel");
#endif
        live::resetCancel();
        check(!live::cancelRequested(), "resetCancel clears the cancel");
    }
} // namespace

int main() {
    // Resources such as hash_list_filtered.txt are read from the source tree.
    NavKit::LivePipeline::setResourceDirectory(fs::path(NAVKIT_TEST_SOURCE_DIR) / "src" / "resource");
    // The launch check logs what it sees; keep the test output to the results.
    NavKit::LivePipeline::setLogSink([](NavKit::LivePipeline::LogLevel, const std::string&) {});

    runTest("text helpers", testTextHelpers);
    runTest("scene template hash", testSceneTemplateHash);
    runTest("mission display name", testMissionDisplayName);
    runTest("named scene of a resource", testNamedScene);
    runTest("output folders", testOutputFolders);
    runTest("clear mission folders", testClearMissionFolders);
    runTest("is inside directory", testIsInsideDirectory);
    runTest("file helpers", testFileHelpers);
    runTest("keep source files", testKeepSourceFiles);
    runTest("mission project", testMissionProject);
    runTest("list of files", testListOfFiles);
    runTest("mission brick resources", testMissionBrickResources);
    runTest("scatter data", testWriteScatterData);
    runTest("partition names", testPartitionNames);
    runTest("SMF v3 mod", testSmfV3Mod);
    runTest("SMF v3 deploy log", testSmfV3DeployLog);
    runTest("extracted file name", testExtractedFileName);
    runTest("deployed contents", testDeployedContents);
    runTest("sort missions by scene", testSortMissionsByScene);
    runTest("append to queue", testAppendToQueue);
    runTest("move queued missions", testMoveQueued);
    runTest("--queue arguments", testMissionsForQueueArguments);
    runTest("scene path from input", testScenePathFromInput);
    runTest("new missions", testNewMissions);
    runTest("new scene resource path", testNewSceneResourcePath);
    runTest("mission scan round trip", testMissionScanRoundTrip);
    runTest("mission scan rejects", testMissionScanRejects);
    runTest("launch through the main menu", testLaunchThroughMainMenu);
    runTest("launch through boot", testLaunchThroughBoot);
    runTest("launch reported directly", testLaunchReportedDirectly);
    runTest("launch of another scene", testLaunchOfAnotherScene);
    runTest("main menu after the mission", testLaunchToMainMenuAfterTheMission);
    runTest("launch not confirmed", testLaunchNotConfirmed);
    runTest("launch ignores other messages", testLaunchIgnoresOtherMessages);
    runTest("auto_load_scene added and restored", testAutoLoadSceneAddedAndRestored);
    runTest("auto_load_scene replaces and restores", testAutoLoadSceneReplacesAndRestoresExisting);
    runTest("auto_load_scene without [sdk]", testAutoLoadSceneWithoutSdkSection);
    runTest("SMF directory for content", testSmfDirectoryForContent);
    runTest("SMF mod from manifest", testSmfModFromManifest);
    runTest("enable SMF mod", testEnableSmfModInSmfConfig);
    runTest("enable SMF mod with options and comments", testEnableSmfModWithOptionsAndComments);
    runTest("enable SMF mod keeps chosen options", testEnableSmfModKeepsChosenOptions);
    runTest("enable SMF mod errors", testEnableSmfModErrors);
    runTest("fill downloaded mods", testFillMods);
    runTest("cancel", testCancel);

    std::cout << (failures == 0 ? "All bulk generation tests passed.\n"
                                : std::to_string(failures) + " bulk generation tests failed.\n");
    return failures == 0 ? 0 : 1;
}
