#include "../../include/NavKit/module/Gfxf.h"
#include "../../include/NavKit/module/RecentFiles.h"
#include "../../include/NavKit/util/FilteredListPicker.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <ranges>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include <GL/glew.h>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <stb_image.h>
#include <wx/app.h>
#include <wx/arrstr.h>
#include <wx/button.h>
#include <wx/choice.h>
#include <wx/clrpicker.h>
#include <wx/hyperlink.h>
#include <wx/listbox.h>
#include <wx/msgdlg.h>
#include <wx/notebook.h>
#include <wx/panel.h>
#include <wx/process.h>
#include <wx/scrolwin.h>
#include <wx/sizer.h>
#include <wx/slider.h>
#include <wx/spinctrl.h>
#include <wx/statbox.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/utils.h>

#include <navkit-rpkg-lib.h>
#include "../../include/NavWeakness/NavWeakness.h"
#include "../../include/NavKit/UiIds.h"
#include "../../include/NavKit/module/Gui.h"
#include "../../include/NavKit/module/Logger.h"
#include "../../include/NavKit/module/Menu.h"
#include "../../include/NavKit/module/Navp.h"
#include "../../include/NavKit/module/Project.h"
#include "../../include/NavKit/module/NavKitSettings.h"
#include "../../include/NavKit/module/ProjectSettings.h"
#include "../../include/NavKit/module/Rpkg.h"
#include "../../include/NavKit/module/SceneMesh.h"
#include "../../include/NavKit/module/Scene.h"
#include "../../include/NavKit/module/WxApplication.h"
#include "../../include/NavKit/util/CommandRunner.h"
#include "../../include/NavKit/util/FileUtil.h"
#include "../../include/NavKit/util/GfxMapAlignment.h"
#include "../../include/NavKit/util/GfxMapLayerSwf.h"
#include "../../include/NavKit/util/NavMeshTriangles.h"
#include "../../include/NavKit/render/Mesh.h"
#include "../../include/NavKit/module/Scda.h"
#include "../../include/NavKit/util/ScatterData.h"

std::map<std::string, std::string> Gfxf::gfxfHashIoiStringMap{};
std::mutex Gfxf::gfxfHashIoiStringMapMutex;
wxDialog* Gfxf::hGfxfDialog = nullptr;
wxDialog* Gfxf::hGfxfSettingsDialog = nullptr;

