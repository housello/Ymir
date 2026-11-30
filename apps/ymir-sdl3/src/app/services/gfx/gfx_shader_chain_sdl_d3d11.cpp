#include "gfx_librashader_api.hpp"

#include "gfx_context_impl_sdl_renderer.hpp"
#include "gfx_shader_chain_impls.hpp"

#include <fmt/format.h>

#include <SDL3/SDL_render.h>

#include <d3d11_1.h>
#include <wrl/client.h>

#include <cstring>
#include <unordered_map>

using Microsoft::WRL::ComPtr;

namespace app::gfx {

namespace {

    ID3D11Device *GetD3D11Device(SDL_Renderer *renderer) {
        if (renderer == nullptr) {
            return nullptr;
        }
        const char *name = SDL_GetRendererName(renderer);
        if (name == nullptr || std::strcmp(name, "direct3d11") != 0) {
            return nullptr;
        }
        return static_cast<ID3D11Device *>(
            SDL_GetPointerProperty(SDL_GetRendererProperties(renderer), SDL_PROP_RENDERER_D3D11_DEVICE_POINTER, nullptr));
    }

    ID3D11Texture2D *GetD3D11Texture(SDL_Texture *texture) {
        if (texture == nullptr) {
            return nullptr;
        }
        return static_cast<ID3D11Texture2D *>(
            SDL_GetPointerProperty(SDL_GetTextureProperties(texture), SDL_PROP_TEXTURE_D3D11_TEXTURE_POINTER, nullptr));
    }

    /// Shader chain running on the Direct3D 11 device of the SDL renderer.
    ///
    /// SDL caches the device context state, so librashader runs inside a separate device context state object which
    /// is swapped in for the duration of the frame. This leaves SDL's state untouched.
    class SDLRendererD3D11ShaderChain final : public IShaderChain {
    public:
        SDLRendererD3D11ShaderChain(SDLRendererGraphicsContext &context, libra_d3d11_filter_chain_t chain,
                                    ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext1> deviceContext,
                                    ComPtr<ID3DDeviceContextState> contextState)
            : m_context(context)
            , m_chain(chain)
            , m_device(std::move(device))
            , m_deviceContext(std::move(deviceContext))
            , m_contextState(std::move(contextState)) {}

        ~SDLRendererD3D11ShaderChain() override {
            if (m_chain != nullptr) {
                librashader::Api().d3d11_filter_chain_free(&m_chain);
            }
        }

        util::VoidResult<> Render(TextureID src, uint32 srcWidth, uint32 srcHeight, TextureID dst, uint32 dstWidth,
                                  uint32 dstHeight, const ShaderFrameParams &params) override {
            ID3D11Texture2D *srcTexture = GetD3D11Texture(m_context.GetSDLTexture(src));
            ID3D11Texture2D *dstTexture = GetD3D11Texture(m_context.GetSDLTexture(dst));
            if (srcTexture == nullptr || dstTexture == nullptr) {
                return util::ErrorMessage{"Invalid shader chain texture"};
            }

            ID3D11ShaderResourceView *srv = GetShaderResourceView(srcTexture);
            ID3D11RenderTargetView *rtv = GetRenderTargetView(dstTexture);
            if (srv == nullptr || rtv == nullptr) {
                return util::ErrorMessage{"Could not create views for shader chain textures"};
            }

            // Make sure SDL has issued all of its pending draws (including the copy into the source texture)
            SDL_FlushRenderer(m_context.GetRenderer());

            const libra_viewport_t viewport{.x = 0.0f, .y = 0.0f, .width = dstWidth, .height = dstHeight};

            frame_d3d11_opt_t options{};
            options.version = LIBRASHADER_CURRENT_VERSION;
            options.clear_history = params.clearHistory;
            options.frame_direction = 1;
            options.rotation = 0;
            options.total_subframes = 1;
            options.current_subframe = 1;
            options.aspect_ratio = 0.0f;
            options.frames_per_second = params.framesPerSecond;
            options.frametime_delta = params.frametimeDelta;
            options.brightness_nits = 200.0f;

            ComPtr<ID3DDeviceContextState> prevState;
            m_deviceContext->SwapDeviceContextState(m_contextState.Get(), &prevState);
            libra_error_t error = librashader::Api().d3d11_filter_chain_frame(
                &m_chain, m_deviceContext.Get(), params.frameCount, srv, rtv, &viewport, nullptr, &options);
            m_deviceContext->SwapDeviceContextState(prevState.Get(), nullptr);

            if (error != nullptr) {
                return util::ErrorMessage{librashader::ConsumeError(error)};
            }
            return {};
        }

        bool SetParameter(const char *name, float value) override {
            libra_error_t error = librashader::Api().d3d11_filter_chain_set_param(&m_chain, name, value);
            if (error != nullptr) {
                librashader::ConsumeError(error);
                return false;
            }
            return true;
        }

    private:
        SDLRendererGraphicsContext &m_context;
        libra_d3d11_filter_chain_t m_chain;
        ComPtr<ID3D11Device> m_device;
        ComPtr<ID3D11DeviceContext1> m_deviceContext;
        ComPtr<ID3DDeviceContextState> m_contextState;

