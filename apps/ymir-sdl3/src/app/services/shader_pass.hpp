#pragma once

/**
@file
@brief Post-processing pass that renders the emulator display through a RetroArch slang shader preset.
*/

#include "gfx/gfx_gui_types.hpp"
#include "gfx/gfx_shader_chain.hpp"

#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace app::services {

class GraphicsService;

/// @brief Renders the native emulator frame through a librashader filter chain.
///
/// The pass takes the native-resolution frame (e.g. 320x224, 704x480 interlaced) and renders the shader chain directly
/// at the final on-screen size of the display (before rotation), so that integer scaling, forced aspect ratio and
/// rotation keep working as without shaders. The chain is recompiled lazily whenever the preset or the graphics context
/// changes.
class ShaderPass {
public:
    enum class Status {
        Disabled,    ///< The shader pass is disabled or no preset is selected
        Unavailable, ///< librashader could not be loaded
        Unsupported, ///< The current graphics backend has no shader support
        Failed,      ///< The preset failed to load, compile or render
        Pending,     ///< The preset will be compiled on the next frame
        Active,      ///< The shader chain is active
    };

    struct Parameter {
        gfx::ShaderParameterInfo info;
        float value;
    };

    explicit ShaderPass(GraphicsService &graphicsService);
    ~ShaderPass();

    ShaderPass(const ShaderPass &) = delete;
    ShaderPass &operator=(const ShaderPass &) = delete;

    // -------------------------------------------------------------------------
    // Configuration

    /// @brief Enables or disables the shader pass. The preset stays loaded while disabled.
    void SetEnabled(bool enabled);
    bool IsEnabled() const {
        return m_enabled;
    }

    /// @brief Selects a preset and applies parameter values on top of the preset's defaults.
    /// An empty path unloads the preset.
    /// @param[in] path the path to the `.slangp` preset
    /// @param[in] parameterValues parameter values to apply; unknown names are ignored
    void SetPreset(const std::filesystem::path &path, const std::map<std::string, float> &parameterValues = {});

    const std::filesystem::path &GetPresetPath() const {
        return m_presetPath;
    }

    /// @brief Recompiles the current preset on the next frame (e.g. after editing shader files).
    void Reload();

    /// @brief Retrieves the runtime parameters of the current preset with their current values.
    const std::vector<Parameter> &GetParameters() const {
        return m_parameters;
    }

    /// @brief Changes the value of a parameter.
    /// @param[in] index the parameter index into the list returned by `GetParameters()`
    /// @param[in] value the new value
    void SetParameter(size_t index, float value);

    /// @brief Restores all parameters to the preset's defaults.
    void ResetParameters();

    /// @brief Returns the parameters whose values differ from the preset defaults.
    std::map<std::string, float> GetModifiedParameters() const;

    Status GetStatus() const {
        return m_status;
    }

    const std::string &GetStatusMessage() const {
        return m_statusMessage;
    }

    // -------------------------------------------------------------------------
    // Rendering

    /// @brief Determines if the shader pass will render this frame.
    bool WantsToRender() const;

    /// @brief Renders the shader chain.
    ///
    /// @param[in] src the native frame texture; `gfx::kInvalidTextureID` reuses the previous frame
    /// @param[in] srcWidth the width of the frame inside `src`
    /// @param[in] srcHeight the height of the frame inside `src`
    /// @param[in] outWidth the width of the on-screen display area, before rotation
    /// @param[in] outHeight the height of the on-screen display area, before rotation
    /// @param[in] framesPerSecond the emulated system's frame rate
    /// @return the texture containing the processed frame (`outWidth` x `outHeight`), or `std::nullopt` if the pass
    /// is inactive or failed, in which case the caller should draw the display normally
    std::optional<gfx::GUITextureHandle> Render(gfx::TextureID src, uint32 srcWidth, uint32 srcHeight, uint32 outWidth,
                                                uint32 outHeight, float framesPerSecond);

    // -------------------------------------------------------------------------
    // Graphics context lifecycle (invoked by GraphicsService)

    /// @brief Destroys the shader chain. Must be called before the graphics context is shut down.
    void OnContextShutdown();

    /// @brief Schedules recompilation of the shader chain for the new graphics context.
    void OnContextCreated();

private:
    GraphicsService &m_graphicsService;

    bool m_enabled = false;
    std::filesystem::path m_presetPath;
    std::vector<Parameter> m_parameters;

    std::unique_ptr<gfx::IShaderChain> m_chain;
    bool m_chainDirty = false;

    Status m_status = Status::Disabled;
    std::string m_statusMessage;

    std::optional<gfx::GUITextureHandle> m_sourceTexture;
    uint32 m_sourceWidth = 0;
    uint32 m_sourceHeight = 0;
    bool m_hasSourceFrame = false;

    std::optional<gfx::GUITextureHandle> m_outputTexture;
    uint32 m_outputWidth = 0;
    uint32 m_outputHeight = 0;

    uint64 m_frameCount = 0;
    uint64 m_lastFrameTicks = 0;
    bool m_clearHistory = true;

    void UpdateStatus();
    void SetFailed(std::string message);
    void EnsureChain();
    bool EnsureTexture(std::optional<gfx::GUITextureHandle> &texture, uint32 &currWidth, uint32 &currHeight,
                       uint32 width, uint32 height, const char *name);
    void DestroyTextures();
};

} // namespace app::services
