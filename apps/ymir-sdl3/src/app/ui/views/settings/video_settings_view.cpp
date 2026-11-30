#include "video_settings_view.hpp"

#include <app/events/gui_event_factory.hpp>

#include <app/ui/widgets/common_widgets.hpp>
#include <app/ui/widgets/settings_widgets.hpp>

#include <app/imgui_data.hpp>

#include <app/services/graphics_service.hpp>

#include <util/sdl_file_dialog.hpp>

#include <ymir/version.hpp>

#include <misc/cpp/imgui_stdlib.h>

#include <fmt/format.h>
#include <fmt/std.h>

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>

namespace app::ui {

VideoSettingsView::VideoSettingsView(SharedContext &context)
    : SettingsViewBase(context) {}

void VideoSettingsView::Display() {
    const YmirImGuiData *imguiData = GetYmirImGuiData();
    auto &settings = GetSettings().video;

    // -----------------------------------------------------------------------------------------------------------------

    ImGui::PushFont(imguiData->fonts.sansSerif.bold, imguiData->fontSizes.large);
    ImGui::SeparatorText("General");
    ImGui::PopFont();

    // TODO: don't apply these settings immediately:
    // - graphics backend
    // - graphics adapter
    // show the current state, an Apply button to apply them at once, and a Revert button to copy the current settings
    // back to the temporary state.

    widgets::settings::video::GraphicsBackendCombo(m_context);
    widgets::settings::video::GraphicsAdapterCombo(m_context);
    widgets::settings::video::UseHardwareAcceleration(m_context);
    ImGui::TextColored(
        imguiData->colors.notice,
        "Hardware acceleration is currently in development. You may encounter bugs, glitches and performance issues.\n"
        "Only Direct3D12 is supported at the moment. Other backends will be supported in the future.");

    // -----------------------------------------------------------------------------------------------------------------

    ImGui::PushFont(imguiData->fonts.sansSerif.bold, imguiData->fontSizes.large);
    ImGui::SeparatorText("Software renderer");
    ImGui::PopFont();

    widgets::settings::video::swrenderer::ThreadedVDP(m_context);

    // -----------------------------------------------------------------------------------------------------------------

    ImGui::PushFont(imguiData->fonts.sansSerif.bold, imguiData->fontSizes.large);
    ImGui::SeparatorText("Enhancements");
    ImGui::PopFont();

    widgets::settings::video::enhancements::Deinterlace(m_context);
    widgets::settings::video::enhancements::TransparentMeshes(m_context);

    // -----------------------------------------------------------------------------------------------------------------

    ImGui::PushFont(imguiData->fonts.sansSerif.bold, imguiData->fontSizes.large);
    ImGui::SeparatorText("Shaders");
    ImGui::PopFont();

    DisplayShaderSettings();

    // -----------------------------------------------------------------------------------------------------------------

    ImGui::PushFont(imguiData->fonts.sansSerif.bold, imguiData->fontSizes.large);
    ImGui::SeparatorText("Display");
    ImGui::PopFont();

    MakeDirty(ImGui::Checkbox("Force integer scaling", &settings.forceIntegerScaling));
    MakeDirty(ImGui::Checkbox("Force aspect ratio", &settings.forceAspectRatio));
    widgets::ExplanationTooltip("If disabled, forces square pixels.");
    ImGui::SameLine();
    if (MakeDirty(ImGui::Button("4:3"))) {
        settings.forcedAspect = {4, 3};
    }
    ImGui::SameLine();
    if (MakeDirty(ImGui::Button("3:2"))) {
        settings.forcedAspect = {3, 2};
    }
    ImGui::SameLine();
    if (MakeDirty(ImGui::Button("16:10"))) {
        settings.forcedAspect = {16, 10};
    }
    ImGui::SameLine();
    if (MakeDirty(ImGui::Button("16:9"))) {
        settings.forcedAspect = {16, 9};
    }
    // TODO: aspect ratio selector? slider?

    widgets::settings::video::DisplayRotation(m_context);

    ImGui::Separator();

    MakeDirty(ImGui::Checkbox("Auto-fit window to screen", &settings.autoResizeWindow));
    widgets::ExplanationTooltip("If forced aspect ratio is disabled, adjusts and recenters the window whenever the "
                                "display resolution changes.");
    ImGui::SameLine();
    if (settings.displayVideoOutputInWindow) {
        ImGui::BeginDisabled();
    }
    if (MakeDirty(ImGui::Button("Fit now"))) {
        m_context.EnqueueEvent(events::gui::FitWindowToScreen());
    }
    if (settings.displayVideoOutputInWindow) {
        ImGui::EndDisabled();
    }

    if (MakeDirty(ImGui::Checkbox("Windowed video output", &settings.displayVideoOutputInWindow))) {
        m_context.EnqueueEvent(events::gui::FitWindowToScreen());
    }
    widgets::ExplanationTooltip("Moves the display into a dedicated window.\n"
                                "Can be helpful when used in conjunction with the debugger windows.");

    ImGui::Separator();

    bool fullScreen = settings.fullScreen.Get();
    if (MakeDirty(ImGui::Checkbox("Full screen", &fullScreen))) {
        settings.fullScreen = fullScreen;
    }

    MakeDirty(ImGui::Checkbox("Double-click to toggle full screen", &settings.doubleClickToFullScreen));
    widgets::ExplanationTooltip("This option will not work if you are using a Virtua Gun or Shuttle Mouse.");

    auto formatDisplay = [&](SDL_DisplayID id) -> std::string {
        if (m_context.display.list.contains(id)) {
            const auto &display = m_context.display.list.at(id);
            return fmt::format("{} [{}x{}]", display.name, display.bounds.x, display.bounds.y);
        }
        const SDL_DisplayID currDisplayID = SDL_GetDisplayForWindow(m_context.screen.window);
        SDL_Rect bounds{};
        if (SDL_GetDisplayBounds(currDisplayID, &bounds)) {
            return fmt::format("Current display - {} [{}x{}]", SDL_GetDisplayName(currDisplayID), bounds.x, bounds.y);
        }
        return fmt::format("Current display - {} [?x?]", SDL_GetDisplayName(currDisplayID));
    };

    auto formatMode = [&](const display::DisplayMode &mode) -> std::string {
        if (mode.IsValid()) {
            const auto *pixelFormat = SDL_GetPixelFormatDetails(mode.pixelFormat);
            return fmt::format("{}x{} {}bpp {} Hz", mode.width, mode.height, pixelFormat->bits_per_pixel,
                               mode.refreshRate);
        }
        const SDL_DisplayMode *desktopMode = SDL_GetDesktopDisplayMode(m_context.GetSelectedDisplay());
        const SDL_PixelFormatDetails *pixelFormat = SDL_GetPixelFormatDetails(desktopMode->format);
        return fmt::format("Desktop resolution - {}x{} {}bpp {} Hz", desktopMode->w, desktopMode->h,
                           pixelFormat->bits_per_pixel, desktopMode->refresh_rate);
    };

    if (ImGui::BeginCombo("Full screen display", formatDisplay(m_context.display.id).c_str())) {
        auto entry = [&](SDL_DisplayID id) {
            if (MakeDirty(ImGui::Selectable(formatDisplay(id).c_str(), m_context.display.id == id))) {
                if (m_context.display.id != id) {
                    m_context.display.id = id;

                    const char *displayName = SDL_GetDisplayName(id);
                    settings.fullScreenDisplay.name = displayName != nullptr ? displayName : "";
                    SDL_Rect bounds{};
                    if (SDL_GetDisplayBounds(id, &bounds)) {
                        settings.fullScreenDisplay.bounds.x = bounds.x;
                        settings.fullScreenDisplay.bounds.y = bounds.y;
                    } else {
                        settings.fullScreenDisplay.bounds.x = 0;
                        settings.fullScreenDisplay.bounds.y = 0;
                    }

                    // Revert to desktop resolution when switching displays
                    settings.fullScreenMode = {};

                    m_context.EnqueueEvent(events::gui::ApplyFullscreenMode());
                }
            }
        };

        entry(0);
        for (const auto &[id, _] : m_context.display.list) {
            entry(id);
        }
        ImGui::EndCombo();
    }
    widgets::ExplanationTooltip(
        "Selects the display to use when switching to full screen mode.\n"
        "\n"
        "The numbers in [brackets] indicate the display's virtual position in multi-monitor systems. [0x0] is your "
        "primary display.\n"
        "\n"
        "The \"Current display\" option causes Ymir to go full screen on the display where the window is located at.");

    if (ImGui::BeginCombo("Full screen resolution",
                          settings.borderlessFullScreen ? "Borderless full screen"
                                                        : formatMode(settings.fullScreenMode).c_str(),
                          ImGuiComboFlags_HeightLarge)) {
        auto entry = [&](const display::DisplayMode &mode) {
            if (MakeDirty(ImGui::Selectable(formatMode(mode).c_str(),
                                            !settings.borderlessFullScreen && settings.fullScreenMode == mode))) {
                if (settings.fullScreenMode != mode || settings.borderlessFullScreen) {
                    settings.borderlessFullScreen = false;
                    settings.fullScreenMode = mode;

                    m_context.EnqueueEvent(events::gui::ApplyFullscreenMode());
                }
            }
        };

        if (MakeDirty(ImGui::Selectable("Borderless full screen", settings.borderlessFullScreen))) {
            if (!settings.borderlessFullScreen) {
                settings.borderlessFullScreen = true;
                settings.fullScreenMode = {};

                m_context.EnqueueEvent(events::gui::ApplyFullscreenMode());
            }
        }

        entry({});

        const SDL_DisplayID selectedDisplay =
            m_context.display.id != 0 ? m_context.display.id : SDL_GetDisplayForWindow(m_context.screen.window);
        const auto &info = m_context.display.list.at(selectedDisplay);
        for (const auto &mode : info.modes) {
            entry(mode);
        }
        ImGui::EndCombo();
    }
    widgets::ExplanationTooltip("Selects the resolution to use when switching to full screen mode.\n"
                                "\n"
                                "All options besides \"Borderless full screen\" are exclusive modes.\n"
                                "\n"
                                "This option is reset when the display is changed or removed, or while using the "
                                "current display and moving the window across different displays.");

    ImGui::Separator();

    MakeDirty(ImGui::Checkbox("Synchronize video in windowed mode", &settings.syncInWindowedMode));
    widgets::ExplanationTooltip(
        "When enabled, synchronizes GUI updates with emulator rendering while in windowed mode.\n"
        "This greatly improves frame pacing but may reduce GUI performance.");

    MakeDirty(ImGui::Checkbox("Synchronize video in full screen mode", &settings.syncInFullscreenMode));
    widgets::ExplanationTooltip(
        "When enabled, synchronizes GUI updates with emulator rendering while in full screen mode.\n"
        "This greatly improves frame pacing but may reduce GUI performance.");

    MakeDirty(
        ImGui::Checkbox("Use full refresh rate when synchronizing video", &settings.useFullRefreshRateWithVideoSync));
    widgets::ExplanationTooltip(
        "When enabled, while synchronizing video, the GUI frame rate will be adjusted to the largest integer multiple "
        "of the emulator's target frame rate that's not greater than your display's refresh rate.\n"
        "When disabled, the GUI frame rate will be limited to the emulator's target frame rate.\n"
        "Enabling this option can slightly reduce input latency on high refresh rate displays.\n"
        "\n"
        "WARNING: Before enabling this option, disable the \"Synchronize video in windowed/full screen mode\" options "
        "above and check if the reported GUI frame rate matches your display's refresh rate. If it is capped to any "
        "value lower than your display's refresh rate (e.g. 60 fps on a 120 Hz display), enabling this option will "
        "significantly slow down emulation.");

    MakeDirty(ImGui::Checkbox("Reduce video latency on low refresh rate displays", &settings.reduceLatency));
    widgets::ExplanationTooltip(
        "This option affects which frame is presented if the emulator is producing more frames than your display is "
        "capable of showing:\n"
        "- When enabled, the latest rendered frame is displayed. Slightly reduces perceived input latency.\n"
        "- When disabled, the first rendered frame since the last refresh is displayed. Slightly improves overall "
        "emulation performance by skipping some framebuffer copies.\n"
        "\n"
        "This option has no effect if your display's refresh rate is higher than the emulator's target frame rate.");
}

void VideoSettingsView::DisplayShaderSettings() {
    const YmirImGuiData *imguiData = GetYmirImGuiData();
    auto &settings = GetSettings().video.shaders;
    auto &shaderPass = m_context.serviceLocator.GetRequired<services::GraphicsService>().GetShaderPass();

    // Apply preset selected through the file dialog
    {
        std::optional<std::filesystem::path> pending;
        {
            std::unique_lock lock{m_pendingPresetMutex};
            pending.swap(m_pendingPreset);
        }
        if (pending) {
            ApplyShaderPreset(*pending);
        }
    }

    const float itemSpacingWidth = ImGui::GetStyle().ItemSpacing.x;
    const float fileSelectorButtonWidth = ImGui::CalcTextSize("...").x + ImGui::GetStyle().FramePadding.x * 2;

    if (MakeDirty(ImGui::Checkbox("Enable shaders", &settings.enabled))) {
        shaderPass.SetEnabled(settings.enabled);
    }
    widgets::ExplanationTooltip(
        "Applies a RetroArch slang shader preset (.slangp) to the display, such as CRT or LCD effects.\n"
        "\n"
        "Shaders are rendered with librashader, which must be installed separately: place librashader.dll "
        "(librashader.so / librashader.dylib on Linux / macOS) next to the Ymir executable.\n"
        "Presets can be found in the libretro slang-shaders repository, which can be downloaded with the button "
        "below.\n"
        "\n"
        "The shader is applied to the native resolution frame and rendered at the final display size, so integer "
        "scaling, aspect ratio and rotation settings still apply. Screenshots are taken without shaders.");

    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Preset");
    ImGui::SameLine();
    const float buttonsWidth = ImGui::CalcTextSize("Reload").x + ImGui::CalcTextSize("Unload").x +
                               ImGui::GetStyle().FramePadding.x * 4 + itemSpacingWidth * 2;
    ImGui::SetNextItemWidth(-(fileSelectorButtonWidth + itemSpacingWidth + buttonsWidth + itemSpacingWidth));
    std::string presetPath = fmt::format("{}", settings.presetPath);
    if (ImGui::InputText("##shader_preset_path", &presetPath,
                         ImGuiInputTextFlags_ElideLeft | ImGuiInputTextFlags_EnterReturnsTrue)) {
        ApplyShaderPreset(std::u8string{presetPath.begin(), presetPath.end()});
    }
    ImGui::SameLine();
    if (ImGui::Button("...##shader_preset_path")) {
        std::filesystem::path defaultPath = settings.presetPath;
        if (defaultPath.empty()) {
            defaultPath = GetShaderLibraryPath();
            if (!std::filesystem::is_directory(defaultPath)) {
                defaultPath = defaultPath.parent_path();
            }
            if (!std::filesystem::is_directory(defaultPath)) {
                defaultPath = m_context.profile.GetPath(ProfilePath::Root);
            }
        }
        m_context.EnqueueEvent(events::gui::OpenFile({
            .dialogTitle = "Load shader preset",
            .defaultPath = defaultPath,
            .filters = {{"Slang shader presets (*.slangp)", "slangp"}, {"All files (*.*)", "*"}},
            .userdata = this,
            .callback = util::WrapSingleSelectionCallback<&VideoSettingsView::ProcessSelectShaderPreset,
                                                          &util::NoopCancelFileDialogCallback,
                                                          &VideoSettingsView::ProcessSelectShaderPresetError>,
        }));
    }
    ImGui::SameLine();
    if (settings.presetPath.empty()) {
        ImGui::BeginDisabled();
    }
    if (ImGui::Button("Reload##shader_preset")) {
        shaderPass.Reload();
    }
    widgets::ExplanationTooltip("Recompiles the preset, e.g. after editing the shader files.");
    ImGui::SameLine();
    if (ImGui::Button("Unload##shader_preset")) {
        ApplyShaderPreset({});
    }
    if (settings.presetPath.empty()) {
        ImGui::EndDisabled();
    }

    // Status
    switch (shaderPass.GetStatus()) {
    case services::ShaderPass::Status::Disabled:
        if (!settings.presetPath.empty() && !settings.enabled) {
            ImGui::TextDisabled("Shaders are disabled.");
        } else if (settings.presetPath.empty()) {
            ImGui::TextDisabled("No preset loaded.");
        }
        break;
    case services::ShaderPass::Status::Pending: ImGui::TextDisabled("Compiling shaders..."); break;
    case services::ShaderPass::Status::Active: ImGui::TextColored(imguiData->colors.good, "Shaders active."); break;
    case services::ShaderPass::Status::Unavailable: [[fallthrough]];
    case services::ShaderPass::Status::Unsupported: [[fallthrough]];
    case services::ShaderPass::Status::Failed:
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x);
        ImGui::TextColored(imguiData->colors.warn, "%s", shaderPass.GetStatusMessage().c_str());
        ImGui::PopTextWrapPos();
        break;
    }