namespace {
    std::vector<unsigned char> readFileBytes(const std::filesystem::path& path) {
        std::ifstream file(path, std::ios::binary);
        if (!file) {
            return {};
        }
        std::vector<char> bytes{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
        if (bytes.empty() || bytes.size() > static_cast<size_t>(std::numeric_limits<int>::max())) {
            return {};
        }
        return std::vector<unsigned char>(bytes.begin(), bytes.end());
    }

    // Whether an RGBA pixel of an exported map layer is its backdrop: transparent, or the canvas and water colour
    // the official maps fill their background with. Floors and walls never use it, so it can be cleared to show the
    // scene through. (A map's corner pixel is no guide: where land reaches the corner it is floor-coloured.)
    bool isMapBackdrop(const unsigned char* rgba) {
        constexpr std::array<int, 3> backdrop = {0x1c, 0x1e, 0x20};
        constexpr int tolerance = 8;
        return rgba[3] == 0 ||
            (std::abs(rgba[0] - backdrop[0]) <= tolerance && std::abs(rgba[1] - backdrop[1]) <= tolerance &&
                std::abs(rgba[2] - backdrop[2]) <= tolerance);
    }

    bool prepareFfdecInput(const std::filesystem::path& inputPath, const std::filesystem::path& outputDirectory,
        std::filesystem::path& ffdecInput, std::string& error) {
        ffdecInput = inputPath;
        std::ifstream input(inputPath, std::ios::binary);
        std::array<unsigned char, 4> signature{};
        input.read(reinterpret_cast<char*>(signature.data()), static_cast<std::streamsize>(signature.size()));
        // GFXF containers use 'F' here; only patch raw GFX files with a numeric format version.
        if (input.gcount() != static_cast<std::streamsize>(signature.size()) || signature[0] != 'G' ||
            signature[1] != 'F' || signature[2] != 'X' || signature[3] >= 0x20) {
            return true;
        }

        constexpr size_t gfxTagStreamOffset = 21;
        std::vector<unsigned char> bytes = readFileBytes(inputPath);
        if (bytes.size() < gfxTagStreamOffset) {
            error = "Could not read the GFX file's tag stream.";
            return false;
        }

        bool patched = false;
        bool foundEndTag = false;
        size_t position = gfxTagStreamOffset;
        while (position < bytes.size()) {
            if (bytes.size() - position < 2) {
                error = "The GFX file contains a truncated tag header.";
                return false;
            }
            const size_t tagHeader =
                static_cast<size_t>(bytes[position]) | (static_cast<size_t>(bytes[position + 1]) << 8);
            const size_t tagCode = tagHeader >> 6;
            size_t tagLength = tagHeader & 0x3f;
            position += 2;
            if (tagLength == 0x3f) {
                if (bytes.size() - position < 4) {
                    error = "The GFX file contains a truncated long tag header.";
                    return false;
                }
                tagLength = static_cast<size_t>(bytes[position]) | (static_cast<size_t>(bytes[position + 1]) << 8) |
                    (static_cast<size_t>(bytes[position + 2]) << 16) | (static_cast<size_t>(bytes[position + 3]) << 24);
                position += 4;
            }
            if (tagLength > bytes.size() - position) {
                error = "The GFX file contains a tag that extends beyond the end of the file.";
                return false;
            }
            if (tagCode == 39) {
                if (tagLength < 4) {
                    error = "The GFX file contains a malformed sprite definition.";
                    return false;
                }
                if (bytes[position + 2] == 0 && bytes[position + 3] == 0) {
                    bytes[position + 2] = 1;
                    patched = true;
                }
            }
            position += tagLength;
            if (tagCode == 0) {
                foundEndTag = true;
                break;
            }
        }
        if (!foundEndTag) {
            error = "The GFX file does not contain a complete tag stream.";
            return false;
        }
        if (!patched) {
            return true;
        }

        ffdecInput = outputDirectory / "gfxf-with-renderable-sprites.gfx";
        std::ofstream output(ffdecInput, std::ios::binary | std::ios::trunc);
        output.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        if (!output) {
            error = "Could not prepare the GFX file for map layer export.";
            return false;
        }
        return true;
    }

    bool isRegularFile(const std::filesystem::path& path) {
        std::error_code error;
        return std::filesystem::is_regular_file(path, error) && !error;
    }

    bool isGfxfContainer(const std::filesystem::path& path) {
        std::ifstream input(path, std::ios::binary);
        std::array<char, 4> signature{};
        input.read(signature.data(), static_cast<std::streamsize>(signature.size()));
        return input.gcount() == static_cast<std::streamsize>(signature.size()) &&
            std::string_view(signature.data(), signature.size()) == "BIN1";
    }

    bool isRawGfx(const std::filesystem::path& path) {
        std::ifstream input(path, std::ios::binary);
        std::array<char, 3> signature{};
        input.read(signature.data(), static_cast<std::streamsize>(signature.size()));
        return input.gcount() == static_cast<std::streamsize>(signature.size()) &&
            std::string_view(signature.data(), signature.size()) == "GFX";
    }

    std::string pathToUtf8(const std::filesystem::path& path) {
        const auto value = path.u8string();
        return {reinterpret_cast<const char*>(value.data()), value.size()};
    }

    std::filesystem::path findExecutableInPath(const wxString& executableName) {
        wxString searchPath;
        if (!wxGetEnv("PATH", &searchPath)) {
            return {};
        }

#ifdef _WIN32
        constexpr wxChar pathSeparator = ';';
#else
        constexpr wxChar pathSeparator = ':';
#endif

        const wxScopedCharBuffer nameBuffer = executableName.ToUTF8();
        if (!nameBuffer) {
            return {};
        }
        size_t start = 0;
        while (start < searchPath.length()) {
            const size_t end = searchPath.find(pathSeparator, start);
            const wxString directory =
                end == wxString::npos ? searchPath.Mid(start) : searchPath.Mid(start, end - start);
            const wxScopedCharBuffer directoryBuffer = directory.ToUTF8();
            if (directoryBuffer) {
                const std::filesystem::path candidate =
                    std::filesystem::u8path(directoryBuffer.data()) / std::filesystem::u8path(nameBuffer.data());
                if (isRegularFile(candidate)) {
                    return candidate;
                }
            }
            if (end == wxString::npos) {
                break;
            }
            start = end + 1;
        }
        return {};
    }

    long executeFfdec(const std::vector<wxString>& arguments) {
        if (wxTheApp == nullptr || wxIsMainThread()) {
#ifdef _WIN32
            // Only the main thread handles events, so it can't wait for one, as when NavKit's tests build a map.
            std::vector<std::wstring> quoted;
            for (const wxString& argument : arguments) {
                quoted.push_back(L"\"" + argument.ToStdWstring() + L"\"");
            }
            std::vector<const wchar_t*> argv;
            for (const std::wstring& argument : quoted) {
                argv.push_back(argument.c_str());
            }
            argv.push_back(nullptr);
            return static_cast<long>(_wspawnvp(_P_WAIT, arguments.front().ToStdWstring().c_str(), argv.data()));
#else
            return -1;
#endif
        }

        struct ProcessState {
            std::mutex mutex;
            std::condition_variable terminatedCondition;
            bool terminated = false;
            long exitCode = -1;
        };
        auto processState = std::make_shared<ProcessState>();
        auto launchResult = std::make_shared<std::promise<std::pair<long, wxProcess*>>>();
        std::future<std::pair<long, wxProcess*>> launchFuture = launchResult->get_future();

        wxTheApp->CallAfter([arguments, processState, launchResult] {
            auto* process = new wxProcess(wxPROCESS_DEFAULT);
            process->Bind(wxEVT_END_PROCESS, [processState](wxProcessEvent& event) {
                {
                    std::lock_guard lock(processState->mutex);
                    processState->exitCode = event.GetExitCode();
                    processState->terminated = true;
                }
                processState->terminatedCondition.notify_one();
            });

            std::vector<const wxChar*> argv;
            argv.reserve(arguments.size() + 1);
            for (const wxString& argument : arguments) {
                argv.push_back(argument.c_str());
            }
            argv.push_back(nullptr);
            const long processId = wxExecute(argv.data(), wxEXEC_ASYNC | wxEXEC_HIDE_CONSOLE, process);
            if (processId <= 0) {
                delete process;
                launchResult->set_value({0, nullptr});
                return;
            }
            launchResult->set_value({processId, process});
        });

        const auto [processId, process] = launchFuture.get();
        if (processId <= 0 || process == nullptr) {
            return -1;
        }
        {
            std::unique_lock lock(processState->mutex);
            processState->terminatedCondition.wait(lock, [&processState] { return processState->terminated; });
        }

        auto cleanupResult = std::make_shared<std::promise<void>>();
        std::future<void> cleanupFuture = cleanupResult->get_future();
        wxTheApp->CallAfter([process, cleanupResult] {
            delete process;
            cleanupResult->set_value();
        });
        cleanupFuture.wait();
        return processState->exitCode;
    }

    // How to start FFDec's CLI: the program and the arguments that go before FFDec's own. Empty when FFDec is missing.
    struct FfdecCommand {
        std::vector<wxString> prefix;
    };

    // Thrown when FFDec could not be started because no suitable Java could be found or started.
    struct JavaMissingError : std::runtime_error {
        using std::runtime_error::runtime_error;
    };

    constexpr int minimumJavaVersion = 8;
    constexpr auto javaDownloadUrl = "https://adoptium.net/temurin/releases/?os=windows&arch=x64&package=jre";

    wxString pathToWx(const std::filesystem::path& path) {
        return wxString::FromUTF8(pathToUtf8(path));
    }

    // Whether an FFDec run that ended with `exitCode` means Java is missing: the process did not start, or the
    // bundled Windows launcher found no suitable Java (it exits with -1 then).
    bool isJavaMissingExit(const long exitCode) {
        return exitCode == -1;
    }

    // The Java major version named by the release file of a Java home, or 0 when it has none.
    int javaHomeMajorVersion(const std::filesystem::path& javaHome) {
        std::ifstream input(javaHome / "release");
        std::string line;
        constexpr std::string_view key = "JAVA_VERSION=";
        while (std::getline(input, line)) {
            if (!line.starts_with(key)) {
                continue;
            }
            std::string value = line.substr(key.size());
            std::erase(value, '"');
            if (value.starts_with("1.")) {
                value.erase(0, 2); // 1.8.0_392 is Java 8
            }
            int major = 0;
            for (const char character : value) {
                if (!std::isdigit(static_cast<unsigned char>(character)) || major > 1000) {
                    break;
                }
                major = major * 10 + (character - '0');
            }
            return major;
        }
        return 0;
    }

    // Java from JAVA_HOME or the PATH that is new enough for FFDec, or an empty path.
    std::filesystem::path findJavaExecutable() {
#ifdef _WIN32
        const wxString javaName = "java.exe";
#else
        const wxString javaName = "java";
#endif
        std::vector<std::filesystem::path> candidates;
        wxString javaHome;
        if (wxGetEnv("JAVA_HOME", &javaHome) && !javaHome.empty()) {
            const auto homeBuffer = javaHome.ToUTF8();
            const auto nameBuffer = javaName.ToUTF8();
            if (homeBuffer && nameBuffer) {
                candidates.push_back(
                    std::filesystem::u8path(homeBuffer.data()) / "bin" / std::filesystem::u8path(nameBuffer.data()));
            }
        }
        candidates.push_back(findExecutableInPath(javaName));

        for (const auto& candidate : candidates) {
            if (candidate.empty() || !isRegularFile(candidate)) {
                continue;
            }
            // Resolve links, such as those in Oracle's javapath folder, to the Java home they belong to.
            std::error_code error;
            std::filesystem::path resolved = std::filesystem::canonical(candidate, error);
            if (error) {
                resolved = candidate;
            }
            const int version = javaHomeMajorVersion(resolved.parent_path().parent_path());
            // A java with no release file beside it is a shim or an unusual layout; trust it to be new enough.
            if (version == 0 || version >= minimumJavaVersion) {
                return candidate;
            }
            Logger::log(NK_WARN, "Ignoring Java %d at %s: FFDec needs Java %d or newer.", version,
                pathToUtf8(candidate).c_str(), minimumJavaVersion);
        }
        return {};
    }

    FfdecCommand findFfdecCommand() {
        wxString configuredPath;
        if (wxGetEnv("FFDEC_PATH", &configuredPath) && !configuredPath.empty()) {
            const auto buffer = configuredPath.ToUTF8();
            if (buffer) {
                const std::filesystem::path path = std::filesystem::u8path(buffer.data());
                if (isRegularFile(path)) {
                    return {{pathToWx(path)}};
                }
            }
        }

        const std::filesystem::path bundledDirectory = FileUtil::getApplicationResourcePath("ffdec");
#ifdef _WIN32
        // The bundled ffdec-cli.exe launcher finds Java only through the registry entries Java installers write, so
        // it misses Java from a zip, a package manager or an IDE. Run FFDec's jar with Java from JAVA_HOME or the
        // PATH when there is one, and leave the registry search to the launcher otherwise.
        const std::filesystem::path bundledJar = bundledDirectory / "ffdec-cli.jar";
        if (isRegularFile(bundledJar)) {
            const std::filesystem::path java = findJavaExecutable();
            if (!java.empty()) {
                return {{pathToWx(java), "-Djava.net.preferIPv4Stack=true", "-Djna.nosys=true",
                    "-Djava.util.Arrays.useLegacyMergeSort=true", "-jar", pathToWx(bundledJar)}};
            }
        }
#endif
        const std::array<wxString, 3> executableNames = {
#ifdef _WIN32
            "ffdec-cli.exe", "ffdec.exe", "ffdec-cli"
#else
            "ffdec", "ffdec.sh", "ffdec-cli"
#endif
        };
        for (const wxString& executableName : executableNames) {
            const wxScopedCharBuffer nameBuffer = executableName.ToUTF8();
            if (nameBuffer) {
                const std::filesystem::path bundledCandidate =
                    bundledDirectory / std::filesystem::u8path(nameBuffer.data());
                if (isRegularFile(bundledCandidate)) {
                    return {{pathToWx(bundledCandidate)}};
                }
            }
            const std::filesystem::path pathCandidate = findExecutableInPath(executableName);
            if (!pathCandidate.empty()) {
                return {{pathToWx(pathCandidate)}};
            }
        }

#ifdef _WIN32
        const std::array<std::filesystem::path, 2> commonInstallPaths = {
            std::filesystem::path("C:/Program Files (x86)/FFDec/ffdec-cli.exe"),
            std::filesystem::path("C:/Program Files/FFDec/ffdec-cli.exe")};
        for (const auto& path : commonInstallPaths) {
            if (isRegularFile(path)) {
                return {{pathToWx(path)}};
            }
        }
#endif
        return {};
    }

    // Tells the user to install Java, with a link to a recommended download. Call on the main thread.
    void showJavaRequiredDialog(const wxString& title) {
        Logger::log(
            NK_ERROR, "FFDec could not run because no Java %d or newer could be found or started.", minimumJavaVersion);
        wxDialog dialog(getMainFrame(), wxID_ANY, title);
        auto* sizer = new wxBoxSizer(wxVERTICAL);
        const wxString message = wxString::Format(
            "NavKit uses FFDec to open and build GFX map files, and FFDec needs Java %d or newer. No suitable Java "
            "installation could be found or started.\n\n"
            "Install Java, then try again. A recommended version is Eclipse Adoptium Temurin: on its download page, "
            "choose the "
            "Windows x64 JRE and download the .msi installer.",
            minimumJavaVersion);
        auto* text = new wxStaticText(&dialog, wxID_ANY, message);
        text->Wrap(dialog.FromDIP(440));
        sizer->Add(text, 0, wxALL, dialog.FromDIP(12));
        sizer->Add(new wxHyperlinkCtrl(&dialog, wxID_ANY, "Download Adoptium Temurin", javaDownloadUrl), 0,
            wxLEFT | wxRIGHT | wxBOTTOM, dialog.FromDIP(12));
        sizer->Add(dialog.CreateStdDialogButtonSizer(wxOK), 0, wxEXPAND | wxALL, dialog.FromDIP(8));
        dialog.SetSizerAndFit(sizer);
        dialog.CentreOnParent();
        dialog.ShowModal();
    }

    void showGfxfError(const std::string& message) {
        Logger::log(NK_ERROR, "%s", message.c_str());
        wxMessageBox(wxString::FromUTF8(message), "GFXF load failed", wxOK | wxICON_ERROR, getMainFrame());
    }

    // The settings dialog's page with the options of the style that maps are drawn in.
    wxWindow* createStylePage(wxWindow* parent) {
        auto* page = new wxPanel(parent);
        auto* layout = new wxBoxSizer(wxVERTICAL);
        auto* intro = new wxStaticText(page, wxID_ANY,
            "Project Settings. The colours recolour the map NavKit built at once; the other options apply to the "
            "next map it builds.");
        intro->Wrap(page->FromDIP(560));
        layout->Add(intro, 0, wxLEFT | wxRIGHT | wxTOP, 10);

        wxArrayString presetNames;
        presetNames.Add("(Choose...)");
        presetNames.Add("NavKit's defaults");
        for (const GfxMapStyle::Preset& preset : Gfxf::stylePresets()) {
            presetNames.Add(wxString::FromUTF8(preset.name));
        }
        auto* presetRow = new wxBoxSizer(wxHORIZONTAL);
        presetRow->Add(new wxStaticText(page, wxID_ANY, "Use the style of:"), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 8);
        auto* presetChoice =
            new wxChoice(page, IDC_CHOICE_GFXF_STYLE_PRESET, wxDefaultPosition, wxDefaultSize, presetNames);
        presetChoice->SetSelection(0);
        presetChoice->SetToolTip("Sets all options below to those that come closest to an official map.");
        presetRow->Add(presetChoice, 1);
        layout->Add(presetRow, 0, wxEXPAND | wxALL, 10);

        auto* scrolled = new wxScrolledWindow(page, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxVSCROLL);
        scrolled->SetScrollRate(0, 16);
        auto* groups = new wxBoxSizer(wxVERTICAL);
        const auto changed = [presetChoice](const std::string& key, const std::string& value) {
            GfxMapStyle::setValue(Gfxf::getInstance().mapStyle, key, value);
            Gfxf::getInstance().saveSettings();
            presetChoice->SetSelection(0);
            Menu::updateMenuState();
        };
        // What shows each option's value, and the colour of each tone that an option chooses.
        auto showValues = std::make_shared<std::vector<std::function<void()>>>();
        auto showSwatches = std::make_shared<std::vector<std::function<void()>>>();
        const auto showAllSwatches = [showSwatches] {
            for (const std::function<void()>& show : *showSwatches) {
                show();
            }
        };
        wxFlexGridSizer* grid = nullptr;
        wxWindow* box = nullptr;
        std::string group;
        for (const GfxMapStyle::Option& option : GfxMapStyle::options()) {
            if (grid == nullptr || option.group != group) {
                group = option.group;
                auto* boxSizer = new wxStaticBoxSizer(wxVERTICAL, scrolled, wxString::FromUTF8(group));
                box = boxSizer->GetStaticBox();
                grid = new wxFlexGridSizer(2, 6, 8);
                grid->AddGrowableCol(1, 1);
                boxSizer->Add(grid, 1, wxEXPAND | wxALL, 6);
                groups->Add(boxSizer, 0, wxEXPAND | wxALL, 6);
            }
            auto* label = new wxStaticText(box, wxID_ANY, wxString::FromUTF8(option.label) + ":");
            label->SetToolTip(wxString::FromUTF8(option.help));
            grid->Add(label, 0, wxALIGN_CENTER_VERTICAL);
            wxWindow* control = nullptr;
            const std::string key = option.key;
            if (option.kind == GfxMapStyle::Kind::Choice) {
                wxArrayString names;
                for (const auto& name : option.choices | std::views::values) {
                    names.Add(wxString::FromUTF8(name));
                }
                auto* choice = new wxChoice(box, wxID_ANY, wxDefaultPosition, wxDefaultSize, names);
                choice->Bind(wxEVT_CHOICE, [changed, showAllSwatches, &option](const wxCommandEvent& event) {
                    if (event.GetInt() >= 0 && static_cast<size_t>(event.GetInt()) < option.choices.size()) {
                        changed(option.key, option.choices[static_cast<size_t>(event.GetInt())].first);
                        showAllSwatches();
                    }
                });
                // So that scrolling the page does not change what is under the pointer.
                choice->Bind(wxEVT_MOUSEWHEEL,
                    [scrolled](wxMouseEvent& event) { scrolled->GetEventHandler()->ProcessEvent(event); });
                showValues->push_back([choice, &option] {
                    const std::string value = GfxMapStyle::value(Gfxf::getInstance().mapStyle, option.key);
                    const auto found = std::ranges::find(option.choices, value, &GfxMapStyle::Choice::first);
                    choice->SetSelection(static_cast<int>(found - option.choices.begin()));
                });
                control = choice;
                if (GfxMapStyle::choosesTone(option)) {
                    // A small square of the chosen tone's colour beside the choice.
                    auto* swatch =
                        new wxPanel(box, wxID_ANY, wxDefaultPosition, box->FromDIP(wxSize(16, 16)), wxBORDER_SIMPLE);
                    showSwatches->push_back([swatch, key, box] {
                        const GfxMapStyle::Style& style = Gfxf::getInstance().mapStyle;
                        const std::string color = GfxMapStyle::toneColor(style, GfxMapStyle::value(style, key));
                        swatch->SetBackgroundColour(
                            color.empty() ? box->GetBackgroundColour() : wxColour(wxString::FromUTF8(color)));
                        swatch->SetToolTip(
                            color.empty() ? wxString("No colour of its own") : wxString::FromUTF8(color));
                        swatch->Refresh();
                    });
                    auto* row = new wxBoxSizer(wxHORIZONTAL);
                    row->Add(choice, 1, wxALIGN_CENTER_VERTICAL);
                    row->Add(swatch, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, 6);
                    choice->SetToolTip(wxString::FromUTF8(option.help));
                    grid->Add(row, 1, wxEXPAND);
                    continue;
                }
            } else if (option.kind == GfxMapStyle::Kind::Color) {
                auto* picker = new wxColourPickerCtrl(box, wxID_ANY, *wxBLACK, wxDefaultPosition, wxDefaultSize,
                    wxCLRP_DEFAULT_STYLE | wxCLRP_USE_TEXTCTRL);
                picker->Bind(
                    wxEVT_COLOURPICKER_CHANGED, [changed, showAllSwatches, key](const wxColourPickerEvent& event) {
                        changed(key, event.GetColour().GetAsString(wxC2S_HTML_SYNTAX).Lower().utf8_string());
                        showAllSwatches();
                        // The map NavKit built shows the new colour at once.
                        Gfxf::getInstance().recolor();
                    });
                showValues->push_back([picker, key] {
                    picker->SetColour(
                        wxColour(wxString::FromUTF8(GfxMapStyle::value(Gfxf::getInstance().mapStyle, key))));
                });
                control = picker;
            } else if (option.kind == GfxMapStyle::Kind::Number) {
                auto* spin = new wxSpinCtrlDouble(box, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize,
                    wxSP_ARROW_KEYS, option.minimum, option.maximum, 0.0, option.step);
                spin->SetDigits(option.step < 1.0 ? 1 : 0);
                spin->Bind(wxEVT_SPINCTRLDOUBLE, [changed, key](const wxSpinDoubleEvent& event) {
                    changed(key, wxString::FromCDouble(event.GetValue(), 1).ToStdString());
                });
                showValues->push_back(
                    [spin, key] { spin->SetValue(GfxMapStyle::numberValue(Gfxf::getInstance().mapStyle, key)); });
                control = spin;
            } else {
                auto* text = new wxTextCtrl(box, wxID_ANY);
                text->Bind(wxEVT_TEXT,
                    [changed, key](const wxCommandEvent& event) { changed(key, event.GetString().utf8_string()); });
                showValues->push_back([text, key] {
                    // Without an event, unlike SetValue.
                    text->ChangeValue(wxString::FromUTF8(GfxMapStyle::value(Gfxf::getInstance().mapStyle, key)));
                });
                control = text;
            }
            control->SetToolTip(wxString::FromUTF8(option.help));
            grid->Add(control, 1, wxEXPAND);
        }
        scrolled->SetSizer(groups);
        layout->Add(scrolled, 1, wxEXPAND);
        page->SetSizer(layout);
        const auto showAll = [showValues, showAllSwatches] {
            for (const std::function<void()>& show : *showValues) {
                show();
            }
            showAllSwatches();
        };
        showAll();
        presetChoice->Bind(wxEVT_CHOICE, [showAll](const wxCommandEvent& event) {
            const int selection = event.GetInt();
            const std::vector<GfxMapStyle::Preset>& presets = Gfxf::stylePresets();
            if (selection < 1 || static_cast<size_t>(selection) > presets.size() + 1) {
                return;
            }
            Gfxf& gfxf = Gfxf::getInstance();
            GfxMapStyle::Style style =
                selection == 1 ? GfxMapStyle::Style{} : presets[static_cast<size_t>(selection) - 2].style;
            // The official maps' styles keep NavKit's colours; its defaults are its default colours too.
            if (selection > 1) {
                for (const std::string& tone : GfxMapStyle::tones()) {
                    GfxMapStyle::setValue(style, GfxMapStyle::colorKey(tone),
                        GfxMapStyle::value(gfxf.mapStyle, GfxMapStyle::colorKey(tone)));
                }
            }
            const bool recolored = GfxMapStyle::palette(style) != GfxMapStyle::palette(gfxf.mapStyle);
            gfxf.mapStyle = std::move(style);
            gfxf.saveSettings();
            showAll();
            if (recolored) {
                gfxf.recolor();
            }
            Menu::updateMenuState();
        });
        return page;
    }

    void closeGfxfSettingsDialog() {
        if (Gfxf::hGfxfSettingsDialog != nullptr) {
            wxDialog* dialog = Gfxf::hGfxfSettingsDialog;
            Gfxf::hGfxfSettingsDialog = nullptr;
            dialog->Destroy();
        }
    }

    std::string spriteLayerName(const std::filesystem::path& path) {
        return GfxMapLayerSwf::spriteLayerName(pathToUtf8(path.parent_path().filename()));
    }

    // FFDec renders map layers at this many pixels per canvas unit (one unit is one metre in the game's maps).
    constexpr float ffdecZoom = 2.0f;
    // NavKit draws the layers of a map it built from their SVG at up to this many pixels per metre, and at most this
    // many pixels a layer.
    constexpr float svgPixelsPerMetre = 8.0f;
    constexpr size_t maximumSvgPixels = 16u * 1024u * 1024u;
    // The largest texture side NavKit draws a layer at: the GPU's limit, within reason.
    int maximumTextureSide() {
        GLint maxTextureSize = 0;
        glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTextureSize);
        return maxTextureSize > 0 ? std::clamp(static_cast<int>(maxTextureSize), 1024, 8192) : 8192;
    }

