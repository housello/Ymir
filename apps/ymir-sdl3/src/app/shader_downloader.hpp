#pragma once

#include <atomic>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>

namespace app {

/// @brief Downloads the libretro slang shader collection and extracts it into a local folder.
///
/// The download and extraction run on a background thread. The status can be polled from any thread.
class ShaderDownloader {
public:
    /// @brief The package downloaded by RetroArch's online updater ("Update Slang Shaders").
    static constexpr const char *kPackageURL = "https://buildbot.libretro.com/assets/frontend/shaders_slang.zip";

    enum class State { Idle, Downloading, Extracting, Done, Failed, Canceled };

    struct Status {
        State state = State::Idle;
        float progress = 0.0f;    // 0..1 for the current state, or negative if unknown
        std::string message;      // Error message or extraction summary
        std::filesystem::path outputPath;
    };

    ShaderDownloader() = default;
    ~ShaderDownloader();

    ShaderDownloader(const ShaderDownloader &) = delete;
    ShaderDownloader &operator=(const ShaderDownloader &) = delete;

    /// @brief Starts downloading the shader package and extracting it into `outputPath`.
    /// The previous contents of `outputPath` are replaced only after the package is fully downloaded and extracted.
    /// Does nothing if a download is already in progress.
    void Start(std::filesystem::path outputPath);

    /// @brief Requests the current download to stop. The status becomes Canceled once the worker exits.
    void Cancel();

    /// @brief Determines if a download or extraction is in progress.
    [[nodiscard]] bool IsBusy() const;

    /// @brief Retrieves the current status.
    [[nodiscard]] Status GetStatus() const;

private:
    void Run(std::filesystem::path outputPath);
    void SetState(State state, float progress, std::string message = {});
    void SetProgress(float progress);

    std::thread m_thread;
    std::atomic_bool m_cancel = false;
    std::atomic_bool m_busy = false;

    mutable std::mutex m_statusMutex;
    Status m_status;
};

} // namespace app
