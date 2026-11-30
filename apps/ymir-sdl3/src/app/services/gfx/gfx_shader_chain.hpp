#pragma once

/**
@file
@brief Post-processing shader chains (RetroArch slang presets rendered through librashader).

librashader is loaded at runtime. When the library is missing or the graphics backend has no shader chain
implementation, creating a chain fails gracefully and the frontend draws the display without post-processing.
*/

#include "gfx_types.hpp"

#include <ymir/util/result.hpp>

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace app::gfx {

class IGraphicsContext;

/// @brief A runtime parameter exposed by a shader preset.
struct ShaderParameterInfo {
    std::string name;        ///< Parameter identifier
    std::string description; ///< Human-readable description
    float initial;           ///< Default value
    float minimum;           ///< Minimum value
    float maximum;           ///< Maximum value
    float step;              ///< Increment step
};

/// @brief Per-frame parameters passed to the shader chain.
struct ShaderFrameParams {
    /// @brief Frame counter fed to the `FrameCount` uniform. Must increase on every rendered frame.
    uint64 frameCount = 0;

    /// @brief Clears the history buffers (e.g. after the input resolution changed).
    bool clearHistory = false;

    /// @brief The original frame rate of the emulated system, fed to the `OriginalFPS` uniform.
    float framesPerSecond = 60.0f;

    /// @brief Milliseconds elapsed since the previous frame, fed to the `FrametimeDelta` uniform.
    uint32 frametimeDelta = 0;
};

/// @brief A compiled shader chain bound to a specific graphics context.
class IShaderChain {
public:
    virtual ~IShaderChain() = default;

    /// @brief Renders the full `src` texture through the shader chain into the full `dst` texture.
    /// Both textures must belong to the graphics context the chain was created for. `dst` must be a render target.
    /// @param[in] src the source texture (the native emulator frame)
    /// @param[in] srcWidth the width of the source texture
    /// @param[in] srcHeight the height of the source texture
    /// @param[in] dst the destination render target texture
    /// @param[in] dstWidth the width of the destination texture
    /// @param[in] dstHeight the height of the destination texture
    /// @param[in] params per-frame parameters
    /// @return nothing on success, an error message on failure
    virtual util::VoidResult<> Render(TextureID src, uint32 srcWidth, uint32 srcHeight, TextureID dst, uint32 dstWidth,
                                      uint32 dstHeight, const ShaderFrameParams &params) = 0;

    /// @brief Changes the value of a runtime parameter.
    /// @param[in] name the parameter name
    /// @param[in] value the new value
    /// @return `true` if the parameter exists and was updated
    virtual bool SetParameter(const char *name, float value) = 0;
};

namespace librashader {

    /// @brief Attempts to load librashader (once) and reports whether it is available.
    /// @return `true` if librashader was loaded and is compatible with the bundled headers
    bool IsAvailable();

    /// @brief Returns a human-readable description of the librashader loader status.
    std::string GetStatusText();

    /// @brief Reads the runtime parameters declared by a shader preset without creating a chain.
    /// @param[in] presetPath the path to the `.slangp` preset
    /// @return the list of parameters, or an error message
    util::ValueResult<std::vector<ShaderParameterInfo>> ReadPresetParameters(const std::filesystem::path &presetPath);

} // namespace librashader

/// @brief Determines if the given graphics context can run shader chains.
/// @param[in] context the graphics context
/// @return `true` if the backend has a shader chain implementation
bool IsShaderChainSupported(const IGraphicsContext &context);

/// @brief Compiles the given preset for the specified graphics context.
/// @param[in] context the graphics context to render with
/// @param[in] presetPath the path to the `.slangp` preset
/// @return the shader chain, or an error message
util::ObjectResult<IShaderChain> CreateShaderChain(IGraphicsContext &context, const std::filesystem::path &presetPath);

} // namespace app::gfx