    struct PixelRect {
        int left = 0;
        int top = 0;
        int right = 0; // exclusive
        int bottom = 0;
    };

    // What a map layer draws besides its backdrop, with a margin, or the whole image when it draws nothing.
    PixelRect mapLayerCrop(const unsigned char* rgba, const int width, const int height) {
        int minX = width;
        int minY = height;
        int maxX = -1;
        int maxY = -1;
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                if (!isMapBackdrop(rgba + (static_cast<size_t>(y) * width + x) * 4)) {
                    minX = std::min(minX, x);
                    minY = std::min(minY, y);
                    maxX = std::max(maxX, x);
                    maxY = std::max(maxY, y);
                }
            }
        }
        if (maxX < minX || maxY < minY) {
            return {0, 0, width, height};
        }
        const int padding = std::max(2, std::max(width, height) / 100);
        return {std::max(0, minX - padding), std::max(0, minY - padding), std::min(width, maxX + padding + 1),
            std::min(height, maxY + padding + 1)};
    }

    std::vector<unsigned char> cropPixels(const unsigned char* rgba, const int width, const PixelRect& rect) {
        const int cropWidth = rect.right - rect.left;
        std::vector<unsigned char> cropped(static_cast<size_t>(cropWidth) * (rect.bottom - rect.top) * 4);
        for (int y = rect.top; y < rect.bottom; ++y) {
            std::copy_n(rgba + (static_cast<size_t>(y) * width + rect.left) * 4, static_cast<size_t>(cropWidth) * 4,
                cropped.data() + static_cast<size_t>(y - rect.top) * cropWidth * 4);
        }
        return cropped;
    }

    void clearMapBackdrop(std::vector<unsigned char>& rgba) {
        for (size_t pixel = 0; pixel < rgba.size(); pixel += 4) {
            if (isMapBackdrop(rgba.data() + pixel)) {
                rgba[pixel + 3] = 0;
            }
        }
    }

    // A layer from FFDec's PNG at ffdecZoom: map layers are cropped to what they draw, with the backdrop cleared.
    Gfxf::PreparedLayer preparePngLayer(
        const std::string& name, const std::vector<unsigned char>& png, const int maximumSide) {
        int width = 0;
        int height = 0;
        unsigned char* pixels =
            stbi_load_from_memory(png.data(), static_cast<int>(png.size()), &width, &height, nullptr, STBI_rgb_alpha);
        if (pixels == nullptr || width <= 0 || height <= 0 || width > maximumSide || height > maximumSide) {
            if (pixels != nullptr) {
                stbi_image_free(pixels);
            }
            throw std::runtime_error(
                "Could not decode an FFDec PNG layer or its dimensions exceed the OpenGL texture limit.");
        }
        Gfxf::PreparedLayer layer;
        layer.name = name;
        layer.placement.slice = GfxMapLayerSwf::layerSliceNumber(name);
        const PixelRect rect =
            layer.placement.slice >= 0 ? mapLayerCrop(pixels, width, height) : PixelRect{0, 0, width, height};
        layer.rgba = cropPixels(pixels, width, rect);
        stbi_image_free(pixels);
        if (layer.placement.slice >= 0) {
            clearMapBackdrop(layer.rgba);
        }
        layer.width = rect.right - rect.left;
        layer.height = rect.bottom - rect.top;
        layer.placement.cropOffset = glm::vec2(static_cast<float>(rect.left), static_cast<float>(rect.top)) / ffdecZoom;
        layer.placement.size = glm::vec2(static_cast<float>(layer.width), static_cast<float>(layer.height)) / ffdecZoom;
        layer.alignmentImage = {layer.width, layer.height, layer.rgba, ffdecZoom};
        return layer;
    }

    // A map layer from the SVG FFDec exported: drawn at FFDec's zoom to crop it and place it on the scene, and as
    // sharp as the GPU and memory allow to show it.
    Gfxf::PreparedLayer prepareSvgLayer(const std::string& name, const std::string& ffdecSvg, const int maximumSide) {
        const std::string svg = GfxMapSvg::inlineUses(ffdecSvg);
        const auto [svgWidth, svgHeight] = GfxMapSvg::size(svg);
        if (!(svgWidth > 0.0) || !(svgHeight > 0.0)) {
            throw std::runtime_error("A map layer's SVG has no size.");
        }
        const GfxMapSvg::Raster coarse = GfxMapSvg::rasterize(svg, 0.0, 0.0, svgWidth, svgHeight, ffdecZoom, 1 << 15);
        Gfxf::PreparedLayer layer;
        layer.name = name;
        layer.placement.slice = GfxMapLayerSwf::layerSliceNumber(name);
        const PixelRect rect = mapLayerCrop(coarse.rgba.data(), coarse.width, coarse.height);
        std::vector<unsigned char> alignment = cropPixels(coarse.rgba.data(), coarse.width, rect);
        clearMapBackdrop(alignment);
        layer.alignmentImage = {rect.right - rect.left, rect.bottom - rect.top, std::move(alignment), ffdecZoom};

        const double left = rect.left / ffdecZoom;
        const double top = rect.top / ffdecZoom;
        const double width = std::min(svgWidth - left, (rect.right - rect.left) / static_cast<double>(ffdecZoom));
        const double height = std::min(svgHeight - top, (rect.bottom - rect.top) / static_cast<double>(ffdecZoom));
        const double scale = std::min({static_cast<double>(svgPixelsPerMetre), maximumSide / std::max(width, height),
            std::sqrt(static_cast<double>(maximumSvgPixels) / std::max(width * height, 1.0))});
        GfxMapSvg::Raster sharp = GfxMapSvg::rasterize(svg, left, top, width, height, scale, maximumSide);
        clearMapBackdrop(sharp.rgba);
        layer.width = sharp.width;
        layer.height = sharp.height;
        layer.rgba = std::move(sharp.rgba);
        layer.placement.cropOffset = glm::vec2(static_cast<float>(left), static_cast<float>(top));
        layer.placement.size =
            glm::vec2(static_cast<float>(layer.width), static_cast<float>(layer.height)) / static_cast<float>(scale);
        return layer;
    }

    // Walls are matched where they cross this far above a layer's floor, like the GFX builder draws them.
    constexpr float sectionHeight = 1.2f;
    // A geometry placement is used only when it is this much better than a random one.
    constexpr float minimumAlignmentConfidence = 1.5f;

    struct Bounds {
        glm::vec3 minimum{std::numeric_limits<float>::max()};
        glm::vec3 maximum{std::numeric_limits<float>::lowest()};

        void add(const Bounds& other) {
            minimum = glm::min(minimum, other.minimum);
            maximum = glm::max(maximum, other.maximum);
        }

        [[nodiscard]] bool valid() const {
            return minimum.x <= maximum.x;
        }
    };

    // The world bounds of a map space config: of its volume boxes and the exported bounds. Some exports drop the
    // leading digit of entity IDs in references, so an unambiguous suffix match is accepted, like the GFX builder does.
    Bounds mapSpaceBounds(const Json::MapSpaceConfig& config, const std::vector<Json::Entity>& volumeBoxes) {
        Bounds bounds;
        for (const std::string& id : config.inclusions.data) {
            if (id.empty()) {
                continue;
            }
            const Json::Entity* volume = nullptr;
            int matches = 0;
            for (const Json::Entity& candidate : volumeBoxes) {
                if (candidate.id == id) {
                    volume = &candidate;
                    matches = 1;
                    break;
                }
                if (candidate.id.size() > id.size() && candidate.id.ends_with(id)) {
                    volume = &candidate;
                    ++matches;
                }
            }
            if (volume == nullptr || matches != 1) {
                continue;
            }
            const glm::quat rotation(volume->rotation.w, volume->rotation.x, volume->rotation.y, volume->rotation.z);
            const glm::vec3 half =
                glm::abs(glm::vec3(volume->scale.data.x, volume->scale.data.y, volume->scale.data.z)) * 0.5f;
            const glm::vec3 centre(volume->position.x, volume->position.y, volume->position.z);
            for (int corner = 0; corner < 8; ++corner) {
                const glm::vec3 local((corner & 1 ? 1.0f : -1.0f) * half.x, (corner & 2 ? 1.0f : -1.0f) * half.y,
                    (corner & 4 ? 1.0f : -1.0f) * half.z);
                const glm::vec3 point = centre + rotation * local;
                bounds.minimum = glm::min(bounds.minimum, point);
                bounds.maximum = glm::max(bounds.maximum, point);
            }
        }
        // The background may be defined by map markers alone; a layer needs volumes for its heights.
        if (config.bounds && (bounds.valid() || GfxMapLayerSwf::isBackgroundMapSpaceName(config.name))) {
            if (!bounds.valid()) {
                bounds.minimum.z = bounds.maximum.z = 0.0f;
            }
            bounds.minimum =
                glm::min(bounds.minimum, glm::vec3(config.bounds->minX, config.bounds->minY, bounds.minimum.z));
            bounds.maximum =
                glm::max(bounds.maximum, glm::vec3(config.bounds->maxX, config.bounds->maxY, bounds.maximum.z));
        }
        return bounds;
    }

    // The bounds of each map layer's volumes, in the order of the GFX builder's slices, of the background volumes,
    // and of the canvas: the background volumes, or else all of the layers' volumes and the land around them.
    struct MapSpaces {
        std::vector<Bounds> slices;
        Bounds background;
        Bounds canvas;
    };

    MapSpaces sceneMapSpaces() {
        const Scene& scene = Scene::getInstance();
        std::vector<Bounds> slices;
        Bounds background;
        Bounds all;
        for (const Json::MapSpaceConfig& config : scene.mapSpaceConfigs) {
            const Bounds bounds = mapSpaceBounds(config, scene.volumeBoxes);
            if (GfxMapLayerSwf::isBackgroundMapSpaceName(config.name)) {
                if (bounds.valid()) {
                    background.add(bounds);
                }
                continue;
            }
            slices.push_back(bounds);
            if (bounds.valid()) {
                all.add(bounds);
            }
        }
        if (background.valid()) {
            return {slices, background, background};
        }
        if (all.valid()) {
            // GfxMap.py draws the same canvas.
            const float margin =
                static_cast<float>(GfxMapStyle::numberValue(Gfxf::getInstance().mapStyle, "landMargin"));
            all.minimum -= glm::vec3(margin, margin, 0.0f);
            all.maximum += glm::vec3(margin, margin, 0.0f);
        }
        return {slices, background, all};
    }

} // namespace

bool Gfxf::canLoad() const {
    return !state.loading;
}

void Gfxf::handleOpenGfxfClicked() {
    const nfdu8filteritem_t filter = {"GFXF, GFX, and SWF files", "gfxf,gfx,swf"};
    if (char* fileName = FileUtil::openNfdLoadDialog(&filter, 1)) {
        const std::string path = fileName;
        NFD_FreePathU8(fileName);
        if (loadGfxfFromFile(path)) {
            RecentFiles::getInstance().add(RecentFiles::Kind::Gfxf, path);
        }
    }
}

void Gfxf::handleOpenGfxClicked() {
    const nfdu8filteritem_t filter = {"GFX files", "gfx"};
    if (char* fileName = FileUtil::openNfdLoadDialog(&filter, 1)) {
        const std::string path = fileName;
        NFD_FreePathU8(fileName);
        if (loadGfxfFromFile(path)) {
            RecentFiles::getInstance().add(RecentFiles::Kind::Gfxf, path);
        }
    }
}

bool Gfxf::loadGfxfFromFile(const std::string& fileName) {
    if (!isRegularFile(std::filesystem::u8path(fileName))) {
        showGfxfError("The selected GFXF/GFX/SWF file does not exist or is not a regular file.");
        return false;
    }
    if (!startLoad(fileName)) {
        return false;
    }
    source = FileSource::disk(fileName);
    return true;
}

bool Gfxf::extractGfxfFromRpkgs(const std::string& hash) {
    const std::filesystem::path outputFile =
        std::filesystem::u8path(NavKitSettings::getInstance().outputFolder) / "gfxf" / (hash + ".GFX");
    std::error_code removeError;
    std::filesystem::remove(outputFile, removeError);
    if (removeError) {
        showGfxfError("Could not remove the previous GFXF extraction: " + removeError.message());
        return false;
    }
    if (Rpkg::extractResourcesFromRpkgs({hash}, GFXF) != 0 || !isRegularFile(outputFile)) {
        showGfxfError("The RPKG library did not produce the expected GFX payload: " + pathToUtf8(outputFile));
        return false;
    }
    Gfxf& gfxf = getInstance();
    if (!gfxf.loadGfxfFromFile(pathToUtf8(outputFile))) {
        return false;
    }
    gfxf.source = FileSource::rpkg(hash);
    return true;
}

bool Gfxf::canSave() const {
    return (gfxBuilt || hasBuiltMap()) && !state.saving;
}

bool Gfxf::hasBuiltMap() const {
    std::lock_guard lock(builtMapMutex);
    return builtMap != nullptr;
}

std::vector<unsigned char> Gfxf::gfxForSaving() {
    std::shared_ptr<const BuiltMap> map;
    GfxMapSvg::Palette palette;
    {
        std::lock_guard lock(builtMapMutex);
        map = builtMap;
        palette = builtMapPalette;
    }
    if (map != nullptr) {
        Logger::log(NK_INFO, "Building the GFX of the map NavKit built, in the colours it is shown in...");
        return buildMapGfx(map->map, palette, map->layout);
    }
    std::lock_guard lock(gfxDataMutex);
    return gfxData;
}

