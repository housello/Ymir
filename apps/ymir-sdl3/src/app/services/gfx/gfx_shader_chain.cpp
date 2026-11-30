#include "gfx_shader_chain.hpp"
#include "gfx_context.hpp"
#include "gfx_librashader_api.hpp"
#include "gfx_shader_chain_impls.hpp"

#include <ymir/util/scope_guard.hpp>

#include <SDL3/SDL_filesystem.h>

#include <fmt/format.h>

#include <filesystem>
#include <mutex>

namespace app::gfx {

namespace librashader {

    namespace {

        struct LoaderState {
            std::once_flag once;
            libra_instance_t instance{};
            bool available = false;
            std::string status;
        };

        LoaderState &GetLoaderState() {
            static LoaderState state;
            std::call_once(state.once, [] {
                state.instance = librashader_load_instance();
                if (!state.instance.instance_loaded) {
                    if (state.instance.instance_abi_version() == 0) {
                        state.status = "librashader was not found";
#ifdef _WIN32
                        // Tell a missing library apart from one that exists but cannot be loaded, which happens when
                        // one of its dependencies is missing (e.g. builds with the Direct3D 9 runtime need D3DX9_43.dll)
                        if (const char *basePath = SDL_GetBasePath(); basePath != nullptr) {
                            std::error_code ec{};
                            const auto dllPath = std::filesystem::path{reinterpret_cast<const char8_t *>(basePath)} /
                                                 "librashader.dll";
                            if (std::filesystem::is_regular_file(dllPath, ec)) {
                                if (HMODULE module = LoadLibraryW(dllPath.c_str()); module != nullptr) {
                                    FreeLibrary(module);
                                    state.status = "librashader.dll is not a compatible librashader build";
                                } else {
                                    state.status = fmt::format(
                                        "librashader.dll could not be loaded (error {}); one of its dependencies may "
                                        "be missing",
                                        GetLastError());
                                }
                            }
                        }
#endif
                    } else {
                        state.status = fmt::format("librashader ABI version {} is not supported (expected {})",
                                                   state.instance.instance_abi_version(), LIBRASHADER_CURRENT_ABI);
                    }
                    return;
                }
                const size_t apiVersion = state.instance.instance_api_version();
                if (apiVersion < LIBRASHADER_CURRENT_VERSION) {
                    state.status = fmt::format("librashader API version {} is too old (need {} or later)", apiVersion,
                                               LIBRASHADER_CURRENT_VERSION);
                    return;
                }
                state.available = true;
                state.status =
                    fmt::format("librashader loaded (ABI {}, API {})", state.instance.instance_abi_version(), apiVersion);
            });
            return state;
        }

    } // namespace

    bool IsAvailable() {
        return GetLoaderState().available;
    }

    std::string GetStatusText() {
        return GetLoaderState().status;
    }

    const libra_instance_t &Api() {
        return GetLoaderState().instance;
    }

    std::string ConsumeError(libra_error_t error) {
        if (error == nullptr) {
            return "unknown error";
        }
        const libra_instance_t &api = Api();
        std::string message;
        char *str = nullptr;
        if (api.error_write(error, &str) == 0 && str != nullptr) {
            message = str;
            api.error_free_string(&str);
        } else {
            message = fmt::format("librashader error code {}", static_cast<int>(api.error_errno(error)));
        }
        api.error_free(&error);
        return message;
    }

    std::string LoadPreset(const std::string &path, libra_shader_preset_t &out) {
        out = nullptr;
        if (!IsAvailable()) {
            return GetStatusText();
        }
        if (libra_error_t error = Api().preset_create(path.c_str(), &out); error != nullptr) {
            out = nullptr;
            return ConsumeError(error);
        }
        return {};
    }

    util::ValueResult<std::vector<ShaderParameterInfo>> ReadPresetParameters(const std::filesystem::path &presetPath) {
        const std::u8string u8path = presetPath.u8string();
        libra_shader_preset_t preset = nullptr;
        if (std::string error = LoadPreset(std::string{u8path.begin(), u8path.end()}, preset); !error.empty()) {
            return util::ErrorMessage{error};
        }
        const libra_instance_t &api = Api();
        util::ScopeGuard sgFreePreset{[&] { api.preset_free(&preset); }};

        libra_preset_param_list_t list{};
        if (libra_error_t error = api.preset_get_runtime_params(&preset, &list); error != nullptr) {
            return util::ErrorMessage{ConsumeError(error)};
        }

        std::vector<ShaderParameterInfo> params;
        params.reserve(list.length);
        for (uint64 i = 0; i < list.length; ++i) {
            const libra_preset_param_t &param = list.parameters[i];
            params.push_back({
                .name = param.name != nullptr ? param.name : "",
                .description = param.description != nullptr ? param.description : "",
                .initial = param.initial,
                .minimum = param.minimum,
                .maximum = param.maximum,
                .step = param.step,
            });
        }
        api.preset_free_runtime_params(list);
        return params;
    }

} // namespace librashader

bool IsShaderChainSupported(const IGraphicsContext &context) {
    switch (context.GetBackend()) {
#if YMIR_PLATFORM_HAS_DIRECT3D
    case Backend::Direct3D12: return true;
    case Backend::SDLRenderer: return IsSDLRendererShaderChainSupported(context);
#endif
#if YMIR_PLATFORM_HAS_VULKAN
    case Backend::Vulkan: return true;
#endif
    default: return false;
    }
}

util::ObjectResult<IShaderChain> CreateShaderChain(IGraphicsContext &context, const std::filesystem::path &presetPath) {
    if (!librashader::IsAvailable()) {
        return util::ErrorMessage{librashader::GetStatusText()};
    }
    if (!IsShaderChainSupported(context)) {
        return util::ErrorMessage{
            fmt::format("Shaders are not supported with the {} backend", GraphicsBackendName(context.GetBackend()))};
    }

    const std::u8string u8path = presetPath.u8string();
    libra_shader_preset_t preset = nullptr;
    if (std::string error = librashader::LoadPreset(std::string{u8path.begin(), u8path.end()}, preset);
        !error.empty()) {
        return util::ErrorMessage{fmt::format("Could not load shader preset: {}", error)};
    }
    // Filter chain creation consumes (and nulls) the preset; freeing a null preset is a no-op
    util::ScopeGuard sgFreePreset{[&] { librashader::Api().preset_free(&preset); }};

    switch (context.GetBackend()) {
#if YMIR_PLATFORM_HAS_DIRECT3D
    case Backend::Direct3D12: return CreateD3D12ShaderChain(context, preset);
    case Backend::SDLRenderer: return CreateSDLRendererShaderChain(context, preset);
#endif
#if YMIR_PLATFORM_HAS_VULKAN
    case Backend::Vulkan: return CreateVulkanShaderChain(context, preset);
#endif
    default: return util::ErrorMessage{"Unsupported graphics backend"};
    }
}

} // namespace app::gfx
