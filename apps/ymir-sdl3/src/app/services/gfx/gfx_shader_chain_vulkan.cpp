#include "gfx_librashader_api.hpp"

#include "gfx_context_impl_vulkan.hpp"
#include "gfx_shader_chain_impls.hpp"

#include <fmt/format.h>

namespace app::gfx {

namespace {

    vk::ImageMemoryBarrier MakeColorImageBarrier(VkImage image, vk::ImageLayout oldLayout, vk::ImageLayout newLayout,
                                                 vk::AccessFlags srcAccess, vk::AccessFlags dstAccess) {
        return vk::ImageMemoryBarrier{
            .srcAccessMask = srcAccess,
            .dstAccessMask = dstAccess,
            .oldLayout = oldLayout,
            .newLayout = newLayout,
            .srcQueueFamilyIndex = vk::QueueFamilyIgnored,
            .dstQueueFamilyIndex = vk::QueueFamilyIgnored,
            .image = image,
            .subresourceRange =
                vk::ImageSubresourceRange{
                    .aspectMask = vk::ImageAspectFlagBits::eColor,
                    .baseMipLevel = 0,
                    .levelCount = 1,
                    .baseArrayLayer = 0,
                    .layerCount = 1,
                },
        };
    }

    libra_device_vk_t MakeDeviceInfo(const VulkanGraphicsContext::NativeHandles &handles) {
        return libra_device_vk_t{
            .physical_device = handles.physicalDevice,
            .instance = handles.instance,
            .device = handles.device,
            .queue = handles.queue,
            .entry = handles.getInstanceProcAddr,
        };
    }

    class VulkanShaderChain final : public IShaderChain {
    public:
        VulkanShaderChain(VulkanGraphicsContext &context, libra_vk_filter_chain_t chain)
            : m_context(context)
            , m_chain(chain) {}

        ~VulkanShaderChain() override {
            if (m_chain != nullptr) {
                // The chain's resources may still be referenced by command buffers in flight
                m_context.WaitForGPUIdle();
                librashader::Api().vk_filter_chain_free(&m_chain);
            }
        }

        util::VoidResult<> Render(TextureID src, uint32 srcWidth, uint32 srcHeight, TextureID dst, uint32 dstWidth,
                                  uint32 dstHeight, const ShaderFrameParams &params) override {
            const VkImage srcImage = m_context.GetTextureImage(src);
            const VkImage dstImage = m_context.GetTextureImage(dst);
            if (srcImage == VK_NULL_HANDLE || dstImage == VK_NULL_HANDLE) {
                return util::ErrorMessage{"Invalid shader chain texture"};
            }

            const libra_image_vk_t input{
                .handle = srcImage,
                .format = m_context.GetTextureFormat(src),
                .width = srcWidth,
                .height = srcHeight,
            };
            const libra_image_vk_t output{
                .handle = dstImage,
                .format = m_context.GetTextureFormat(dst),
                .width = dstWidth,
                .height = dstHeight,
            };
            const libra_viewport_t viewport{.x = 0.0f, .y = 0.0f, .width = dstWidth, .height = dstHeight};

            frame_vk_opt_t options{};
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

            // librashader requires a command buffer without prior commands, so the layout transition of the target
            // goes into a separate command buffer submitted just before it.
            // Textures rest in SHADER_READ_ONLY_OPTIMAL, which is what librashader expects for the source image.
            return m_context.SubmitNativeCommands(2, [&](std::span<VkCommandBuffer> cmdBufs) -> util::VoidResult<> {
                vk::CommandBuffer preCmdBuf{cmdBufs[0]};
                vk::CommandBuffer cmdBuf{cmdBufs[1]};

                preCmdBuf.pipelineBarrier(vk::PipelineStageFlagBits::eAllGraphics,
                                          vk::PipelineStageFlagBits::eColorAttachmentOutput, {}, {}, {},
                                          {MakeColorImageBarrier(dstImage, vk::ImageLayout::eShaderReadOnlyOptimal,
                                                                 vk::ImageLayout::eColorAttachmentOptimal,
                                                                 vk::AccessFlagBits::eShaderRead,
                                                                 vk::AccessFlagBits::eColorAttachmentWrite)});

                libra_error_t error = librashader::Api().vk_filter_chain_frame(
                    &m_chain, cmdBufs[1], params.frameCount, input, output, &viewport, nullptr, &options);

                // librashader leaves the target in COLOR_ATTACHMENT_OPTIMAL
                cmdBuf.pipelineBarrier(vk::PipelineStageFlagBits::eColorAttachmentOutput,
                                       vk::PipelineStageFlagBits::eAllCommands, {}, {}, {},
                                       {MakeColorImageBarrier(dstImage, vk::ImageLayout::eColorAttachmentOptimal,
                                                              vk::ImageLayout::eShaderReadOnlyOptimal,
                                                              vk::AccessFlagBits::eColorAttachmentWrite,
                                                              vk::AccessFlagBits::eShaderRead)});

                if (error != nullptr) {
                    return util::ErrorMessage{librashader::ConsumeError(error)};
                }
                return {};
            });
        }

        bool SetParameter(const char *name, float value) override {
            libra_error_t error = librashader::Api().vk_filter_chain_set_param(&m_chain, name, value);
            if (error != nullptr) {
                librashader::ConsumeError(error);
                return false;
            }
            return true;
        }

    private:
        VulkanGraphicsContext &m_context;
        libra_vk_filter_chain_t m_chain;
    };

} // namespace

util::ObjectResult<IShaderChain> CreateVulkanShaderChain(IGraphicsContext &context, libra_shader_preset_t &preset) {
    auto *vkContext = context.As<VulkanGraphicsContext>();
    if (vkContext == nullptr) {
        return util::ErrorMessage{"Not a Vulkan graphics context"};
    }

    filter_chain_vk_opt_t options{};
    options.version = LIBRASHADER_CURRENT_VERSION;
    options.frames_in_flight = 3;
    options.force_no_mipmaps = false;
    options.use_dynamic_rendering = false; // the graphics context does not enable VK_KHR_dynamic_rendering
    options.disable_cache = false;

    // Use the deferred variant so that lookup texture uploads go through the context's own submission path instead
    // of librashader submitting to the render queue by itself
    libra_vk_filter_chain_t chain = nullptr;
    std::string createError;
    auto submitResult = vkContext->SubmitNativeCommands(1, [&](std::span<VkCommandBuffer> cmdBufs) {
        if (libra_error_t error = librashader::Api().vk_filter_chain_create_deferred(
                &preset, MakeDeviceInfo(vkContext->GetNativeHandles()), cmdBufs[0], &options, &chain);
            error != nullptr) {
            createError = librashader::ConsumeError(error);
            chain = nullptr;
        }
        return util::VoidResult<>{};
    });
    if (!createError.empty()) {
        return util::ErrorMessage{fmt::format("Could not create shader chain: {}", createError)};
    }
    if (!submitResult) {
        if (chain != nullptr) {
            librashader::Api().vk_filter_chain_free(&chain);
        }
        return util::ErrorMessage{
            fmt::format("Could not submit shader chain initialization: {}", submitResult.Error().message)};
    }

    // The initialization commands must complete before the first frame is rendered with the chain
    vkContext->WaitForGPUIdle();

    return std::unique_ptr<IShaderChain>{std::make_unique<VulkanShaderChain>(*vkContext, chain)};
}

} // namespace app::gfx