char* Gfxf::openSaveGfxfFileDialog() {
    const nfdu8filteritem_t filter = {"GFXF files", "GFXF"};
    return FileUtil::openNfdSaveDialog(&filter, 1, "output.GFXF");
}

std::vector<unsigned char> Gfxf::extractGfxFromGfxf(const std::vector<unsigned char>& gfxfBytes) {
    // GFXF resources are BIN1 containers: a 16-byte header with a big-endian data size, then a data section whose
    // first two 64-bit fields are the GFX payload's offset (relative to the data section) and its size.
    // The game's own GFXF files put a 32-bit element count directly before the payload (offset 0x44), but the
    // glacier_bin1 serializer that navkit-rpkg-lib uses leaves it out (offset 0x40); the game reads both, so the
    // payload is located through its offset rather than at a fixed position.
    constexpr size_t dataSectionOffset = 16;
    const auto readLittleEndian = [&gfxfBytes](const size_t offset) {
        std::uint64_t value = 0;
        for (size_t i = 0; i < 8; ++i) {
            value |= static_cast<std::uint64_t>(gfxfBytes[offset + i]) << (8 * i);
        }
        return value;
    };
    if (gfxfBytes.size() < dataSectionOffset + 16 || !std::equal(gfxfBytes.begin(), gfxfBytes.begin() + 4, "BIN1")) {
        throw std::runtime_error("The GFXF file is missing its BIN1 header.");
    }
    const std::uint64_t dataSize = static_cast<std::uint64_t>(gfxfBytes[8]) << 24 |
        static_cast<std::uint64_t>(gfxfBytes[9]) << 16 | static_cast<std::uint64_t>(gfxfBytes[10]) << 8 |
        static_cast<std::uint64_t>(gfxfBytes[11]);
    if (dataSize > gfxfBytes.size() - dataSectionOffset) {
        throw std::runtime_error("The GFXF data section extends beyond the end of the file.");
    }
    const std::uint64_t gfxOffset = readLittleEndian(dataSectionOffset);
    const std::uint64_t gfxSize = readLittleEndian(dataSectionOffset + 8);
    if (gfxOffset > dataSize || gfxSize > dataSize - gfxOffset) {
        throw std::runtime_error("The GFXF payload extends beyond its data section.");
    }
    const auto gfxBegin = gfxfBytes.begin() + static_cast<std::ptrdiff_t>(dataSectionOffset + gfxOffset);
    std::vector<unsigned char> gfxBytes(gfxBegin, gfxBegin + static_cast<std::ptrdiff_t>(gfxSize));
    if (gfxBytes.size() < 8 || !std::equal(gfxBytes.begin(), gfxBytes.begin() + 3, "GFX")) {
        throw std::runtime_error("The GFXF payload is not a GFX file.");
    }
    const std::uint32_t declaredLength = static_cast<std::uint32_t>(gfxBytes[4]) |
        static_cast<std::uint32_t>(gfxBytes[5]) << 8 | static_cast<std::uint32_t>(gfxBytes[6]) << 16 |
        static_cast<std::uint32_t>(gfxBytes[7]) << 24;
    if (declaredLength != gfxBytes.size()) {
        throw std::runtime_error("The GFXF payload's GFX header does not match its size.");
    }
    return gfxBytes;
}

std::vector<unsigned char> Gfxf::loadGfxFromFile(const std::string& fileName) {
    std::vector<unsigned char> bytes = readFileBytes(std::filesystem::u8path(fileName));
    if (bytes.empty()) {
        throw std::runtime_error("Could not read GFX/GFXF file: " + fileName);
    }
    if (bytes.size() >= 4 && std::equal(bytes.begin(), bytes.begin() + 4, "BIN1")) {
        return extractGfxFromGfxf(bytes);
    }
    if (bytes.size() < 8 || !std::equal(bytes.begin(), bytes.begin() + 3, "GFX")) {
        throw std::runtime_error("The file is neither a GFX nor a GFXF file: " + fileName);
    }
    return bytes;
}

bool Gfxf::packGfxToGfxfFile(const std::vector<unsigned char>& gfxBytes, const std::string& fileName) {
    return !gfxBytes.empty() &&
        pack_gfx_to_gfxf(gfxBytes.data(), gfxBytes.size(), fileName.c_str(), Logger::rustLogCallback) == 0;
}

void Gfxf::setGfxData(std::vector<unsigned char> bytes) {
    {
        std::lock_guard lock(gfxDataMutex);
        gfxData = std::move(bytes);
        gfxBuilt = !gfxData.empty();
    }
    Menu::updateMenuState();
}

bool Gfxf::exportGfxfToGfxfFile(const std::string& fileName) {
    state.saving = true;
    bool saved = false;
    Menu::updateMenuState();
    const auto start = std::chrono::high_resolution_clock::now();
    Logger::log(NK_INFO, "Saving Gfxf to file: '%s'...", fileName.c_str());

    try {
        if (const std::vector<unsigned char> gfx = gfxForSaving(); gfx.empty()) {
            Logger::log(NK_ERROR, "No built GFX is available to save as Gfxf.");
        } else if (!packGfxToGfxfFile(gfx, fileName)) {
            Logger::log(NK_ERROR, "Error saving Gfxf file '%s'.", fileName.c_str());
        } else {
            const auto end = std::chrono::high_resolution_clock::now();
            const auto duration = std::chrono::duration_cast<std::chrono::milliseconds>(end - start);
            Logger::log(NK_INFO, "Finished saving Gfxf in %lld ms.", duration.count());
            saved = true;
        }
    } catch (const JavaMissingError& error) {
        Logger::log(NK_ERROR, "Could not save the Gfxf: %s", error.what());
        if (wxTheApp != nullptr) {
            wxTheApp->CallAfter([] { showJavaRequiredDialog("Gfxf save failed"); });
        }
    } catch (const std::exception& error) {
        Logger::log(NK_ERROR, "Could not save the Gfxf: %s", error.what());
    }

    state.saving = false;
    Menu::updateMenuState();
    return saved;
}

void Gfxf::handleSaveGfxfClicked() {
    if (char* fileName = openSaveGfxfFileDialog()) {
        const std::string path = fileName;
        NFD_FreePathU8(fileName);
        saveWorker.emplace([this, path] {
            if (exportGfxfToGfxfFile(path)) {
                Project::fileSaved([this, path] { source = FileSource::disk(path); });
            }
        });
    }
}

bool Gfxf::exportGfxToGfxFile(const std::string& fileName) {
    state.saving = true;
    bool saved = false;
    Menu::updateMenuState();
    Logger::log(NK_INFO, "Saving Gfx to file: '%s'...", fileName.c_str());

    try {
        if (const std::vector<unsigned char> gfx = gfxForSaving(); gfx.empty()) {
            Logger::log(NK_ERROR, "No GFX is available to save.");
        } else {
            std::ofstream output(std::filesystem::u8path(fileName), std::ios::binary | std::ios::trunc);
            output.write(reinterpret_cast<const char*>(gfx.data()), static_cast<std::streamsize>(gfx.size()));
            output.close();
            if (output) {
                Logger::log(NK_INFO, "Finished saving Gfx.");
                saved = true;
            } else {
                Logger::log(NK_ERROR, "Error saving Gfx file '%s'.", fileName.c_str());
            }
        }
    } catch (const JavaMissingError& error) {
        Logger::log(NK_ERROR, "Could not save the Gfx: %s", error.what());
        if (wxTheApp != nullptr) {
            wxTheApp->CallAfter([] { showJavaRequiredDialog("Gfx save failed"); });
        }
    } catch (const std::exception& error) {
        Logger::log(NK_ERROR, "Could not save the Gfx: %s", error.what());
    }

    state.saving = false;
    Menu::updateMenuState();
    return saved;
}

void Gfxf::handleSaveGfxClicked() {
    const nfdu8filteritem_t filter = {"GFX files", "gfx"};
    if (char* fileName = FileUtil::openNfdSaveDialog(&filter, 1, "output.gfx")) {
        const std::string path = fileName;
        NFD_FreePathU8(fileName);
        saveWorker.emplace([this, path] {
            if (exportGfxToGfxFile(path)) {
                Project::fileSaved([this, path] { source = FileSource::disk(path); });
            }
        });
    }
}

void Gfxf::buildGfx() {
    const std::time_t startTime = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    Logger::log(NK_INFO, "Starting GFX build at %s", std::ctime(&startTime));
    const auto start = std::chrono::high_resolution_clock::now();
    std::string error;
    std::shared_ptr<BuiltMap> built;
    try {
        const std::filesystem::path outputDirectory =
            std::filesystem::u8path(NavKitSettings::getInstance().outputFolder);
        GfxMapSvg::Map map = renderMapLayers(outputDirectory);
        GfxLayout layout = sceneGfxLayout(map.layers.size());
        built = std::make_shared<BuiltMap>(BuiltMap{std::move(map), std::move(layout)});
    } catch (const std::exception& exception) {
        error = "Failed to build the map: " + std::string(exception.what());
    }

    if (!error.empty()) {
        Logger::log(NK_ERROR, "%s", error.c_str());
        if (wxTheApp != nullptr) {
            wxTheApp->CallAfter([error] {
                wxMessageBox(wxString::FromUTF8(error), "GFX build failed", wxOK | wxICON_ERROR, getMainFrame());
            });
        }
    }

    const auto end = std::chrono::high_resolution_clock::now();
    const auto duration = std::chrono::duration_cast<std::chrono::seconds>(end - start);
    Logger::log(NK_INFO, "Finished drawing the map in %s seconds. Save it with File > Save Gfxf.",
        std::to_string(duration.count()).c_str());
    if (built && wxTheApp != nullptr) {
        wxTheApp->CallAfter([built] { getInstance().showBuiltMap(std::move(*built)); });
    }
    state.building = false;
    if (wxTheApp != nullptr) {
        wxTheApp->CallAfter([] { Menu::updateMenuState(); });
    }
}

void Gfxf::extractMapResources(
    const std::filesystem::path& hitmanDirectory, const std::filesystem::path& outputDirectory) {
    const std::filesystem::path directory = outputDirectory / MAP_RESOURCES_FOLDER_NAME;
    const Scene& scene = Scene::getInstance();
    const GfxMapStyle::Style& style = getInstance().mapStyle;
    std::filesystem::create_directories(directory);
    std::ofstream(directory / MAP_STYLE_FILE_NAME, std::ios::trunc) << GfxMapStyle::toJson(style);
    if (Rpkg::partitionManager == nullptr) {
        Logger::log(NK_WARN,
            "The game's RPKG files have not been read, so the map has no tall grass, roads, fields and rocks.");
        return;
    }
    const auto extract = [&](const std::set<std::string>& hashes, const char* extension, const std::string& use) {
        std::set<std::string> missing;
        for (const std::string& hash : hashes) {
            if (!hash.empty() && !isRegularFile(directory / (hash + "." + extension))) {
                missing.insert(hash);
            }
        }
        if (missing.empty()) {
            return;
        }
        std::vector<const char*> pointers;
        for (const std::string& hash : missing) {
            pointers.push_back(hash.c_str());
        }
        Logger::log(
            NK_INFO, "Extracting %zu %ss from RPKG files for the map's %s.", pointers.size(), extension, use.c_str());
        extract_resources_from_rpkg((hitmanDirectory / "Runtime").string().c_str(), pointers.data(), pointers.size(),
            Rpkg::partitionManager, directory.string().c_str(), extension, Logger::rustLogCallback);
        for (const std::string& hash : missing) {
            if (!isRegularFile(directory / (hash + "." + extension))) {
                Logger::log(
                    NK_WARN, "Could not extract %s %s; the map lacks its %s.", extension, hash.c_str(), use.c_str());
            }
        }
    };

    std::set<std::string> scatterHashes;
    for (const Json::Scatter& scatter : scene.scatters) {
        // NavKit's own SCDAs may be newer than those in the RPKGs.
        const std::filesystem::path built = std::filesystem::u8path(NavKitSettings::getInstance().outputFolder) /
            Scda::FOLDER_NAME / (scatter.scatterData + ".SCDA");
        if (ScatterData::isBuiltByNavKit(scatter) && isRegularFile(built)) {
            std::error_code error;
            std::filesystem::copy_file(
                built, directory / built.filename(), std::filesystem::copy_options::overwrite_existing, error);
            continue;
        }
        scatterHashes.insert(scatter.scatterData);
    }
    extract(scatterHashes, "SCDA", "tall grass");

    std::set<std::string> meshPrims;
    std::set<std::string> backdropPrims;
    for (const Json::Mesh& mesh : scene.meshes) {
        meshPrims.insert(mesh.primHash);
    }
    for (const Json::Mesh& mesh : scene.backdrops) {
        meshPrims.insert(mesh.primHash);
        backdropPrims.insert(mesh.primHash);
    }
    std::set<std::string> materialHashes;
    for (const auto& primMati : scene.primMatis | std::views::values) {
        if (meshPrims.contains(primMati.primHash)) {
            materialHashes.insert(primMati.matiHashes.begin(), primMati.matiHashes.end());
        }
    }
    extract(materialHashes, "MATI", "materials");
    std::map<std::string, std::string> materialNames;
    for (const std::string& hash : materialHashes) {
        const std::filesystem::path path = directory / (hash + ".MATI");
        std::ifstream input(path, std::ios::binary);
        std::string start(1024, '\0');
        input.read(start.data(), static_cast<std::streamsize>(start.size()));
        start.resize(static_cast<size_t>(input.gcount()));
        if (const std::string name = GfxMapLayerSwf::materialName(start); !name.empty()) {
            materialNames[hash] = name;
        }
    }
    std::ofstream names(directory / "materials.json", std::ios::trunc);
    names << "{";
    auto separator = "";
    for (const auto& [hash, name] : materialNames) {
        names << separator << '"' << hash << "\":\"" << name << '"';
        separator = ",";
    }
    names << "}";

    // What is around the level: land, buildings and water, but no sky, effects and plants.
    std::set<std::string> landPrims;
    for (const auto& primMati : scene.primMatis | std::views::values) {
        if (backdropPrims.contains(primMati.primHash) &&
            std::ranges::any_of(primMati.matiHashes, [&](const std::string& hash) {
                const auto name = materialNames.find(hash);
                return name != materialNames.end() &&
                    GfxMapLayerSwf::isLandMaterial(name->second, GfxMapStyle::value(style, "mountains") == "on");
            })) {
            landPrims.insert(primMati.primHash);
        }
    }
    extract(landPrims, "PRIM", "surroundings");

    std::set<std::string> surfacePrims;
    for (const auto& primMati : scene.primMatis | std::views::values) {
        if (meshPrims.contains(primMati.primHash) &&
            std::ranges::any_of(primMati.matiHashes, [&](const std::string& hash) {
                const auto name = materialNames.find(hash);
                return name != materialNames.end() &&
                    GfxMapLayerSwf::isSurfaceMaterial(name->second, GfxMapStyle::value(style, "roadMaterials"));
            })) {
            surfacePrims.insert(primMati.primHash);
        }
    }
    extract(surfacePrims, "PRIM", "roads, fields and water");
}

