#pragma once
#include <functional>
#include <optional>
#include <thread>

class SceneExtract {
public:
    SceneExtract();

    ~SceneExtract();

    static SceneExtract& getInstance() {
        static SceneExtract instance;
        return instance;
    }

    bool extractingFromGame;
    bool doneExtractingFromGame;

    void handleExtractFromGameClicked();

    bool canExtractFromGame() const;

    bool canExtractFromGameAndBuildGlb() const;

    bool canExtractFromGameAndBuildAll() const;

    void handleExtractFromGameAndBuildGlbClicked();

    void handleExtractFromGameAndBuildAllClicked();

    /// Extracts every part of the mission running in Hitman: Absolution, which loads one at a time, as one scene.
    void handleExtractWholeMissionClicked();

    bool alsoBuildGlb;
    bool alsoBuildAll;

    std::optional<std::jthread> backgroundWorker;

    void extractScene(bool wholeMission = false);

    void finalizeExtractScene();

private:
    static void extractFromGame(
        bool wholeMission, const std::function<void()>& callback, const std::function<void()>& errorCallback);
};
