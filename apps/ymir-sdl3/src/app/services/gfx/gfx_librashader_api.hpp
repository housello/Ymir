#pragma once

/**
@file
@brief Internal header that pulls in the runtime-loaded librashader C API.

Every translation unit including this header sees the same set of `LIBRA_RUNTIME_*` macros, so the layout of
`libra_instance_t` is consistent across the program. Only shader chain implementation files should include it, since it
drags in Windows, Direct3D and Vulkan headers.
*/

#include <ymir/core/types.hpp>

#include <string>

#if YMIR_PLATFORM_HAS_DIRECT3D
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #define LIBRA_RUNTIME_D3D11
    #define LIBRA_RUNTIME_D3D12
#endif

#if YMIR_PLATFORM_HAS_VULKAN
    #include <ymir/gpu/vulkan/vulkan_api.hpp>
    #define LIBRA_RUNTIME_VULKAN
#endif

#include <librashader_ld.h>

namespace app::gfx::librashader {

/// @brief Retrieves the loaded librashader instance. Only valid if `IsAvailable()` returns `true`.
const libra_instance_t &Api();

/// @brief Converts a librashader error into a string and frees the error object.
/// @param[in] error the error to convert; may be null
/// @return the error message
std::string ConsumeError(libra_error_t error);

/// @brief Loads a shader preset from the given UTF-8 path.
/// @param[in] path the path to the preset file
/// @param[out] out receives the preset handle
/// @return nothing on success, an error message on failure
std::string LoadPreset(const std::string &path, libra_shader_preset_t &out);

} // namespace app::gfx::librashader
