#pragma once

#include "settings_view_base.hpp"

#include <app/shader_downloader.hpp>

#include <filesystem>
#include <mutex>
#include <optional>

namespace app::ui {

class VideoSettingsView : public SettingsViewBase {
public:
    VideoSettingsView(SharedContext &context);

    void Display();

private:
    void DisplayShaderSettings();
    void DisplayShaderDownloader();

    std::filesystem::path GetShaderLibraryPath() const;

    void ApplyShaderPreset(const std::filesystem::path &path);

    static void ProcessSelectShaderPreset(void *userdata, std::filesystem::path file, int filter);
    static void ProcessSelectShaderPresetError(void *userdata, const char *message, int filter);

    // The file dialog callback may run on another thread; the selection is applied on the next Display() call
    std::mutex m_pendingPresetMutex;
    std::optional<std::filesystem::path> m_pendingPreset;

    char m_parameterFilter[64] = {};

    ShaderDownloader m_shaderDownloader;
};

} // namespace app::ui
