#pragma once

#include "gfx_context.hpp"

#include <ymir/gpu/vulkan/vulkan_api.hpp>

#include <functional>
#include <span>

namespace app::gfx {

struct VulkanGraphicsContextSpec;

class VulkanGraphicsContext final : public IGraphicsContext {
    struct Impl;

public:
    static constexpr Backend kBackend = Backend::Vulkan;

    VulkanGraphicsContext(const VulkanGraphicsContextSpec &spec);
    ~VulkanGraphicsContext();

    /// @brief Creates a Vulkan graphics context.
    /// @param[in] spec the backend specifications
    /// @return the graphics context instance or an error message
    static util::ObjectResult<VulkanGraphicsContext> Create(const VulkanGraphicsContextSpec &spec);

    util::VoidResult<> Initialize() override;
    void Shutdown() override;
    bool IsInitialized() const override;

    util::VoidResult<> ResizeFramebuffer(uint32 width, uint32 height) override;

    void ClearScreen(gfx::ColorRGBA color) override;

    bool ImGuiInit() override;
    void ImGuiShutdown() override;
    void ImGuiNewFrame() override;
    void ImGuiRenderFrame() override;

    util::ValueResult<TextureID> CreateTexture(const Texture2DSpec &spec) override;
    void DestroyTexture(TextureID id) override;
    bool IsTextureValid(TextureID id) const override;
    ImTextureID GetImGuiTextureID(TextureID id) const override;
    util::VoidResult<> ResizeTexture(TextureID id, uint32 width, uint32 height) override;
    util::VoidResult<> UpdateTexture(TextureID id, const IRect *rect,
                                     const std::function<void(void *data, size_t pitch)> &fnUpdate) override;
    util::VoidResult<> RenderToTexture(TextureID src, TextureID dst, const FRect &srcRect,
                                       const FRect &dstRect) override;
    util::VoidResult<> DrawTextureRotated(TextureID id, const FRect &srcRect, const FRect &dstRect, double rotAngle,
                                          const FPoint2D *anchorPoint = nullptr) override;

    std::optional<DisplayTextureSpec> AcquireCurrentDisplayOutputTexture() override;
    void ReleaseCurrentDisplayOutputTexture() override;
    void ResetDisplayOutputTextures() override;
    util::ValueResult<size_t> DownloadDisplayOutputTexture(void *buffer, size_t size) override;

    util::VoidResult<> SetPresentMode(PresentMode mode) override;
    util::ValueResult<PresentResult> Present() override;

    // -------------------------------------------------------------------------
    // Native access for post-processing shader chains

    /// @brief Raw Vulkan handles owned by this graphics context.
    struct NativeHandles {
        VkInstance instance;
        VkPhysicalDevice physicalDevice;
        VkDevice device;
        VkQueue queue; ///< The render queue
        PFN_vkGetInstanceProcAddr getInstanceProcAddr;
    };

    /// @brief Retrieves the raw Vulkan handles of this context.
    NativeHandles GetNativeHandles() const;

    /// @brief Retrieves the image backing the given texture.
    /// Textures rest in `VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL` between operations.
    /// @param[in] id the texture ID
    /// @return the texture's image, or `VK_NULL_HANDLE` if the ID is invalid
    VkImage GetTextureImage(TextureID id) const;

    /// @brief Retrieves the Vulkan format of the given texture.
    /// @param[in] id the texture ID
    /// @return the texture's format, or `VK_FORMAT_UNDEFINED` if the ID is invalid
    VkFormat GetTextureFormat(TextureID id) const;

    /// @brief Allocates `count` transient command buffers ready for recording, invokes `fn` to record commands into
    /// them, then submits them in order to the render queue ahead of the current frame's main command buffer.
    /// @param[in] count the number of command buffers to allocate
    /// @param[in] fn the function that records the commands
    /// @return the result of `fn`, or an error message if the command buffers could not be allocated or submitted
    util::VoidResult<> SubmitNativeCommands(uint32 count,
                                            const std::function<util::VoidResult<>(std::span<VkCommandBuffer>)> &fn);

    /// @brief Blocks until the GPU finishes executing all submitted command buffers.
    void WaitForGPUIdle();

private:
    std::unique_ptr<Impl> m_impl;

    bool m_imguiInitialized = false;
};

} // namespace app::gfx