        // Views are cached per texture object. SDL recreates the texture object when a texture is resized.
        // Holding a reference on the texture keeps the pointer from being reused while the view is cached.
        struct CachedSRV {
            ComPtr<ID3D11Texture2D> texture;
            ComPtr<ID3D11ShaderResourceView> view;
        } m_srv;
        struct CachedRTV {
            ComPtr<ID3D11Texture2D> texture;
            ComPtr<ID3D11RenderTargetView> view;
        } m_rtv;

        static DXGI_FORMAT ViewFormat(ID3D11Texture2D *texture) {
            D3D11_TEXTURE2D_DESC desc{};
            texture->GetDesc(&desc);
            switch (desc.Format) {
            case DXGI_FORMAT_R8G8B8A8_TYPELESS: return DXGI_FORMAT_R8G8B8A8_UNORM;
            case DXGI_FORMAT_B8G8R8A8_TYPELESS: return DXGI_FORMAT_B8G8R8A8_UNORM;
            case DXGI_FORMAT_B8G8R8X8_TYPELESS: return DXGI_FORMAT_B8G8R8X8_UNORM;
            default: return desc.Format;
            }
        }

        ID3D11ShaderResourceView *GetShaderResourceView(ID3D11Texture2D *texture) {
            if (m_srv.texture.Get() != texture) {
                m_srv = {};
                D3D11_SHADER_RESOURCE_VIEW_DESC desc{};
                desc.Format = ViewFormat(texture);
                desc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
                desc.Texture2D.MostDetailedMip = 0;
                desc.Texture2D.MipLevels = 1;
                if (FAILED(m_device->CreateShaderResourceView(texture, &desc, &m_srv.view))) {
                    return nullptr;
                }
                m_srv.texture = texture;
            }
            return m_srv.view.Get();
        }

        ID3D11RenderTargetView *GetRenderTargetView(ID3D11Texture2D *texture) {
            if (m_rtv.texture.Get() != texture) {
                m_rtv = {};
                D3D11_RENDER_TARGET_VIEW_DESC desc{};
                desc.Format = ViewFormat(texture);
                desc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
                desc.Texture2D.MipSlice = 0;
                if (FAILED(m_device->CreateRenderTargetView(texture, &desc, &m_rtv.view))) {
                    return nullptr;
                }
                m_rtv.texture = texture;
            }
            return m_rtv.view.Get();
        }
    };

} // namespace

bool IsSDLRendererShaderChainSupported(const IGraphicsContext &context) {
    const auto *sdlContext = context.As<SDLRendererGraphicsContext>();
    return sdlContext != nullptr && GetD3D11Device(sdlContext->GetRenderer()) != nullptr;
}

util::ObjectResult<IShaderChain> CreateSDLRendererShaderChain(IGraphicsContext &context,
                                                              libra_shader_preset_t &preset) {
    auto *sdlContext = context.As<SDLRendererGraphicsContext>();
    if (sdlContext == nullptr) {
        return util::ErrorMessage{"Not an SDL renderer graphics context"};
    }
    ComPtr<ID3D11Device> device = GetD3D11Device(sdlContext->GetRenderer());
    if (!device) {
        return util::ErrorMessage{"Shaders require the Direct3D 11 SDL renderer driver"};
    }

    ComPtr<ID3D11Device1> device1;
    if (FAILED(device.As(&device1))) {
        return util::ErrorMessage{"Direct3D 11.1 is required for shaders"};
    }
    ComPtr<ID3D11DeviceContext> immediateContext;
    device->GetImmediateContext(&immediateContext);
    ComPtr<ID3D11DeviceContext1> deviceContext;
    if (FAILED(immediateContext.As(&deviceContext))) {
        return util::ErrorMessage{"Direct3D 11.1 is required for shaders"};
    }

    const D3D_FEATURE_LEVEL featureLevel = device->GetFeatureLevel();
    const UINT singleThreaded =
        (device->GetCreationFlags() & D3D11_CREATE_DEVICE_SINGLETHREADED) ? D3D11_1_CREATE_DEVICE_CONTEXT_STATE_SINGLETHREADED
                                                                         : 0;
    ComPtr<ID3DDeviceContextState> contextState;
    if (FAILED(device1->CreateDeviceContextState(singleThreaded, &featureLevel, 1, D3D11_SDK_VERSION,
                                                 __uuidof(ID3D11Device), nullptr, &contextState))) {
        return util::ErrorMessage{"Could not create device context state for shaders"};
    }

    filter_chain_d3d11_opt_t options{};
    options.version = LIBRASHADER_CURRENT_VERSION;
    options.force_no_mipmaps = false;
    options.disable_cache = false;

    // Lookup textures are uploaded through the immediate context inside the shader chain's own state
    libra_d3d11_filter_chain_t chain = nullptr;
    ComPtr<ID3DDeviceContextState> prevState;
    SDL_FlushRenderer(sdlContext->GetRenderer());
    deviceContext->SwapDeviceContextState(contextState.Get(), &prevState);
    libra_error_t error = librashader::Api().d3d11_filter_chain_create_deferred(&preset, device.Get(),
                                                                                deviceContext.Get(), &options, &chain);
    deviceContext->SwapDeviceContextState(prevState.Get(), nullptr);
    if (error != nullptr) {
        return util::ErrorMessage{fmt::format("Could not create shader chain: {}", librashader::ConsumeError(error))};
    }

    return std::unique_ptr<IShaderChain>{std::make_unique<SDLRendererD3D11ShaderChain>(*sdlContext, chain, std::move(device),
                                                         std::move(deviceContext), std::move(contextState))};
}

} // namespace app::gfx
