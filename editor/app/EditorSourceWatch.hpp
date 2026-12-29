#pragma once

#include <tina/core/error/Result.hpp>

#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Tina::EditorApp::Detail {

struct EditorSourceChanges final {
    std::vector<std::string> added;
    std::string missing; // Source-relative path of the first missing registered input
    bool recheck{};
    bool manual{};
};

// The worker owns both directory snapshots. Only a small, stable delta crosses
// to the workspace. A suspended workspace never acknowledges a pending delta.
class EditorSourceWatch final {
public:
    EditorSourceWatch();
    ~EditorSourceWatch();
    void reset() noexcept;
    void pauseAutomatic() noexcept { automaticPausePending_ = true; }
    void rescan() noexcept;
    // A cheap readiness check before the workspace inspects unsaved edits.
    [[nodiscard]] bool needsPoll(std::chrono::steady_clock::time_point now, bool enabled) const noexcept;
    [[nodiscard]] Core::Result<std::optional<EditorSourceChanges>> poll(
        std::string_view root, std::string_view state, bool enabled);
private:
    struct Worker;
    std::unique_ptr<Worker> worker_;
    std::chrono::steady_clock::time_point next_{};
    bool manual_{};
    bool automaticPausePending_{};
};

} // namespace Tina::EditorApp::Detail