    DisplayShaderDownloader();

    // Parameters
    const auto &params = shaderPass.GetParameters();
    if (!params.empty() &&
        ImGui::TreeNodeEx("##shader_params", ImGuiTreeNodeFlags_None, "Parameters (%zu)", params.size())) {
        if (ImGui::Button("Reset all")) {
            shaderPass.ResetParameters();
            settings.parameters = shaderPass.GetModifiedParameters();
            MakeDirty();
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::InputTextWithHint("##shader_param_filter", "Filter", m_parameterFilter, sizeof(m_parameterFilter));

        const std::string_view filter = m_parameterFilter;
        auto matchesFilter = [&](const gfx::ShaderParameterInfo &info) {
            if (filter.empty()) {
                return true;
            }
            auto contains = [&](std::string_view str) {
                return std::search(str.begin(), str.end(), filter.begin(), filter.end(), [](char a, char b) {
                           return std::tolower((unsigned char)a) == std::tolower((unsigned char)b);
                       }) != str.end();
            };
            return contains(info.name) || contains(info.description);
        };

        if (ImGui::BeginTable("shader_params", 2, ImGuiTableFlags_SizingFixedFit)) {
            ImGui::TableSetupColumn("Parameter", ImGuiTableColumnFlags_WidthStretch, 1.0f);
            ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch, 1.0f);
            for (size_t i = 0; i < params.size(); ++i) {
                const auto &param = params[i];
                if (!matchesFilter(param.info)) {
                    continue;
                }
                ImGui::PushID(static_cast<int>(i));
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::AlignTextToFramePadding();
                const std::string &label = param.info.description.empty() ? param.info.name : param.info.description;
                ImGui::TextUnformatted(label.c_str());
                if (ImGui::BeginItemTooltip()) {
                    ImGui::Text("%s\nDefault: %g  Range: %g to %g  Step: %g", param.info.name.c_str(),
                                param.info.initial, param.info.minimum, param.info.maximum, param.info.step);
                    ImGui::EndTooltip();
                }
                ImGui::TableNextColumn();
                const bool modified = param.value != param.info.initial;
                float value = param.value;
                ImGui::SetNextItemWidth(-(ImGui::GetFrameHeight() + itemSpacingWidth));
                bool changed = false;
                if (param.info.minimum == param.info.maximum) {
                    ImGui::BeginDisabled();
                    ImGui::DragFloat("##value", &value);
                    ImGui::EndDisabled();
                } else {
                    changed = ImGui::SliderFloat("##value", &value, param.info.minimum, param.info.maximum, "%.3g");
                    if (changed && param.info.step > 0.0f) {
                        value = param.info.minimum +
                                std::round((value - param.info.minimum) / param.info.step) * param.info.step;
                        value = std::clamp(value, std::min(param.info.minimum, param.info.maximum),
                                           std::max(param.info.minimum, param.info.maximum));
                    }
                }
                ImGui::SameLine();
                if (!modified) {
                    ImGui::BeginDisabled();
                }
                if (ImGui::Button("R", ImVec2(ImGui::GetFrameHeight(), 0))) {
                    value = param.info.initial;
                    changed = true;
                }
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                    ImGui::SetTooltip("Reset to default");
                }
                if (!modified) {
                    ImGui::EndDisabled();
                }
                if (changed) {
                    shaderPass.SetParameter(i, value);
                    settings.parameters = shaderPass.GetModifiedParameters();
                    MakeDirty();
                }
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
        ImGui::TreePop();
    }
}

std::filesystem::path VideoSettingsView::GetShaderLibraryPath() const {
    return m_context.profile.GetPath(ProfilePath::Root) / "shaders" / "slang";
}

void VideoSettingsView::DisplayShaderDownloader() {
    const YmirImGuiData *imguiData = GetYmirImGuiData();
    const std::filesystem::path libraryPath = GetShaderLibraryPath();
    const ShaderDownloader::Status status = m_shaderDownloader.GetStatus();

    if (m_shaderDownloader.IsBusy()) {
        const bool downloading = status.state == ShaderDownloader::State::Downloading;
        const float cancelWidth = ImGui::CalcTextSize("Cancel").x + ImGui::GetStyle().FramePadding.x * 2;
        std::string overlay;
        if (status.progress >= 0.0f) {
            overlay = fmt::format("{} {:.0f}%", downloading ? "Downloading shaders..." : "Extracting shaders...",
                                  status.progress * 100.0f);
        } else {
            overlay = downloading ? "Downloading shaders..." : "Extracting shaders...";
        }
        ImGui::ProgressBar(status.progress >= 0.0f ? status.progress : -1.0f * static_cast<float>(ImGui::GetTime()),
                           ImVec2(-(cancelWidth + ImGui::GetStyle().ItemSpacing.x), 0.0f), overlay.c_str());
        ImGui::SameLine();
        if (ImGui::Button("Cancel##shader_download")) {
            m_shaderDownloader.Cancel();
        }
        return;
    }

    const bool installed = std::filesystem::is_directory(libraryPath);
    if (ImGui::Button(installed ? "Update shaders##shader_download" : "Download shaders##shader_download")) {
        m_shaderDownloader.Start(libraryPath);
    }
    widgets::ExplanationTooltip(
        fmt::format("Downloads the libretro slang shader collection (about 55 MB, the same package used by "
                    "RetroArch's online updater) from\n{}\nand extracts it into\n{}\n\n"
                    "Updating replaces the contents of that folder; keep your own presets elsewhere.\n"
                    "The shaders are distributed under their own licenses; see the license notes in each shader.",
                    ShaderDownloader::kPackageURL, libraryPath)
            .c_str());
    ImGui::SameLine();
    switch (status.state) {
    case ShaderDownloader::State::Done:
        ImGui::TextColored(imguiData->colors.good, "Downloaded %s. Click ... to pick a preset.",
                           status.message.c_str());
        break;
    case ShaderDownloader::State::Canceled: ImGui::TextDisabled("Download canceled."); break;
    case ShaderDownloader::State::Failed:
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x);
        ImGui::TextColored(imguiData->colors.warn, "%s", status.message.c_str());
        ImGui::PopTextWrapPos();
        break;
    default:
        if (installed) {
            ImGui::TextDisabled("Shaders are in %s", fmt::format("{}", libraryPath).c_str());
        } else {
            ImGui::TextDisabled("No shaders downloaded yet.");
        }
        break;
    }
}

void VideoSettingsView::ApplyShaderPreset(const std::filesystem::path &path) {
    auto &settings = GetSettings().video.shaders;
    auto &shaderPass = m_context.serviceLocator.GetRequired<services::GraphicsService>().GetShaderPass();

    settings.presetPath = path;
    settings.parameters.clear();
    if (!path.empty()) {
        settings.enabled = true;
    }
    shaderPass.SetPreset(path);
    shaderPass.SetEnabled(settings.enabled);
    MakeDirty();
}

void VideoSettingsView::ProcessSelectShaderPreset(void *userdata, std::filesystem::path file, int filter) {
    auto *view = static_cast<VideoSettingsView *>(userdata);
    std::unique_lock lock{view->m_pendingPresetMutex};
    view->m_pendingPreset = file;
}

void VideoSettingsView::ProcessSelectShaderPresetError(void *userdata, const char *message, int filter) {
    auto *view = static_cast<VideoSettingsView *>(userdata);
    view->m_context.EnqueueEvent(events::gui::ShowError(fmt::format("Could not open shader preset: {}", message)));
}

} // namespace app::ui