GfxMapSvg::Map Gfxf::renderMapLayers(const std::filesystem::path& outputDirectory, const GlacierMap::Spaces* spaces,
    const RunBlender& runBlender, const std::filesystem::path& glb) {
    std::filesystem::create_directories(outputDirectory);
    const std::filesystem::path sceneFile = outputDirectory / "outputForGfx.nav.json";
    const std::filesystem::path navpFile = outputDirectory / "outputForGfx.navtris";
    const std::filesystem::path glbFile =
        glb.empty() ? std::filesystem::u8path(SceneMesh::getInstance().loadedGlbFile) : glb;
    if ((glb.empty() && !SceneMesh::getInstance().ensureGlbFile()) || !isRegularFile(glbFile)) {
        throw std::runtime_error("The GLB the map is built from is missing: " + pathToUtf8(glbFile));
    }
    // The map shows the Navp and scene as they are now, saved or not.
    if (!Scene::getInstance().saveScene(pathToUtf8(sceneFile), spaces)) {
        throw std::runtime_error("Could not save the scene for the map: " + pathToUtf8(sceneFile));
    }
    NavMeshTriangles::write(*Navp::getInstance().navMesh, navpFile);

    const NavKitSettings& settings = NavKitSettings::getInstance();
    std::vector<std::string> arguments{"-b", "--factory-startup", "--python-exit-code", "1", "-P",
        FileUtil::getApplicationResourcePath("GfxMap.py").string(), "--"};
    extractMapResources(std::filesystem::u8path(settings.hitmanFolder), outputDirectory);
    for (const std::filesystem::path& path : {sceneFile, navpFile, glbFile, outputDirectory / MAP_RESOURCES_FOLDER_NAME,
             outputDirectory / MAP_RESOURCES_FOLDER_NAME / MAP_STYLE_FILE_NAME}) {
        arguments.push_back(pathToUtf8(path));
    }
    Logger::log(NK_INFO, "GFX build: drawing the map layers from the scene, Navp and GLB...");
    bool failed = false;
    // GfxMap.py prints the layers rather than writing files.
    GfxMapSvg::Reader reader;
    std::string readError;
    const auto readLine = [&reader, &readError](const std::string& line) {
        try {
            return reader.read(line);
        } catch (const std::exception& error) {
            readError = error.what();
            return true;
        }
    };
    if (runBlender) {
        const std::filesystem::path log = outputDirectory / "blender_map.log";
        failed = !runBlender(arguments, log);
        std::ifstream input(log, std::ios::binary);
        for (std::string line; std::getline(input, line);) {
            if (line.ends_with('\r')) {
                line.pop_back();
            }
            readLine(line);
        }
    } else {
        std::string command = "\"" + settings.blenderPath + "\"";
        for (const std::string& argument : arguments) {
            command += argument.starts_with("-") || argument == "1" ? " " + argument : " \"" + argument + "\"";
        }
        CommandRunner::getInstance().runCommandReadingLines(command, [] {}, [&failed] { failed = true; }, readLine);
    }
    if (!readError.empty()) {
        throw std::runtime_error(readError);
    }
    if (failed) {
        throw std::runtime_error("Blender could not draw the map layers; see the log.");
    }
    GfxMapSvg::Map map = reader.finish();
    if (map.layers.empty()) {
        throw std::runtime_error("The loaded scene has no map-space configurations for map layers.");
    }
    return map;
}

Gfxf::GfxLayout Gfxf::sceneGfxLayout(const size_t layerCount) {
    const auto& mapSpaceConfigs = Scene::getInstance().mapSpaceConfigs;
    // The scene's map-layer ZUIControlEntity class names ("<package>.SLICE_NN", or "<package>.F0" and so on in
    // later scenes) give the package that replaces the template's Generated_Map, and the layer names, so the GFX
    // defines the classes the scene's map layers name.
    std::string mapPackage;
    std::vector<std::string> sceneLayerNames;
    for (const Json::UIControl& uiControl : Scene::getInstance().uiControls) {
        const std::string package = GfxMapLayerSwf::mapLayerPackage(uiControl.className);
        if (package.empty()) {
            continue;
        }
        if (mapPackage.empty() || package == mapPackage) {
            sceneLayerNames.push_back(GfxMapLayerSwf::mapLayerName(uiControl.className));
        }
        if (mapPackage.empty()) {
            mapPackage = package;
        } else if (package != mapPackage) {
            Logger::log(NK_WARN, "Map layer class '%s' is not in package '%s'; using '%s' for the GFX.",
                uiControl.className.c_str(), mapPackage.c_str(), mapPackage.c_str());
        }
    }
    if (mapPackage.empty()) {
        Logger::log(
            NK_WARN, "The loaded scene has no map-layer UI control class names; the GFX keeps the template's package.");
    } else {
        Logger::log(NK_INFO, "Using map class package '%s' for the GFX.", mapPackage.c_str());
    }
    const auto [slices, background, canvas] = sceneMapSpaces();
    std::vector<std::string> layerNames = GfxMapLayerSwf::orderedLayerNames(sceneLayerNames);
    if (!layerNames.empty() && layerNames.size() != layerCount) {
        Logger::log(NK_WARN,
            "The scene names %zu map layers but has %zu map-space configs; naming the layers SLICE_NN.",
            layerNames.size(), layerCount);
        layerNames.clear();
    }
    // Scenes extracted before NavKitSDKMod exported the map spaces' bounds lack a background of markers only (Paris).
    if (!background.valid() && std::ranges::any_of(mapSpaceConfigs, [](const auto& config) {
            return GfxMapLayerSwf::isBackgroundMapSpaceName(config.name);
        })) {
        Logger::log(NK_WARN,
            "The scene's map background has no extent, so the map may be offset from the level in the game. Extract "
            "the "
            "scene again with the latest NavKitSDKMod.");
    }
    const auto topLeft = [](const Bounds& bounds) -> std::optional<GfxMapLayerSwf::Point> {
        if (!bounds.valid()) {
            return std::nullopt;
        }
        return GfxMapLayerSwf::Point{bounds.minimum.x, bounds.maximum.y};
    };
    std::vector<std::optional<double>> layerBottoms;
    std::vector<GfxMapLayerSwf::Point> layerOffsets;
    for (const Bounds& slice : slices) {
        layerBottoms.push_back(slice.valid() ? std::optional<double>(slice.minimum.z) : std::nullopt);
        layerOffsets.push_back(canvas.valid()
                ? GfxMapLayerSwf::layerCanvasOffset(*topLeft(canvas), topLeft(slice), topLeft(background))
                : GfxMapLayerSwf::Point{});
    }
    layerNames = GfxMapLayerSwf::layerNamesByHeight(layerNames, layerBottoms);
    return {mapPackage, layerNames, layerOffsets};
}

