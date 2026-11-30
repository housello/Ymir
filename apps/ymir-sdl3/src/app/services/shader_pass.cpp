#include "shader_pass.hpp"

#include "graphics_service.hpp"

#include <ymir/util/dev_log.hpp>

#include <SDL3/SDL_timer.h>

#include <fmt/format.h>
#include <fmt/std.h>

#include <algorithm>
#include <cmath>

using namespace app::gfx;

namespace app::services {

namespace grp {

    struct shaders {
        static constexpr bool enabled = true;
        static constexpr devlog::Level level = devlog::level::debug;
        static constexpr std::string_view name = "Shaders";
    };

} // namespace grp

ShaderPass::ShaderPass(GraphicsService &graphicsService)
    : m_graphicsService(graphicsService) {}

ShaderPass::~ShaderPass() {
    m_chain.reset();
    DestroyTextures();
}

// -----------------------------------------------------------------------------
// Configuration

void ShaderPass::SetEnabled(bool enabled) {
    if (m_enabled == enabled) {
        return;
    }
    m_enabled = enabled;
    if (enabled && !m_chain && !m_presetPath.empty()) {
        m_chainDirty = true;
    }
    UpdateStatus();
}

void ShaderPass::SetPreset(const std::filesystem::path &path, const std::map<std::string, float> &parameterValues) {
    m_presetPath = path;
    m_parameters.clear();
    m_chainDirty = !path.empty();
    m_status = Status::Pending;
    m_statusMessage.clear();

    if (path.empty()) {
        UpdateStatus();
        return;
    }

    if (!librashader::IsAvailable()) {
        UpdateStatus();
        return;
    }

    auto paramsResult = librashader::ReadPresetParameters(path);
    if (!paramsResult) {
        SetFailed(fmt::format("Could not load shader preset: {}", paramsResult.Error().message));
        m_chainDirty = false;
        return;
    }
    for (auto &info : paramsResult.Value()) {
        float value = info.initial;
        if (auto it = parameterValues.find(info.name); it != parameterValues.end()) {
            value = std::clamp(it->second, std::min(info.minimum, info.maximum), std::max(info.minimum, info.maximum));
        }
        m_parameters.push_back({.info = std::move(info), .value = value});
    }
    UpdateStatus();
}

void ShaderPass::Reload() {
    if (m_presetPath.empty()) {
        return;
    }
    SetPreset(m_presetPath, GetModifiedParameters());
}

void ShaderPass::SetParameter(size_t index, float value) {
    if (index >= m_parameters.size()) {
        return;
    }
    Parameter &param = m_parameters[index];
    param.value = value;
    if (m_chain) {
        m_chain->SetParameter(param.info.name.c_str(), value);
    }
}

void ShaderPass::ResetParameters() {
    for (size_t i = 0; i < m_parameters.size(); ++i) {
        SetParameter(i, m_parameters[i].info.initial);
    }
}

std::map<std::string, float> ShaderPass::GetModifiedParameters() const {
    std::map<std::string, float> params;
    for (const Parameter &param : m_parameters) {
        if (param.value != param.info.initial) {
            params[param.info.name] = param.value;
        }
    }
    return params;
}

void ShaderPass::UpdateStatus() {
    if (!m_enabled || m_presetPath.empty()) {
        m_status = Status::Disabled;
        m_statusMessage.clear();
    } else if (!librashader::IsAvailable()) {
        m_status = Status::Unavailable;
        m_statusMessage = librashader::GetStatusText();
    } else if (!IsShaderChainSupported(m_graphicsService.GetGraphicsContext())) {
        m_status = Status::Unsupported;
        m_statusMessage = fmt::format("Shaders are not supported by the {} graphics backend",
                                      GraphicsBackendName(m_graphicsService.GetGraphicsContextBackend()));
    } else if (m_status == Status::Failed && !m_chainDirty) {
        // Keep the failure message until the preset changes
    } else if (m_chain && !m_chainDirty) {
        m_status = Status::Active;
        m_statusMessage.clear();
    } else {
        m_status = Status::Pending;
        m_statusMessage.clear();
    }
}

void ShaderPass::SetFailed(std::string message) {
    devlog::warn<grp::shaders>("{}", message);
    m_status = Status::Failed;
    m_statusMessage = std::move(message);
}

void ShaderPass::EnsureChain() {
    if (!m_chainDirty) {
        return;
    }
    m_chainDirty = false;
    m_chain.reset();
    m_clearHistory = true;

    IGraphicsContext &context = m_graphicsService.GetGraphicsContext();
    if (m_presetPath.empty() || !librashader::IsAvailable() || !IsShaderChainSupported(context)) {
        UpdateStatus();
        return;
    }

    const uint64 start = SDL_GetTicksNS();
    auto chainResult = CreateShaderChain(context, m_presetPath);
    if (!chainResult) {
        SetFailed(chainResult.Error().message);
        return;
    }
    m_chain = chainResult.Value();
    for (const Parameter &param : m_parameters) {
        m_chain->SetParameter(param.info.name.c_str(), param.value);
    }
    devlog::info<grp::shaders>("Shader preset {} compiled for {} in {} ms", m_presetPath,
                               GraphicsBackendName(context.GetBackend()), (SDL_GetTicksNS() - start) / 1000000);
    m_status = Status::Active;
    m_statusMessage.clear();
}

// -----------------------------------------------------------------------------
// Rendering

bool ShaderPass::WantsToRender() const {
    return m_enabled && !m_presetPath.empty() && (m_chainDirty || m_chain != nullptr);
}

std::optional<GUITextureHandle> ShaderPass::Render(TextureID src, uint32 srcWidth, uint32 srcHeight, uint32 outWidth,
                                                   uint32 outHeight, float framesPerSecond) {
    if (!m_enabled || m_presetPath.empty()) {
        return std::nullopt;
    }
    EnsureChain();
    if (!m_chain) {
        return std::nullopt;
    }
    if (outWidth == 0 || outHeight == 0) {
        return std::nullopt;
    }

    IGraphicsContext &context = m_graphicsService.GetGraphicsContext();

    // Copy the native frame into a texture of the exact frame size, since shaders sample the whole source texture.
    // The copy is kept around so that the chain can keep running when no new frame is available.
    if (src != kInvalidTextureID && srcWidth != 0 && srcHeight != 0) {
        if (srcWidth != m_sourceWidth || srcHeight != m_sourceHeight) {
            // New input resolution (e.g. switching to or from interlaced/high resolution modes)
            m_clearHistory = true;
        }
        if (!EnsureTexture(m_sourceTexture, m_sourceWidth, m_sourceHeight, srcWidth, srcHeight,
                           "[Ymir] Shader source")) {
            return std::nullopt;
        }
        const FRect rect{.x = 0.0f, .y = 0.0f, .w = (float)srcWidth, .h = (float)srcHeight};
        auto copyResult = context.RenderToTexture(src, m_graphicsService.GetTextureID(*m_sourceTexture), rect, rect);
        if (!copyResult) {
            SetFailed(fmt::format("Could not copy frame to shader source texture: {}", copyResult.Error().message));
            m_chain.reset();
            return std::nullopt;
        }
        m_hasSourceFrame = true;
    }
    if (!m_hasSourceFrame) {
        return std::nullopt;
    }

    if (!EnsureTexture(m_outputTexture, m_outputWidth, m_outputHeight, outWidth, outHeight, "[Ymir] Shader output")) {
        return std::nullopt;
    }

    const uint64 now = SDL_GetTicks();
    ShaderFrameParams params{
        .frameCount = m_frameCount++,
        .clearHistory = m_clearHistory,
        .framesPerSecond = framesPerSecond,
        .frametimeDelta = m_lastFrameTicks != 0 ? static_cast<uint32>(std::min<uint64>(now - m_lastFrameTicks, 1000))
                                                : 0u,
    };
    m_lastFrameTicks = now;
    m_clearHistory = false;

    auto renderResult =
        m_chain->Render(m_graphicsService.GetTextureID(*m_sourceTexture), m_sourceWidth, m_sourceHeight,
                        m_graphicsService.GetTextureID(*m_outputTexture), m_outputWidth, m_outputHeight, params);
    if (!renderResult) {
        SetFailed(fmt::format("Shader chain failed to render: {}", renderResult.Error().message));
        m_chain.reset();
        return std::nullopt;
    }
    return *m_outputTexture;
}

bool ShaderPass::EnsureTexture(std::optional<GUITextureHandle> &texture, uint32 &currWidth, uint32 &currHeight,
                               uint32 width, uint32 height, const char *name) {
    if (texture && m_graphicsService.IsTextureHandleValid(*texture)) {
        if (currWidth == width && currHeight == height) {
            return true;
        }
        auto result = m_graphicsService.ResizeTexture(*texture, width, height);
        if (result) {
            currWidth = width;
            currHeight = height;
            return true;
        }
        devlog::warn<grp::shaders>("Could not resize {} texture: {}", name, result.Error().message);
        m_graphicsService.DestroyTexture(*texture);
        texture.reset();
    }

    auto result = m_graphicsService.CreateTexture({
        .width = width,
        .height = height,
        .format = PixelFormat::R8G8B8A8_UNORM,
        .access = TextureAccess::RenderTarget,
        .filterMode = TextureFilterMode::Nearest,
        .name = name,
    });
    if (!result) {
        SetFailed(fmt::format("Could not create {} texture: {}", name, result.Error().message));
        m_chain.reset();
        return false;
    }
    texture = result.Value();
    currWidth = width;
    currHeight = height;
    return true;
}

void ShaderPass::DestroyTextures() {
    if (m_sourceTexture) {
        m_graphicsService.DestroyTexture(*m_sourceTexture);
        m_sourceTexture.reset();
    }
    if (m_outputTexture) {
        m_graphicsService.DestroyTexture(*m_outputTexture);
        m_outputTexture.reset();
    }
    m_sourceWidth = m_sourceHeight = 0;
    m_outputWidth = m_outputHeight = 0;
    m_hasSourceFrame = false;
}

// -----------------------------------------------------------------------------
// Graphics context lifecycle

void ShaderPass::OnContextShutdown() {
    m_chain.reset();
}

void ShaderPass::OnContextCreated() {
    // Textures are recreated by the graphics service; their contents are lost
    m_hasSourceFrame = false;
    m_chainDirty = !m_presetPath.empty();
    if (m_status == Status::Failed) {
        m_status = Status::Pending;
    }
    UpdateStatus();
}

} // namespace app::services
