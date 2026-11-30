#pragma once

#include "gfx_context.hpp"

// -----------------------------------------------------------------------------
// Forward declarations

struct ID3D12Device;
struct ID3D12GraphicsCommandList;
struct ID3D12Resource;
struct ID3D12Fence;

// -----------------------------------------------------------------------------
// Implementation

namespace app::gfx {

struct Direct3D12GraphicsContextSpec;

class Direct3D12GraphicsContext final : public IGraphicsContext {
    struct Impl;

public:
    static constexpr Backend kBackend = Backend::Direct3D12;

    Direct3D12GraphicsContext(const Direct3D12GraphicsContextSpec &spec);
    ~Direct3D12GraphicsContext();

    /// @brief Creates a Direct3D 12 graphics context.
    /// @param[in] spec the backend specifications
    /// @return the graphics context instance or an error message
    static util::ObjectResult<Direct3D12GraphicsContext> Create(const Direct3D12GraphicsContextSpec &spec);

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
                                          const FPoint2D *pivot = nullptr) override;

    std::optional<DisplayTextureSpec> AcquireCurrentDisplayOutputTexture() override;
    void ReleaseCurrentDisplayOutputTexture() override;
    void ResetDisplayOutputTextures() override;
    util::ValueResult<size_t> DownloadDisplayOutputTexture(void *buffer, size_t size) override;

    util::VoidResult<> SetPresentMode(PresentMode mode) override;
    util::ValueResult<PresentResult> Present() override;

    /// @brief Retrieves a pointer to the `ID3D12Device` managed by this graphics context.
    /// @return a pointer to the context's Direct3D 12 device instance
    ID3D12Device *GetDevice() const;

    /// @brief Retrieves a pointer to the next free display output texture, or `nullptr` if no slots are available.
    /// @param[in] fence the compute fence to wait for
    /// @param[in] fenceValue the fence value to wait for
    /// @param[in] width the display width
    /// @param[in] height the display height
    /// @return a pointer to the next free display output frame, or `nullptr` if no frame is available
    ID3D12Resource *GetNextDisplayOutputTexture(ID3D12Fence *fence, uint64 fenceValue, uint32 width, uint32 height);

    // -------------------------------------------------------------------------
    // Native access for post-processing shader chains

    /// @brief Retrieves the frame command list currently being recorded.
    /// @return a pointer to the open frame command list
    ID3D12GraphicsCommandList *GetFrameCommandList() const;

    /// @brief Retrieves the resource backing the given texture.
    /// @param[in] id the texture ID
    /// @return the texture's resource, or `nullptr` if the ID is invalid
    ID3D12Resource *GetTextureResource(TextureID id) const;

    /// @brief Determines if textures are transitioned with enhanced barriers.
    /// Textures rest in `D3D12_BARRIER_LAYOUT_COMMON` with enhanced barriers, or in
    /// `D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE` with legacy barriers.
    /// @return `true` if enhanced barriers are in use
    bool UsesEnhancedBarriers() const;

    /// @brief Restores the frame command list state (descriptor heaps, root signature, pipeline state, render target,
    /// viewport and scissor rect) after external code recorded commands into it.
    void RestoreFrameState();

    /// @brief Blocks until the GPU finishes executing all submitted command lists.
    void WaitForGPUIdle();

private:
    std::unique_ptr<Impl> m_impl;

    bool m_imguiInitialized = false;
};

} // namespace app::gfx
