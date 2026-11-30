#pragma once

/**
@file
@brief Internal declarations of the backend-specific shader chain factories.
Requires `gfx_librashader_api.hpp` to be included first.
*/

#include "gfx_shader_chain.hpp"

namespace app::gfx {

#if YMIR_PLATFORM_HAS_DIRECT3D
util::ObjectResult<IShaderChain> CreateD3D12ShaderChain(IGraphicsContext &context, libra_shader_preset_t &preset);

/// @brief Checks if the SDL renderer runs on Direct3D 11, which is the only SDL renderer driver with shader support.
bool IsSDLRendererShaderChainSupported(const IGraphicsContext &context);
util::ObjectResult<IShaderChain> CreateSDLRendererShaderChain(IGraphicsContext &context,
                                                              libra_shader_preset_t &preset);
#endif

#if YMIR_PLATFORM_HAS_VULKAN
util::ObjectResult<IShaderChain> CreateVulkanShaderChain(IGraphicsContext &context, libra_shader_preset_t &preset);
#endif

} // namespace app::gfx
