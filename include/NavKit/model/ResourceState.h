#pragma once
#include <atomic>

/// Whether a module holds a resource (a Navp, an AIRG, ...) and the background work running on it. Background workers
/// update it while the UI reads it, so every flag is atomic. Loading, building and saving can overlap in modules that
/// run them on separate workers.
struct ResourceState {
    std::atomic_bool loaded = false;
    std::atomic_bool loading = false;
    std::atomic_bool building = false;
    std::atomic_bool saving = false;

    [[nodiscard]] bool busy() const {
        return loading || building || saving;
    }

    void reset() {
        loaded = false;
        loading = false;
        building = false;
        saving = false;
    }
};