std::vector<unsigned char> Gfxf::buildMapGfx(
    const GfxMapSvg::Map& map, const GfxMapSvg::Palette& palette, const GfxLayout& layout) {
    const size_t layerCount = map.layers.size();
    if (layerCount == 0) {
        throw std::runtime_error("The map has no layers.");
    }
    std::filesystem::path temporaryDirectory;
    // Removes the temporary build folder however the build ends.
    struct TemporaryDirectoryCleanup {
        const std::filesystem::path& directory;
        ~TemporaryDirectoryCleanup() {
            if (directory.empty()) {
                return;
            }
            std::error_code cleanupError;
            std::filesystem::remove_all(directory, cleanupError);
            if (cleanupError) {
                Logger::log(NK_WARN, "Could not remove temporary GFX build files: %s", cleanupError.message().c_str());
            }
        }
    } cleanup{temporaryDirectory};

    const FfdecCommand ffdecCommand = findFfdecCommand();
    if (ffdecCommand.prefix.empty()) {
        throw std::runtime_error(
            "The bundled FFDec CLI is missing. Repair the NavKit installation or set FFDEC_PATH to an "
            "FFDec CLI executable.");
    }

    const std::filesystem::path templatePath = FileUtil::getApplicationResourcePath("map_template.gfx");
    if (!isRegularFile(templatePath)) {
        throw std::runtime_error("The GFX template is missing: " + pathToUtf8(templatePath));
    }

    std::error_code filesystemError;
    static std::atomic_uint64_t outputCounter = 0;
    temporaryDirectory = std::filesystem::temp_directory_path() / "NavKit" / "gfx-build" /
        (std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "-" +
            std::to_string(++outputCounter));
    std::filesystem::create_directories(temporaryDirectory, filesystemError);
    if (filesystemError) {
        throw std::runtime_error("Could not create the temporary GFX build folder: " + filesystemError.message());
    }

    const std::filesystem::path templateXml = temporaryDirectory / "template.xml";
    const auto runFfdec = [&ffdecCommand](std::vector<wxString> arguments, const std::string& action) {
        arguments.insert(arguments.begin(), ffdecCommand.prefix.begin(), ffdecCommand.prefix.end());
        Logger::log(NK_INFO, "GFX build: %s...", action.c_str());
        const auto stepStart = std::chrono::steady_clock::now();
        const long exitCode = executeFfdec(arguments);
        const std::chrono::duration<double> stepDuration = std::chrono::steady_clock::now() - stepStart;
        Logger::log(NK_INFO, "GFX build: finished %s in %.1f seconds.", action.c_str(), stepDuration.count());
        if (isJavaMissingExit(exitCode)) {
            throw JavaMissingError("FFDec could not start while " + action + ": Java was not found.");
        }
        if (exitCode != 0) {
            throw std::runtime_error("FFDec failed while " + action + " (exit code " + std::to_string(exitCode) + ").");
        }
    };
    const auto asWxPath = [](const std::filesystem::path& path) { return wxString::FromUTF8(pathToUtf8(path)); };
    const auto readText = [](const std::filesystem::path& path, const std::string& description) {
        std::ifstream input(path, std::ios::binary);
        if (!input) {
            throw std::runtime_error("FFDec did not write the " + description + ".");
        }
        return std::string{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    };
    runFfdec({"-swf2xml", asWxPath(templatePath), asWxPath(templateXml)}, "opening the GFX template");

    const std::string generatedXml = GfxMapLayerSwf::createMapLayerSwfXml(readText(templateXml, "GFX template XML"),
        layerCount, map.width, map.height, layout.package, layout.layerNames, layout.layerOffsets);
    const std::filesystem::path generatedXmlPath = temporaryDirectory / "generated.xml";
    const auto writeText = [](const std::filesystem::path& path, const std::string& text, const std::string& what) {
        std::ofstream output(path, std::ios::binary | std::ios::trunc);
        output.write(text.data(), static_cast<std::streamsize>(text.size()));
        output.close();
        if (!output) {
            throw std::runtime_error("Could not write the " + what + ".");
        }
    };
    writeText(generatedXmlPath, generatedXml, "generated GFX shell");

    // FFDec fills each shape from <shape id>.svg: every layer's sprite has the background and the layer's own shape.
    const std::filesystem::path shapeDirectory = temporaryDirectory / "shapes";
    std::filesystem::create_directories(shapeDirectory, filesystemError);
    if (filesystemError) {
        throw std::runtime_error("Could not create the temporary GFX shape folder: " + filesystemError.message());
    }
    const std::string backgroundSvg = GfxMapSvg::backgroundDocument(map, palette);
    for (size_t layerIndex = 0; layerIndex < layerCount; ++layerIndex) {
        writeText(shapeDirectory / (std::to_string(GfxMapLayerSwf::backgroundShapeId(layerIndex)) + ".svg"),
            backgroundSvg, "map background SVG");
        writeText(shapeDirectory / (std::to_string(GfxMapLayerSwf::layerShapeId(layerIndex)) + ".svg"),
            GfxMapSvg::layerDocument(map, layerIndex, palette), "map-layer SVG");
    }

    const std::filesystem::path baseGfx = temporaryDirectory / "base.gfx";
    runFfdec({"-xml2swf", asWxPath(generatedXmlPath), asWxPath(baseGfx)}, "creating map-layer sprites");
    const std::filesystem::path importedGfx = temporaryDirectory / "imported.gfx";
    runFfdec({"-importShapes", asWxPath(baseGfx), asWxPath(importedGfx), asWxPath(shapeDirectory)},
        "importing map-layer SVGs");

    const std::filesystem::path importedXml = temporaryDirectory / "imported.xml";
    runFfdec({"-swf2xml", asWxPath(importedGfx), asWxPath(importedXml)}, "validating map-layer sprites");
    if (const std::string validationError = GfxMapLayerSwf::validateMapLayerSwfXml(
            readText(importedXml, "generated GFX XML"), layerCount, layout.layerNames);
        !validationError.empty()) {
        throw std::runtime_error("FFDec produced an invalid map GFX: " + validationError);
    }

    std::vector<unsigned char> builtGfx = readFileBytes(importedGfx);
    if (builtGfx.size() < 21 || !std::equal(builtGfx.begin(), builtGfx.begin() + 3, "GFX")) {
        throw std::runtime_error("FFDec did not produce a valid GFX file.");
    }
    Logger::log(NK_INFO, "Built GFX with %zu map layers.", layerCount);
    return builtGfx;
}

std::filesystem::path Gfxf::buildGfxfFiles(const std::filesystem::path& outputDirectory, const GfxMapSvg::Map& map) {
    std::error_code filesystemError;
    std::filesystem::create_directories(outputDirectory, filesystemError);
    if (filesystemError) {
        throw std::runtime_error("Could not create the GFX output folder: " + filesystemError.message());
    }
    const std::vector<unsigned char> builtGfx =
        buildMapGfx(map, GfxMapStyle::palette(mapStyle), sceneGfxLayout(map.layers.size()));
    const std::filesystem::path outputPath = outputDirectory / "output.gfx";
    {
        std::ofstream output(outputPath, std::ios::binary | std::ios::trunc);
        output.write(reinterpret_cast<const char*>(builtGfx.data()), static_cast<std::streamsize>(builtGfx.size()));
        output.close();
        if (!output) {
            throw std::runtime_error("Could not save output.gfx.");
        }
    }
    Logger::log(NK_INFO, "GFX build: packing the GFXF...");
    // Pack the GFX into output.gfxf and make sure it reads back to the same GFX.
    const std::filesystem::path outputGfxfPath = outputDirectory / "output.gfxf";
    if (!packGfxToGfxfFile(builtGfx, pathToUtf8(outputGfxfPath))) {
        throw std::runtime_error("Could not save output.gfxf.");
    }
    if (loadGfxFromFile(pathToUtf8(outputGfxfPath)) != builtGfx) {
        throw std::runtime_error("output.gfxf does not read back to the built GFX.");
    }
    Logger::log(NK_INFO, "Saved Gfxf to %s", pathToUtf8(outputGfxfPath).c_str());
    return outputGfxfPath;
}

bool Gfxf::startLoad(const std::string& fileName) {
    if (!canLoad()) {
        return false;
    }
    closeGfxfSettingsDialog();

    const FfdecCommand ffdecCommand = findFfdecCommand();
    if (ffdecCommand.prefix.empty()) {
        showGfxfError("The bundled FFDec CLI is missing. Repair the NavKit installation or set FFDEC_PATH to an "
                      "FFDec CLI executable.");
        return false;
    }

    ++loadGeneration;
    const std::uint64_t generation = loadGeneration;
    model.cleanup();
    state.loaded = false;
    loadedFile.clear();
    layerNames.clear();
    layerImages.clear();
    layerPlacements.clear();
    selectedLayerIndex = 0;
    state.loading = true;
    // Saving must only ever write the map on screen, so the previous GFX goes until this one has loaded.
    setGfxData({});
    {
        std::lock_guard lock(builtMapMutex);
        builtMap.reset();
    }
    rasterPending = false;

    static std::atomic_uint64_t outputCounter = 0;
    const std::string inputFile = fileName;
    const int maximumSide = maximumTextureSide();
    backgroundWorker.emplace([this, generation, ffdecCommand, inputFile, maximumSide](std::stop_token) {
        ExportResult result{generation, inputFile, {}, {}};
        std::filesystem::path outputDirectory;
        try {
            outputDirectory = std::filesystem::temp_directory_path() / "NavKit" / "gfxf" /
                (std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "-" +
                    std::to_string(++outputCounter));
            std::filesystem::create_directories(outputDirectory);

            // FFDec cannot read the BIN1 container of a GFXF, so hand it the GFX payload instead.
            std::filesystem::path gfxInput = std::filesystem::u8path(inputFile);
            if (isGfxfContainer(gfxInput)) {
                result.gfx = loadGfxFromFile(inputFile);
                gfxInput = outputDirectory / "gfxf-payload.gfx";
                std::ofstream payload(gfxInput, std::ios::binary | std::ios::trunc);
                payload.write(
                    reinterpret_cast<const char*>(result.gfx.data()), static_cast<std::streamsize>(result.gfx.size()));
                payload.close();
                if (!payload) {
                    throw std::runtime_error("Could not write the GFXF's GFX payload for FFDec.");
                }
            } else if (isRawGfx(gfxInput)) {
                result.gfx = loadGfxFromFile(inputFile);
            }

            std::filesystem::path ffdecInput;
            if (prepareFfdecInput(gfxInput, outputDirectory, ffdecInput, result.error)) {
                // The sprites FFDec exported to @p directory as files with @p extension, by layer name.
                const auto spriteFiles = [](const std::filesystem::path& directory, const std::string& extension) {
                    std::vector<std::pair<std::string, std::filesystem::path>> files;
                    if (std::filesystem::exists(directory)) {
                        for (const auto& entry : std::filesystem::recursive_directory_iterator(directory)) {
                            if (!entry.is_regular_file() || entry.path().extension() != extension) {
                                continue;
                            }
                            if (std::string layerName = spriteLayerName(entry.path()); !layerName.empty()) {
                                files.emplace_back(std::move(layerName), entry.path());
                            }
                        }
                    }
                    std::ranges::sort(files, [](const auto& left, const auto& right) {
                        return left.first != right.first ? left.first < right.first : left.second < right.second;
                    });
                    return files;
                };
                const auto runFfdec = [&ffdecCommand, &ffdecInput](std::vector<wxString> arguments,
                                          const std::filesystem::path& exportDirectory) {
                    arguments.insert(arguments.begin(), ffdecCommand.prefix.begin(), ffdecCommand.prefix.end());
                    arguments.push_back(pathToWx(exportDirectory));
                    arguments.push_back(pathToWx(ffdecInput));
                    return executeFfdec(arguments);
                };

                // The map layers are drawn from their vector shapes when NavKit can draw all of them.
                const std::filesystem::path svgDirectory = outputDirectory / "svg";
                long exitCode = runFfdec({"-format", "sprite:svg", "-export", "sprite"}, svgDirectory);
                if (isJavaMissingExit(exitCode)) {
                    result.javaMissing = true;
                    result.error = "FFDec CLI could not start: Java was not found (exit code -1).";
                } else if (exitCode != 0) {
                    Logger::log(NK_INFO,
                        "Showing the map from FFDec's images: FFDec could not export its SVG (exit code %ld).",
                        exitCode);
                } else {
                    try {
                        for (const auto& [layerName, svgFile] : spriteFiles(svgDirectory, ".svg")) {
                            const std::vector<unsigned char> bytes = readFileBytes(svgFile);
                            result.layers.push_back(
                                prepareSvgLayer(layerName, std::string(bytes.begin(), bytes.end()), maximumSide));
                        }
                        result.fromSvg = !result.layers.empty();
                        if (!result.fromSvg) {
                            Logger::log(
                                NK_INFO, "Showing the map from FFDec's images: FFDec exported no map layer SVGs.");
                        }
                    } catch (const std::exception& error) {
                        Logger::log(
                            NK_INFO, "Showing the map from FFDec's images instead of its SVG: %s", error.what());
                        result.layers.clear();
                    }
                }

                if (result.layers.empty() && !result.javaMissing) {
                    exitCode = runFfdec(
                        {"-zoom", "2", "-format", "frame:png,sprite:png", "-export", "frame,sprite"}, outputDirectory);
                    if (isJavaMissingExit(exitCode)) {
                        result.javaMissing = true;
                        result.error = "FFDec CLI could not start: Java was not found (exit code -1).";
                    } else if (exitCode != 0) {
                        result.error =
                            "FFDec CLI failed to export SWF map layers (exit code " + std::to_string(exitCode) + ").";
                    } else {
                        for (const auto& [layerName, spriteFile] : spriteFiles(outputDirectory / "sprites", ".png")) {
                            std::vector<unsigned char> bytes = readFileBytes(spriteFile);
                            if (bytes.empty()) {
                                result.error = "FFDec produced an empty or oversized image for " + layerName + ".";
                                break;
                            }
                            result.layers.push_back(preparePngLayer(layerName, bytes, maximumSide));
                        }

                        if (result.layers.empty() && result.error.empty()) {
                            std::filesystem::path frameFile = outputDirectory / "frames" / "1.png";
                            if (!isRegularFile(frameFile)) {
                                frameFile = outputDirectory / "1.png";
                            }
                            std::vector<unsigned char> bytes = readFileBytes(frameFile);
                            if (bytes.empty()) {
                                result.error =
                                    "FFDec completed without producing a usable map layer or first SWF frame.";
                            } else {
                                result.layers.push_back(preparePngLayer("Frame 1", bytes, maximumSide));
                            }
                        }
                    }
                }
            }
        } catch (const std::exception& exception) {
            result.error = "Failed to export SWF map layers: " + std::string(exception.what());
        }

        if (!outputDirectory.empty()) {
            std::error_code error;
            std::filesystem::remove_all(outputDirectory, error);
            if (error && result.error.empty()) {
                result.error = "Failed to remove temporary FFDec output: " + error.message();
            }
        }

        std::lock_guard lock(resultMutex);
        completedLoad = std::move(result);
    });
    return true;
}

void Gfxf::showExtractGfxfDialog() {
    if (hGfxfDialog) {
        hGfxfDialog->Raise();
        return;
    }

    std::vector<std::pair<std::string, std::string>> entries;
    {
        std::lock_guard lock(gfxfHashIoiStringMapMutex);
        entries.assign(gfxfHashIoiStringMap.begin(), gfxfHashIoiStringMap.end());
    }
    std::ranges::sort(entries, [](const auto& left, const auto& right) {
        return left.second != right.second ? left.second < right.second : left.first < right.first;
    });
    if (entries.empty()) {
        wxMessageBox("No GFXF resources were found in the loaded RPKG files.", "No GFXF resources",
            wxOK | wxICON_INFORMATION, getMainFrame());
        return;
    }

    auto* dialog = new wxDialog(getMainFrame(), wxID_ANY, "Load GFXF from resource package", wxDefaultPosition,
        wxSize(750, 450), wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER);
    hGfxfDialog = dialog;
    auto* picker = new FilteredListPicker(dialog, IDC_COMBOBOX_GFXF);
    std::vector<std::string> items;
    items.reserve(entries.size());
    for (const auto& [hash, ioiString] : entries) {
        items.push_back(Rpkg::displayName(hash, ioiString));
    }
    picker->setItems(std::move(items));

    auto* buttons = new wxStdDialogButtonSizer();
    auto* open = new wxButton(dialog, wxID_OK, "Load GFXF");
    auto* cancel = new wxButton(dialog, wxID_CANCEL, "Cancel");
    buttons->AddButton(open);
    buttons->AddButton(cancel);
    buttons->Realize();

    auto* sizer = new wxBoxSizer(wxVERTICAL);
    sizer->Add(
        new wxStaticText(dialog, wxID_ANY, "GFXF file in resource packages (RPKG) to extract and load"), 0, wxALL, 10);
    sizer->Add(picker, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 10);
    sizer->Add(buttons, 0, wxALIGN_RIGHT | wxALL, 10);
    dialog->SetSizer(sizer);

    open->Bind(wxEVT_BUTTON, [dialog, picker, entries = std::move(entries)](wxCommandEvent&) {
        const std::string selected = picker->getSelection();
        const auto entry = std::ranges::find_if(entries, [&selected](const auto& candidate) {
            return Rpkg::displayName(candidate.first, candidate.second) == selected;
        });
        if (entry != entries.end()) {
            extractGfxfFromRpkgs(entry->first);
        }
        dialog->Close();
    });
    cancel->Bind(wxEVT_BUTTON, [dialog](wxCommandEvent&) { dialog->Close(); });
    picker->onActivate([open] {
        wxCommandEvent clickEvent(wxEVT_BUTTON, open->GetId());
        clickEvent.SetEventObject(open);
        open->ProcessWindowEvent(clickEvent);
    });
    dialog->Bind(wxEVT_CLOSE_WINDOW, [dialog](wxCloseEvent&) {
        if (hGfxfDialog == dialog) {
            hGfxfDialog = nullptr;
        }
        dialog->Destroy();
    });
    dialog->Layout();
    dialog->CentreOnParent();
    dialog->Show();
}

void Gfxf::updateDialogControls(wxDialog* dialog) {
    auto* offsetXSlider = static_cast<wxSlider*>(dialog->FindWindow(IDC_SLIDER_GFXF_OFFSET_X));
    auto* offsetYSlider = static_cast<wxSlider*>(dialog->FindWindow(IDC_SLIDER_GFXF_OFFSET_Y));
    auto* offsetZSlider = static_cast<wxSlider*>(dialog->FindWindow(IDC_SLIDER_GFXF_OFFSET_Z));
    auto* scaleSlider = static_cast<wxSlider*>(dialog->FindWindow(IDC_SLIDER_GFXF_SCALE));
    auto* opacitySlider = static_cast<wxSlider*>(dialog->FindWindow(IDC_SLIDER_GFXF_OPACITY));
    float renderScale = 1.0f;
    float renderOpacity = 1.0f;
    offsetXSlider->SetValue(offsetX);
    offsetYSlider->SetValue(offsetY);
    offsetZSlider->SetValue(offsetZ);
    scaleSlider->SetValue(static_cast<int>(renderScale * 100.0f + 0.5f));
    opacitySlider->SetValue(static_cast<int>(renderOpacity * 100.0f + 0.5f));
    dialog->FindWindow(IDC_STATIC_GFXF_OFFSET_X_VALUE)->SetLabel(std::to_string(offsetX));
    dialog->FindWindow(IDC_STATIC_GFXF_OFFSET_Y_VALUE)->SetLabel(std::to_string(offsetY));
    dialog->FindWindow(IDC_STATIC_GFXF_OFFSET_Z_VALUE)->SetLabel(std::to_string(offsetZ));
    dialog->FindWindow(IDC_STATIC_GFXF_SCALE_VALUE)
        ->SetLabel(wxString::Format("%d%%", static_cast<int>(renderScale * 100.0f + 0.5f)));
    dialog->FindWindow(IDC_STATIC_GFXF_OPACITY_VALUE)
        ->SetLabel(wxString::Format("%d%%", static_cast<int>(renderOpacity * 100.0f + 0.5f)));
}

void Gfxf::showGfxfSettingsDialog() {
    if (hGfxfSettingsDialog != nullptr) {
        hGfxfSettingsDialog->Raise();
        return;
    }
    auto* frame = new wxDialog(getMainFrame(), wxID_ANY, "GFXF Settings", wxDefaultPosition, wxSize(620, 640),
        wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER);
    hGfxfSettingsDialog = frame;
    auto* notebook = new wxNotebook(frame, wxID_ANY);
    auto* dialog = new wxPanel(notebook);
    notebook->AddPage(dialog, "View");
    notebook->AddPage(createStylePage(notebook), "Map Style");
    auto* frameSizer = new wxBoxSizer(wxVERTICAL);
    frameSizer->Add(notebook, 1, wxEXPAND | wxALL, 6);
    frame->SetSizer(frameSizer);
    auto* content = new wxBoxSizer(wxVERTICAL);
    if (state.loaded && !layerNames.empty()) {
        content->Add(new wxStaticText(dialog, wxID_ANY, "Map Layer:"), 0, wxLEFT | wxRIGHT | wxTOP, 10);
        wxArrayString choices;
        for (const std::string& layerName : layerNames) {
            choices.Add(wxString::FromUTF8(layerName));
        }
        auto* list = new wxListBox(dialog, wxID_ANY, wxDefaultPosition, wxDefaultSize, choices);
        list->SetSelection(static_cast<int>(std::min(selectedLayerIndex, layerNames.size() - 1)));
        list->Bind(wxEVT_LISTBOX, [this](wxCommandEvent& event) {
            const int selection = event.GetSelection();
            if (selection < 0 || static_cast<size_t>(selection) >= layerNames.size()) {
                return;
            }
            selectedLayerIndex = static_cast<size_t>(selection);
            Logger::log(NK_INFO, "Selected GFXF layer: %s", layerNames[selectedLayerIndex].c_str());
        });
        content->Add(list, 1, wxEXPAND | wxLEFT | wxRIGHT, 10);
    } else {
        content->Add(new wxStaticText(dialog, wxID_ANY, "No GFXF map is currently loaded."), 0, wxALL, 10);
    }
    content->Add(new wxStaticText(dialog, wxID_ANY, "Project Settings:"), 0, wxLEFT | wxRIGHT | wxTOP, 10);

    offsetX = std::clamp(offsetX, -100, 100);
    offsetY = std::clamp(offsetY, -100, 100);
    offsetZ = std::clamp(offsetZ, -100, 100);
    const int scalePercent = std::clamp(static_cast<int>(renderScale * 100.0f + 0.5f), 25, 150);
    const int opacityPercent = std::clamp(static_cast<int>(renderOpacity * 100.0f + 0.5f), 0, 100);
    auto* offsetXValue = new wxStaticText(dialog, IDC_STATIC_GFXF_OFFSET_X_VALUE, wxString::Format("%d", offsetX));
    auto* offsetYValue = new wxStaticText(dialog, IDC_STATIC_GFXF_OFFSET_Y_VALUE, wxString::Format("%d", offsetY));
    auto* offsetZValue = new wxStaticText(dialog, IDC_STATIC_GFXF_OFFSET_Z_VALUE, wxString::Format("%d", offsetZ));
    auto* scaleValue = new wxStaticText(dialog, IDC_STATIC_GFXF_SCALE_VALUE, wxString::Format("%d%%", scalePercent));
    auto* opacityValue =
        new wxStaticText(dialog, IDC_STATIC_GFXF_OPACITY_VALUE, wxString::Format("%d%%", opacityPercent));
    auto* controls = new wxFlexGridSizer(5, 3, 8, 8);
    controls->Add(new wxStaticText(dialog, wxID_ANY, "Scale:"), 0, wxALIGN_CENTER_VERTICAL);
    auto* scaleSlider = new wxSlider(dialog, IDC_SLIDER_GFXF_SCALE, scalePercent, 25, 150);
    controls->Add(scaleSlider, 1, wxEXPAND);
    controls->Add(scaleValue, 0, wxALIGN_CENTER_VERTICAL);
    controls->Add(new wxStaticText(dialog, wxID_ANY, "Opacity:"), 0, wxALIGN_CENTER_VERTICAL);
    auto* opacitySlider = new wxSlider(dialog, IDC_SLIDER_GFXF_OPACITY, opacityPercent, 0, 100);
    controls->Add(opacitySlider, 1, wxEXPAND);
    controls->Add(opacityValue, 0, wxALIGN_CENTER_VERTICAL);
    controls->Add(new wxStaticText(dialog, wxID_ANY, "X Offset:"), 0, wxALIGN_CENTER_VERTICAL);
    auto* offsetXSlider = new wxSlider(dialog, IDC_SLIDER_GFXF_OFFSET_X, offsetX, -100, 100);
    controls->Add(offsetXSlider, 1, wxEXPAND);
    controls->Add(offsetXValue, 0, wxALIGN_CENTER_VERTICAL);
    controls->Add(new wxStaticText(dialog, wxID_ANY, "Y Offset:"), 0, wxALIGN_CENTER_VERTICAL);
    auto* offsetYSlider = new wxSlider(dialog, IDC_SLIDER_GFXF_OFFSET_Y, offsetY, -100, 100);
    controls->Add(offsetYSlider, 1, wxEXPAND);
    controls->Add(offsetYValue, 0, wxALIGN_CENTER_VERTICAL);
    controls->Add(new wxStaticText(dialog, wxID_ANY, "Z Offset:"), 0, wxALIGN_CENTER_VERTICAL);
    auto* offsetZSlider = new wxSlider(dialog, IDC_SLIDER_GFXF_OFFSET_Z, offsetZ, -100, 100);
    controls->Add(offsetZSlider, 1, wxEXPAND);
    controls->Add(offsetZValue, 0, wxALIGN_CENTER_VERTICAL);
    controls->AddGrowableCol(1, 1);
    content->Add(controls, 0, wxEXPAND | wxALL, 10);
    auto* align = new wxButton(dialog, wxID_ANY, "Align to Scene");
    align->SetToolTip("Place the map on the loaded GLB's geometry (or, without one, on the scene's map space "
                      "volumes). The offsets above move it from there.");
    align->Enable(state.loaded && !aligning);
    auto* reset = new wxButton(dialog, IDC_BUTTON_RESET_DEFAULTS, "Reset Defaults");
    auto* buttonRow = new wxBoxSizer(wxHORIZONTAL);
    buttonRow->Add(align, 0, wxRIGHT, 8);
    buttonRow->Add(reset, 0);
    dialog->SetSizer(content);
    content->Add(buttonRow, 0, wxALIGN_RIGHT | wxLEFT | wxRIGHT | wxBOTTOM, 10);
    align->Bind(wxEVT_BUTTON, [](wxCommandEvent&) { getInstance().alignToScene(); });

    scaleSlider->Bind(wxEVT_SLIDER, [this, scaleValue](wxCommandEvent& event) {
        renderScale = static_cast<float>(event.GetInt()) / 100.0f;
        scaleValue->SetLabel(wxString::Format("%d%%", event.GetInt()));
    });
    opacitySlider->Bind(wxEVT_SLIDER, [this, opacityValue](wxCommandEvent& event) {
        renderOpacity = static_cast<float>(event.GetInt()) / 100.0f;
        opacityValue->SetLabel(wxString::Format("%d%%", event.GetInt()));
    });
    offsetXSlider->Bind(wxEVT_SLIDER, [this, offsetXValue](wxCommandEvent& event) {
        offsetX = event.GetInt();
        offsetXValue->SetLabel(wxString::Format("%d", offsetX));
    });
    offsetYSlider->Bind(wxEVT_SLIDER, [this, offsetYValue](wxCommandEvent& event) {
        offsetY = event.GetInt();
        offsetYValue->SetLabel(wxString::Format("%d", offsetY));
    });
    offsetZSlider->Bind(wxEVT_SLIDER, [this, offsetZValue](wxCommandEvent& event) {
        offsetZ = event.GetInt();
        offsetZValue->SetLabel(wxString::Format("%d", offsetZ));
    });
    reset->Bind(wxEVT_BUTTON, [frame](wxCommandEvent&) {
        getInstance().resetDefaults();
        getInstance().updateDialogControls(frame);
    });

    frame->Bind(wxEVT_CLOSE_WINDOW, [frame](wxCloseEvent&) {
        if (hGfxfSettingsDialog == frame) {
            hGfxfSettingsDialog = nullptr;
        }
        frame->Destroy();
    });
    frame->SetMinSize(wxSize(480, 420));
    frame->Layout();
    frame->CentreOnParent();
    frame->Show();
}

void Gfxf::loadSettings() {
    const ProjectSettings& settings = ProjectSettings::getInstance();
    mapStyle.clear();
    for (const GfxMapStyle::Option& option : GfxMapStyle::options()) {
        const std::string value = settings.getValue("GfxMapStyle", option.key);
        if (!GfxMapStyle::setValue(mapStyle, option.key, value)) {
            Logger::log(NK_WARN, "The map style's %s can't be \"%s\".", option.key.c_str(), value.c_str());
        }
    }
}

void Gfxf::saveSettings() const {
    ProjectSettings& settings = ProjectSettings::getInstance();
    for (const GfxMapStyle::Option& option : GfxMapStyle::options()) {
        settings.setValue("GfxMapStyle", option.key, GfxMapStyle::value(mapStyle, option.key));
    }
}

const std::vector<GfxMapStyle::Preset>& Gfxf::stylePresets() {
    static const std::vector<GfxMapStyle::Preset> presets = [] {
        try {
            return GfxMapStyle::readPresets(FileUtil::getApplicationResourcePath("gfx_map_styles.json"));
        } catch (const std::exception& error) {
            Logger::log(NK_ERROR, "%s", error.what());
            return std::vector<GfxMapStyle::Preset>{};
        }
    }();
    return presets;
}

void Gfxf::resetDefaults() {
    renderScale = 1.0f;
    renderOpacity = 1.0f;
    offsetX = 0;
    offsetY = 0;
    offsetZ = 0;
}

void Gfxf::finalizeLoad() {
    finalizeAlignment();
    finalizeRaster();
    std::optional<ExportResult> result;
    {
        std::lock_guard lock(resultMutex);
        if (completedLoad) {
            result = std::move(completedLoad);
            completedLoad.reset();
        }
    }
    if (!result) {
        return;
    }

    backgroundWorker.reset();
    state.loading = false;
    if (result->generation != loadGeneration) {
        Menu::updateMenuState();
        return;
    }
    if (result->javaMissing) {
        showJavaRequiredDialog("GFXF load failed");
        Menu::updateMenuState();
        return;
    }
    if (!result->error.empty()) {
        showGfxfError(result->error);
        Menu::updateMenuState();
        return;
    }

    layerImages.clear();
    layerPlacements.clear();
    for (size_t layerIndex = 0; layerIndex < result->layers.size(); ++layerIndex) {
        PreparedLayer& layer = result->layers[layerIndex];
        layerPlacements.push_back(layer.placement);
        // The pixels go to the GPU; keep a copy for placing the map on the scene's geometry.
        layerImages.push_back(std::move(layer.alignmentImage));
        addLayerMesh(layerIndex, layer.width, layer.height, std::move(layer.rgba));
        layerNames.push_back(layer.name);
    }
    model.initGl();
    selectedLayerIndex = 0;
    loadedFile = std::move(result->sourceFile);
    state.loaded = true;
    setGfxData(std::move(result->gfx));
    Logger::log(NK_INFO, "GFXF load complete: %s (%zu map layers, drawn from %s)", loadedFile.c_str(),
        layerNames.size(), result->fromSvg ? "SVG" : "FFDec's images");
    alignToScene();
}

void Gfxf::addLayerMesh(const size_t layerIndex, const int width, const int height, std::vector<unsigned char> rgba) {
    Texture texture{};
    texture.type = "texture_diffuse";
    const std::string textureName = "gfxf-layer-" + std::to_string(layerIndex) + ".png";
    texture.path.Set(textureName.c_str());
    texture.bpp = 32;
    texture.internalFormat = GL_RGBA8;
    texture.uploadFormat = GL_RGBA;
    texture.loaded = true;
    texture.width = width;
    texture.height = height;
    texture.data = std::move(rgba);
    for (size_t alphaIndex = 3; alphaIndex < texture.data.size(); alphaIndex += 4) {
        if (texture.data[alphaIndex] > 25 && texture.data[alphaIndex] < 255) {
            texture.hasBlendedAlpha = true;
            break;
        }
    }
    const float scale = 5.0f;
    const std::vector<Vertex> vertices = {
        {{-scale, 0.0f, scale}, {0.0f, 1.0f, 0.0f}, {1.0f, 1.0f, 1.0f, 1.0f}, {0.0f, 0.0f}},
        {{scale, 0.0f, scale}, {0.0f, 1.0f, 0.0f}, {1.0f, 1.0f, 1.0f, 1.0f}, {1.0f, 0.0f}},
        {{scale, 0.0f, -scale}, {0.0f, 1.0f, 0.0f}, {1.0f, 1.0f, 1.0f, 1.0f}, {1.0f, 1.0f}},
        {{-scale, 0.0f, -scale}, {0.0f, 1.0f, 0.0f}, {1.0f, 1.0f, 1.0f, 1.0f}, {0.0f, 1.0f}},
    };
    const std::vector<unsigned int> indices = {0, 1, 2, 0, 2, 3};
    model.texturesLoaded.push_back(texture);
    model.meshes.emplace_back(vertices, indices, std::vector<Texture>{texture});
}

void Gfxf::showBuiltMap(BuiltMap map) {
    closeGfxfSettingsDialog();
    ++loadGeneration;
    model.cleanup();
    state.loaded = false;
    loadedFile.clear();
    layerNames.clear();
    layerImages.clear();
    layerPlacements.clear();
    selectedLayerIndex = 0;
    setGfxData({});
    {
        std::lock_guard lock(builtMapMutex);
        builtMap = std::make_shared<const BuiltMap>(std::move(map));
    }
    source = FileSource::generated();
    state.loading = true;
    Menu::updateMenuState();
    startRaster(true);
}

void Gfxf::recolor() {
    if (hasBuiltMap()) {
        startRaster(false);
    }
}

void Gfxf::startRaster(const bool fresh) {
    if (rasterRunning) {
        // Drawn again with the latest colours once the running one is done.
        rasterPending = true;
        rasterPendingFresh = rasterPendingFresh || fresh;
        return;
    }
    std::shared_ptr<const BuiltMap> map;
    GfxMapSvg::Palette palette = GfxMapStyle::palette(mapStyle);
    {
        std::lock_guard lock(builtMapMutex);
        map = builtMap;
        builtMapPalette = palette;
    }
    if (map == nullptr) {
        return;
    }
    // Sharper than FFDec draws a GFX for NavKit, within the GPU's and memory's limits.
    const int maximumSide = maximumTextureSide();
    rasterRunning = true;
    rasterWorker.reset();
    rasterWorker.emplace(
        [this, map, palette = std::move(palette), fresh, generation = loadGeneration, maximumSide](std::stop_token) {
            RasterResult result{generation, fresh, {}, {}};
            const auto start = std::chrono::steady_clock::now();
            try {
                std::vector<std::future<GfxMapSvg::Raster>> layers;
                for (size_t layer = 0; layer < map->map.layers.size(); ++layer) {
                    layers.push_back(std::async(std::launch::async, [&map, &palette, layer, maximumSide] {
                        return GfxMapSvg::rasterizeLayer(
                            map->map, layer, palette, svgPixelsPerMetre, maximumSide, maximumSvgPixels);
                    }));
                }
                for (std::future<GfxMapSvg::Raster>& layer : layers) {
                    result.layers.push_back(layer.get());
                }
            } catch (const std::exception& error) {
                result.error = "Could not draw the map: " + std::string(error.what());
            }
            const std::chrono::duration<double> duration = std::chrono::steady_clock::now() - start;
            Logger::log(NK_DEBUG, "Drew the map's %zu layers from their SVG in %.2f seconds.", result.layers.size(),
                duration.count());
            std::lock_guard lock(resultMutex);
            completedRaster = std::move(result);
        });
}

void Gfxf::finalizeRaster() {
    std::optional<RasterResult> result;
    {
        std::lock_guard lock(resultMutex);
        result.swap(completedRaster);
    }
    if (!result) {
        return;
    }
    rasterWorker.reset();
    rasterRunning = false;
    if (rasterPending) {
        rasterPending = false;
        const bool fresh = rasterPendingFresh || (result->fresh && result->generation == loadGeneration);
        rasterPendingFresh = false;
        startRaster(fresh);
        return;
    }
    if (result->generation != loadGeneration) {
        return;
    }
    if (!result->error.empty()) {
        state.loading = false;
        Logger::log(NK_ERROR, "%s", result->error.c_str());
        Menu::updateMenuState();
        return;
    }
    const std::shared_ptr<const BuiltMap> map = [this] {
        std::lock_guard lock(builtMapMutex);
        return builtMap;
    }();
    model.cleanup();
    std::vector<LayerPlacement> placements;
    for (size_t layer = 0; layer < result->layers.size(); ++layer) {
        GfxMapSvg::Raster& raster = result->layers[layer];
        LayerPlacement placement =
            !result->fresh && layer < layerPlacements.size() ? layerPlacements[layer] : LayerPlacement{};
        placement.slice = static_cast<int>(layer);
        placement.cropOffset = glm::vec2(static_cast<float>(raster.left), static_cast<float>(raster.top));
        placement.size =
            glm::vec2(static_cast<float>(raster.width), static_cast<float>(raster.height)) / raster.pixelsPerMetre;
        placements.push_back(placement);
        addLayerMesh(layer, raster.width, raster.height, std::move(raster.rgba));
    }
    model.initGl();
    layerPlacements = std::move(placements);
    if (!result->fresh) {
        Logger::log(NK_INFO, "Recoloured the map.");
        return;
    }
    layerNames.clear();
    for (size_t layer = 0; layer < layerPlacements.size(); ++layer) {
        const std::string level = "Level " + std::string(layer < 10 ? "0" : "") + std::to_string(layer);
        const std::vector<std::string>& names = map != nullptr ? map->layout.layerNames : std::vector<std::string>{};
        layerNames.push_back(layer < names.size() && !names[layer].empty() ? names[layer] : level);
    }
    selectedLayerIndex = 0;
    state.loading = false;
    state.loaded = true;
    Logger::log(NK_INFO, "The map NavKit built is shown (%zu map layers). It is saved as a GFXF with File > Save Gfxf.",
        layerNames.size());
    Menu::updateMenuState();
    alignToScene();
}

void Gfxf::placeFromScene() {
    // A map built by NavKit has its canvas on the background (or else the layers') volumes, at one unit per
    // metre, and each layer on its slice's floor.
    const auto [slices, background, canvas] = sceneMapSpaces();
    canvasOrigin = canvas.valid() ? glm::vec2(canvas.minimum.x, -canvas.maximum.y) : glm::vec2(0.0f);
    for (LayerPlacement& placement : layerPlacements) {
        const bool known = placement.slice >= 0 && static_cast<size_t>(placement.slice) < slices.size() &&
            slices[placement.slice].valid();
        placement.elevation = known ? slices[placement.slice].minimum.z : 0.0f;
    }
}

void Gfxf::alignToScene() {
    if (!state.loaded || aligning || layerPlacements.empty()) {
        return;
    }
    placeFromScene();
    const SceneMesh& sceneMesh = SceneMesh::getInstance();
    if (!sceneMesh.state.loaded || sceneMesh.model.meshes.empty()) {
        Logger::log(NK_INFO, "GFXF placed from the scene's map space volumes (no GLB is loaded to align it to).");
        return;
    }

    // The GLB is y-up: the game's (x, y, z) is the GLB's (x, -z, y).
    std::vector<glm::vec3> triangles;
    for (const Mesh& mesh : sceneMesh.model.meshes) {
        for (const unsigned int index : mesh.indices) {
            const glm::vec3& position = mesh.vertices[index].position;
            triangles.emplace_back(position.x, -position.z, position.y);
        }
    }
    const std::vector<Bounds> slices = sceneMapSpaces().slices;
    std::vector<std::optional<std::pair<float, float>>> sliceHeights;
    for (const LayerPlacement& placement : layerPlacements) {
        if (placement.slice >= 0 && static_cast<size_t>(placement.slice) < slices.size() &&
            slices[placement.slice].valid()) {
            sliceHeights.emplace_back(std::pair{slices[placement.slice].minimum.z, slices[placement.slice].maximum.z});
        } else {
            sliceHeights.emplace_back(std::nullopt);
        }
    }
    aligning = true;
    alignWorker.reset();
    alignWorker.emplace([this, generation = loadGeneration, images = layerImages, placements = layerPlacements,
                            triangles = std::move(triangles), sliceHeights = std::move(sliceHeights)](std::stop_token) {
        // A map NavKit built has no images to match: the scene's volumes place it exactly.
        AlignmentResult result{generation, std::nullopt, 0.0f, {}, !images.empty()};
        // Each layer's floor: the main floor level inside its slice, or else the slice-th level of the scene.
        const std::vector<float> sceneLevels = GfxMapAlignment::floorLevels(
            triangles, std::numeric_limits<float>::lowest(), std::numeric_limits<float>::max(), 2.5f);
        for (size_t layer = 0; layer < placements.size(); ++layer) {
            float elevation = 0.0f;
            if (sliceHeights[layer]) {
                const auto [bottom, top] = *sliceHeights[layer];
                const auto levels = GfxMapAlignment::floorLevels(triangles, bottom - 0.5f, top, 2.5f);
                elevation = levels.empty() ? bottom : levels.front();
            } else if (!sceneLevels.empty()) {
                const size_t level = placements[layer].slice >= 0 ? static_cast<size_t>(placements[layer].slice) : 0;
                elevation = sceneLevels[std::min(level, sceneLevels.size() - 1)];
            }
            result.elevations.push_back(elevation);
            if (layer >= images.size()) {
                continue;
            }
            const auto placement = GfxMapAlignment::placeLayer(
                images[layer], GfxMapAlignment::sectionSegments(triangles, elevation + sectionHeight));
            if (placement && placement->confidence > result.confidence) {
                result.confidence = placement->confidence;
                result.canvasOrigin = placement->topLeft - placements[layer].cropOffset;
            }
        }
        if (result.confidence < minimumAlignmentConfidence) {
            result.canvasOrigin.reset();
        }
        std::lock_guard lock(resultMutex);
        completedAlignment = std::move(result);
    });
    Logger::log(NK_INFO, "Aligning the GFXF map with the loaded GLB...");
}

void Gfxf::finalizeAlignment() {
    std::optional<AlignmentResult> result;
    {
        std::lock_guard lock(resultMutex);
        result.swap(completedAlignment);
    }
    if (!result) {
        return;
    }
    alignWorker.reset();
    aligning = false;
    if (result->generation != loadGeneration || result->elevations.size() != layerPlacements.size()) {
        return;
    }
    for (size_t layer = 0; layer < layerPlacements.size(); ++layer) {
        layerPlacements[layer].elevation = result->elevations[layer];
    }
    if (!result->matchedImages) {
        Logger::log(NK_INFO, "Placed the map on the scene's map space volumes, at the heights of the GLB's floors.");
    } else if (result->canvasOrigin) {
        canvasOrigin = *result->canvasOrigin;
        Logger::log(NK_INFO, "Aligned the GFXF map with the GLB geometry (canvas origin %.1f, %.1f; match %.1fx).",
            canvasOrigin.x, -canvasOrigin.y, result->confidence);
    } else {
        Logger::log(NK_WARN,
            "Could not align the GFXF map with the GLB geometry; it stays where the scene's map "
            "space volumes put it.");
    }
}

void Gfxf::render(const Shader& shader, const glm::mat4& view, const glm::mat4& projection) const {
    if (!state.loaded || !showGfxf || model.meshes.empty() || selectedLayerIndex >= model.meshes.size()) {
        return;
    }

    const Mesh& mesh = model.meshes[selectedLayerIndex];
    if (mesh.textures.empty() || mesh.textures.front().height <= 0) {
        return;
    }
    // The layer lies on the map plane at one metre per canvas unit: u is the GLB's x and v its z (the game's -y),
    // with the image's top row at the smallest v. The quad spans 10 units, its first texel at (-5, -5) once turned.
    const LayerPlacement placement =
        selectedLayerIndex < layerPlacements.size() ? layerPlacements[selectedLayerIndex] : LayerPlacement{};
    const glm::vec2 centre = canvasOrigin + placement.cropOffset + placement.size * 0.5f;
    const glm::vec3 offset{static_cast<float>(offsetX), static_cast<float>(offsetZ), static_cast<float>(offsetY)};
    // Just above the floor so that the map shows over it.
    const glm::vec3 position = glm::vec3(centre.x, placement.elevation + 0.05f, centre.y) + offset;
    glm::mat4 modelMatrix = glm::translate(glm::mat4(1.0f), position);
    modelMatrix = glm::rotate(modelMatrix, glm::radians(180.0f), glm::vec3(1.0f, 0.0f, 0.0f));
    modelMatrix = glm::scale(
        modelMatrix, glm::vec3(placement.size.x / 10.0f * renderScale, 1.0f, placement.size.y / 10.0f * renderScale));
    shader.use();
    shader.setBool("useFlatColor", true);
    shader.setBool("useVertexColor", true);
    shader.setBool("useTexture", false);
    shader.setBool("useUiTexture", true);
    shader.setBool("useAlphaTexture", false);
    shader.setBool("useFog", false);
    shader.setVec4("flatColor", {1.0f, 1.0f, 1.0f, renderOpacity});
    shader.setInt("uiTexture", 0);
    shader.setMat4("projection", projection);
    shader.setMat4("view", view);
    shader.setMat4("model", modelMatrix);
    shader.setMat3("normalMatrix", glm::mat3(1.0f));

    const GLboolean depthTestEnabled = glIsEnabled(GL_DEPTH_TEST);
    const GLboolean cullEnabled = glIsEnabled(GL_CULL_FACE);
    const GLboolean polygonOffsetEnabled = glIsEnabled(GL_POLYGON_OFFSET_FILL);
    GLboolean depthWriteEnabled = GL_TRUE;
    GLint depthFunction = GL_LESS;
    GLfloat polygonOffsetFactor = 0.0f;
    GLfloat polygonOffsetUnits = 0.0f;
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depthWriteEnabled);
    glGetIntegerv(GL_DEPTH_FUNC, &depthFunction);
    glGetFloatv(GL_POLYGON_OFFSET_FACTOR, &polygonOffsetFactor);
    glGetFloatv(GL_POLYGON_OFFSET_UNITS, &polygonOffsetUnits);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDepthFunc(GL_LEQUAL);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(-1.0f, -1.0f);
    glDisable(GL_CULL_FACE);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, mesh.textures.front().id);
    glBindVertexArray(mesh.VAO);
    glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(mesh.indices.size()), GL_UNSIGNED_INT, nullptr);
    glBindVertexArray(0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glUseProgram(0);
    glPolygonOffset(polygonOffsetFactor, polygonOffsetUnits);
    if (!polygonOffsetEnabled) {
        glDisable(GL_POLYGON_OFFSET_FILL);
    }
    glDepthFunc(depthFunction);
    glDepthMask(depthWriteEnabled);
    if (cullEnabled) {
        glEnable(GL_CULL_FACE);
    }
    if (!depthTestEnabled) {
        glDisable(GL_DEPTH_TEST);
    }
}

