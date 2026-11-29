#pragma once
#include <SimpleIni.h>
#include <string>

class PersistedSettings {
    explicit PersistedSettings();

    CSimpleIniA ini;
    std::string iniPath;
    std::string oldIniPath;

public:
    static PersistedSettings& getInstance() {
        static PersistedSettings instance;
        return instance;
    }

    [[nodiscard]] const char* getValue(
        const std::string& folder, const std::string& key, const std::string& defaultValue) const;

    void setValue(const std::string& folder, const std::string& key, const std::string& value);

    bool save() const;

    /// @p scanRpkgFiles: whether a newly set Hitman folder starts NavKit's background RPKG scan.
    void load(bool scanRpkgFiles = true);

    void loadFile();
};
