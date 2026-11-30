#include "gfx_librashader_api.hpp"

#include "gfx_context_impl_d3d12.hpp"
#include "gfx_shader_chain_impls.hpp"

#include <fmt/format.h>

#include <d3d12.h>

namespace app::gfx {

namespace {

    class D3D12ShaderChain final : public IShaderChain {
    public:
        D3D12ShaderChain(Direct3D12GraphicsContext &context, libra_d3d12_filter_chain_t chain)
            : m_context(context)
            , m_chain(chain) {}

        ~D3D12ShaderChain() override {
            if (m_chain != nullptr) {
                // The chain's resources may still be referenced by command lists in flight
                m_context.WaitForGPUIdle();
                librashader::Api().d3d12_filter_chain_free(&m_chain);
            }
        }

        util::VoidResult<> Render(TextureID src, uint32 srcWidth, uint32 srcHeight, TextureID dst, uint32 dstWidth,
                                  uint32 dstHeight, const ShaderFrameParams &params) override {
            ID3D12Resource *srcResource = m_context.GetTextureResource(src);
            ID3D12Resource *dstResource = m_context.GetTextureResource(dst);
            if (srcResource == nullptr || dstResource == nullptr) {
                return util::ErrorMessage{"Invalid shader chain texture"};
            }
            ID3D12GraphicsCommandList *cmdList = m_context.GetFrameCommandList();

            // Textures rest in COMMON (enhanced barriers) or PIXEL_SHADER_RESOURCE (legacy barriers).
            // librashader expects the source in PIXEL_SHADER_RESOURCE and the target in RENDER_TARGET.
            // Legacy barriers are compatible with enhanced barrier layouts as long as the COMMON state is used.
            const D3D12_RESOURCE_STATES restingState = m_context.UsesEnhancedBarriers()
                                                           ? D3D12_RESOURCE_STATE_COMMON
                                                           : D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;

            auto transition = [](ID3D12Resource *resource, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) {
                D3D12_RESOURCE_BARRIER barrier{};
                barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                barrier.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
                barrier.Transition.pResource = resource;
                barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                barrier.Transition.StateBefore = before;
                barrier.Transition.StateAfter = after;
                return barrier;
            };

            {
                D3D12_RESOURCE_BARRIER barriers[2];
                UINT count = 0;
                if (restingState != D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE) {
                    barriers[count++] =
                        transition(srcResource, restingState, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                }
                barriers[count++] = transition(dstResource, restingState, D3D12_RESOURCE_STATE_RENDER_TARGET);
                cmdList->ResourceBarrier(count, barriers);
            }

            libra_image_d3d12_t input{};
            input.image_type = LIBRA_D3D12_IMAGE_TYPE_RESOURCE;
            input.handle.resource = srcResource;

            libra_image_d3d12_t output{};
            output.image_type = LIBRA_D3D12_IMAGE_TYPE_RESOURCE;
            output.handle.resource = dstResource;

            const libra_viewport_t viewport{.x = 0.0f, .y = 0.0f, .width = dstWidth, .height = dstHeight};

            frame_d3d12_opt_t options{};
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

            libra_error_t error = librashader::Api().d3d12_filter_chain_frame(
                &m_chain, cmdList, params.frameCount, input, output, &viewport, nullptr, &options);

            {
                D3D12_RESOURCE_BARRIER barriers[2];
                UINT count = 0;
                barriers[count++] = transition(dstResource, D3D12_RESOURCE_STATE_RENDER_TARGET, restingState);
                if (restingState != D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE) {
                    barriers[count++] =
                        transition(srcResource, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, restingState);
                }
                cmdList->ResourceBarrier(count, barriers);
            }

            // librashader binds its own descriptor heaps, pipelines and render targets
            m_context.RestoreFrameState();

            if (error != nullptr) {
                return util::ErrorMessage{librashader::ConsumeError(error)};
            }
            return {};
        }

        bool SetParameter(const char *name, float value) override {
            libra_error_t error = librashader::Api().d3d12_filter_chain_set_param(&m_chain, name, value);
            if (error != nullptr) {
                librashader::ConsumeError(error);
                return false;
            }
            return true;
        }

    private:
        Direct3D12GraphicsContext &m_context;
        libra_d3d12_filter_chain_t m_chain;
    };

} // namespace

util::ObjectResult<IShaderChain> CreateD3D12ShaderChain(IGraphicsContext &context, libra_shader_preset_t &preset) {
    auto *d3d12Context = context.As<Direct3D12GraphicsContext>();
    if (d3d12Context == nullptr) {
        return util::ErrorMessage{"Not a Direct3D 12 graphics context"};
    }

    filter_chain_d3d12_opt_t options{};
    options.version = LIBRASHADER_CURRENT_VERSION;
    options.force_hlsl_pipeline = false;
    options.force_no_mipmaps = false;
    options.disable_cache = false;
    options.frames_in_flight = 3;

    // The non-deferred variant uploads lookup textures through its own command queue and waits for completion
    libra_d3d12_filter_chain_t chain = nullptr;
    if (libra_error_t error =
            librashader::Api().d3d12_filter_chain_create(&preset, d3d12Context->GetDevice(), &options, &chain);
        error != nullptr) {
        return util::ErrorMessage{fmt::format("Could not create shader chain: {}", librashader::ConsumeError(error))};
    }
    return std::unique_ptr<IShaderChain>{std::make_unique<D3D12ShaderChain>(*d3d12Context, chain)};
}

} // namespace app::gfx