void Gfxf::clear() {
    ++loadGeneration;
    closeGfxfSettingsDialog();
    state.loaded = false;
    loadedFile.clear();
    source = {};
    layerNames.clear();
    layerImages.clear();
    layerPlacements.clear();
    selectedLayerIndex = 0;
    model.cleanup();
    setGfxData({});
    {
        std::lock_guard lock(builtMapMutex);
        builtMap.reset();
    }
    rasterPending = false;
    if (backgroundWorker) {
        state.loading = true;
    } else {
        state.loading = false;
        std::lock_guard lock(resultMutex);
        completedLoad.reset();
    }
}

bool Gfxf::canBuildGfx() const {
    const NavKitSettings& settings = NavKitSettings::getInstance();
    const Navp& navp = Navp::getInstance();
    return !state.building && settings.hasOutputFolder() && settings.hasBlenderPath() &&
        Scene::getInstance().state.loaded && navp.state.loaded && navp.navMesh != nullptr && !navp.state.building &&
        !navp.state.loading && SceneMesh::getInstance().state.loaded;
}

void Gfxf::startGfxBuild() {
    if (state.building) {
        return;
    }
    // The previous build, if any, has finished; join its thread before starting the next one.
    buildWorker.reset();
    state.building = true;
    Gui::getInstance().showLog = true;
    buildWorker.emplace(&Gfxf::buildGfx, this);
    Menu::updateMenuState();
}
