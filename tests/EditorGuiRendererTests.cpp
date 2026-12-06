#include "LamaPon/Editor/EditorGuiRenderer.h"
#include "LamaPon/Editor/EditorModelPreviewRenderer.h"
#include "LamaPon/Assets/AssetManager.h"
#include "LamaPon/Audio/AudioSystem.h"
#include "LamaPon/Components/UIImageComponent.h"
#include "LamaPon/Components/UIRectTransformComponent.h"
#include "LamaPon/Components/UIScrollViewComponent.h"
#include "LamaPon/Core/DebugOverlay.h"
#include "LamaPon/Core/Log.h"
#include "LamaPon/Graphics/DebugRenderer.h"
#include "LamaPon/Graphics/EnvironmentSettings.h"
#include "LamaPon/Graphics/GraphicsDevice.h"
#include "LamaPon/Graphics/GraphicsDeviceD3D11Access.h"
#include "LamaPon/Graphics/LitEffect.h"
#include "LamaPon/Graphics/LitMaterial.h"
#include "LamaPon/Graphics/RenderTarget.h"
#include "LamaPon/Graphics/ShadowMap.h"
#include "LamaPon/Input/InputSystem.h"
#include "LamaPon/Scene/Component.h"
#include "LamaPon/Scene/GameObject.h"
#include "LamaPon/Scene/Scene.h"
#include "LamaPon/Scene/SceneManager.h"

#include <Windows.h>
#include <CommonStates.h>
#include <DirectXPackedVector.h>
#include <imgui.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <span>
#include <stdexcept>
#include <thread>
#include <type_traits>
#include <typeinfo>
#include <vector>

namespace
{
    using D3D11Access =
        LamaPon::Detail::GraphicsDeviceD3D11Access;

    template <typename T>
    concept HasPublicD3D11Device = requires(const T& graphics)
    {
        graphics.Device();
    };

    template <typename T>
    concept HasPublicD3D11Context = requires(const T& graphics)
    {
        graphics.Context();
    };

    template <typename T>
    concept HasPublicD3D11States = requires(const T& graphics)
    {
        graphics.States();
    };

    template <typename T>
    concept HasPublicD3D11AdditiveBlend = requires(const T& graphics)
    {
        graphics.AdditiveBlendPreservingAlpha();
    };

    template <typename T>
    concept HasPublicD3D11HandleResolver = requires(
        const T& graphics,
        const LamaPon::GraphicsViewHandle& view)
    {
        graphics.TryResolveD3D11ShaderResourceView(view);
    };

    template <typename T>
    concept HasPublicD3D11SnapshotResolver = requires(
        const T& graphics,
        const LamaPon::TextureResourceSnapshot& resources)
    {
        graphics.TryResolveD3D11ShaderResourceView(resources);
    };

    static_assert(!HasPublicD3D11Device<LamaPon::GraphicsDevice>);
    static_assert(!HasPublicD3D11Context<LamaPon::GraphicsDevice>);
    static_assert(!HasPublicD3D11States<LamaPon::GraphicsDevice>);
    static_assert(!HasPublicD3D11AdditiveBlend<LamaPon::GraphicsDevice>);
    static_assert(!HasPublicD3D11HandleResolver<LamaPon::GraphicsDevice>);
    static_assert(!HasPublicD3D11SnapshotResolver<LamaPon::GraphicsDevice>);

    class TestGraphicsOutputState final
        : public LamaPon::GraphicsOutputState
    {
    };

    // API-neutral draw contextとScene所有のpass・scissorを検証します。
    class NeutralSceneSpriteComponent final
        : public LamaPon::Component
    {
    public:
        // DrawCalls(): draw callbackの呼出回数を返します。
        [[nodiscard]] std::size_t DrawCalls() const noexcept
        {
            // 記録したdraw回数を返します。
            return m_drawCalls;
        }

        // ContextWasActive(): 有効なdraw contextを受けたか返します。
        [[nodiscard]] bool ContextWasActive() const noexcept
        {
            // draw contextの受信状態を返します。
            return m_contextWasActive;
        }

        // DrawWasAccepted(): sprite要求が受理されたか返します。
        [[nodiscard]] bool DrawWasAccepted() const noexcept
        {
            // sprite要求の受理状態を返します。
            return m_drawWasAccepted;
        }

        // ThrowAfterNextDraw(): 次のdraw後に例外を注入します。
        void ThrowAfterNextDraw() noexcept
        {
            m_throwAfterDraw = true;
        }

        // RenderSortOrder(): componentの描画順を返します。
        [[nodiscard]] int RenderSortOrder() const noexcept override
        {
            // 他のspriteより先に描画するsort orderを返します。
            return 1;
        }

    protected:
        // OnRender2D(sprites: API-neutral draw context): 要求を描画し指定時は失敗を注入します。
        void OnRender2D(
            const LamaPon::SpriteDrawContext& sprites) override
        {
            ++m_drawCalls;
            m_contextWasActive = static_cast<bool>(sprites);
            // request: test用矩形sprite要求。
            LamaPon::SpriteDrawRequest request;
            request.position = { 4.0f, 4.0f };
            request.scale = { 32.0f, 32.0f };
            request.tint = { 0.0f, 1.0f, 0.0f, 1.0f };
            m_drawWasAccepted = sprites.Draw(request);
            // 次draw後のfailure注入状態を確認します。
            if (m_throwAfterDraw)
            {
                m_throwAfterDraw = false;
                // draw後failure経路をテストへ通知します。
                throw std::runtime_error(
                    "Injected neutral Scene draw failure.");
            }
        }

    private:
        // m_drawCalls: draw callback回数。
        std::size_t m_drawCalls{};
        // m_contextWasActive: draw callback実行時にImGui contextが有効か確認する値。
        bool m_contextWasActive{};
        // m_drawWasAccepted: 描画要求の受理状態。
        bool m_drawWasAccepted{};
        // m_throwAfterDraw: 描画後の例外伝播を切り替えるflag。
        bool m_throwAfterDraw{};
    };

    // Require(condition: 期待条件, message: 失敗理由): 条件違反を例外にします。
    void Require(const bool condition, const char* message)
    {
        // 条件が不成立なら失敗理由を送出します。
        if (!condition) throw std::runtime_error(message);
    }

    // RequireThrows<Exception>(function: 実行処理, message: 失敗理由): 指定例外の発生を検証します。
    template <typename Exception, typename Function>
    void RequireThrows(Function&& function, const char* message)
    {
        // callbackで発生する例外型を検査します。
        try
        {
            function();
        }
        // 指定例外を受けた場合は検証成功です。
        catch (const Exception&)
        {
            // 期待した例外を確認したため戻ります。
            return;
        }
        // 指定例外が発生しない場合は失敗します。
        throw std::runtime_error(message);
    }

    // RequireThrowsExactly<Exception>(function: 実行処理, message: 失敗理由): 例外の動的型まで検証します。
    template <typename Exception, typename Function>
    void RequireThrowsExactly(Function&& function, const char* message)
    {
        // callbackからの例外を型比較します。
        try
        {
            function();
        }
        // 期待型と完全一致する例外だけ成功にします。
        catch (const Exception& exception)
        {
            // dynamic typeが一致するか確認します。
            if (typeid(exception) == typeid(Exception))
            {
                // 指定型の例外を確認したため戻ります。
                return;
            }
        }
        // Exception以外の例外を型不一致として処理します。
        catch (...)
        {
        }
        // 期待型と異なる場合は失敗理由を送出します。
        throw std::runtime_error(message);
    }

    // RequireFactoryRejected(activeApi: 描画API, message: 失敗理由): GUI renderer factoryの拒否を検証します。
    void RequireFactoryRejected(
        const LamaPon::RenderingApi activeApi,
        const char* message)
    {
        // active APIでfactoryが例外を出すことを確認します。
        try
        {
            // renderer: 非対応APIで誤生成されないことを調べる値。
            const auto renderer =
                LamaPon::CreateEditorGuiRenderer(activeApi);
            static_cast<void>(renderer);
        }
        // 非対応APIの拒否を確認したため戻ります。
        catch (const std::logic_error&)
        {
            // 期待する拒否を確認しました。
            return;
        }
        // factoryがrendererを作れた場合は失敗です。
        throw std::runtime_error(message);
    }

    // RequireModelPreviewFactoryRejected(activeApi: 描画API, graphics: device, message: 失敗理由): preview factoryの拒否を検証します。
    void RequireModelPreviewFactoryRejected(
        const LamaPon::RenderingApi activeApi,
        LamaPon::GraphicsDevice& graphics,
        const char* message)
    {
        // active APIでpreview factoryが例外を出すことを確認します。
        try
        {
            // renderer: 非対応APIで誤生成されないpreview値。
            const auto renderer =
                LamaPon::CreateEditorModelPreviewRenderer(
                    activeApi,
                    graphics);
            static_cast<void>(renderer);
        }
        // 非対応APIの拒否を確認したため戻ります。
        catch (const std::logic_error&)
        {
            // 期待する拒否を確認しました。
            return;
        }
        // factoryがpreview rendererを作れた場合は失敗です。
        throw std::runtime_error(message);
    }

    // Width: GUI描画fixtureの横幅。
    constexpr std::uint32_t Width = 96;
    // Height: GUI描画fixtureの縦幅。
    constexpr std::uint32_t Height = 64;

    // ExpectedTextureId(view: D3D11 SRV): ImGuiに渡すtexture IDへ変換します。
    [[nodiscard]] ImTextureID ExpectedTextureId(
        const ID3D11ShaderResourceView* const view) noexcept
    {
        // D3D11 view pointerをImGui texture IDに変換します。
        return static_cast<ImTextureID>(
            reinterpret_cast<std::uintptr_t>(view));
    }

    struct BoundVertexBuffer final
    {
        // buffer: IA slotにbindされたvertex buffer。
        Microsoft::WRL::ComPtr<ID3D11Buffer> buffer;
        // stride: vertex elementのbyte幅。
        UINT stride{};
        // offset: buffer先頭からのbyte offset。
        UINT offset{};
    };

    // CaptureBoundVertexBuffer(graphics: 描画device, slot: IA slot): slotのbuffer bindingを取得します。
    [[nodiscard]] BoundVertexBuffer CaptureBoundVertexBuffer(
        LamaPon::GraphicsDevice& graphics,
        const UINT slot)
    {
        // result: 現在のvertex buffer binding。
        BoundVertexBuffer result;
        D3D11Access::Context(graphics)->IAGetVertexBuffers(
            slot,
            1,
            result.buffer.ReleaseAndGetAddressOf(),
            &result.stride,
            &result.offset);
        // 読み取ったbinding情報を返します。
        return result;
    }

    // CaptureBoundPixelShaderResource(graphics: 描画device, slot: PS slot): slotのSRVを取得します。
    [[nodiscard]] Microsoft::WRL::ComPtr<
        ID3D11ShaderResourceView> CaptureBoundPixelShaderResource(
            LamaPon::GraphicsDevice& graphics,
            const UINT slot)
    {
        // result: 指定slotのpixel shader resource view。
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> result;
        D3D11Access::Context(graphics)->PSGetShaderResources(
            slot,
            1,
            result.ReleaseAndGetAddressOf());
        // slotから取得したSRVを返します。
        return result;
    }

    // CaptureTexturePixel(graphics: 描画device, view: texture view, x: 横位置, y: 縦位置): HALF RGBA pixelをfloat化します。
    [[nodiscard]] std::array<float, 4>
        CaptureTexturePixel(
            LamaPon::GraphicsDevice& graphics,
            const LamaPon::GraphicsViewHandle& view,
            const std::uint32_t x,
            const std::uint32_t y)
    {
        // shaderResourceView: 現在有効なD3D11 SRV。
        auto* const shaderResourceView =
            D3D11Access::TryResolveD3D11ShaderResourceView(
                graphics,
                view);
        Require(shaderResourceView != nullptr,
            "A texture readback was requested without a current view");
        // resource: SRVが参照するtexture resource。
        Microsoft::WRL::ComPtr<ID3D11Resource> resource;
        shaderResourceView->GetResource(
            resource.ReleaseAndGetAddressOf());
        // texture: pixelを読み取る2D texture。
        Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
        Require(
            resource != nullptr
                && SUCCEEDED(resource.As(&texture)),
            "A texture readback view did not reference a 2D texture");
        // description: readback staging用texture設定。
        D3D11_TEXTURE2D_DESC description{};
        texture->GetDesc(&description);
        Require(
            description.Format == DXGI_FORMAT_R16G16B16A16_FLOAT
                && x < description.Width
                && y < description.Height,
            "A texture readback used an unsupported format or coordinate");

        description.Usage = D3D11_USAGE_STAGING;
        description.BindFlags = 0;
        description.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        description.MiscFlags = 0;
        // staging: CPU readback用texture。
        Microsoft::WRL::ComPtr<ID3D11Texture2D> staging;
        Require(
            SUCCEEDED(D3D11Access::Device(graphics)->CreateTexture2D(
                &description,
                nullptr,
                staging.ReleaseAndGetAddressOf())),
            "A texture staging resource could not be created");
        D3D11Access::Context(graphics)->CopyResource(
            staging.Get(),
            texture.Get());

        // mapped: CPUから読むstaging resource view。
        D3D11_MAPPED_SUBRESOURCE mapped{};
        Require(
            SUCCEEDED(D3D11Access::Context(graphics)->Map(
                staging.Get(),
                0,
                D3D11_MAP_READ,
                0,
                &mapped)),
            "A texture staging resource could not be mapped");
        // source: 指定pixelのHALF RGBA先頭byte。
        const auto* const source =
            static_cast<const std::uint8_t*>(mapped.pData)
            + static_cast<std::size_t>(y) * mapped.RowPitch
            + static_cast<std::size_t>(x) * 8u;
        // halves: 4 channel分のHALF値。
        const auto* const halves = reinterpret_cast<
            const DirectX::PackedVector::HALF*>(source);
        // pixel: floatへ変換したRGBA値。
        std::array<float, 4> pixel{};
        std::transform(
            halves,
            halves + pixel.size(),
            pixel.begin(),
            [](const DirectX::PackedVector::HALF value)
            {
                // HALF channelをfloatへ変換して返します。
                return DirectX::PackedVector::XMConvertHalfToFloat(value);
            });
        D3D11Access::Context(graphics)->Unmap(staging.Get(), 0);
        // 読み取ったRGBA値を返します。
        return pixel;
    }

    // PublishSolidTexture(asset: 公開先asset, graphics: 描画device, color: RGBA値): immutable 1x1 textureを公開します。
    void PublishSolidTexture(
        LamaPon::TextureAsset& asset,
        LamaPon::GraphicsDevice& graphics,
        const std::array<std::uint8_t, 4>& color)
    {
        // initialData: 1x1 RGBA textureの初期subresource。
        const std::array initialData{
            LamaPon::GraphicsTextureSubresourceData{
                std::as_bytes(std::span{ color }),
                static_cast<std::uint32_t>(color.size()),
                static_cast<std::uint32_t>(color.size())
            }
        };
        // texture: 作成するimmutable RGBA texture。
        auto texture = graphics.CreateTexture2D(
            LamaPon::GraphicsTexture2DDescription{
                1,
                1,
                1,
                LamaPon::GraphicsTextureFormat::Rgba8Unorm,
                LamaPon::GraphicsTextureUpdateMode::Immutable
            },
            initialData);
        // view: textureを参照するshader resource handle。
        auto view = graphics.CreateShaderResourceView(
            texture,
            LamaPon::GraphicsTextureViewDescription{ 0, 1 });
        // d3d11View: DirectX 11で解決可能なSRV。
        auto* const d3d11View =
            D3D11Access::TryResolveD3D11ShaderResourceView(graphics, view);
        Require(
            graphics.IsGraphicsViewCurrent(view)
                && (graphics.ActiveRenderingApi()
                        != LamaPon::RenderingApi::DirectX11
                    || d3d11View != nullptr),
            "Editor GUI test texture view creation failed");

        // resources: assetへ渡すtextureとviewのsnapshot。
        LamaPon::TextureResourceSnapshot resources;
        resources.texture = std::move(texture);
        resources.shaderResourceView = std::move(view);
        resources.d3d11ShaderResourceView = d3d11View;
        asset.resources.Publish(std::move(resources));
        asset.width = 1;
        asset.height = 1;
    }

    // CreateSolidTexture(graphics: 描画device, color: RGBA値): test用texture assetを作成します。
    [[nodiscard]] LamaPon::TextureAsset CreateSolidTexture(
        LamaPon::GraphicsDevice& graphics,
        const std::array<std::uint8_t, 4>& color)
    {
        // asset: 1x1 solid textureを保持するfixture。
        LamaPon::TextureAsset asset;
        PublishSolidTexture(asset, graphics, color);
        // 公開済みtexture assetを返します。
        return asset;
    }

    // DrawSolidRectangle(graphics: 描画device, position: 左上座標, size: 矩形寸法, color: RGBA): sprite passで矩形を描きます。
    // DrawSolidRectangle(graphics: 描画device, position: 左上, size: 寸法, color: RGBA): sprite passで矩形を描きます。
    void DrawSolidRectangle(
        LamaPon::GraphicsDevice& graphics,
        const DirectX::XMFLOAT2 position,
        const DirectX::XMFLOAT2 size,
        const DirectX::XMFLOAT4 color)
    {
        // pass: 矩形spriteを送るrender pass。
        auto pass = graphics.BeginSpritePass();
        // request: 指定位置・寸法・色の矩形要求。
        LamaPon::SpriteDrawRequest request;
        request.position = position;
        request.scale = size;
        request.tint = color;
        Require(pass.Draw(request),
            "A solid rectangle was rejected by the sprite pass");
        pass.End();
    }

    // DrawImageWindow(title: window名, position: 表示位置, texture: 表示texture): borderless ImGui windowへ画像を描きます。
    void DrawImageWindow(
        const char* const title,
        const ImVec2 position,
        const ImTextureRef texture)
    {
        // flags: 入力・背景・装飾を持たないwindow設定。
        constexpr ImGuiWindowFlags flags =
            ImGuiWindowFlags_NoDecoration
            | ImGuiWindowFlags_NoBackground
            | ImGuiWindowFlags_NoInputs
            | ImGuiWindowFlags_NoSavedSettings;
        ImGui::SetNextWindowPos(position, ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2{ 40.0f, 48.0f }, ImGuiCond_Always);
        ImGui::PushStyleVar(
            ImGuiStyleVar_WindowPadding,
            ImVec2{ 0.0f, 0.0f });
        ImGui::Begin(title, nullptr, flags);
        ImGui::Image(texture, ImVec2{ 40.0f, 48.0f });
        ImGui::End();
        ImGui::PopStyleVar();
    }

    // RequirePixelNear(pixels: back buffer, x: 横位置, y: 縦位置, expected: RGB値, message: 失敗説明): pixel色の許容差を検証します。
    void RequirePixelNear(
        const std::vector<std::uint8_t>& pixels,
        const std::uint32_t x,
        const std::uint32_t y,
        const std::array<std::uint8_t, 3>& expected,
        const char* const message)
    {
        // offset: RGBA buffer内のpixel先頭位置。
        const auto offset =
            (static_cast<std::size_t>(y) * Width + x) * 4u;
        Require(offset + 2u < pixels.size(),
            "Editor GUI sampled pixel is outside the back buffer");
        // tolerance: 許容する各channel差。
        constexpr int tolerance = 4;
        Require(
            std::abs(static_cast<int>(pixels[offset]) - expected[0])
                    <= tolerance
                && std::abs(
                    static_cast<int>(pixels[offset + 1u])
                    - expected[1]) <= tolerance
                && std::abs(
                    static_cast<int>(pixels[offset + 2u])
                    - expected[2]) <= tolerance,
            message);
    }

    class HiddenWindow final
    {
    public:
        // HiddenWindow(): GUI描画用の隠しWin32 windowを作ります。
        HiddenWindow()
            : m_instance(GetModuleHandleW(nullptr))
        {
            // windowClass: test windowのWin32 class設定。
            WNDCLASSEXW windowClass{};
            windowClass.cbSize = sizeof(windowClass);
            windowClass.lpfnWndProc = DefWindowProcW;
            windowClass.hInstance = m_instance;
            windowClass.lpszClassName = ClassName;
            Require(RegisterClassExW(&windowClass) != 0,
                "Editor GUI test window registration failed");
            m_window = CreateWindowExW(
                0,
                ClassName,
                L"LamaPonEditorGuiRendererTests",
                WS_OVERLAPPEDWINDOW,
                0,
                0,
                static_cast<int>(Width),
                static_cast<int>(Height),
                nullptr,
                nullptr,
                m_instance,
                nullptr);
            Require(m_window != nullptr,
                "Editor GUI test window creation failed");
        }

        // ~HiddenWindow(): windowとclass resourceを解放します。
        ~HiddenWindow()
        {
            // 有効なwindow handleだけを破棄します。
            if (m_window != nullptr)
            {
                DestroyWindow(m_window);
            }
            UnregisterClassW(ClassName, m_instance);
        }

        HiddenWindow(const HiddenWindow&) = delete;
        HiddenWindow& operator=(const HiddenWindow&) = delete;

        // Get(): native window handleを返します。
        [[nodiscard]] HWND Get() const noexcept
        {
            // 作成したwindow handleを返します。
            return m_window;
        }

    private:
        // Native hidden test window class name.
        inline static constexpr wchar_t ClassName[] =
            L"LamaPonEditorGuiRendererTests";
        // m_instance: test processのmodule instance。
        HINSTANCE m_instance{};
        // m_window: 作成した隠しwindow handle。
        HWND m_window{};
    };

    class ImGuiContextScope final
    {
    public:
        // ImGuiContextScope(): test用contextと固定表示寸法を初期化します。
        ImGuiContextScope()
        {
            IMGUI_CHECKVERSION();
            ImGui::CreateContext();
            // io: test用ImGui contextの設定。
            auto& io = ImGui::GetIO();
            io.IniFilename = nullptr;
            io.DisplaySize = ImVec2(
                static_cast<float>(Width),
                static_cast<float>(Height));
            io.DeltaTime = 1.0f / 60.0f;
        }

        // ~ImGuiContextScope(): test用ImGui contextを破棄します。
        ~ImGuiContextScope()
        {
            ImGui::DestroyContext();
        }

        ImGuiContextScope(const ImGuiContextScope&) = delete;
        ImGuiContextScope& operator=(
            const ImGuiContextScope&) = delete;
    };

    // CheckD3D11Lifecycle(): D3D11 GUI rendererのstate restoreとresource lifetimeを検証します。
    void CheckD3D11Lifecycle()
    {
        static_assert(
            sizeof(LamaPon::GraphicsDevice) == sizeof(void*),
            "GraphicsDevice exposed implementation state in its SDK layout");
        static_assert(
            std::is_nothrow_destructible_v<LamaPon::GraphicsDevice>);
        static_assert(
            !std::is_copy_constructible_v<LamaPon::GraphicsDevice>);
        static_assert(
            !std::is_move_constructible_v<LamaPon::GraphicsDevice>);

        // D3D11 lifecycle検査用のhidden window。
        HiddenWindow window;
        LamaPon::GraphicsDevice::SetPreferWarpAdapter(true);

        // GPU初期化前でもfile-only AssetManagerとScene async loadは使えるため、初回Initializeもlive ownerがいれば安全側で拒否します。
        LamaPon::SpriteRenderPass passPastDeviceLifetime;
        // contextPastDeviceLifetime: device破棄後のcontext終了を試す値。
        LamaPon::SpriteDrawContext contextPastDeviceLifetime;
        // leasePastDeviceLifetime: device破棄後のlease解放を試す値。
        LamaPon::GraphicsDeviceResourceLease leasePastDeviceLifetime;
        {
            // initiallyGuardedGraphics: 初回Initializeの所有者判定に使うdevice。
            LamaPon::GraphicsDevice initiallyGuardedGraphics;
            // 同一deviceのsettings storage参照。
            const auto* const settingsStorage =
                &initiallyGuardedGraphics.Settings();
            // 同一deviceのframe statistics参照。
            const auto* const frameStatisticsStorage =
                &initiallyGuardedGraphics.FrameStats();
            // 同一deviceのmemory statistics参照。
            const auto* const memoryStatisticsStorage =
                &initiallyGuardedGraphics.MemoryStats();
            // 同一deviceのGPU profiler参照。
            const auto* const gpuProfilerStorage =
                &initiallyGuardedGraphics.Gpu();
            // 同一deviceのlighting state参照。
            const auto* const lightingStorage =
                &initiallyGuardedGraphics.Lighting();
            // 同一deviceのscene projection参照。
            const auto* const sceneProjectionStorage =
                &initiallyGuardedGraphics.SceneProjection();
            // 同一deviceのsprite offset参照。
            const auto* const spriteOffsetStorage =
                &initiallyGuardedGraphics.Sprite2DOffset();
            // hasStableOpaqueStorage: 同一device中のopaque storage安定性判定。
            const auto hasStableOpaqueStorage = [&]() noexcept
            {
                // 同じ設定領域がdevice破棄後も安定して参照できるか返します。
                return settingsStorage
                        == &initiallyGuardedGraphics.Settings()
                    && frameStatisticsStorage
                        == &initiallyGuardedGraphics.FrameStats()
                    && memoryStatisticsStorage
                        == &initiallyGuardedGraphics.MemoryStats()
                    && gpuProfilerStorage
                        == &initiallyGuardedGraphics.Gpu()
                    && lightingStorage
                        == &initiallyGuardedGraphics.Lighting()
                    && sceneProjectionStorage
                        == &initiallyGuardedGraphics.SceneProjection()
                    && spriteOffsetStorage
                        == &initiallyGuardedGraphics.Sprite2DOffset();
            };
            Require(
                !initiallyGuardedGraphics.IsInitialized()
                    && initiallyGuardedGraphics.Width() == 0u
                    && initiallyGuardedGraphics.Height() == 0u
                    && initiallyGuardedGraphics.UIWidth() == 0u
                    && initiallyGuardedGraphics.UIHeight() == 0u
                    && initiallyGuardedGraphics.SceneCompositionTarget()
                        == nullptr
                    && !initiallyGuardedGraphics.WhiteTextureHandle()
                    && !initiallyGuardedGraphics.WhiteTextureViewHandle()
                    && initiallyGuardedGraphics.DepthPass()
                        == LamaPon::DepthPassKind::None
                    && !initiallyGuardedGraphics.IsDepthOnlyPass()
                    && initiallyGuardedGraphics
                        .IsAsyncShaderCompilationEnabled()
                    && initiallyGuardedGraphics.StartupRenderingApi()
                        == LamaPon::RenderingApi::DirectX11
                    && initiallyGuardedGraphics.RenderingApiFallback()
                        == LamaPon::RenderingApiFallbackReason::None
                    && initiallyGuardedGraphics.FrameStats().totalFrames
                        == 0u
                    && hasStableOpaqueStorage(),
                "A default opaque GraphicsDevice changed its public state");
            // 未初期化deviceから取得したfile-only AssetManager。
            auto* const fileOnlyAssets =
                &initiallyGuardedGraphics.Assets();
            // uninitializedShaderPath: 未初期化rendererへ渡すshader path。
            const std::filesystem::path uninitializedShaderPath{
                L"uninitialized-shader.hlsl" };
            initiallyGuardedGraphics.InvalidateComputeEffectShader(
                uninitializedShaderPath);
            initiallyGuardedGraphics.InvalidateScreenEffectShader(
                uninitializedShaderPath);
            initiallyGuardedGraphics.InvalidateMaterialShader(
                uninitializedShaderPath);
            initiallyGuardedGraphics.InvalidateSpriteShader(
                uninitializedShaderPath);
            initiallyGuardedGraphics.InvalidateCustomPixelShader(
                uninitializedShaderPath);
            Require(
                !initiallyGuardedGraphics.IsShaderCompiling(
                    uninitializedShaderPath),
                "An uninitialized graphics device reported shader work");
            RequireThrowsExactly<std::logic_error>(
                [&]
                {
                    static_cast<void>(
                        initiallyGuardedGraphics.BeginSpritePass());
                },
                "An uninitialized graphics device accepted a sprite pass");
            {
                // initialScene: device初期化前のscene fixture。
                LamaPon::Scene initialScene(
                    initiallyGuardedGraphics);
                RequireThrowsExactly<std::logic_error>(
                    [&]
                    {
                        initiallyGuardedGraphics.Initialize(
                            window.Get(),
                            Width,
                            Height,
                            LamaPon::RenderingApi::DirectX11);
                    },
                    "Initial graphics setup accepted a live Scene");
                Require(
                    !initiallyGuardedGraphics.IsInitialized()
                        && initiallyGuardedGraphics.TryAssets()
                            == fileOnlyAssets
                        && hasStableOpaqueStorage(),
                    "Rejected initial setup replaced the file-only AssetManager");
            }
            // resourceLease: device所有中に解放するresource lease。
            auto resourceLease =
                initiallyGuardedGraphics.AcquireResourceLease();
            // movedResourceLease: move後に解放するresource lease。
            auto movedResourceLease = std::move(resourceLease);
            Require(
                !resourceLease && movedResourceLease,
                "Moving a graphics resource lease changed its ownership count");
            RequireThrowsExactly<std::logic_error>(
                [&]
                {
                    initiallyGuardedGraphics.Initialize(
                        window.Get(),
                        Width,
                        Height,
                        LamaPon::RenderingApi::DirectX11);
                },
                "A moved graphics resource lease did not block initialization");
            movedResourceLease.Reset();
            movedResourceLease.Reset();
            initiallyGuardedGraphics.Initialize(
                window.Get(),
                Width,
                Height,
                LamaPon::RenderingApi::DirectX11);
            Require(
                initiallyGuardedGraphics.IsInitialized()
                    && hasStableOpaqueStorage(),
                "Resetting the final resource lease did not reopen initialization");
            initiallyGuardedGraphics.Resize(80u, 48u);
            Require(
                initiallyGuardedGraphics.Width() == 80u
                    && initiallyGuardedGraphics.Height() == 48u
                    && hasStableOpaqueStorage(),
                "Graphics resize replaced the fixed opaque state");
            initiallyGuardedGraphics.Resize(Width, Height);
            Require(
                initiallyGuardedGraphics.Width() == Width
                    && initiallyGuardedGraphics.Height() == Height
                    && hasStableOpaqueStorage(),
                "Graphics resize recovery replaced the fixed opaque state");

            // sprite pass開始前のviewportを比較基準にします。
            const D3D11_VIEWPORT spritePassViewport{
                0.0f,
                0.0f,
                static_cast<float>(Width),
                static_cast<float>(Height),
                0.0f,
                1.0f };
            D3D11Access::Context(initiallyGuardedGraphics)->RSSetViewports(
                1,
                &spritePassViewport);
            // invalidSpriteDescription: invalid sprite descriptor。
            LamaPon::SpritePassDescription invalidSpriteDescription;
            invalidSpriteDescription.blend =
                static_cast<LamaPon::SpriteBlendMode>(255);
            RequireThrowsExactly<std::invalid_argument>(
                [&]
                {
                    static_cast<void>(
                        initiallyGuardedGraphics.BeginSpritePass(
                            invalidSpriteDescription));
                },
                "An invalid sprite pass did not report its blend mode");
            // passAfterRejectedBegin: Begin拒否後のpass状態。
            auto passAfterRejectedBegin =
                initiallyGuardedGraphics.BeginSpritePass();
            Require(static_cast<bool>(passAfterRejectedBegin),
                "A rejected sprite pass retained its backend reservation");
            passAfterRejectedBegin.End();

            // spritePass: device破棄をまたぐEnd処理の検証pass。
            auto spritePass =
                initiallyGuardedGraphics.BeginSpritePass();
            // spriteContext: sprite passへ渡す描画context。
            auto spriteContext = spritePass.Context();
            // movedSpritePass: move後にEndするsprite pass。
            auto movedSpritePass = std::move(spritePass);
            Require(
                !spritePass && movedSpritePass && spriteContext,
                "Moving a sprite render pass lost its active context");
            RequireThrowsExactly<std::logic_error>(
                [&]
                {
                    initiallyGuardedGraphics.Initialize(
                        window.Get(),
                        Width,
                        Height,
                        LamaPon::RenderingApi::DirectX11);
                },
                "An active sprite render pass did not block initialization");
            // wrongThreadEndRejected: 別threadのEnd拒否結果。
            std::atomic_bool wrongThreadEndRejected{};
            // wrongThreadEnd: 別threadから呼ぶEnd処理。
            std::thread wrongThreadEnd(
                [&]
                {
                    // 別threadからのEnd拒否を記録します。
                    try
                    {
                        movedSpritePass.End();
                    }
                    // 期待したthread違反例外を受け取ります。
                    catch (const std::logic_error&)
                    {
                        wrongThreadEndRejected.store(
                            true,
                            std::memory_order_relaxed);
                    }
                });
            wrongThreadEnd.join();
            Require(
                wrongThreadEndRejected.load(
                    std::memory_order_relaxed)
                    && movedSpritePass
                    && spriteContext,
                "A wrong-thread End corrupted the active sprite pass");
            movedSpritePass.End();
            movedSpritePass.End();
            movedSpritePass.Abort();
            Require(
                !movedSpritePass
                    && !spriteContext
                    && !spriteContext.Draw({})
                    && !spriteContext.PushScissor({})
                    && !spriteContext.PopScissor(),
                "A context remained usable after its sprite pass ended");

            {
                // automaticSpritePass: scope終了時の自動Endを試すpass。
                auto automaticSpritePass =
                    initiallyGuardedGraphics.BeginSpritePass();
                Require(static_cast<bool>(automaticSpritePass),
                    "A sprite render pass could not restart after End");
            }
            // spritePassAfterAbort: 例外終了後のpass再利用確認。
            auto spritePassAfterAbort =
                initiallyGuardedGraphics.BeginSpritePass();
            Require(static_cast<bool>(spritePassAfterAbort),
                "The sprite pass destructor did not close its batch");
            spritePassAfterAbort.End();

            // 初回rendererが所有するImGui context。
            ImGuiContextScope initialRendererContext;
            // initialRenderer: 再初期化前のrenderer状態。
            auto initialRenderer =
                LamaPon::CreateEditorGuiRenderer(
                    initiallyGuardedGraphics.ActiveRenderingApi());
            initialRenderer->Initialize(
                initiallyGuardedGraphics);
            Microsoft::WRL::ComPtr<ID3D11Device>
                initialRendererDevice =
                    D3D11Access::Device(initiallyGuardedGraphics);
            RequireThrowsExactly<std::logic_error>(
                [&]
                {
                    initiallyGuardedGraphics.Initialize(
                        window.Get(),
                        Width,
                        Height,
                        LamaPon::RenderingApi::DirectX11);
                },
                "Graphics initialization accepted an active editor renderer");
            initialRenderer->Shutdown();
            initiallyGuardedGraphics.Initialize(
                window.Get(),
                Width,
                Height,
                LamaPon::RenderingApi::DirectX11);
            Require(
                D3D11Access::Device(initiallyGuardedGraphics)
                    != initialRendererDevice.Get(),
                "Editor renderer shutdown did not release its resource lease");

            // preservedAssetRoot: 再初期化後も保持するasset root。
            const auto preservedAssetRoot =
                std::filesystem::path{ LAMAPON_TEST_ASSET_DIR };
            initiallyGuardedGraphics.Assets().SetAssetRoot(
                preservedAssetRoot);
            initiallyGuardedGraphics.Assets()
                .SetProgressiveUploadThreshold(4096);
            initiallyGuardedGraphics.Assets()
                .SetTextCacheBudgetBytes(8192);
            initiallyGuardedGraphics.Input().SetActions(
                {
                    {
                        "PreservedAction",
                        {
                            {
                                LamaPon::InputControl::KeyboardSpace,
                                0.75f
                            }
                        }
                    }
                });
            // 再初期化をまたいで保持するaudio system。
            auto* const preservedAudio =
                &initiallyGuardedGraphics.Audio();
            preservedAudio->SetMasterVolume(0.65f);
            preservedAudio->SetBusVolume(
                LamaPon::AudioBus::Effects,
                0.4f);
            preservedAudio->SetSuspended(true);
            Require(
                D3D11Access::States(initiallyGuardedGraphics).Opaque() != nullptr
                    && D3D11Access::AdditiveBlendPreservingAlpha(
                        initiallyGuardedGraphics) != nullptr,
                "Graphics resources were not available before failed reinitialization");
            Microsoft::WRL::ComPtr<ID3D11Device>
                deviceBeforeFailedReinitialization =
                    D3D11Access::Device(initiallyGuardedGraphics);
            RequireThrows<std::runtime_error>(
                [&]
                {
                    initiallyGuardedGraphics.Initialize(
                        nullptr,
                        Width,
                        Height,
                        LamaPon::RenderingApi::DirectX11);
                },
                "Invalid graphics reinitialization must report a failure");
            Require(
                !initiallyGuardedGraphics.IsInitialized()
                    && D3D11Access::Device(initiallyGuardedGraphics) == nullptr
                    && &initiallyGuardedGraphics.Audio()
                        == preservedAudio
                    && std::abs(
                        preservedAudio->MasterVolume() - 0.65f)
                        < 0.0001f
                    && std::abs(
                        preservedAudio->BusVolume(
                            LamaPon::AudioBus::Effects) - 0.4f)
                        < 0.0001f
                    && preservedAudio->IsSuspended()
                    && hasStableOpaqueStorage(),
                "Failed graphics reinitialization did not preserve audio");
            initiallyGuardedGraphics.Initialize(
                window.Get(),
                Width,
                Height,
                LamaPon::RenderingApi::DirectX11);
            // 再初期化後のopaque blend state。
            auto* const recoveredOpaque =
                D3D11Access::States(initiallyGuardedGraphics).Opaque();
            // 再初期化後のadditive blend state。
            auto* const recoveredAdditive =
                D3D11Access::AdditiveBlendPreservingAlpha(
                    initiallyGuardedGraphics);
            Microsoft::WRL::ComPtr<ID3D11Device>
                recoveredOpaqueDevice;
            Microsoft::WRL::ComPtr<ID3D11Device>
                recoveredAdditiveDevice;
            // 復元されたopaque stateがあれば所有deviceを取得します。
            if (recoveredOpaque != nullptr)
            {
                recoveredOpaque->GetDevice(
                    recoveredOpaqueDevice.ReleaseAndGetAddressOf());
            }
            // 復元されたadditive blend stateがあれば所有deviceを取得します。
            if (recoveredAdditive != nullptr)
            {
                recoveredAdditive->GetDevice(
                    recoveredAdditiveDevice.ReleaseAndGetAddressOf());
            }
            Require(
                D3D11Access::Device(initiallyGuardedGraphics) != nullptr
                    && D3D11Access::Device(initiallyGuardedGraphics)
                        != deviceBeforeFailedReinitialization.Get()
                    && recoveredOpaqueDevice.Get()
                        == D3D11Access::Device(initiallyGuardedGraphics)
                    && recoveredAdditiveDevice.Get()
                        == D3D11Access::Device(initiallyGuardedGraphics)
                    && hasStableOpaqueStorage(),
                "Graphics recovery did not rebuild DirectX 11 frontend resources");
            Require(
                &initiallyGuardedGraphics.Audio()
                    == preservedAudio
                    && std::abs(
                        preservedAudio->MasterVolume() - 0.65f)
                        < 0.0001f
                    && std::abs(
                        preservedAudio->BusVolume(
                            LamaPon::AudioBus::Effects) - 0.4f)
                        < 0.0001f
                    && preservedAudio->IsSuspended(),
                "Graphics recovery recreated preserved audio");
            Require(
                initiallyGuardedGraphics.Assets().AssetRoot()
                        == preservedAssetRoot
                    && initiallyGuardedGraphics.Assets()
                        .ProgressiveUploadThreshold() == 4096
                    && initiallyGuardedGraphics.Assets()
                        .TextCacheBudgetBytes() == 8192,
                "Graphics recovery lost asset configuration");
            // restoredActions: 復旧後のInput Action一覧。
            const auto& restoredActions =
                initiallyGuardedGraphics.Input().Actions();
            Require(
                restoredActions.size() == 1
                    && restoredActions.front().name
                        == "PreservedAction"
                    && restoredActions.front().bindings.size() == 1
                    && restoredActions.front().bindings.front().control
                        == LamaPon::InputControl::KeyboardSpace
                    && std::abs(
                        restoredActions.front().bindings.front().scale
                            - 0.75f) < 0.0001f,
                "Graphics recovery lost input action configuration");
            preservedAudio->SetSuspended(false);
            D3D11Access::Context(initiallyGuardedGraphics)->RSSetViewports(
                1,
                &spritePassViewport);
            passPastDeviceLifetime =
                initiallyGuardedGraphics.BeginSpritePass();
            contextPastDeviceLifetime =
                passPastDeviceLifetime.Context();
            leasePastDeviceLifetime =
                initiallyGuardedGraphics.AcquireResourceLease();
        }
        Require(
            !passPastDeviceLifetime
                && !contextPastDeviceLifetime
                && !passPastDeviceLifetime.Draw({})
                && !contextPastDeviceLifetime.Draw({}),
            "A sprite pass accessed its GraphicsDevice after destruction");
        passPastDeviceLifetime.End();
        passPastDeviceLifetime.Abort();
        Require(
            static_cast<bool>(leasePastDeviceLifetime),
            "A surviving resource lease lost its detached state");
        leasePastDeviceLifetime.Reset();
        Require(
            !leasePastDeviceLifetime,
            "A resource lease touched its destroyed GraphicsDevice on reset");

        // A background model import owns the old Device beyond the initiating
        // call. Reinitialization must join it before stopping the backend,
        // then create a fresh AssetManager that remains usable.
        {
            // asyncGraphics: 非同期shader reload後のGraphicsDevice。
            LamaPon::GraphicsDevice asyncGraphics;
            asyncGraphics.Initialize(
                window.Get(),
                Width,
                Height,
                LamaPon::RenderingApi::DirectX11);
            asyncGraphics.Assets().SetAssetRoot(
                std::filesystem::path{ LAMAPON_TEST_ASSET_DIR });
            // modelPath: preview対象modelのasset path。
            const auto modelPath =
                std::filesystem::path{ LAMAPON_TEST_ASSET_DIR }
                / L"models/arrow.cmo";
            Require(
                asyncGraphics.Assets().PrepareModelAsync(modelPath),
                "Background model preparation did not start");
            // asyncShaderPath: 非同期reload対象のshader path。
            const auto asyncShaderPath =
                std::filesystem::path{ LAMAPON_TEST_ASSET_DIR }
                / L"shaders/LamaPonCustomMaterial.hlsl";
            // asyncShaderGeneration: 非同期reloadで更新される世代番号。
            std::uint64_t asyncShaderGeneration{};
            // asyncShaderError: 非同期reload後のerror message。
            std::string asyncShaderError;
            const auto& shader = asyncGraphics.MaterialShader(
                asyncShaderPath,
                asyncShaderGeneration,
                asyncShaderError);
            const bool pending =
                asyncGraphics.IsShaderCompiling(asyncShaderPath);
            const bool usingFallback = &shader == &asyncGraphics.Lit();
            Require(
                asyncShaderError.empty()
                    && (pending
                        ? asyncShaderGeneration == 0 && usingFallback
                        : asyncShaderGeneration != 0 && !usingFallback),
                asyncShaderError.empty()
                    ? "Material shader neither used the cached effect nor began asynchronous preparation"
                    : asyncShaderError.c_str());
            asyncGraphics.Initialize(
                window.Get(),
                Width,
                Height,
                LamaPon::RenderingApi::DirectX11);
            Require(
                asyncGraphics.IsInitialized()
                    && asyncGraphics.Assets().LoadModel(modelPath)
                        != nullptr,
                "Graphics reinitialization did not quiesce model work");
        }

        // failedGraphics: failure graphics。
        LamaPon::GraphicsDevice failedGraphics;
        RequireThrows<std::runtime_error>(
            [&]
            {
                failedGraphics.Initialize(
                    nullptr,
                    Width,
                    Height,
                    LamaPon::RenderingApi::DirectX11);
            },
            "Invalid graphics initialization must report a failure");
        Require(
            !failedGraphics.IsInitialized()
                && D3D11Access::Device(failedGraphics) == nullptr
                && D3D11Access::Context(failedGraphics) == nullptr
                && failedGraphics.TryAssets() == nullptr,
            "Failed graphics initialization retained partial resources");

        {
            // fallbackGraphics: fallback描画経路を検証するGraphicsDevice。
            LamaPon::GraphicsDevice fallbackGraphics;
            fallbackGraphics.Initialize(
                window.Get(),
                Width,
                Height,
                LamaPon::RenderingApi::DirectX11);
            Require(
                fallbackGraphics.StartupRenderingApi()
                        == LamaPon::RenderingApi::DirectX11
                    && fallbackGraphics.ActiveRenderingApi()
                        == LamaPon::RenderingApi::DirectX11
                    && fallbackGraphics.RenderingApiFallback()
                        == LamaPon::RenderingApiFallbackReason::None,
                "Sprite smoke test requires the DirectX 11 renderer");
            // fallback rendererのframe clear color。
            constexpr float fallbackClearColor[]{
                0.0f, 0.0f, 0.0f, 1.0f };
            fallbackGraphics.BeginFrame(fallbackClearColor);
            // fallbackNeutralPass: fallback API-neutral pass。
            auto fallbackNeutralPass =
                fallbackGraphics.BeginSpritePass();
            // fallbackNeutralRequest: fallback API-neutral request。
            LamaPon::SpriteDrawRequest fallbackNeutralRequest;
            Require(fallbackNeutralPass.Draw(
                    fallbackNeutralRequest),
                "The DirectX 12 fallback rejected a neutral sprite draw");
            fallbackNeutralPass.End();
            fallbackGraphics.EndFrame();
        }

        // graphics: lifecycleと描画状態を検証するGraphicsDevice。
        LamaPon::GraphicsDevice graphics;
        graphics.Initialize(
            window.Get(),
            Width,
            Height,
            LamaPon::RenderingApi::DirectX11);
        graphics.Assets().SetAssetRoot(
            std::filesystem::path{ LAMAPON_TEST_ASSET_DIR });
        Require(
            graphics.StartupRenderingApi()
                    == LamaPon::RenderingApi::DirectX11
                && graphics.ActiveRenderingApi()
                    == LamaPon::RenderingApi::DirectX11
                && graphics.RenderingApiFallback()
                    == LamaPon::RenderingApiFallbackReason::None,
            "Editor GUI smoke test requires the DirectX 11 renderer");

        // Backend差し替え前に遅延生成資源も作り、同じGraphicsDeviceを再初期化した後の描画で旧Device由来の資源が残らないことをこのテスト全体で確認します。
        Microsoft::WRL::ComPtr<ID3D11Device> previousDevice =
            D3D11Access::Device(graphics);
        // previousWhiteTexture: 再初期化前のwhite texture。
        const auto previousWhiteTexture =
            graphics.WhiteTextureHandle();
        // previousWhiteView: 再初期化前のwhite view。
        const auto previousWhiteView =
            graphics.WhiteTextureViewHandle();
        // 再初期化前のnative white texture view。
        auto* const previousWhiteD3D11View =
            D3D11Access::TryResolveD3D11ShaderResourceView(graphics,
                previousWhiteView);
        Require(
            previousWhiteD3D11View != nullptr
                && D3D11Access::AdditiveBlendPreservingAlpha(graphics) != nullptr,
            "DirectX 11 compatibility resources were not created");

        // Device世代へ属する遅延D3D11資源をすべて作ってから同じGraphicsDeviceを再初期化し、cacheと一時queueが残らないことを確認します。
        // 設定とgeneration counterはCPU側の継続状態です。
        graphics.SetAsyncShaderCompilationEnabled(false);
        // materialShaderPath: material reload対象のshader path。
        const auto materialShaderPath =
            std::filesystem::path{ LAMAPON_TEST_ASSET_DIR }
            / L"shaders/LamaPonCustomMaterial.hlsl";
        // spriteShaderPath: sprite reload対象のshader path。
        const auto spriteShaderPath =
            std::filesystem::path{ LAMAPON_TEST_ASSET_DIR }
            / L"shaders/LamaPonSpriteMask.hlsl";
        // screenShaderPath: screen reload対象のshader path。
        const auto screenShaderPath =
            std::filesystem::path{ LAMAPON_TEST_FIXTURE_DIR }
            / L"bright-dot.hlsl";
        const std::array<DirectX::XMFLOAT4, 8>
            shaderParameters{};
        // previousMaterialShaderGeneration: 再初期化前のmaterial世代番号。
        std::uint64_t previousMaterialShaderGeneration{};
        // shaderError: shader reloadの診断message。
        std::string shaderError;
        static_cast<void>(graphics.MaterialShader(
            materialShaderPath,
            previousMaterialShaderGeneration,
            shaderError));
        Require(
            previousMaterialShaderGeneration != 0
                && shaderError.empty(),
            "The pre-reinitialization material shader was not cached");
        // previousSkinnedMaterialShaderGeneration: 再初期化前のskinned material世代番号。
        std::uint64_t previousSkinnedMaterialShaderGeneration{};
        shaderError.clear();
        // 再初期化前のskinned material shader。
        auto* const previousSkinnedMaterialShader =
            graphics.SkinnedMaterialShader(
                materialShaderPath,
                previousSkinnedMaterialShaderGeneration,
                shaderError);
        Require(
            previousSkinnedMaterialShader != nullptr
                && previousSkinnedMaterialShader->IsSkinned()
                && previousSkinnedMaterialShaderGeneration != 0
                && shaderError.empty(),
            "The pre-reinitialization skinned material shader was not cached");
        previousSkinnedMaterialShader->Apply(
            D3D11Access::Context(graphics));
        Microsoft::WRL::ComPtr<ID3D11PixelShader>
            previousSkinnedMaterialPixelShader;
        D3D11Access::Context(graphics)->PSGetShader(
            previousSkinnedMaterialPixelShader.ReleaseAndGetAddressOf(),
            nullptr,
            nullptr);
        Microsoft::WRL::ComPtr<ID3D11Device>
            previousSkinnedMaterialShaderDevice;
        // reload前にshaderが存在した場合だけ旧deviceを記録します。
        if (previousSkinnedMaterialPixelShader)
        {
            previousSkinnedMaterialPixelShader->GetDevice(
                previousSkinnedMaterialShaderDevice.ReleaseAndGetAddressOf());
        }
        Require(
            previousSkinnedMaterialShaderDevice.Get()
                == previousDevice.Get(),
            "The skinned material shader did not use the old device");
        graphics.Lit().Apply(D3D11Access::Context(graphics));
        Microsoft::WRL::ComPtr<ID3D11PixelShader>
            previousLitPixelShader;
        D3D11Access::Context(graphics)->PSGetShader(
            previousLitPixelShader.ReleaseAndGetAddressOf(),
            nullptr,
            nullptr);
        Microsoft::WRL::ComPtr<ID3D11Device>
            previousLitShaderDevice;
        // reload前にlit shaderが存在した場合だけ旧deviceを記録します。
        if (previousLitPixelShader)
        {
            previousLitPixelShader->GetDevice(
                previousLitShaderDevice.ReleaseAndGetAddressOf());
        }
        graphics.SkinnedLit().Apply(D3D11Access::Context(graphics));
        Microsoft::WRL::ComPtr<ID3D11PixelShader>
            previousSkinnedLitPixelShader;
        D3D11Access::Context(graphics)->PSGetShader(
            previousSkinnedLitPixelShader.ReleaseAndGetAddressOf(),
            nullptr,
            nullptr);
        Microsoft::WRL::ComPtr<ID3D11Device>
            previousSkinnedLitShaderDevice;
        // reload前にskinned lit shaderが存在した場合だけ旧deviceを記録します。
        if (previousSkinnedLitPixelShader)
        {
            previousSkinnedLitPixelShader->GetDevice(
                previousSkinnedLitShaderDevice.ReleaseAndGetAddressOf());
        }

        // previousSpriteShaderGeneration: 再初期化前のsprite世代番号。
        std::uint64_t previousSpriteShaderGeneration{};
        shaderError.clear();
        Require(
            graphics.ApplyCustomPixelShader(
                spriteShaderPath,
                shaderParameters,
                &previousSpriteShaderGeneration,
                &shaderError)
                && previousSpriteShaderGeneration != 0
                && shaderError.empty(),
            "The pre-reinitialization sprite shader was not cached");
        // queuedScreenEffect: queue済み screen effect。
        LamaPon::ScreenEffectRequest queuedScreenEffect;
        queuedScreenEffect.shader = screenShaderPath;
        queuedScreenEffect.customParameters[0] = {
            0.05f, 6.0f, 0.0f, 0.0f };
        // previousScreenShaderGeneration: 再初期化前のscreen世代番号。
        std::uint64_t previousScreenShaderGeneration{};
        shaderError.clear();
        Require(
            graphics.QueueScreenEffect(
                queuedScreenEffect,
                &previousScreenShaderGeneration,
                &shaderError)
                && previousScreenShaderGeneration != 0
                && shaderError.empty(),
            "The pre-reinitialization screen shader was not queued");

        // computeEffect: compute passのreload対象effect。
        LamaPon::ComputeEffectRequest computeEffect;
        computeEffect.shader =
            std::filesystem::path{ LAMAPON_TEST_FIXTURE_DIR }
            / L"compute-probe.hlsl";
        computeEffect.outputTexture = "api66ComputeProbe";
        computeEffect.outputWidth = 16;
        computeEffect.outputHeight = 16;
        computeEffect.customParameters[0] = {
            0.75f, 0.0f, 0.0f, 0.0f };
        // computeError: compute shader reload時のerror message。
        std::string computeError;
        Require(
            graphics.DispatchComputeEffect(
                computeEffect,
                &computeError),
            ("The pre-reinitialization compute shader did not run: "
                + computeError).c_str());
        // 再初期化前のnative compute target。
        const auto* const previousComputeTarget =
            graphics.FindRenderTexture(computeEffect.outputTexture);
        // previousComputeView: 再初期化前のcompute view。
        const auto previousComputeView = previousComputeTarget != nullptr
            ? previousComputeTarget->DisplayViewHandle()
            : LamaPon::GraphicsViewHandle{};
        Require(
            previousComputeView
                && graphics.IsGraphicsViewCurrent(previousComputeView),
            "The compute output was not created on the old device");
        // previousComputePixel: 再初期化前のcompute pixel。
        const auto previousComputePixel = CaptureTexturePixel(
            graphics,
            previousComputeView,
            2,
            8);
        Require(
            std::abs(previousComputePixel[0] - 0.75f) <= 0.02f
                && previousComputePixel[1] <= 0.02f
                && previousComputePixel[2] <= 0.02f,
            "The compute shader did not write through the old context");

        // previousShadowView: 再初期化前のshadow view。
        const auto previousShadowView =
            graphics.Shadows().ViewHandle();
        // previousSpotShadowView: 再初期化前のspot shadow view。
        const auto previousSpotShadowView =
            graphics.SpotShadows().ViewHandle();
        // previousPointShadowView: 再初期化前のpoint shadow view。
        const auto previousPointShadowView =
            graphics.PointShadows().ViewHandle();
        // previousClusteredLighting: 再初期化前のclustered lighting。
        LamaPon::LightingState previousClusteredLighting;
        previousClusteredLighting.clusteredLights.push_back({
            { 0.0f, 0.0f, 2.0f, 10.0f },
            { 1.0f, 1.0f, 1.0f, 1.0f },
            {},
            {}
        });
        // identityMatrix: scene再設定に使うidentity matrix。
        const auto identityMatrix = DirectX::XMMatrixIdentity();
        // projectionMatrix: scene再設定に使うprojection matrix。
        const auto projectionMatrix = DirectX::XMMatrixPerspectiveFovRH(
            DirectX::XM_PIDIV4,
            static_cast<float>(Width) / static_cast<float>(Height),
            0.1f,
            100.0f);
        graphics.UpdateClusteredLights(
            previousClusteredLighting,
            identityMatrix,
            projectionMatrix,
            Width,
            Height);
        // previousClusteredViews: 再初期化前のclustered view群。
        const std::array previousClusteredViews{
            previousClusteredLighting.clustered.lights,
            previousClusteredLighting.clustered.lightIndices,
            previousClusteredLighting.clustered.clusterCounts
        };
        Require(
            previousLitShaderDevice.Get() == previousDevice.Get()
                && previousSkinnedLitShaderDevice.Get()
                    == previousDevice.Get(),
            "A built-in Lit effect did not use the old device");
        Require(
            previousShadowView
                && previousSpotShadowView
                && previousPointShadowView
                && graphics.IsGraphicsViewCurrent(previousShadowView)
                && graphics.IsGraphicsViewCurrent(previousSpotShadowView)
                && graphics.IsGraphicsViewCurrent(previousPointShadowView),
            "The shadow maps were not created on the old device");
        Require(
            std::ranges::all_of(
                previousClusteredViews,
                [&graphics](const auto& view)
                {
                    // 各viewが現在のdevice世代に属するか返します。
                    return graphics.IsGraphicsViewCurrent(view);
                }),
            "Clustered-light views were not created on the old device");

        // resource lifecycle testのframe clear color。
        constexpr float resourceClearColor[]{
            0.0f, 0.0f, 0.0f, 1.0f };
        // enabledSkySettings: sky shader reload用の有効設定。
        LamaPon::SkySettings enabledSkySettings;
        enabledSkySettings.enabled = true;
        D3D11Access::Context(graphics)->PSSetShader(
            nullptr,
            nullptr,
            0);
        graphics.DrawSky(
            identityMatrix,
            projectionMatrix,
            enabledSkySettings);
        Microsoft::WRL::ComPtr<ID3D11PixelShader>
            previousSkyPixelShader;
        D3D11Access::Context(graphics)->PSGetShader(
            previousSkyPixelShader.ReleaseAndGetAddressOf(),
            nullptr,
            nullptr);
        Microsoft::WRL::ComPtr<ID3D11Device>
            previousSkyShaderDevice;
        // reload前にsky shaderが存在した場合だけ旧deviceを記録します。
        if (previousSkyPixelShader)
        {
            previousSkyPixelShader->GetDevice(
                previousSkyShaderDevice.ReleaseAndGetAddressOf());
        }
        Require(
            previousSkyShaderDevice.Get() == previousDevice.Get(),
            "The pre-reinitialization environment used another device");

        // pixel shader SRV上限slotへのbindを試します。
        constexpr UINT PixelShaderResourceTestSlot =
            D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT - 1;
        const std::array<LamaPon::GraphicsViewHandle, 1>
            missingPixelShaderResource{};
        Require(
            graphics.TryBindPixelShaderResources(
                PixelShaderResourceTestSlot,
                missingPixelShaderResource,
                previousWhiteView)
                && CaptureBoundPixelShaderResource(
                    graphics,
                    PixelShaderResourceTestSlot).Get()
                    == previousWhiteD3D11View,
            "Neutral pixel shader resource fallback was not bound");
        Require(
            graphics.TryBindPixelShaderResources(
                PixelShaderResourceTestSlot,
                missingPixelShaderResource)
                && CaptureBoundPixelShaderResource(
                    graphics,
                    PixelShaderResourceTestSlot) == nullptr,
            "An empty neutral pixel shader resource did not unbind its slot");
        const LamaPon::TextureResourceSnapshot
            previousWhiteResources{
                previousWhiteTexture,
                previousWhiteView,
                previousWhiteD3D11View
            };
        // instanceData: GPUへ再送するinstance record列。
        const std::array<float, 4> instanceData{
            1.0f, 2.0f, 3.0f, 4.0f };
        // instanceBytes: instance bufferへ送るbyte数。
        const auto instanceBytes = std::as_bytes(
            std::span{ instanceData });
        // previousInstanceBuffer: 再初期化前のinstance buffer。
        const auto previousInstanceBuffer =
            graphics.AcquireInstanceBufferHandle(instanceBytes);
        // reusedPreviousInstanceBuffer: 初回Initializeで再利用するinstance buffer。
        const auto reusedPreviousInstanceBuffer =
            graphics.AcquireInstanceBufferHandle(instanceBytes);
        // vertex buffer上限slotへのbindを試します。
        constexpr UINT InstanceBufferTestSlot =
            D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT - 1;
        // instance vertexのbyte strideを指定します。
        constexpr UINT InstanceBufferTestStride =
            sizeof(instanceData);
        graphics.BindVertexBuffer(
            previousInstanceBuffer,
            InstanceBufferTestSlot,
            InstanceBufferTestStride);
        // previousBoundInstanceBuffer: 前回の bind済み instance buffer。
        const auto previousBoundInstanceBuffer =
            CaptureBoundVertexBuffer(
                graphics,
                InstanceBufferTestSlot);
        Require(
            previousWhiteTexture
                && previousWhiteView
                && previousWhiteView.Kind()
                    == LamaPon::GraphicsViewKind::ShaderResource
                && previousInstanceBuffer
                && D3D11Access::TryResolveD3D11ShaderResourceView(graphics,
                    previousWhiteView) == previousWhiteD3D11View
                && reusedPreviousInstanceBuffer
                    == previousInstanceBuffer
                && previousBoundInstanceBuffer.buffer
                && previousBoundInstanceBuffer.stride
                    == InstanceBufferTestStride
                && previousBoundInstanceBuffer.offset == 0,
            "Neutral graphics resources were not reused and bound correctly");
        RequireThrowsExactly<std::invalid_argument>(
            [&]
            {
                graphics.BindVertexBuffer(
                    {},
                    InstanceBufferTestSlot,
                    InstanceBufferTestStride);
            },
            "An empty vertex buffer handle was accepted");
        RequireThrowsExactly<std::invalid_argument>(
            [&]
            {
                graphics.BindVertexBuffer(
                    previousInstanceBuffer,
                    InstanceBufferTestSlot,
                    0);
            },
            "A zero vertex buffer stride was accepted");
        RequireThrowsExactly<std::invalid_argument>(
            [&]
            {
                graphics.BindVertexBuffer(
                    previousInstanceBuffer,
                    D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT,
                    InstanceBufferTestStride);
            },
            "An out-of-range vertex buffer slot was accepted");
        const LamaPon::TextureResourceSnapshot
            incompleteNeutralResources{
                previousWhiteTexture,
                {},
                previousWhiteD3D11View
            };
        Require(
            D3D11Access::TryResolveD3D11ShaderResourceView(graphics,
                incompleteNeutralResources) == nullptr,
            "An incomplete neutral snapshot fell back to its raw D3D11 view");

        // SceneとそのComponentは旧Device世代のAssetManager / Effect等を保持します。
        // 再起動前提の設定を実行中に適用しようとしても、現在の状態を一切破棄する前に拒否されることを確認します。
        auto* const previousAssets = graphics.TryAssets();
        {
            // liveScene: device再初期化後も使うscene。
            LamaPon::Scene liveScene(graphics);
            RequireThrowsExactly<std::logic_error>(
                [&]
                {
                    graphics.Initialize(
                        window.Get(),
                        Width,
                        Height,
                        LamaPon::RenderingApi::DirectX11);
                },
                "Graphics reinitialization accepted a live Scene");
            Require(
                graphics.IsInitialized()
                    && D3D11Access::Device(graphics) == previousDevice.Get()
                    && graphics.TryAssets() == previousAssets
                    && D3D11Access::TryResolveD3D11ShaderResourceView(graphics,
                        previousWhiteView)
                        == previousWhiteD3D11View,
                "Rejected reinitialization changed the active graphics state");
        }

        previousLitPixelShader.Reset();
        previousLitShaderDevice.Reset();
        previousSkinnedLitPixelShader.Reset();
        previousSkinnedLitShaderDevice.Reset();
        previousSkinnedMaterialPixelShader.Reset();
        previousSkinnedMaterialShaderDevice.Reset();
        previousSkyPixelShader.Reset();
        previousSkyShaderDevice.Reset();
        graphics.Initialize(
            window.Get(),
            Width,
            Height,
            LamaPon::RenderingApi::DirectX11);
        // rebuiltWhiteView: 再初期化後のwhite view。
        const auto rebuiltWhiteView =
            graphics.WhiteTextureViewHandle();
        // 再初期化後に再生成されたnative white texture view。
        auto* const rebuiltWhiteD3D11View =
            D3D11Access::TryResolveD3D11ShaderResourceView(graphics,
                rebuiltWhiteView);

        // rebuiltShadowView: 再初期化後のshadow view。
        const auto rebuiltShadowView =
            graphics.Shadows().ViewHandle();
        // rebuiltSpotShadowView: 再初期化後のspot shadow view。
        const auto rebuiltSpotShadowView =
            graphics.SpotShadows().ViewHandle();
        // rebuiltPointShadowView: 再初期化後のpoint shadow view。
        const auto rebuiltPointShadowView =
            graphics.PointShadows().ViewHandle();
        // rebuiltClusteredLighting: 再初期化後のclustered lighting。
        LamaPon::LightingState rebuiltClusteredLighting;
        rebuiltClusteredLighting.clusteredLights.push_back({
            { 0.0f, 0.0f, 2.0f, 10.0f },
            { 1.0f, 1.0f, 1.0f, 1.0f },
            {},
            {}
        });
        graphics.UpdateClusteredLights(
            rebuiltClusteredLighting,
            identityMatrix,
            projectionMatrix,
            Width,
            Height);
        // rebuiltClusteredViews: 再初期化後のclustered view群。
        const std::array rebuiltClusteredViews{
            rebuiltClusteredLighting.clustered.lights,
            rebuiltClusteredLighting.clustered.lightIndices,
            rebuiltClusteredLighting.clustered.clusterCounts
        };
        Require(
            !graphics.IsAsyncShaderCompilationEnabled()
                && rebuiltShadowView
                && rebuiltSpotShadowView
                && rebuiltPointShadowView
                && rebuiltShadowView != previousShadowView
                && rebuiltSpotShadowView != previousSpotShadowView
                && rebuiltPointShadowView != previousPointShadowView
                && !graphics.IsGraphicsViewCurrent(previousShadowView)
                && !graphics.IsGraphicsViewCurrent(previousSpotShadowView)
                && !graphics.IsGraphicsViewCurrent(previousPointShadowView)
                && graphics.IsGraphicsViewCurrent(rebuiltShadowView)
                && graphics.IsGraphicsViewCurrent(rebuiltSpotShadowView)
                && graphics.IsGraphicsViewCurrent(rebuiltPointShadowView)
                && std::ranges::all_of(
                    rebuiltClusteredViews,
                    [&graphics](const auto& view)
                    {
                        // 各viewが再初期化後のdevice世代に属するか返します。
                        return graphics.IsGraphicsViewCurrent(view);
                    })
                && !graphics.IsGraphicsViewCurrent(
                    previousClusteredViews[0])
                && !graphics.IsGraphicsViewCurrent(
                    previousClusteredViews[1])
                && !graphics.IsGraphicsViewCurrent(
                    previousClusteredViews[2])
                && !graphics.IsGraphicsViewCurrent(previousComputeView)
                && graphics.FindRenderTexture(
                    computeEffect.outputTexture) == nullptr,
            "Reinitialization retained D3D11 shadow, cluster, or compute resources");

        graphics.Lit().Apply(D3D11Access::Context(graphics));
        Microsoft::WRL::ComPtr<ID3D11PixelShader>
            rebuiltLitPixelShader;
        D3D11Access::Context(graphics)->PSGetShader(
            rebuiltLitPixelShader.ReleaseAndGetAddressOf(),
            nullptr,
            nullptr);
        Microsoft::WRL::ComPtr<ID3D11Device>
            rebuiltLitShaderDevice;
        // 再初期化後にlit shaderがあれば所有deviceを調べます。
        if (rebuiltLitPixelShader)
        {
            rebuiltLitPixelShader->GetDevice(
                rebuiltLitShaderDevice.ReleaseAndGetAddressOf());
        }
        graphics.SkinnedLit().Apply(D3D11Access::Context(graphics));
        Microsoft::WRL::ComPtr<ID3D11PixelShader>
            rebuiltSkinnedLitPixelShader;
        D3D11Access::Context(graphics)->PSGetShader(
            rebuiltSkinnedLitPixelShader.ReleaseAndGetAddressOf(),
            nullptr,
            nullptr);
        Microsoft::WRL::ComPtr<ID3D11Device>
            rebuiltSkinnedLitShaderDevice;
        // 再初期化後にskinned lit shaderがあれば所有deviceを調べます。
        if (rebuiltSkinnedLitPixelShader)
        {
            rebuiltSkinnedLitPixelShader->GetDevice(
                rebuiltSkinnedLitShaderDevice.ReleaseAndGetAddressOf());
        }
        graphics.BeginFrame(resourceClearColor);
        D3D11Access::Context(graphics)->PSSetShader(
            nullptr,
            nullptr,
            0);
        graphics.DrawSky(
            identityMatrix,
            projectionMatrix,
            enabledSkySettings);
        Microsoft::WRL::ComPtr<ID3D11PixelShader>
            rebuiltSkyPixelShader;
        D3D11Access::Context(graphics)->PSGetShader(
            rebuiltSkyPixelShader.ReleaseAndGetAddressOf(),
            nullptr,
            nullptr);
        Microsoft::WRL::ComPtr<ID3D11Device>
            rebuiltSkyShaderDevice;
        // 再初期化後にsky shaderがあれば所有deviceを調べます。
        if (rebuiltSkyPixelShader)
        {
            rebuiltSkyPixelShader->GetDevice(
                rebuiltSkyShaderDevice.ReleaseAndGetAddressOf());
        }
        graphics.EndFrame();
        Require(
            rebuiltLitShaderDevice.Get() == D3D11Access::Device(graphics)
                && rebuiltLitShaderDevice.Get() != previousDevice.Get()
                && rebuiltSkinnedLitShaderDevice.Get()
                    == D3D11Access::Device(graphics)
                && rebuiltSkinnedLitShaderDevice.Get()
                    != previousDevice.Get()
                && rebuiltSkyShaderDevice.Get() == D3D11Access::Device(graphics)
                && rebuiltSkyShaderDevice.Get() != previousDevice.Get(),
            "Reinitialized built-in effects retained the old device");

        // 旧queueは旧ScreenEffectへのraw pointerを持っていました。
        // 新しいeffectを作る前にpost processを通し、queueがcacheより先に空になっていることを描画経路でも確認します。
        graphics.BeginFrame(resourceClearColor);
        graphics.BeginSceneComposition(resourceClearColor);
        graphics.EndSceneComposition(
            LamaPon::BloomSettings{},
            LamaPon::ColorGradingSettings{});
        // emptyQueueWidth: 空queue時のcapture幅。
        std::uint32_t emptyQueueWidth{};
        // emptyQueueHeight: 空queue時のcapture高さ。
        std::uint32_t emptyQueueHeight{};
        // emptyQueuePixels: 空の queue pixel列。
        const auto emptyQueuePixels = graphics.CaptureBackBuffer(
            emptyQueueWidth,
            emptyQueueHeight);
        graphics.EndFrame();
        Require(
            emptyQueueWidth == Width && emptyQueueHeight == Height,
            "The empty post-process queue changed the output size");
        RequirePixelNear(
            emptyQueuePixels,
            Width / 2u,
            Height / 2u,
            { 0u, 0u, 0u },
            "A queued screen effect survived graphics reinitialization");

        // rebuiltMaterialShaderGeneration: 再初期化後のmaterial世代番号。
        std::uint64_t rebuiltMaterialShaderGeneration{};
        shaderError.clear();
        static_cast<void>(graphics.MaterialShader(
            materialShaderPath,
            rebuiltMaterialShaderGeneration,
            shaderError));
        Require(
            rebuiltMaterialShaderGeneration
                    > previousMaterialShaderGeneration
                && shaderError.empty(),
            "The material shader cache did not rebuild monotonically");
        // rebuiltSkinnedMaterialShaderGeneration: 再初期化後のskinned material世代番号。
        std::uint64_t rebuiltSkinnedMaterialShaderGeneration{};
        shaderError.clear();
        // 再初期化後に再生成されたskinned shader。
        auto* const rebuiltSkinnedMaterialShader =
            graphics.SkinnedMaterialShader(
                materialShaderPath,
                rebuiltSkinnedMaterialShaderGeneration,
                shaderError);
        Require(
            rebuiltSkinnedMaterialShader != nullptr
                && rebuiltSkinnedMaterialShader->IsSkinned()
                && rebuiltSkinnedMaterialShaderGeneration
                    > previousSkinnedMaterialShaderGeneration
                && shaderError.empty(),
            "The skinned material shader cache did not rebuild monotonically");
        rebuiltSkinnedMaterialShader->Apply(
            D3D11Access::Context(graphics));
        Microsoft::WRL::ComPtr<ID3D11PixelShader>
            rebuiltSkinnedMaterialPixelShader;
        D3D11Access::Context(graphics)->PSGetShader(
            rebuiltSkinnedMaterialPixelShader.ReleaseAndGetAddressOf(),
            nullptr,
            nullptr);
        Microsoft::WRL::ComPtr<ID3D11Device>
            rebuiltSkinnedMaterialShaderDevice;
        // 再初期化後にskinned material shaderがあれば所有deviceを調べます。
        if (rebuiltSkinnedMaterialPixelShader)
        {
            rebuiltSkinnedMaterialPixelShader->GetDevice(
                rebuiltSkinnedMaterialShaderDevice.ReleaseAndGetAddressOf());
        }
        Require(
            rebuiltSkinnedMaterialShaderDevice.Get()
                    == D3D11Access::Device(graphics)
                && rebuiltSkinnedMaterialShaderDevice.Get()
                    != previousDevice.Get(),
            "The rebuilt skinned material shader retained the old device");

        computeError.clear();
        Require(
            graphics.DispatchComputeEffect(
                computeEffect,
                &computeError),
            ("The rebuilt compute shader did not run: "
                + computeError).c_str());
        // 再初期化後に再生成されたnative compute target。
        const auto* const rebuiltComputeTarget =
            graphics.FindRenderTexture(computeEffect.outputTexture);
        // rebuiltComputeView: 再初期化後のcompute view。
        const auto rebuiltComputeView = rebuiltComputeTarget != nullptr
            ? rebuiltComputeTarget->DisplayViewHandle()
            : LamaPon::GraphicsViewHandle{};
        Require(
            rebuiltComputeView
                && rebuiltComputeView != previousComputeView
                && graphics.IsGraphicsViewCurrent(rebuiltComputeView),
            "The compute shader cache did not rebuild on the current device");
        // rebuiltComputePixel: 再初期化後のcompute pixel。
        const auto rebuiltComputePixel = CaptureTexturePixel(
            graphics,
            rebuiltComputeView,
            2,
            8);
        Require(
            std::abs(rebuiltComputePixel[0] - 0.75f) <= 0.02f
                && rebuiltComputePixel[1] <= 0.02f
                && rebuiltComputePixel[2] <= 0.02f,
            "The compute shader did not write through the current context");
        // rebuiltSpriteShaderGeneration: 再初期化後のsprite世代番号。
        std::uint64_t rebuiltSpriteShaderGeneration{};
        shaderError.clear();
        Require(
            graphics.ApplyCustomPixelShader(
                spriteShaderPath,
                shaderParameters,
                &rebuiltSpriteShaderGeneration,
                &shaderError)
                && rebuiltSpriteShaderGeneration
                    > previousSpriteShaderGeneration
                && shaderError.empty(),
            "The sprite shader cache did not rebuild monotonically");
        // rebuiltScreenShaderGeneration: 再初期化後のscreen世代番号。
        std::uint64_t rebuiltScreenShaderGeneration{};
        shaderError.clear();
        Require(
            graphics.QueueScreenEffect(
                queuedScreenEffect,
                &rebuiltScreenShaderGeneration,
                &shaderError)
                && rebuiltScreenShaderGeneration
                    > previousScreenShaderGeneration
                && shaderError.empty(),
            "The screen shader cache did not rebuild monotonically");
        graphics.BeginFrame(resourceClearColor);
        graphics.BeginSceneComposition(resourceClearColor);
        graphics.EndSceneComposition(
            LamaPon::BloomSettings{},
            LamaPon::ColorGradingSettings{});
        // rebuiltScreenWidth: 再初期化後のscreen capture幅。
        std::uint32_t rebuiltScreenWidth{};
        // rebuiltScreenHeight: 再初期化後のscreen capture高さ。
        std::uint32_t rebuiltScreenHeight{};
        // rebuiltScreenPixels: 再構築後の screen pixel列。
        const auto rebuiltScreenPixels = graphics.CaptureBackBuffer(
            rebuiltScreenWidth,
            rebuiltScreenHeight);
        graphics.EndFrame();
        // rebuiltScreenCenter: 再初期化後のscreen中心pixel。
        const auto rebuiltScreenCenter =
            (static_cast<std::size_t>(Height / 2u) * Width
                + Width / 2u) * 4u;
        Require(
            rebuiltScreenWidth == Width
                && rebuiltScreenHeight == Height
                && rebuiltScreenCenter + 2u
                    < rebuiltScreenPixels.size()
                && (static_cast<unsigned int>(
                        rebuiltScreenPixels[rebuiltScreenCenter])
                    + static_cast<unsigned int>(
                        rebuiltScreenPixels[rebuiltScreenCenter + 1u])
                    + static_cast<unsigned int>(
                        rebuiltScreenPixels[rebuiltScreenCenter + 2u]))
                    > 300u,
            "The rebuilt screen shader cache did not render");

        // stalePixelShaderResource: 破棄後に残るpixel shader resource。
        const std::array stalePixelShaderResource{
            previousWhiteView
        };
        Require(
            graphics.TryBindPixelShaderResources(
                PixelShaderResourceTestSlot,
                stalePixelShaderResource,
                rebuiltWhiteView)
                && CaptureBoundPixelShaderResource(
                    graphics,
                    PixelShaderResourceTestSlot).Get()
                    == rebuiltWhiteD3D11View,
            "A stale pixel shader resource did not use the current fallback");
        Require(
            graphics.TryBindPixelShaderResources(
                PixelShaderResourceTestSlot,
                stalePixelShaderResource,
                previousWhiteView)
                && CaptureBoundPixelShaderResource(
                    graphics,
                    PixelShaderResourceTestSlot) == nullptr,
            "Invalid pixel shader resource and fallback did not bind null");
        Require(
            graphics.TryBindPixelShaderResources(
                PixelShaderResourceTestSlot,
                missingPixelShaderResource,
                rebuiltWhiteView),
            "The pixel shader resource baseline could not be restored");
        // overflowPixelShaderResources: overflow pixel shader resource。
        const std::array overflowPixelShaderResources{
            rebuiltWhiteView,
            rebuiltWhiteView
        };
        Require(
            !graphics.TryBindPixelShaderResources(
                PixelShaderResourceTestSlot,
                overflowPixelShaderResources,
                rebuiltWhiteView)
                && CaptureBoundPixelShaderResource(
                    graphics,
                    PixelShaderResourceTestSlot).Get()
                    == rebuiltWhiteD3D11View,
            "An overflowing pixel shader resource range changed pipeline state");
        Require(
            graphics.TryBindPixelShaderResources(
                PixelShaderResourceTestSlot,
                std::span<const LamaPon::GraphicsViewHandle>{})
                && CaptureBoundPixelShaderResource(
                    graphics,
                    PixelShaderResourceTestSlot).Get()
                    == rebuiltWhiteD3D11View,
            "An empty pixel shader resource range was not a no-op");
        Require(
            graphics.TryBindPixelShaderResources(
                PixelShaderResourceTestSlot,
                missingPixelShaderResource)
                && CaptureBoundPixelShaderResource(
                    graphics,
                    PixelShaderResourceTestSlot) == nullptr,
            "Neutral pixel shader resource cleanup failed");
        Require(
            graphics.StartupRenderingApi()
                    == LamaPon::RenderingApi::DirectX11
                && graphics.ActiveRenderingApi()
                    == LamaPon::RenderingApi::DirectX11
                && graphics.RenderingApiFallback()
                    == LamaPon::RenderingApiFallbackReason::None
                && rebuiltWhiteD3D11View != nullptr
                && D3D11Access::AdditiveBlendPreservingAlpha(graphics) != nullptr
                && D3D11Access::Device(graphics) != previousDevice.Get(),
            "GraphicsDevice reinitialization did not rebuild DirectX 11 resources");
        Require(
            previousWhiteTexture
                && previousWhiteView
                && previousInstanceBuffer,
            "Backend shutdown invalidated externally owned handle lifetimes");
        Require(
            D3D11Access::TryResolveD3D11ShaderResourceView(graphics,
                previousWhiteView) == nullptr,
            "The non-throwing shader view resolver accepted a stale handle");
        Require(
            D3D11Access::TryResolveD3D11ShaderResourceView(graphics,
                previousWhiteResources) == nullptr,
            "A stale texture snapshot fell back to its old raw D3D11 view");
        RequireThrowsExactly<std::invalid_argument>(
            [&]
            {
                graphics.BindVertexBuffer(
                    previousInstanceBuffer,
                    InstanceBufferTestSlot,
                    InstanceBufferTestStride);
            },
            "A buffer from the previous backend generation was accepted");

        // rebuiltInstanceHandle: 再初期化後のinstance handle。
        const auto rebuiltInstanceHandle =
            graphics.AcquireInstanceBufferHandle(instanceBytes);
        // reusedRebuiltInstanceHandle: 再初期化後に再利用したinstance handle。
        const auto reusedRebuiltInstanceHandle =
            graphics.AcquireInstanceBufferHandle(instanceBytes);
        graphics.BindVertexBuffer(
            rebuiltInstanceHandle,
            InstanceBufferTestSlot,
            InstanceBufferTestStride);
        // rebuiltBoundInstanceBuffer: 再構築後の bind済み instance buffer。
        const auto rebuiltBoundInstanceBuffer =
            CaptureBoundVertexBuffer(
                graphics,
                InstanceBufferTestSlot);
        Require(
            rebuiltInstanceHandle
                && rebuiltInstanceHandle != previousInstanceBuffer
                && reusedRebuiltInstanceHandle
                    == rebuiltInstanceHandle
                && graphics.WhiteTextureHandle()
                    != previousWhiteTexture
                && rebuiltWhiteView
                    != previousWhiteView
                && rebuiltBoundInstanceBuffer.buffer
                && rebuiltBoundInstanceBuffer.buffer.Get()
                    != previousBoundInstanceBuffer.buffer.Get(),
            "GraphicsDevice reinitialization did not rebuild neutral resources");

        // grownInstanceData: capacity拡張後に送るinstance data。
        std::vector<std::byte> grownInstanceData(
            8192,
            std::byte{ 0x2a });
        // grownInstanceHandle: capacity拡張後のinstance handle。
        const auto grownInstanceHandle =
            graphics.AcquireInstanceBufferHandle(grownInstanceData);
        graphics.BindVertexBuffer(
            grownInstanceHandle,
            InstanceBufferTestSlot,
            InstanceBufferTestStride);
        // grownBoundInstanceBuffer: 拡張後の bind済み instance buffer。
        const auto grownBoundInstanceBuffer =
            CaptureBoundVertexBuffer(
                graphics,
                InstanceBufferTestSlot);
        graphics.BindVertexBuffer(
            rebuiltInstanceHandle,
            InstanceBufferTestSlot,
            InstanceBufferTestStride);
        // retainedRebuiltInstanceBuffer: 再初期化後も保持するinstance buffer。
        const auto retainedRebuiltInstanceBuffer =
            CaptureBoundVertexBuffer(
                graphics,
                InstanceBufferTestSlot);
        graphics.BindVertexBuffer(
            grownInstanceHandle,
            InstanceBufferTestSlot,
            InstanceBufferTestStride);
        Require(
            grownInstanceHandle
                && grownInstanceHandle != rebuiltInstanceHandle
                && grownBoundInstanceBuffer.buffer
                && grownBoundInstanceBuffer.buffer.Get()
                    != rebuiltBoundInstanceBuffer.buffer.Get()
                && retainedRebuiltInstanceBuffer.buffer.Get()
                    == rebuiltBoundInstanceBuffer.buffer.Get(),
            "Growing a neutral buffer invalidated an externally held handle");

        // API非依存texture契約のinitial upload、mip範囲view、後続update、入力検証をD3D11/WARP実装に対して確認します。
        const std::array<std::uint8_t, 16> textureMip0{
            0xffu, 0x00u, 0x00u, 0xffu,
            0x00u, 0xffu, 0x00u, 0xffu,
            0x00u, 0x00u, 0xffu, 0xffu,
            0xffu, 0xffu, 0xffu, 0xffu
        };
        // textureMip1: mip 1へ書き込むRGBA pixel data。
        const std::array<std::uint8_t, 4> textureMip1{
            0x7fu, 0x7fu, 0x7fu, 0xffu
        };
        // textureInitialData: texture作成時に渡す初期pixel data。
        const std::array textureInitialData{
            LamaPon::GraphicsTextureSubresourceData{
                std::as_bytes(std::span{ textureMip0 }),
                8,
                16
            },
            LamaPon::GraphicsTextureSubresourceData{
                std::as_bytes(std::span{ textureMip1 }),
                4,
                4
            }
        };
        // textureDescription: texture descriptor。
        const LamaPon::GraphicsTexture2DDescription textureDescription{
            2,
            2,
            2,
            LamaPon::GraphicsTextureFormat::Rgba8Unorm,
            LamaPon::GraphicsTextureUpdateMode::Immutable
        };
        // neutralTexture: API-neutral texture。
        const auto neutralTexture = graphics.CreateTexture2D(
            textureDescription,
            textureInitialData);
        // fullTextureView: 全mipを公開するshader resource view。
        const auto fullTextureView = graphics.CreateShaderResourceView(
            neutralTexture,
            LamaPon::GraphicsTextureViewDescription{ 0, 2 });
        // smallestMipView: 最小mipだけを公開するview。
        const auto smallestMipView = graphics.CreateShaderResourceView(
            neutralTexture,
            LamaPon::GraphicsTextureViewDescription{ 1, 1 });
        // 最小mip専用に作成したnative texture view。
        auto* const nativeSmallestMipView =
            D3D11Access::TryResolveD3D11ShaderResourceView(graphics, smallestMipView);
        Require(
            nativeSmallestMipView != nullptr,
            "The neutral texture mip view did not resolve to D3D11");
        // mip viewが公開する範囲を検査するdescriptorです。
        D3D11_SHADER_RESOURCE_VIEW_DESC smallestMipDescription{};
        nativeSmallestMipView->GetDesc(&smallestMipDescription);
        Require(
            neutralTexture
                && fullTextureView
                && fullTextureView.Kind()
                    == LamaPon::GraphicsViewKind::ShaderResource
                && smallestMipDescription.ViewDimension
                    == D3D11_SRV_DIMENSION_TEXTURE2D
                && smallestMipDescription.Texture2D.MostDetailedMip == 1
                && smallestMipDescription.Texture2D.MipLevels == 1,
            "The neutral texture mip view did not preserve its range");

        // updatedTextureMip0: 更新後にreadbackするmip 0のdata。
        const std::array<std::uint8_t, 16> updatedTextureMip0{
            0x20u, 0x30u, 0x40u, 0xffu,
            0x20u, 0x30u, 0x40u, 0xffu,
            0x20u, 0x30u, 0x40u, 0xffu,
            0x20u, 0x30u, 0x40u, 0xffu
        };
        // updateableTexture: mip更新を受けるtexture resource。
        const auto updateableTexture = graphics.CreateTexture2D(
            LamaPon::GraphicsTexture2DDescription{
                2,
                2,
                1,
                LamaPon::GraphicsTextureFormat::Rgba8Unorm,
                LamaPon::GraphicsTextureUpdateMode::PerMipUpdate
            },
            {});
        graphics.UpdateTexture2D(
            updateableTexture,
            0,
            LamaPon::GraphicsTextureSubresourceData{
                std::as_bytes(std::span{ updatedTextureMip0 }),
                8,
                16
            });
        RequireThrowsExactly<std::invalid_argument>(
            [&]
            {
                graphics.UpdateTexture2D(
                    neutralTexture,
                    0,
                    LamaPon::GraphicsTextureSubresourceData{
                        std::as_bytes(std::span{ updatedTextureMip0 }),
                        8,
                        16
                    });
            },
            "An immutable neutral texture accepted a later update");
        RequireThrowsExactly<std::invalid_argument>(
            [&]
            {
                static_cast<void>(graphics.CreateTexture2D(
                    LamaPon::GraphicsTexture2DDescription{
                        0,
                        2,
                        1,
                        LamaPon::GraphicsTextureFormat::Rgba8Unorm
                    },
                    {}));
            },
            "A zero-width neutral texture was accepted");
        RequireThrowsExactly<std::invalid_argument>(
            [&]
            {
                // shortMip: 不足mip数を検証するfixture。
                const std::array shortMip{
                    LamaPon::GraphicsTextureSubresourceData{
                        std::as_bytes(std::span{ textureMip1 }),
                        8,
                        4
                    }
                };
                static_cast<void>(graphics.CreateTexture2D(
                    LamaPon::GraphicsTexture2DDescription{
                        2,
                        2,
                        1,
                        LamaPon::GraphicsTextureFormat::Rgba8Unorm
                    },
                    shortMip));
            },
            "A truncated neutral texture subresource was accepted");
        RequireThrowsExactly<std::invalid_argument>(
            [&]
            {
                static_cast<void>(graphics.CreateShaderResourceView(
                    neutralTexture,
                    LamaPon::GraphicsTextureViewDescription{ 1, 2 }));
            },
            "An out-of-range neutral texture view was accepted");

        // Baked GIで使うimmutable 3D textureも、生成・view・所有・転送内容をAPI非依存handle経由で保ちます。
        const std::array<std::uint16_t, 32> texture3DVoxels{
            0x0000u, 0x0001u, 0x0002u, 0x0003u,
            0x0010u, 0x0011u, 0x0012u, 0x0013u,
            0x0020u, 0x0021u, 0x0022u, 0x0023u,
            0x0030u, 0x0031u, 0x0032u, 0x0033u,
            0x0100u, 0x0101u, 0x0102u, 0x0103u,
            0x0110u, 0x0111u, 0x0112u, 0x0113u,
            0x0120u, 0x0121u, 0x0122u, 0x0123u,
            0x0130u, 0x0131u, 0x0132u, 0x0133u
        };
        // texture3DInitialData: 3D texture作成時の初期pixel data。
        const std::array texture3DInitialData{
            LamaPon::GraphicsTextureSubresourceData{
                std::as_bytes(std::span{ texture3DVoxels }),
                16,
                32
            }
        };
        // neutralTexture3D: API-neutral texture 3 d。
        auto neutralTexture3D = graphics.CreateTexture3D(
            LamaPon::GraphicsTexture3DDescription{
                2,
                2,
                2,
                1,
                LamaPon::GraphicsTextureFormat::Rgba16Float
            },
            texture3DInitialData);
        // texture3DView: 3D textureを公開するshader resource view。
        const auto texture3DView = graphics.CreateShaderResourceView(
            neutralTexture3D,
            LamaPon::GraphicsTextureViewDescription{ 0, 1 });
        // 3D textureから作成したnative shader view。
        auto* const nativeTexture3DView =
            D3D11Access::TryResolveD3D11ShaderResourceView(graphics, texture3DView);
        Require(
            neutralTexture3D
                && texture3DView
                && texture3DView.Kind()
                    == LamaPon::GraphicsViewKind::ShaderResource
                && nativeTexture3DView != nullptr,
            "The neutral Texture3D view did not resolve to D3D11");

        // 3D texture viewの公開範囲を検査するdescriptorです。
        D3D11_SHADER_RESOURCE_VIEW_DESC texture3DViewDescription{};
        nativeTexture3DView->GetDesc(&texture3DViewDescription);
        // native 3D viewの基底resource。
        Microsoft::WRL::ComPtr<ID3D11Resource> texture3DResource;
        nativeTexture3DView->GetResource(
            texture3DResource.ReleaseAndGetAddressOf());
        // shader viewから解決したnative 3D texture。
        Microsoft::WRL::ComPtr<ID3D11Texture3D> nativeTexture3D;
        Require(
            SUCCEEDED(texture3DResource.As(&nativeTexture3D)),
            "The neutral Texture3D view did not own a 3D texture");
        // native textureが3Dか確認するdescriptorです。
        D3D11_TEXTURE3D_DESC nativeTexture3DDescription{};
        nativeTexture3D->GetDesc(&nativeTexture3DDescription);
        Require(
            texture3DViewDescription.Format
                    == DXGI_FORMAT_R16G16B16A16_FLOAT
                && texture3DViewDescription.ViewDimension
                    == D3D11_SRV_DIMENSION_TEXTURE3D
                && texture3DViewDescription.Texture3D.MostDetailedMip == 0
                && texture3DViewDescription.Texture3D.MipLevels == 1
                && nativeTexture3DDescription.Width == 2
                && nativeTexture3DDescription.Height == 2
                && nativeTexture3DDescription.Depth == 2
                && nativeTexture3DDescription.MipLevels == 1
                && nativeTexture3DDescription.Format
                    == DXGI_FORMAT_R16G16B16A16_FLOAT
                && nativeTexture3DDescription.Usage
                    == D3D11_USAGE_IMMUTABLE,
            "The neutral Texture3D description was not preserved");

        // stagingTexture3DDescription: staging texture 3 d descriptor。
        auto stagingTexture3DDescription = nativeTexture3DDescription;
        stagingTexture3DDescription.Usage = D3D11_USAGE_STAGING;
        stagingTexture3DDescription.BindFlags = 0;
        stagingTexture3DDescription.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        stagingTexture3DDescription.MiscFlags = 0;
        // readback用staging 3D texture。
        Microsoft::WRL::ComPtr<ID3D11Texture3D> stagingTexture3D;
        Require(
            SUCCEEDED(D3D11Access::Device(graphics)->CreateTexture3D(
                &stagingTexture3DDescription,
                nullptr,
                stagingTexture3D.ReleaseAndGetAddressOf())),
            "The Texture3D readback resource could not be created");
        D3D11Access::Context(graphics)->CopyResource(
            stagingTexture3D.Get(),
            nativeTexture3D.Get());
        // CPU readbackした3D textureのmapped領域です。
        D3D11_MAPPED_SUBRESOURCE mappedTexture3D{};
        Require(
            SUCCEEDED(D3D11Access::Context(graphics)->Map(
                stagingTexture3D.Get(),
                0,
                D3D11_MAP_READ,
                0,
                &mappedTexture3D)),
            "The neutral Texture3D could not be mapped for verification");
        // texture3DContentMatches: 3D texture readback内容の一致結果。
        bool texture3DContentMatches = true;
        // 全depth sliceを順に検証します。
        for (std::uint32_t z{}; z < 2; ++z)
        {
            // 各slice内のrowを順に検証します。
            for (std::uint32_t y{}; y < 2; ++y)
            {
        // CPU readback用にmapした3D texture data。
        const auto* const source = reinterpret_cast<
                    const std::uint16_t*>(
                        static_cast<const std::byte*>(
                            mappedTexture3D.pData)
                        + z * mappedTexture3D.DepthPitch
                        + y * mappedTexture3D.RowPitch);
                // sourceOffset: source buffer内の更新開始byte位置。
                const auto sourceOffset =
                    static_cast<std::size_t>((z * 2 + y) * 8);
                // 各RGBA half値をexpected dataと比較します。
                for (std::size_t value{}; value < 8; ++value)
                {
                    texture3DContentMatches =
                        texture3DContentMatches
                        && source[value]
                            == texture3DVoxels[sourceOffset + value];
                }
            }
        }
        D3D11Access::Context(graphics)->Unmap(stagingTexture3D.Get(), 0);
        Require(
            texture3DContentMatches,
            "The neutral Texture3D upload changed voxel data");

        // depthだけが縮むmip chainも有効です。
        // 2D前提のmip上限計算へ戻らないことと、Texture3Dの部分viewを確認します。
        const std::array<std::uint16_t, 8> depthMip0{
            0x1000u, 0x1001u, 0x1002u, 0x1003u,
            0x1010u, 0x1011u, 0x1012u, 0x1013u
        };
        // depthMip1: depth mipへ書き込むfloat data。
        const std::array<std::uint16_t, 4> depthMip1{
            0x2000u, 0x2001u, 0x2002u, 0x2003u
        };
        // depthMipInitialData: depth texture作成時の初期data。
        const std::array depthMipInitialData{
            LamaPon::GraphicsTextureSubresourceData{
                std::as_bytes(std::span{ depthMip0 }),
                8,
                8
            },
            LamaPon::GraphicsTextureSubresourceData{
                std::as_bytes(std::span{ depthMip1 }),
                8,
                8
            }
        };
        // depthMipTexture3D: depth mipを持つ3D texture。
        const auto depthMipTexture3D = graphics.CreateTexture3D(
            LamaPon::GraphicsTexture3DDescription{
                1,
                1,
                2,
                2,
                LamaPon::GraphicsTextureFormat::Rgba16Float
            },
            depthMipInitialData);
        // depthMipView: depth mipを公開するshader resource view。
        const auto depthMipView = graphics.CreateShaderResourceView(
            depthMipTexture3D,
            LamaPon::GraphicsTextureViewDescription{ 1, 1 });
        // depth pyramidの対象mip native view。
        auto* const nativeDepthMipView =
            D3D11Access::TryResolveD3D11ShaderResourceView(graphics, depthMipView);
        // depth mip viewが公開する範囲のdescriptorです。
        D3D11_SHADER_RESOURCE_VIEW_DESC depthMipViewDescription{};
        // native viewが解決できた場合だけdescriptorを読む。
        if (nativeDepthMipView != nullptr)
        {
            nativeDepthMipView->GetDesc(&depthMipViewDescription);
        }
        Require(
            nativeDepthMipView != nullptr
                && depthMipViewDescription.ViewDimension
                    == D3D11_SRV_DIMENSION_TEXTURE3D
                && depthMipViewDescription.Texture3D.MostDetailedMip == 1
                && depthMipViewDescription.Texture3D.MipLevels == 1,
            "A depth-only Texture3D mip range was not preserved");

        RequireThrowsExactly<std::invalid_argument>(
            [&]
            {
                static_cast<void>(graphics.CreateTexture3D(
                    LamaPon::GraphicsTexture3DDescription{
                        2,
                        2,
                        0,
                        1,
                        LamaPon::GraphicsTextureFormat::Rgba16Float
                    },
                    texture3DInitialData));
            },
            "A zero-depth neutral Texture3D was accepted");
        RequireThrowsExactly<std::invalid_argument>(
            [&]
            {
                static_cast<void>(graphics.CreateTexture3D(
                    LamaPon::GraphicsTexture3DDescription{
                        D3D11_REQ_TEXTURE3D_U_V_OR_W_DIMENSION + 1u,
                        1,
                        1,
                        1,
                        LamaPon::GraphicsTextureFormat::Rgba16Float
                    },
                    texture3DInitialData));
            },
            "An oversized neutral Texture3D was accepted");
        RequireThrowsExactly<std::invalid_argument>(
            [&]
            {
                static_cast<void>(graphics.CreateTexture3D(
                    LamaPon::GraphicsTexture3DDescription{
                        2,
                        2,
                        2,
                        1,
                        LamaPon::GraphicsTextureFormat::Rgba16Float
                    },
                    {}));
            },
            "A neutral Texture3D without subresources was accepted");
        RequireThrowsExactly<std::invalid_argument>(
            [&]
            {
                // invalidInitialData: 不正なinitial dataによる作成拒否を試す値。
                const std::array invalidInitialData{
                    LamaPon::GraphicsTextureSubresourceData{
                        std::as_bytes(std::span{ texture3DVoxels }),
                        15,
                        32
                    }
                };
                static_cast<void>(graphics.CreateTexture3D(
                    LamaPon::GraphicsTexture3DDescription{
                        2,
                        2,
                        2,
                        1,
                        LamaPon::GraphicsTextureFormat::Rgba16Float
                    },
                    invalidInitialData));
            },
            "A neutral Texture3D with a short row pitch was accepted");
        RequireThrowsExactly<std::invalid_argument>(
            [&]
            {
                // invalidInitialData: 不正なinitial dataによる作成拒否を試す値。
                const std::array invalidInitialData{
                    LamaPon::GraphicsTextureSubresourceData{
                        std::as_bytes(std::span{ texture3DVoxels }),
                        16,
                        31
                    }
                };
                static_cast<void>(graphics.CreateTexture3D(
                    LamaPon::GraphicsTexture3DDescription{
                        2,
                        2,
                        2,
                        1,
                        LamaPon::GraphicsTextureFormat::Rgba16Float
                    },
                    invalidInitialData));
            },
            "A neutral Texture3D with a short slice pitch was accepted");
        RequireThrowsExactly<std::invalid_argument>(
            [&]
            {
                // invalidInitialData: 不正なinitial dataによる作成拒否を試す値。
                const std::array invalidInitialData{
                    LamaPon::GraphicsTextureSubresourceData{
                        std::as_bytes(std::span{ texture3DVoxels })
                            .first(63),
                        16,
                        32
                    }
                };
                static_cast<void>(graphics.CreateTexture3D(
                    LamaPon::GraphicsTexture3DDescription{
                        2,
                        2,
                        2,
                        1,
                        LamaPon::GraphicsTextureFormat::Rgba16Float
                    },
                    invalidInitialData));
            },
            "A truncated neutral Texture3D volume was accepted");
        RequireThrowsExactly<std::invalid_argument>(
            [&]
            {
                static_cast<void>(graphics.CreateShaderResourceView(
                    neutralTexture3D,
                    LamaPon::GraphicsTextureViewDescription{ 1, 1 }));
            },
            "An out-of-range neutral Texture3D view was accepted");
        neutralTexture3D.Reset();
        Require(
            D3D11Access::TryResolveD3D11ShaderResourceView(graphics, texture3DView)
                == nativeTexture3DView,
            "A neutral Texture3D view did not retain its texture");

        // bakedGiCoefficients: baked GI textureへ書く係数。
        const std::array<std::uint16_t, 12> bakedGiCoefficients{
            0x0000u, 0x0001u, 0x0002u, 0x0003u,
            0x0010u, 0x0011u, 0x0012u, 0x0013u,
            0x0020u, 0x0021u, 0x0022u, 0x0023u
        };
        // neutralBakedGiViews: API-neutral baked GI views。
        const auto neutralBakedGiViews =
            graphics.UploadBakedGlobalIlluminationViews(
                1,
                1,
                1,
                bakedGiCoefficients);
        // bakedGiViewsAreTexture3D: baked GI viewが3D textureかの判定。
        bool bakedGiViewsAreTexture3D = true;
        // 各baked GI viewのnative descriptorを検査します。
        for (const auto& view : neutralBakedGiViews)
        {
            // 検査対象baked GI viewのnative handle。
            auto* const nativeView =
                D3D11Access::TryResolveD3D11ShaderResourceView(graphics, view);
            // 各baked GI viewのdimensionを検査するdescriptorです。
            D3D11_SHADER_RESOURCE_VIEW_DESC description{};
            // native viewを解決できない場合は3D判定を失敗させます。
            if (nativeView == nullptr)
            {
                bakedGiViewsAreTexture3D = false;
                // 無効なviewのdescriptor検査を飛ばします。
                continue;
            }
            nativeView->GetDesc(&description);
            bakedGiViewsAreTexture3D = bakedGiViewsAreTexture3D
                && view.Kind()
                    == LamaPon::GraphicsViewKind::ShaderResource
                && description.Format
                    == DXGI_FORMAT_R16G16B16A16_FLOAT
                && description.ViewDimension
                    == D3D11_SRV_DIMENSION_TEXTURE3D;
        }
        Require(
            bakedGiViewsAreTexture3D,
            "Baked GI upload did not create three neutral Texture3D views");
        // invalidBakedGiViews: 不正なbaked GI viewの拒否確認用。
        const auto invalidBakedGiViews =
            graphics.UploadBakedGlobalIlluminationViews(
                1,
                1,
                1,
                std::span{ bakedGiCoefficients }.first<11>());
        Require(
            !invalidBakedGiViews[0]
                && !invalidBakedGiViews[1]
                && !invalidBakedGiViews[2],
            "An invalid Baked GI payload returned partial neutral views");

        // RuntimeのAssetManagerはactive Backendを受け取り、通常画像・文字・DDSの所有権をneutral handleへ置きます。
        // raw SRVは同じhandleを解決したDirectX 11互換mirrorでなければなりません。
        auto& assets = graphics.Assets();
        // builtInTexture: 組み込みtextureの参照。
        const auto builtInTexture = assets.LoadTexture(
            L"builtin/circle");
        // builtInResources: built-in in resource。
        const auto builtInResources =
            builtInTexture->resources.Acquire();
        Require(
            builtInResources != nullptr
                && builtInResources->texture
                && builtInResources->shaderResourceView
                && builtInResources->d3d11ShaderResourceView != nullptr
                && D3D11Access::TryResolveD3D11ShaderResourceView(graphics,
                    builtInResources->shaderResourceView)
                    == builtInResources->d3d11ShaderResourceView.Get(),
            "Built-in texture handles diverged from the D3D11 mirror");
        // textTexture: font glyph textureの参照。
        const auto textTexture = assets.LoadTextTexture(
            "Rendering API",
            "Yu Gothic UI",
            18.0f);
        // textResources: text resource。
        const auto textResources =
            textTexture->resources.Acquire();
        Require(
            textResources != nullptr
                && textResources->texture
                && textResources->shaderResourceView
                && textResources->d3d11ShaderResourceView != nullptr
                && D3D11Access::TryResolveD3D11ShaderResourceView(graphics,
                    textResources->shaderResourceView)
                    == textResources->d3d11ShaderResourceView.Get(),
            "Text texture handles diverged from the D3D11 mirror");

        // writerがA/Bを繰り返し公開している間も、readerにはtexture・view・compatibility mirrorが必ず同じ世代の組として見えることを確認します。
        LamaPon::TextureResourceBinding concurrentBinding;
        // resourcesA: resource a。
        const auto resourcesA = *builtInResources;
        // resourcesB: resource b。
        const auto resourcesB = *textResources;
        concurrentBinding.Publish(resourcesA);
        // concurrentPhase: reader/writer同期用phase。
        std::atomic_int concurrentPhase{};
        // writerFinished: writer threadの完了flag。
        std::atomic_bool writerFinished{};
        // coherentSnapshots: 読み取ったsnapshotの整合性結果。
        std::atomic_bool coherentSnapshots{ true };
        // matchesSnapshot: resource組とsnapshotの一致判定。
        const auto matchesSnapshot =
            [](const std::shared_ptr<
                    const LamaPon::TextureResourceSnapshot>& current,
                const LamaPon::TextureResourceSnapshot& expected)
            {
                // resource handleと各GPU viewが期待値に一致するか返します。
                return current != nullptr
                    && current->texture == expected.texture
                    && current->shaderResourceView
                        == expected.shaderResourceView
                    && current->d3d11ShaderResourceView.Get()
                        == expected.d3d11ShaderResourceView.Get();
            };
        // snapshotWriter: resourceを更新するwriter thread。
        std::thread snapshotWriter(
            [&]
            {
                // 最初のB/Aはreaderのackを待ち、別threadで両世代を必ず観測させます。
                // その後は同期せずpublishを繰り返します。
                concurrentBinding.Publish(resourcesB);
                concurrentPhase.store(1, std::memory_order_release);
                // writerの次のpublish完了までreaderを待たせます。
                while (concurrentPhase.load(std::memory_order_acquire) < 2)
                {
                    std::this_thread::yield();
                }
                concurrentBinding.Publish(resourcesA);
                concurrentPhase.store(3, std::memory_order_release);
                // readerが検証を終えるまで次のpublishを待ちます。
                while (concurrentPhase.load(std::memory_order_acquire) < 5)
                {
                    std::this_thread::yield();
                }
                // 固定回数のread/writeを繰り返して競合を発生させます。
                for (int index = 0; index < 20000; ++index)
                {
                    concurrentBinding.Publish(
                        (index & 1) == 0
                            ? resourcesA
                            : resourcesB);
                }
                writerFinished.store(true, std::memory_order_release);
            });
        // snapshotReader: snapshotを検査するreader thread。
        std::thread snapshotReader(
            [&]
            {
                // 初回publish前にreaderが進まないよう待機します。
                while (concurrentPhase.load(std::memory_order_acquire) < 1)
                {
                    std::this_thread::yield();
                }
                // 初回snapshotがresource組Bと一致するか検査します。
                if (!matchesSnapshot(
                    concurrentBinding.Acquire(),
                    resourcesB))
                {
                    coherentSnapshots.store(false);
                }
                concurrentPhase.store(2, std::memory_order_release);
                // writerが次のresource組をpublishするまで待機します。
                while (concurrentPhase.load(std::memory_order_acquire) < 3)
                {
                    std::this_thread::yield();
                }
                // 次snapshotがresource組Aと一致するか検査します。
                if (!matchesSnapshot(
                    concurrentBinding.Acquire(),
                    resourcesA))
                {
                    coherentSnapshots.store(false);
                }
                concurrentPhase.store(5, std::memory_order_release);
                // writer完了後の最終snapshotまで検査を続けます。
                while (!writerFinished.load(std::memory_order_acquire))
                {
                    // current: 現在読み取ったresource snapshot。
                    const auto current = concurrentBinding.Acquire();
                    // 取得値がどちらの完全なresource組にも属さない場合は失敗です。
                    if (!matchesSnapshot(current, resourcesA)
                        && !matchesSnapshot(current, resourcesB))
                    {
                        coherentSnapshots.store(
                            false,
                            std::memory_order_relaxed);
                        // 不整合snapshotを見つけたらreader loopを終了します。
                        break;
                    }
                }
            });
        snapshotWriter.join();
        snapshotReader.join();
        Require(
            coherentSnapshots.load(std::memory_order_relaxed),
            "Concurrent texture publication exposed a torn snapshot");

        // ddsTexture: DDS load対象のtexture。
        const auto ddsTexture = assets.LoadTexture(
            std::filesystem::path{ LAMAPON_TEST_ASSET_DIR }
                / L"models/arrow.fbm_arrow.dds");
        // ddsResources: dds resource。
        const auto ddsResources =
            ddsTexture->resources.Acquire();
        Require(
            ddsResources != nullptr
                && ddsResources->texture
                && ddsResources->shaderResourceView
                && ddsResources->d3d11ShaderResourceView != nullptr
                && D3D11Access::TryResolveD3D11ShaderResourceView(graphics,
                    ddsResources->shaderResourceView)
                    == ddsResources->d3d11ShaderResourceView.Get(),
            "DDS import did not enter the active backend generation");

        assets.SetProgressiveUploadThreshold(1);
        // progressiveTexture: 段階loadを検証するtexture。
        const auto progressiveTexture = assets.LoadTexture(
            std::filesystem::path{ LAMAPON_TEST_ASSET_DIR }
                / L"textures/LamaPonEngineLogo.png");
        // placeholderResources: placeholder resource。
        const auto placeholderResources =
            progressiveTexture->resources.Acquire();
        Require(placeholderResources != nullptr,
            "Progressive loading did not publish a resource snapshot");
        // placeholderTextureHandle: placeholder textureのhandle。
        const auto placeholderTextureHandle =
            placeholderResources->texture;
        // placeholderViewHandle: placeholder viewのhandle。
        const auto placeholderViewHandle =
            placeholderResources->shaderResourceView;
        Require(
            placeholderTextureHandle
                && placeholderViewHandle
                && assets.PendingTextureUploadCount() == 1u,
            "Backend-aware progressive loading did not publish a placeholder");
        assets.PumpTextureUploads(1);
        // firstProgressiveResources: 初回の progressive resource。
        const auto firstProgressiveResources =
            progressiveTexture->resources.Acquire();
        Require(
            firstProgressiveResources != nullptr
                && firstProgressiveResources->texture
                    != placeholderTextureHandle
                && firstProgressiveResources->shaderResourceView
                    != placeholderViewHandle
                && D3D11Access::TryResolveD3D11ShaderResourceView(graphics,
                    firstProgressiveResources->shaderResourceView)
                    == firstProgressiveResources
                        ->d3d11ShaderResourceView.Get()
                && D3D11Access::TryResolveD3D11ShaderResourceView(graphics,
                    placeholderViewHandle) != nullptr,
            "The first progressive upload did not transactionally publish "
            "the final texture generation");
        // upload queueが空になるまで上限回数だけpumpします。
        for (int index = 0;
            index < 64
                && assets.PendingTextureUploadCount() != 0;
            ++index)
        {
            assets.PumpTextureUploads(1u << 30);
        }
        // finalProgressiveResources: 最終の progressive resource。
        const auto finalProgressiveResources =
            progressiveTexture->resources.Acquire();
        Require(
            assets.PendingTextureUploadCount() == 0
                && finalProgressiveResources != nullptr
                && finalProgressiveResources->texture
                    != placeholderTextureHandle
                && D3D11Access::TryResolveD3D11ShaderResourceView(graphics,
                    finalProgressiveResources->shaderResourceView)
                    == finalProgressiveResources
                        ->d3d11ShaderResourceView.Get(),
            "Backend-aware progressive loading did not publish its final view");
        assets.SetProgressiveUploadThreshold(
            LamaPon::AssetManager::DefaultProgressiveUploadThreshold);

        // colorVariant: color texture variant。
        const auto colorVariant = assets.LoadTexture(
            L"builtin/triangle",
            LamaPon::TextureLoader::TextureUsage::Color);
        // normalVariant: normal texture variant。
        const auto normalVariant = assets.LoadTexture(
            L"builtin/triangle",
            LamaPon::TextureLoader::TextureUsage::NormalMap);
        // dataVariant: data texture variant。
        const auto dataVariant = assets.LoadTexture(
            L"builtin/triangle",
            LamaPon::TextureLoader::TextureUsage::DataMap);
        assets.Invalidate(L"builtin/triangle");
        Require(
            assets.LoadTexture(
                L"builtin/triangle",
                LamaPon::TextureLoader::TextureUsage::Color)
                    != colorVariant
                && assets.LoadTexture(
                    L"builtin/triangle",
                    LamaPon::TextureLoader::TextureUsage::NormalMap)
                    != normalVariant
                && assets.LoadTexture(
                    L"builtin/triangle",
                    LamaPon::TextureLoader::TextureUsage::DataMap)
                    != dataVariant,
            "Texture invalidation retained a usage-specific cache variant");

        // white texture viewが所有するdevice。
        Microsoft::WRL::ComPtr<ID3D11Device> whiteDevice;
        // additive blend stateが所有するdevice。
        Microsoft::WRL::ComPtr<ID3D11Device> blendDevice;
        // instance bufferが所有するdevice。
        Microsoft::WRL::ComPtr<ID3D11Device> instanceDevice;
        rebuiltWhiteD3D11View->GetDevice(
            whiteDevice.ReleaseAndGetAddressOf());
        D3D11Access::AdditiveBlendPreservingAlpha(graphics)->GetDevice(
            blendDevice.ReleaseAndGetAddressOf());
        grownBoundInstanceBuffer.buffer->GetDevice(
            instanceDevice.ReleaseAndGetAddressOf());
        Require(
            whiteDevice.Get() == D3D11Access::Device(graphics)
                && blendDevice.Get() == D3D11Access::Device(graphics)
                && instanceDevice.Get() == D3D11Access::Device(graphics),
            "Reinitialized compatibility resources belong to the old device");
        // 別backend由来として拒否するoutput state。
        TestGraphicsOutputState foreignOutputState;
        RequireThrowsExactly<std::invalid_argument>(
            [&]
            {
                graphics.RestoreOutputState(
                    foreignOutputState);
            },
            "Output state from another backend must be rejected");

        // ShadowMap::Begin/Endが従来から持つsilent no-opを、Backend経由でも維持します。
        LamaPon::ShadowMap emptyShadowMap;
        graphics.BeginShadowMap(emptyShadowMap, 0);
        graphics.EndShadowMap(emptyShadowMap);

        // ライトが無いフレームは、前回値を残さず無効へ戻します。
        LamaPon::LightingState emptyClusteredLighting;
        emptyClusteredLighting.clustered.enabled = true;
        emptyClusteredLighting.clustered.lightCount = 123u;
        // emptyClusteredIdentity: 未初期化clustered lighting用identity。
        const auto emptyClusteredIdentity =
            DirectX::XMMatrixIdentity();
        graphics.UpdateClusteredLights(
            emptyClusteredLighting,
            emptyClusteredIdentity,
            emptyClusteredIdentity,
            Width,
            Height);
        Require(
            !emptyClusteredLighting.clustered.enabled
                && emptyClusteredLighting.clustered.lightCount == 0u
                && !emptyClusteredLighting.clustered.lights
                && !emptyClusteredLighting.clustered.lightIndices
                && !emptyClusteredLighting.clustered.clusterCounts,
            "Empty clustered lighting must clear the previous result");

        // display targetへ描画するclear color。
        constexpr float displayColor[]{
            0.1f, 0.85f, 0.2f, 1.0f };
        // sprite pass前のcamera matrixを復元確認に使います。
        const DirectX::XMFLOAT4X4 historyViewProjection{
            1.0f, 2.0f, 3.0f, 4.0f,
            5.0f, 6.0f, 7.0f, 8.0f,
            9.0f, 10.0f, 11.0f, 12.0f,
            13.0f, 14.0f, 15.0f, 16.0f };
        // autoExposureSettings: auto exposureの既定設定。
        LamaPon::AutoExposureSettings autoExposureSettings{};
        autoExposureSettings.enabled = true;
        // emptyOffscreenTarget: target未作成時の描画拒否fixture。
        LamaPon::RenderTarget emptyOffscreenTarget;
        RequireThrows<std::invalid_argument>(
            [&]
            {
                graphics.BeginOffscreenTarget(
                    emptyOffscreenTarget,
                    displayColor);
            },
            "Beginning an empty offscreen target must be rejected");
        RequireThrows<std::invalid_argument>(
            [&]
            {
                graphics.BindOffscreenTarget(
                    emptyOffscreenTarget);
            },
            "Binding an empty offscreen target must be rejected");
        RequireThrows<std::invalid_argument>(
            [&]
            {
                graphics.BindOffscreenTargetDepthOnly(
                    emptyOffscreenTarget);
            },
            "Binding an empty offscreen depth target must be rejected");
        RequireThrows<std::invalid_argument>(
            [&]
            {
                graphics.CaptureOffscreenTargetDepth(
                    emptyOffscreenTarget);
            },
            "Capturing an empty offscreen depth target must be rejected");
        RequireThrowsExactly<std::invalid_argument>(
            [&]
            {
                graphics.CaptureOffscreenTargetColorHistory(
                    emptyOffscreenTarget,
                    historyViewProjection);
            },
            "Capturing color history from an empty offscreen target must be rejected");
        RequireThrowsExactly<std::invalid_argument>(
            [&]
            {
                graphics.CaptureOffscreenTargetTemporalHistory(
                    emptyOffscreenTarget,
                    historyViewProjection);
            },
            "Capturing temporal history from an empty offscreen target must be rejected");
        RequireThrowsExactly<std::invalid_argument>(
            [&]
            {
                static_cast<void>(
                    graphics.UpdateOffscreenTargetAutoExposure(
                        emptyOffscreenTarget,
                        autoExposureSettings,
                        1.0f / 60.0f));
            },
            "Updating auto exposure for an empty offscreen target must be rejected");
        RequireThrows<std::invalid_argument>(
            [&]
            {
                graphics.PublishOffscreenTarget(
                    emptyOffscreenTarget);
            },
            "Publishing an empty offscreen target must be rejected");

        // rendererとの結び付きを検査するImGui context。
        ImGuiContextScope imguiContext;
        // renderer: 現在のgraphics API用GUI renderer。
        auto renderer = LamaPon::CreateEditorGuiRenderer(
            graphics.ActiveRenderingApi());

        // assetColor: asset textureから得たsample color。
        constexpr std::array<std::uint8_t, 4> assetColor{
            224u, 48u, 32u, 255u };
        // textureAsset: 描画対象textureを持つasset。
        auto textureAsset = CreateSolidTexture(graphics, assetColor);
        // displayTarget: GUI結果を表示するrender target。
        LamaPon::RenderTarget displayTarget;
        graphics.ResizeOffscreenTarget(displayTarget, 0, 0);
        Require(
            displayTarget.IsValid()
                && displayTarget.Width() == 1u
                && displayTarget.Height() == 1u,
            "Offscreen target dimensions must be clamped to at least one");
        // firstAmbientOcclusionView: resize前のambient occlusion view。
        const auto firstAmbientOcclusionView =
            displayTarget.AmbientOcclusionViewHandle();
        // firstReflectionDepthView: resize前のreflection depth view。
        const auto firstReflectionDepthView =
            displayTarget.ReflectionDepthPyramidViewHandle();
        // firstDepthView: resize前のdepth view。
        const auto firstDepthView = displayTarget.DepthViewHandle();
        Require(
            firstAmbientOcclusionView
                && firstReflectionDepthView
                && firstDepthView
                && !displayTarget.ColorHistoryViewHandle(),
            "Offscreen screen-space views were not published atomically");
        graphics.ResizeOffscreenTarget(displayTarget, 8, 4);
        Require(
            displayTarget.IsValid()
                && displayTarget.Width() == 8u
                && displayTarget.Height() == 4u,
            "Offscreen target resize must apply the requested dimensions");
        Require(
            displayTarget.AmbientOcclusionViewHandle()
                    != firstAmbientOcclusionView
                && displayTarget.ReflectionDepthPyramidViewHandle()
                    != firstReflectionDepthView
                && displayTarget.DepthViewHandle() != firstDepthView
                && !displayTarget.ColorHistoryViewHandle(),
            "Offscreen resize retained stale screen-space views");
        // resizedAmbientOcclusionView: resize後の ambient occlusion view。
        const auto resizedAmbientOcclusionView =
            displayTarget.AmbientOcclusionViewHandle();
        // resizedReflectionDepthView: resize後の reflection depth view。
        const auto resizedReflectionDepthView =
            displayTarget.ReflectionDepthPyramidViewHandle();
        // resizedDepthView: resize後の depth view。
        const auto resizedDepthView = displayTarget.DepthViewHandle();
        graphics.ResizeOffscreenTarget(displayTarget, 8, 4);
        Require(
            displayTarget.AmbientOcclusionViewHandle()
                    == resizedAmbientOcclusionView
                && displayTarget.ReflectionDepthPyramidViewHandle()
                    == resizedReflectionDepthView
                && displayTarget.DepthViewHandle() == resizedDepthView,
            "A no-op offscreen resize rebuilt neutral views");
        RequireThrows<std::invalid_argument>(
            [&]
            {
                graphics.BeginOffscreenTarget(
                    displayTarget,
                    nullptr);
            },
            "Beginning an offscreen target with no clear color must be rejected");

        graphics.BeginOffscreenTarget(displayTarget, displayColor);
        // 深度専用bindはカラーRTVを外し、同じターゲットのDSVとviewportだけを設定します。
        // また、直前のLit描画で残り得るt0〜t15を解除して、深度を次の描画先として安全に使える状態へ戻します。
        std::array<ID3D11ShaderResourceView*, 16> testResources{};
        testResources.fill(rebuiltWhiteD3D11View);
        D3D11Access::Context(graphics)->PSSetShaderResources(
            0,
            static_cast<UINT>(testResources.size()),
            testResources.data());
        graphics.BindOffscreenTargetDepthOnly(displayTarget);

        Microsoft::WRL::ComPtr<ID3D11RenderTargetView>
            depthOnlyColorTarget;
        Microsoft::WRL::ComPtr<ID3D11DepthStencilView>
            depthOnlyDepthTarget;
        D3D11Access::Context(graphics)->OMGetRenderTargets(
            1,
            depthOnlyColorTarget.ReleaseAndGetAddressOf(),
            depthOnlyDepthTarget.ReleaseAndGetAddressOf());
        Require(
            depthOnlyColorTarget.Get() == nullptr
                && depthOnlyDepthTarget.Get() != nullptr,
            "Depth-only binding must keep a depth target without a color target");

        // depth-only描画後のrasterizer viewportです。
        D3D11_VIEWPORT depthOnlyViewport{};
        // 取得したviewport数を受け取ります。
        UINT depthOnlyViewportCount = 1;
        D3D11Access::Context(graphics)->RSGetViewports(
            &depthOnlyViewportCount,
            &depthOnlyViewport);
        Require(
            depthOnlyViewportCount == 1
                && depthOnlyViewport.Width == 8.0f
                && depthOnlyViewport.Height == 4.0f,
            "Depth-only binding must apply the offscreen target viewport");

        std::array<ID3D11ShaderResourceView*, 16>
            boundResources{};
        D3D11Access::Context(graphics)->PSGetShaderResources(
            0,
            static_cast<UINT>(boundResources.size()),
            boundResources.data());
        // allResourcesUnbound: 全 resource 未bindの状態。
        bool allResourcesUnbound = true;
        // 全pixel shader resource slotを走査します。
        for (auto*& resource : boundResources)
        {
            // bind中のresourceだけを解除します。
            if (resource != nullptr)
            {
                allResourcesUnbound = false;
                resource->Release();
                resource = nullptr;
            }
        }
        Require(
            allResourcesUnbound,
            "Depth-only binding must unbind pixel shader resources t0 through t15");

        // SSRと同じ順序で、DSVが刺さっている深度を読取用資源へ控えます。
        // この操作と深度専用bindはいずれも描画内容を消さないため、カラーへ戻した後の既存画素検証がそのまま境界の回帰検証になります。
        graphics.CaptureOffscreenTargetDepth(displayTarget);
        graphics.BindOffscreenTarget(displayTarget);
        // 左側spriteの比較用red colorです。
        constexpr DirectX::XMFLOAT4 leftColor{
            0.9f, 0.1f, 0.05f, 1.0f };
        DrawSolidRectangle(
            graphics,
            { 0.0f, 0.0f },
            { 2.0f, 4.0f },
            leftColor);

        // diversionTarget: GUI描画を一時退避するtarget。
        LamaPon::RenderTarget diversionTarget;
        graphics.ResizeOffscreenTarget(diversionTarget, 8, 4);
        // diversion targetのframe clear color。
        constexpr float diversionColor[]{
            0.02f, 0.03f, 0.04f, 1.0f };
        graphics.BeginOffscreenTarget(
            diversionTarget,
            diversionColor);
        graphics.BindOffscreenTarget(displayTarget);
        // 右側spriteの比較用blue colorです。
        constexpr DirectX::XMFLOAT4 rightColor{
            0.05f, 0.2f, 0.9f, 1.0f };
        DrawSolidRectangle(
            graphics,
            { 6.0f, 0.0f },
            { 2.0f, 4.0f },
            rightColor);

        // 履歴用コピーは現在の描画色を変えません。
        // 両履歴を控えた後にpublishし、下のImGui画像に対する左・中央・右の画素検証で描画済みの内容が保たれていることも確認します。
        Require(
            !displayTarget.ColorHistoryViewHandle(),
            "Color history must be unavailable before its first capture");
        graphics.CaptureOffscreenTargetColorHistory(
            displayTarget,
            historyViewProjection);
        graphics.CaptureOffscreenTargetTemporalHistory(
            displayTarget,
            historyViewProjection);
        // capturedColorHistory: capture済み color 履歴。
        const auto capturedColorHistory =
            displayTarget.ColorHistoryViewHandle();
        Require(
            capturedColorHistory
                && D3D11Access::TryResolveD3D11ShaderResourceView(graphics,
                    capturedColorHistory) != nullptr,
            "Color history must become available after capture");
        graphics.ResizeOffscreenTarget(displayTarget, 8, 4);
        Require(
            displayTarget.ColorHistoryViewHandle()
                == capturedColorHistory,
            "A no-op offscreen resize discarded valid color history");
        // storedHistoryViewProjection: Color履歴の変換行列。
        const auto& storedHistoryViewProjection =
            displayTarget.ColorHistoryViewProjection();
        Require(
            storedHistoryViewProjection._11
                    == historyViewProjection._11
                && storedHistoryViewProjection._12
                    == historyViewProjection._12
                && storedHistoryViewProjection._13
                    == historyViewProjection._13
                && storedHistoryViewProjection._14
                    == historyViewProjection._14
                && storedHistoryViewProjection._21
                    == historyViewProjection._21
                && storedHistoryViewProjection._22
                    == historyViewProjection._22
                && storedHistoryViewProjection._23
                    == historyViewProjection._23
                && storedHistoryViewProjection._24
                    == historyViewProjection._24
                && storedHistoryViewProjection._31
                    == historyViewProjection._31
                && storedHistoryViewProjection._32
                    == historyViewProjection._32
                && storedHistoryViewProjection._33
                    == historyViewProjection._33
                && storedHistoryViewProjection._34
                    == historyViewProjection._34
                && storedHistoryViewProjection._41
                    == historyViewProjection._41
                && storedHistoryViewProjection._42
                    == historyViewProjection._42
                && storedHistoryViewProjection._43
                    == historyViewProjection._43
                && storedHistoryViewProjection._44
                    == historyViewProjection._44,
            "Color history capture must preserve its view-projection matrix");
        graphics.PublishOffscreenTarget(displayTarget);

        RequireThrows<std::logic_error>(
            [&]
            {
                static_cast<void>(
                    renderer->TextureReference(textureAsset));
            },
            "An uninitialized editor GUI renderer must reject asset textures");
        RequireThrows<std::logic_error>(
            [&]
            {
                static_cast<void>(
                    renderer->DisplayTextureReference(displayTarget));
            },
            "An uninitialized editor GUI renderer must reject display textures");

        renderer->Initialize(graphics);
        Require(renderer->IsInitialized(),
            "DirectX 11 editor GUI renderer initialization failed");
        Microsoft::WRL::ComPtr<ID3D11Device>
            rendererDevice = D3D11Access::Device(graphics);
        RequireThrowsExactly<std::logic_error>(
            [&]
            {
                graphics.Initialize(
                    window.Get(),
                    Width,
                    Height,
                    LamaPon::RenderingApi::DirectX11);
            },
            "Graphics reinitialization accepted an active editor GUI renderer");
        Require(
            D3D11Access::Device(graphics) == rendererDevice.Get()
                && renderer->IsInitialized(),
            "Rejected editor GUI reinitialization changed active state");

        renderer->NewFrame();
        ImGui::NewFrame();

        // emptyTextureAsset: texture未設定のasset fixture。
        LamaPon::TextureAsset emptyTextureAsset;
        // emptyDisplayTarget: 未初期化display targetのfixture。
        LamaPon::RenderTarget emptyDisplayTarget;
        RequireThrows<std::invalid_argument>(
            [&]
            {
                static_cast<void>(
                    renderer->TextureReference(emptyTextureAsset));
            },
            "Editor GUI renderer must reject an asset with no texture view");
        RequireThrows<std::invalid_argument>(
            [&]
            {
                static_cast<void>(
                    renderer->DisplayTextureReference(
                        emptyDisplayTarget));
            },
            "Editor GUI renderer must reject an empty display target");

        // assetTextureReference: asset内textureのresource reference。
        const auto assetTextureReference =
            renderer->TextureReference(textureAsset);
        // displayTextureReference: display target textureのreference。
        const auto displayTextureReference =
            renderer->DisplayTextureReference(displayTarget);
        // asset snapshotが保持していた元native view。
        ID3D11ShaderResourceView* originalAssetView{};
        {
            // assetResources: asset resource。
            const auto assetResources =
                textureAsset.resources.Acquire();
            Require(assetResources != nullptr,
                "The editor GUI test asset must publish a resource snapshot");
            originalAssetView =
                D3D11Access::TryResolveD3D11ShaderResourceView(graphics,
                    *assetResources);
            Require(
                originalAssetView != nullptr
                    && assetTextureReference.GetTexID()
                        == ExpectedTextureId(originalAssetView),
                "Asset texture reference must contain its DirectX 11 SRV");
        }
        Require(
            displayTextureReference.GetTexID()
                == ExpectedTextureId(
                    D3D11Access::TryResolveD3D11ShaderResourceView(graphics,
                        displayTarget.DisplayViewHandle())),
            "Display texture reference must contain its DirectX 11 SRV");

        ImGui::SetNextWindowPos(ImVec2(4.0f, 4.0f));
        ImGui::SetNextWindowSize(ImVec2(88.0f, 56.0f));
        ImGui::Begin("Editor GUI backend smoke test");
        ImGui::TextUnformatted("DirectX 11 fallback");
        ImGui::End();
        DrawImageWindow(
            "Asset texture",
            ImVec2{ 4.0f, 8.0f },
            assetTextureReference);
        DrawImageWindow(
            "Render target texture",
            ImVec2{ 52.0f, 8.0f },
            displayTextureReference);
        ImGui::Render();

        // ImGui draw commands retain only the numeric texture ID. Replacing
        // the asset snapshot after command construction must not invalidate
        // that SRV before RenderDrawData consumes the commands.
        constexpr std::array<std::uint8_t, 4> replacementAssetColor{
            32u, 208u, 96u, 255u };
        PublishSolidTexture(
            textureAsset,
            graphics,
            replacementAssetColor);
        // replacementResources: replacement resource。
        const auto replacementResources =
            textureAsset.resources.Acquire();
        Require(
            replacementResources != nullptr
                && D3D11Access::TryResolveD3D11ShaderResourceView(graphics,
                    *replacementResources) != originalAssetView,
            "Replacing an asset snapshot must publish a distinct SRV");

        // replacement testのframe clear color。
        constexpr float clearColor[]{
            0.05f, 0.1f, 0.15f, 1.0f };
        graphics.BeginFrame(clearColor);
        Microsoft::WRL::ComPtr<ID3D11RenderTargetView>
            expectedRenderTarget;
        Microsoft::WRL::ComPtr<ID3D11DepthStencilView>
            expectedDepthTarget;
        D3D11Access::Context(graphics)->OMGetRenderTargets(
            1,
            expectedRenderTarget.ReleaseAndGetAddressOf(),
            expectedDepthTarget.ReleaseAndGetAddressOf());
        // renderer呼出し前に期待するviewportです。
        D3D11_VIEWPORT expectedViewport{};
        // 取得したviewport数を受け取ります。
        UINT expectedViewportCount = 1;
        D3D11Access::Context(graphics)->RSGetViewports(
            &expectedViewportCount,
            &expectedViewport);
        // backBufferOutputState: GUI後のback buffer出力状態。
        auto backBufferOutputState =
            graphics.CaptureOutputState();
        graphics.BeginOffscreenTarget(
            diversionTarget,
            diversionColor);
        graphics.RestoreOutputState(
            *backBufferOutputState);
        Microsoft::WRL::ComPtr<ID3D11RenderTargetView>
            restoredRenderTarget;
        Microsoft::WRL::ComPtr<ID3D11DepthStencilView>
            restoredDepthTarget;
        D3D11Access::Context(graphics)->OMGetRenderTargets(
            1,
            restoredRenderTarget.ReleaseAndGetAddressOf(),
            restoredDepthTarget.ReleaseAndGetAddressOf());
        // renderer終了後に復元されたviewportです。
        D3D11_VIEWPORT restoredViewport{};
        // 取得したviewport数を受け取ります。
        UINT restoredViewportCount = 1;
        D3D11Access::Context(graphics)->RSGetViewports(
            &restoredViewportCount,
            &restoredViewport);
        Require(
            expectedRenderTarget.Get() != nullptr
                && expectedDepthTarget.Get() != nullptr
                && expectedViewportCount == 1
                && restoredRenderTarget.Get()
                    == expectedRenderTarget.Get()
                && restoredDepthTarget.Get()
                    == expectedDepthTarget.Get()
                && restoredViewportCount
                    == expectedViewportCount
                && restoredViewport.TopLeftX
                    == expectedViewport.TopLeftX
                && restoredViewport.TopLeftY
                    == expectedViewport.TopLeftY
                && restoredViewport.Width
                    == expectedViewport.Width
                && restoredViewport.Height
                    == expectedViewport.Height
                && restoredViewport.MinDepth
                    == expectedViewport.MinDepth
                && restoredViewport.MaxDepth
                    == expectedViewport.MaxDepth,
            "Output state restore must recover targets and viewport");
        renderer->RenderDrawData(ImGui::GetDrawData());
        // capturedWidth: capture済み 幅。
        std::uint32_t capturedWidth{};
        // capturedHeight: capture済み 高さ。
        std::uint32_t capturedHeight{};
        // pixels: pixel列。
        const auto pixels = graphics.CaptureBackBuffer(
            capturedWidth,
            capturedHeight);
        graphics.EndFrame();

        Require(
            capturedWidth == Width
                && capturedHeight == Height
                && pixels.size()
                    == static_cast<std::size_t>(Width)
                        * Height * 4u,
            "Editor GUI renderer must draw to the active back buffer");
        // containsGuiPixel: captureにGUI pixelが含まれるかの結果。
        bool containsGuiPixel{};
        // readback pixel列からGUI色を探します。
        for (std::size_t offset = 0;
            offset + 2u < pixels.size();
            offset += 4u)
        {
            // R8G8B8A8_UNORMへ書いたclear色は概ね(13, 26, 38)。
            // Dear ImGuiのwindow/textが描かれれば、この範囲外の画素が必ず現れます。
            if (pixels[offset] < 5u || pixels[offset] > 21u
                || pixels[offset + 1u] < 18u
                || pixels[offset + 1u] > 34u
                || pixels[offset + 2u] < 30u
                || pixels[offset + 2u] > 46u)
            {
                containsGuiPixel = true;
                // GUI色を1つ見つけたら走査を終えます。
                break;
            }
        }
        Require(containsGuiPixel,
            "Dear ImGui draw data must change the cleared back buffer");
        RequirePixelNear(
            pixels,
            24u,
            32u,
            { assetColor[0], assetColor[1], assetColor[2] },
            "ImGui::Image must sample the asset texture reference");
        RequirePixelNear(
            pixels,
            59u,
            32u,
            { 230u, 26u, 13u },
            "Beginning an offscreen target must bind it for drawing");
        RequirePixelNear(
            pixels,
            72u,
            32u,
            { 26u, 217u, 51u },
            "Beginning an offscreen target must clear it before drawing");
        RequirePixelNear(
            pixels,
            84u,
            32u,
            { 13u, 51u, 230u },
            "Binding must restore and publishing must expose the offscreen target");

        // API非依存passはhandleを強所有し、nested Beginをpin破棄より前に拒否します。
        // stale handleは白へ化けず、同じpassの後続Drawを壊しません。
        auto neutralSpriteAsset =
            CreateSolidTexture(graphics, assetColor);
        // neutralSpriteResources: API-neutral sprite resource。
        auto neutralSpriteResources =
            neutralSpriteAsset.resources.Acquire();
        Require(neutralSpriteResources != nullptr,
            "Neutral sprite test texture was not published");
        // neutralRequest: API-neutral request。
        LamaPon::SpriteDrawRequest neutralRequest;
        neutralRequest.texture =
            neutralSpriteResources->shaderResourceView;
        neutralRequest.position = { 16.0f, 0.0f };
        neutralRequest.scale = { 16.0f, 16.0f };
        // neutral lighting testのframe clear color。
        constexpr float neutralClearColor[]{
            0.0f, 0.0f, 0.0f, 1.0f };
        graphics.BeginFrame(neutralClearColor);
        // neutralPass: API-neutral pass。
        auto neutralPass = graphics.BeginSpritePass();
        // neutralContext: API-neutral context。
        auto neutralContext = neutralPass.Context();
        Require(neutralPass.Draw(neutralRequest),
            "A current neutral sprite view was rejected");
        neutralRequest.texture.Reset();
        neutralSpriteResources.reset();
        RequireThrowsExactly<std::logic_error>(
            [&]
            {
                static_cast<void>(graphics.BeginSpritePass());
            },
            "A nested neutral sprite pass was accepted");
        PublishSolidTexture(
            neutralSpriteAsset,
            graphics,
            replacementAssetColor);

        neutralRequest.texture = previousWhiteView;
        neutralRequest.position = { 32.0f, 0.0f };
        Require(!neutralContext.Draw(neutralRequest),
            "A stale sprite view was accepted by the current backend");
        // neutralReplacementResources: API-neutral replacement resource。
        const auto neutralReplacementResources =
            neutralSpriteAsset.resources.Acquire();
        Require(neutralReplacementResources != nullptr,
            "Replacement neutral sprite texture was not published");
        neutralRequest.texture =
            neutralReplacementResources->shaderResourceView;
        Require(neutralContext.Draw(neutralRequest),
            "A valid draw after a stale handle was rejected");

        neutralRequest.texture.Reset();
        neutralRequest.position = { 48.0f, 0.0f };
        neutralRequest.tint = { 0.0f, 0.0f, 1.0f, 1.0f };
        Require(neutralPass.Draw(neutralRequest),
            "An empty sprite view did not use the white texture fallback");
        neutralPass.End();
        Require(!neutralContext && !neutralContext.Draw(neutralRequest),
            "A neutral context remained active after End");
        // neutralWidth: API-neutral 幅。
        std::uint32_t neutralWidth{};
        // neutralHeight: API-neutral 高さ。
        std::uint32_t neutralHeight{};
        // neutralPixels: API-neutral pixel列。
        const auto neutralPixels = graphics.CaptureBackBuffer(
            neutralWidth,
            neutralHeight);
        graphics.EndFrame();
        Require(
            neutralWidth == Width && neutralHeight == Height,
            "Neutral sprite test must capture the active back buffer");
        RequirePixelNear(
            neutralPixels,
            24u,
            8u,
            { assetColor[0], assetColor[1], assetColor[2] },
            "A neutral sprite pass did not retain its original view");
        RequirePixelNear(
            neutralPixels,
            40u,
            8u,
            {
                replacementAssetColor[0],
                replacementAssetColor[1],
                replacementAssetColor[2]
            },
            "A valid draw after a stale view did not reach the batch");
        RequirePixelNear(
            neutralPixels,
            56u,
            8u,
            { 0u, 0u, 255u },
            "The neutral white texture fallback did not preserve tint");

        // threePixelColors: 3個の pixel color列。
        constexpr std::array<std::uint8_t, 12> threePixelColors{
            255u, 0u, 0u, 255u,
            0u, 255u, 0u, 255u,
            0u, 0u, 255u, 255u };
        // threePixelData: 3個の pixel data。
        const std::array threePixelData{
            LamaPon::GraphicsTextureSubresourceData{
                std::as_bytes(std::span{ threePixelColors }),
                12u,
                12u
            }
        };
        // threePixelTexture: 3個の pixel texture。
        const auto threePixelTexture = graphics.CreateTexture2D(
            LamaPon::GraphicsTexture2DDescription{
                3u,
                1u,
                1u,
                LamaPon::GraphicsTextureFormat::Rgba8Unorm,
                LamaPon::GraphicsTextureUpdateMode::Immutable
            },
            threePixelData);
        // threePixelView: 3個の pixel view。
        const auto threePixelView =
            graphics.CreateShaderResourceView(
                threePixelTexture,
                { 0u, 1u });
        // flipPassDescription: flip pass descriptor。
        LamaPon::SpritePassDescription flipPassDescription;
        flipPassDescription.blend =
            LamaPon::SpriteBlendMode::Opaque;
        // flipRequest: 上下反転描画の要求条件。
        LamaPon::SpriteDrawRequest flipRequest;
        flipRequest.texture = threePixelView;
        flipRequest.hasSourceRectangle = true;
        flipRequest.sourceRectangle = { 0, 0, 2, 1 };
        flipRequest.scale = { 16.0f, 16.0f };
        flipRequest.flip = LamaPon::SpriteFlip::Horizontal;
        graphics.BeginFrame(neutralClearColor);
        // flipPass: 上下反転を検証するsprite pass。
        auto flipPass = graphics.BeginSpritePass(
            flipPassDescription);
        Require(flipPass.Draw(flipRequest),
            "A neutral source rectangle and flip were rejected");
        flipPass.End();
        // flipWidth: 上下反転captureの幅。
        std::uint32_t flipWidth{};
        // flipHeight: 上下反転captureの高さ。
        std::uint32_t flipHeight{};
        // flipPixels: flip pixel列。
        const auto flipPixels = graphics.CaptureBackBuffer(
            flipWidth,
            flipHeight);
        graphics.EndFrame();
        Require(
            flipWidth == Width && flipHeight == Height,
            "Neutral flip test must capture the active back buffer");
        // flippedLeft: 反転後左側で期待するcolor。
        const auto flippedLeft =
            (static_cast<std::size_t>(8u) * Width + 8u) * 4u;
        // flippedRight: 反転後右側で期待するcolor。
        const auto flippedRight =
            (static_cast<std::size_t>(8u) * Width + 24u) * 4u;
        Require(
            flipPixels[flippedLeft + 1u]
                    > flipPixels[flippedLeft] + 64u
                && flipPixels[flippedRight]
                    > flipPixels[flippedRight + 1u] + 64u,
            "Sprite source selection and horizontal flip were not applied");

        // 入れ子のUIシザーは外側との交差だけを描画し、余分なPopは進行中のSprite passを壊さないことを実画素で確認します。
        constexpr float scissorClearColor[]{
            0.0f, 0.0f, 0.0f, 1.0f };
        // scissor fixtureの左側sprite colorです。
        const DirectX::XMFLOAT4 scissorRed{
            1.0f, 0.0f, 0.0f, 1.0f };
        // scissor fixtureの右側sprite colorです。
        const DirectX::XMFLOAT4 scissorGreen{
            0.0f, 1.0f, 0.0f, 1.0f };
        graphics.BeginFrame(scissorClearColor);
        // scissorPass: scissor範囲を検証するsprite pass。
        auto scissorPass = graphics.BeginSpritePass();
        // drawScissorColor: scissor領域に描くtest color。
        const auto drawScissorColor =
            [&scissorPass](
                const DirectX::XMFLOAT4& color)
            {
                // request: sprite passへ渡す描画条件。
                LamaPon::SpriteDrawRequest request;
                request.scale = {
                    static_cast<float>(Width),
                    static_cast<float>(Height) };
                request.tint = color;
                Require(scissorPass.Draw(request),
                    "A scissored neutral sprite draw was rejected");
            };
        Require(scissorPass.PushScissor(
                { 8.0f, 8.0f, 56.0f, 48.0f }),
            "The outer sprite scissor was rejected");
        drawScissorColor(scissorRed);
        Require(scissorPass.PushScissor(
                { 24.0f, 16.0f, 72.0f, 32.0f }),
            "The inner sprite scissor was rejected");
        drawScissorColor(scissorGreen);
        Require(scissorPass.PopScissor(),
            "The inner sprite scissor could not be popped");
        Require(scissorPass.PopScissor(),
            "The outer sprite scissor could not be popped");
        Require(!scissorPass.PopScissor(),
            "An extra sprite scissor pop was accepted");
        scissorPass.End();
        // scissorWidth: scissor captureの幅。
        std::uint32_t scissorWidth{};
        // scissorHeight: scissor captureの高さ。
        std::uint32_t scissorHeight{};
        // scissorPixels: scissor pixel列。
        const auto scissorPixels = graphics.CaptureBackBuffer(
            scissorWidth,
            scissorHeight);
        graphics.EndFrame();
        Require(
            scissorWidth == Width && scissorHeight == Height,
            "Nested UI scissor test must capture the active back buffer");
        RequirePixelNear(
            scissorPixels,
            12u,
            12u,
            { 255u, 0u, 0u },
            "The outer-only scissor region must retain the outer draw");
        RequirePixelNear(
            scissorPixels,
            32u,
            24u,
            { 0u, 255u, 0u },
            "The nested scissor intersection must contain the inner draw");
        RequirePixelNear(
            scissorPixels,
            64u,
            24u,
            { 0u, 0u, 0u },
            "The nested scissor must not draw outside its outer region");
        RequirePixelNear(
            scissorPixels,
            4u,
            4u,
            { 0u, 0u, 0u },
            "The outer UI scissor must preserve pixels outside its bounds");

        // Opaque blendを指定したneutral passでも、scissorの内部flush後にblend設定がNonPremultipliedへ戻らないことを確認します。
        LamaPon::SpritePassDescription opaqueSpriteDescription;
        opaqueSpriteDescription.blend =
            LamaPon::SpriteBlendMode::Opaque;
        // opaqueSpriteRequest: opaque spriteの描画条件。
        LamaPon::SpriteDrawRequest opaqueSpriteRequest;
        opaqueSpriteRequest.scale = {
            static_cast<float>(Width),
            static_cast<float>(Height) };
        opaqueSpriteRequest.tint = {
            1.0f, 0.0f, 0.0f, 0.25f };
        graphics.BeginFrame(scissorClearColor);
        // opaqueSpritePass: opaque blendを検証するsprite pass。
        auto opaqueSpritePass = graphics.BeginSpritePass(
            opaqueSpriteDescription);
        Require(opaqueSpritePass.PushScissor(
                { 8.0f, 8.0f, 56.0f, 48.0f })
                && opaqueSpritePass.Draw(opaqueSpriteRequest),
            "The neutral outer scissor rejected a draw");
        opaqueSpriteRequest.tint = {
            0.0f, 1.0f, 0.0f, 0.25f };
        Require(opaqueSpritePass.PushScissor(
                { 24.0f, 16.0f, 72.0f, 32.0f })
                && opaqueSpritePass.Draw(opaqueSpriteRequest)
                && opaqueSpritePass.PopScissor(),
            "The neutral inner scissor could not be restored");
        opaqueSpriteRequest.position = { 8.0f, 32.0f };
        opaqueSpriteRequest.scale = { 16.0f, 8.0f };
        opaqueSpriteRequest.tint = {
            0.0f, 0.0f, 1.0f, 1.0f };
        Require(opaqueSpritePass.Draw(opaqueSpriteRequest),
            "A draw after restoring the outer scissor was rejected");
        Require(
            opaqueSpritePass.PopScissor()
                && !opaqueSpritePass.PopScissor(),
            "The neutral outer scissor stack was not balanced");
        opaqueSpriteRequest.position = { 0.0f, 0.0f };
        opaqueSpriteRequest.scale = { 8.0f, 8.0f };
        opaqueSpriteRequest.tint = {
            1.0f, 1.0f, 0.0f, 1.0f };
        Require(opaqueSpritePass.Draw(opaqueSpriteRequest),
            "A draw after removing every scissor was rejected");
        opaqueSpritePass.End();
        // opaqueScissorWidth: opaque scissor captureの幅。
        std::uint32_t opaqueScissorWidth{};
        // opaqueScissorHeight: opaque scissor captureの高さ。
        std::uint32_t opaqueScissorHeight{};
        // opaqueScissorPixels: opaque scissor pixel列。
        const auto opaqueScissorPixels = graphics.CaptureBackBuffer(
            opaqueScissorWidth,
            opaqueScissorHeight);
        graphics.EndFrame();
        Require(
            opaqueScissorWidth == Width
                && opaqueScissorHeight == Height,
            "Neutral scissor test must capture the active back buffer");
        RequirePixelNear(
            opaqueScissorPixels,
            12u,
            12u,
            { 255u, 0u, 0u },
            "Neutral scissor restart lost the opaque blend mode");
        RequirePixelNear(
            opaqueScissorPixels,
            32u,
            24u,
            { 0u, 255u, 0u },
            "Neutral nested scissor did not preserve its intersection");
        RequirePixelNear(
            opaqueScissorPixels,
            64u,
            24u,
            { 0u, 0u, 0u },
            "Neutral nested scissor drew outside the outer rectangle");
        RequirePixelNear(
            opaqueScissorPixels,
            12u,
            36u,
            { 0u, 0u, 255u },
            "Popping the inner scissor did not restore the outer scissor");
        RequirePixelNear(
            opaqueScissorPixels,
            4u,
            4u,
            { 255u, 255u, 0u },
            "Popping every scissor did not restore unclipped drawing");

        // Deferred callbackは、同じshaderがpass中に利用・再compileされてもBegin時のeffect世代と定数をEndまで保持します。
        const auto spriteMaskShaderPath =
            std::filesystem::path(LAMAPON_TEST_ASSET_DIR)
            / L"shaders/LamaPonSpriteMask.hlsl";
        // retainedShaderDescription: 保持された shader descriptor。
        LamaPon::SpritePassDescription retainedShaderDescription;
        retainedShaderDescription.pixelShader =
            spriteMaskShaderPath;
        retainedShaderDescription.blend =
            LamaPon::SpriteBlendMode::Opaque;
        retainedShaderDescription.customParameters[0] = {
            0.0f, 0.0f, 0.0f, 0.0f };
        retainedShaderDescription.customParameters[1] = {
            8.0f, 8.0f, 8.0f, 8.0f };
        // retainedShaderRequest: shader reload後も保持する描画条件。
        LamaPon::SpriteDrawRequest retainedShaderRequest;
        retainedShaderRequest.scale = { 16.0f, 16.0f };
        retainedShaderRequest.tint = {
            0.0f, 1.0f, 1.0f, 1.0f };
        graphics.BeginFrame(scissorClearColor);
        // retainedShaderPass: shader reload後も継続するsprite pass。
        auto retainedShaderPass = graphics.BeginSpritePass(
            retainedShaderDescription);
        // retainedShaderStatus: reload前shader statusの保存値。
        const auto retainedShaderStatus =
            retainedShaderPass.ShaderStatus();
        Require(
            retainedShaderStatus.error.empty()
                && retainedShaderStatus.fallback
                    == LamaPon::SpriteShaderFallback::None
                && retainedShaderPass.Draw(retainedShaderRequest),
            "A valid custom sprite shader pass was not prepared");
        // conflictingParameters: 競合する parameter。
        auto conflictingParameters =
            retainedShaderDescription.customParameters;
        conflictingParameters[0].y = 1.0f;
        // reusedShaderGeneration: 再利用時に比較するshader世代番号。
        std::uint64_t reusedShaderGeneration{};
        // reusedShaderError: 再利用時に確認するshader error。
        std::string reusedShaderError;
        Require(
            graphics.ApplyCustomPixelShader(
                spriteMaskShaderPath,
                conflictingParameters,
                &reusedShaderGeneration,
                &reusedShaderError)
                && reusedShaderError.empty()
                && reusedShaderGeneration
                    == retainedShaderStatus.generation,
            "The active sprite shader could not be reused with new values");
        graphics.InvalidateCustomPixelShader(
            spriteMaskShaderPath);
        // reloadedShaderGeneration: reload後の shader generation。
        std::uint64_t reloadedShaderGeneration{};
        // reloadedShaderError: reload後の shader error。
        std::string reloadedShaderError;
        Require(
            graphics.ApplyCustomPixelShader(
                spriteMaskShaderPath,
                conflictingParameters,
                &reloadedShaderGeneration,
                &reloadedShaderError)
                && reloadedShaderError.empty()
                && reloadedShaderGeneration
                    > retainedShaderStatus.generation,
            "The active sprite shader could not retain a hot-reloaded generation");
        retainedShaderPass.End();
        // retainedShaderWidth: reload後も維持するcapture幅。
        std::uint32_t retainedShaderWidth{};
        // retainedShaderHeight: reload後も維持するcapture高さ。
        std::uint32_t retainedShaderHeight{};
        // retainedShaderPixels: 保持された shader pixel列。
        const auto retainedShaderPixels = graphics.CaptureBackBuffer(
            retainedShaderWidth,
            retainedShaderHeight);
        graphics.EndFrame();
        Require(
            retainedShaderWidth == Width
                && retainedShaderHeight == Height,
            "Retained sprite shader test did not capture the back buffer");
        RequirePixelNear(
            retainedShaderPixels,
            8u,
            8u,
            { 0u, 255u, 255u },
            "A sprite pass lost its shader generation or constants before End");

        // spriteLitShaderPath: sprite lighting test用shader path。
        const auto spriteLitShaderPath =
            std::filesystem::path(LAMAPON_TEST_ASSET_DIR)
            / L"shaders/LamaPonSpriteLit.hlsl";
        // retainedLightingDescription: 保持された lighting descriptor。
        LamaPon::SpritePassDescription retainedLightingDescription;
        retainedLightingDescription.pixelShader =
            spriteLitShaderPath;
        retainedLightingDescription.blend =
            LamaPon::SpriteBlendMode::Opaque;
        retainedLightingDescription.lighting.counts = {
            1u, 0u, 0u, 0u };
        retainedLightingDescription.lighting.lights[0]
            .positionRadiusIntensity = {
                32.5f, 8.5f, 4096.0f, 1.0f };
        retainedLightingDescription.lighting.lights[0].color = {
            0.0f, 0.0f, 1.0f, 0.0f };
        // retainedLightingRequest: lighting reload後も保持する描画条件。
        LamaPon::SpriteDrawRequest retainedLightingRequest;
        retainedLightingRequest.position = { 24.0f, 0.0f };
        retainedLightingRequest.scale = { 16.0f, 16.0f };
        retainedLightingRequest.tint = {
            0.25f, 0.25f, 0.25f, 1.0f };
        graphics.BeginFrame(scissorClearColor);
        // retainedLightingPass: lighting reload後も継続するsprite pass。
        auto retainedLightingPass = graphics.BeginSpritePass(
            retainedLightingDescription);
        // retainedLightingStatus: reload前lighting statusの保存値。
        const auto retainedLightingStatus =
            retainedLightingPass.ShaderStatus();
        Require(
            retainedLightingStatus.error.empty()
                && retainedLightingStatus.fallback
                    == LamaPon::SpriteShaderFallback::None
                && retainedLightingPass.Draw(
                    retainedLightingRequest),
            "A lit sprite pass was not prepared");
        graphics.InvalidateCustomPixelShader(
            spriteLitShaderPath);
        // reloadedLightingGeneration: reload後の lighting generation。
        std::uint64_t reloadedLightingGeneration{};
        // reloadedLightingError: reload後の lighting error。
        std::string reloadedLightingError;
        Require(
            graphics.ApplyCustomPixelShader(
                spriteLitShaderPath,
                {},
                &reloadedLightingGeneration,
                &reloadedLightingError)
                && reloadedLightingError.empty()
                && reloadedLightingGeneration
                    > retainedLightingStatus.generation,
            "The active lit sprite shader could not retain a reload");
        retainedLightingPass.End();
        // retainedLightingWidth: lighting reload後も維持するcapture幅。
        std::uint32_t retainedLightingWidth{};
        // retainedLightingHeight: lighting reload後も維持するcapture高さ。
        std::uint32_t retainedLightingHeight{};
        // retainedLightingPixels: 保持された lighting pixel列。
        const auto retainedLightingPixels = graphics.CaptureBackBuffer(
            retainedLightingWidth,
            retainedLightingHeight);
        graphics.EndFrame();
        Require(
            retainedLightingWidth == Width
                && retainedLightingHeight == Height,
            "Retained sprite lighting test did not capture the back buffer");
        RequirePixelNear(
            retainedLightingPixels,
            32u,
            8u,
            { 64u, 64u, 128u },
            "A sprite pass lost its lighting snapshot before End");

        // missingShaderDescription: missing shader descriptor。
        LamaPon::SpritePassDescription missingShaderDescription;
        missingShaderDescription.pixelShader =
            L"shaders/definitely-missing-neutral-sprite.hlsl";
        missingShaderDescription.blend =
            LamaPon::SpriteBlendMode::Opaque;
        graphics.ResetShaderFallbackDraws();
        graphics.BeginFrame(scissorClearColor);
        // fallbackSpritePass: fallback sprite描画を検証するpass。
        auto fallbackSpritePass = graphics.BeginSpritePass(
            missingShaderDescription);
        Require(
            !fallbackSpritePass.ShaderStatus().error.empty()
                && fallbackSpritePass.ShaderStatus().fallback
                    == LamaPon::SpriteShaderFallback::ErrorPlaceholder
                && graphics.FrameStats().shaderFallbackDraws == 1u,
            "A missing neutral sprite shader did not report its fallback");
        Require(
            fallbackSpritePass.PushScissor(
                { 0.0f, 0.0f, 16.0f, 16.0f })
                && fallbackSpritePass.PopScissor(),
            "A fallback sprite pass could not restart around a scissor");
        // fallbackSpriteRequest: fallback passへ渡す描画要求。
        LamaPon::SpriteDrawRequest fallbackSpriteRequest;
        fallbackSpriteRequest.scale = { 16.0f, 16.0f };
        Require(fallbackSpritePass.Draw(fallbackSpriteRequest),
            "The sprite error placeholder rejected the white fallback");
        fallbackSpritePass.End();
        // fallbackSpriteWidth: fallback描画capture幅。
        std::uint32_t fallbackSpriteWidth{};
        // fallbackSpriteHeight: fallback描画capture高さ。
        std::uint32_t fallbackSpriteHeight{};
        // fallbackSpritePixels: fallback sprite pixel列。
        const auto fallbackSpritePixels = graphics.CaptureBackBuffer(
            fallbackSpriteWidth,
            fallbackSpriteHeight);
        graphics.EndFrame();
        Require(
            fallbackSpriteWidth == Width
                && fallbackSpriteHeight == Height
                && graphics.FrameStats().shaderFallbackDraws == 1u,
            "Scissor restart requested the sprite fallback more than once");
        RequirePixelNear(
            fallbackSpritePixels,
            8u,
            8u,
            { 255u, 0u, 255u },
            "A missing sprite shader did not draw its error placeholder");

        // loadingScreenSettings: loading screen描画へ渡すsettings。
        LamaPon::SceneLoadingScreenSettings loadingScreenSettings;
        loadingScreenSettings.message.clear();
        loadingScreenSettings.showPercentage = false;
        loadingScreenSettings.backgroundColor = {
            1.0f, 0.0f, 0.0f, 0.5f };
        loadingScreenSettings.barBackgroundColor = {
            0.0f, 1.0f, 0.0f, 1.0f };
        loadingScreenSettings.barFillColor = {
            0.0f, 0.0f, 1.0f, 1.0f };
        graphics.BeginFrame(scissorClearColor);
        graphics.DrawLoadingScreen(
            0.5f,
            loadingScreenSettings,
            Width,
            Height);
        // loadingScreenWidth: loading screen captureの幅。
        std::uint32_t loadingScreenWidth{};
        // loadingScreenHeight: loading screen captureの高さ。
        std::uint32_t loadingScreenHeight{};
        // loadingScreenPixels: loading screen pixel列。
        const auto loadingScreenPixels = graphics.CaptureBackBuffer(
            loadingScreenWidth,
            loadingScreenHeight);
        graphics.EndFrame();
        Require(
            loadingScreenWidth == Width
                && loadingScreenHeight == Height,
            "Loading screen test did not capture the back buffer");
        RequirePixelNear(
            loadingScreenPixels,
            2u,
            2u,
            { 64u, 0u, 0u },
            "The neutral loading screen lost its background color");
        RequirePixelNear(
            loadingScreenPixels,
            24u,
            48u,
            { 0u, 0u, 255u },
            "The neutral loading screen lost its progress fill");
        RequirePixelNear(
            loadingScreenPixels,
            72u,
            48u,
            { 0u, 255u, 0u },
            "The neutral loading screen lost its progress background");

        // startupLogoPath: startup logoのasset path。
        const auto startupLogoPath =
            std::filesystem::path(LAMAPON_TEST_ASSET_DIR)
            / L"textures/LamaPonEngineLogo.png";
        graphics.BeginFrame(scissorClearColor);
        graphics.DrawStartupLogo(
            startupLogoPath,
            Width,
            Height);
        // startupLogoWidth: startup logo captureの幅。
        std::uint32_t startupLogoWidth{};
        // startupLogoHeight: startup logo captureの高さ。
        std::uint32_t startupLogoHeight{};
        // startupLogoPixels: startup logo pixel列。
        const auto startupLogoPixels = graphics.CaptureBackBuffer(
            startupLogoWidth,
            startupLogoHeight);
        graphics.EndFrame();
        // startupLogoColoredPixels: startup logo colored pixel列。
        std::size_t startupLogoColoredPixels{};
        // logo captureのRGBA pixelを順に数えます。
        for (std::size_t offset = 0;
            offset + 3u < startupLogoPixels.size();
            offset += 4u)
        {
            // 透明でも暗色でもないpixelを色付きとして数えます。
            if (startupLogoPixels[offset]
                    + startupLogoPixels[offset + 1u]
                    + startupLogoPixels[offset + 2u] > 24u)
            {
                ++startupLogoColoredPixels;
            }
        }
        Require(
            startupLogoWidth == Width
                && startupLogoHeight == Height
                && startupLogoColoredPixels >= 16u,
            "The neutral startup logo did not reach the back buffer");
        RequirePixelNear(
            startupLogoPixels,
            48u,
            19u,
            { 132u, 214u, 255u },
            "The neutral startup logo lost its placement or texture color");
        RequirePixelNear(
            startupLogoPixels,
            20u,
            20u,
            { 0u, 0u, 0u },
            "The neutral startup logo exceeded its scaled bounds");

        // debug overlay captureのframe clear color。
        constexpr float debugOverlayClearColor[]{
            1.0f, 0.0f, 0.0f, 1.0f };
        // debugOverlayPixels: debug overlay pixel列。
        std::vector<std::uint8_t> debugOverlayPixels;
        // debugOverlayWidth: debug overlay captureの幅。
        std::uint32_t debugOverlayWidth{};
        // debugOverlayHeight: debug overlay captureの高さ。
        std::uint32_t debugOverlayHeight{};
        {
            // debugOverlayScene: overlay描画用scene fixture。
            LamaPon::Scene debugOverlayScene(graphics);
            // debugOverlay: debug overlay描画結果。
            LamaPon::DebugOverlay debugOverlay;
            debugOverlay.SetVisible(true);
            graphics.BeginFrame(debugOverlayClearColor);
            debugOverlay.Update(
                graphics,
                debugOverlayScene,
                1.0f);
            Require(debugOverlay.IsVisible(),
                "The neutral debug overlay hid after drawing failed");
            debugOverlayPixels = graphics.CaptureBackBuffer(
                debugOverlayWidth,
                debugOverlayHeight);
            graphics.EndFrame();
        }
        Require(
            debugOverlayWidth == Width
                && debugOverlayHeight == Height,
            "Debug overlay test did not capture the back buffer");
        RequirePixelNear(
            debugOverlayPixels,
            8u,
            8u,
            { 82u, 0u, 0u },
            "The neutral debug overlay lost its translucent panel");
        // debugOverlayTextPixels: debug overlay text pixel列。
        std::size_t debugOverlayTextPixels{};
        // overlay captureのRGBA pixelを順に調べます。
        for (std::size_t offset = 0;
            offset + 3u < debugOverlayPixels.size();
            offset += 4u)
        {
            // 緑または青channelが強いtext pixelを数えます。
            if (debugOverlayPixels[offset + 1u] > 32u
                || debugOverlayPixels[offset + 2u] > 32u)
            {
                ++debugOverlayTextPixels;
            }
        }
        Require(debugOverlayTextPixels >= 16u,
            "The neutral debug overlay did not draw its text handles");

        graphics.BeginFrame(scissorClearColor);
        // passAfterDebugOverlay: overlay描画後のpass再利用確認。
        auto passAfterDebugOverlay = graphics.BeginSpritePass();
        passAfterDebugOverlay.End();
        graphics.EndFrame();

        // SceneはAPI非依存contextをComponentへ渡し、ScrollViewの子だけをview矩形へclipします。
        // 後続の通常UIまでclipされたままなら、赤いUIImageが消えるためPop漏れも同じframeで検出できます。
        std::vector<std::uint8_t> neutralScenePixels;
        // neutralSceneWidth: API-neutral scene 幅。
        std::uint32_t neutralSceneWidth{};
        // neutralSceneHeight: API-neutral scene 高さ。
        std::uint32_t neutralSceneHeight{};
        {
            // neutralScene: API-neutral scene。
            LamaPon::Scene neutralScene(graphics);
            // scrollObject: ScrollViewを載せるObject。
            auto& scrollObject =
                neutralScene.CreateGameObject(
                    "Neutral Scroll View");
            scrollObject.AddComponent<
                LamaPon::UIRectTransformComponent>(
                    DirectX::XMFLOAT2{ 0.0f, 0.0f },
                    DirectX::XMFLOAT2{ 0.0f, 0.0f },
                    DirectX::XMFLOAT2{ 0.0f, 0.0f },
                    DirectX::XMFLOAT2{ 8.0f, 8.0f },
                    DirectX::XMFLOAT2{ 16.0f, 16.0f });
            // scrollView: 描画・入力対象のScrollView。
            auto& scrollView = scrollObject.AddComponent<
                LamaPon::UIScrollViewComponent>();
            scrollView.SetBackgroundColor(
                { 0.0f, 0.0f, 0.0f, 0.0f });

            // clippedObject: ScrollViewで切り抜くSprite。
            auto& clippedObject =
                neutralScene.CreateGameObject(
                    "Neutral Clipped Sprite");
            clippedObject.SetParent(&scrollObject);
            // clippedSprite: 切り抜き対象のSprite Component。
            auto& clippedSprite = clippedObject.AddComponent<
                NeutralSceneSpriteComponent>();

            // fallbackObject: 通常描画するImage Object。
            auto& fallbackObject =
                neutralScene.CreateGameObject(
                    "Neutral Fallback Image");
            fallbackObject.AddComponent<
                LamaPon::UIRectTransformComponent>(
                    DirectX::XMFLOAT2{ 0.0f, 0.0f },
                    DirectX::XMFLOAT2{ 0.0f, 0.0f },
                    DirectX::XMFLOAT2{ 0.0f, 0.0f },
                    DirectX::XMFLOAT2{ 40.0f, 8.0f },
                    DirectX::XMFLOAT2{ 8.0f, 8.0f });
            // fallbackImage: ScrollView外のImage Component。
            auto& fallbackImage = fallbackObject.AddComponent<
                LamaPon::UIImageComponent>();
            fallbackImage.SetColor(
                { 1.0f, 0.0f, 0.0f, 1.0f });
            fallbackImage.SetSortOrder(2);

            graphics.SetUIViewportSize(Width, Height);
            graphics.BeginFrame(scissorClearColor);
            neutralScene.Render2D();
            neutralScenePixels = graphics.CaptureBackBuffer(
                neutralSceneWidth,
                neutralSceneHeight);
            graphics.EndFrame();

            Require(
                clippedSprite.DrawCalls() == 1u,
                "Scene did not invoke the neutral Component render hook once");
            Require(
                clippedSprite.ContextWasActive(),
                "Scene passed an inactive neutral sprite context to a Component");
            Require(
                clippedSprite.DrawWasAccepted(),
                "The neutral Component draw was rejected by the Scene pass");

            // Component例外でもpassのRAII cleanupがactive scissorごとbatchを閉じ、同じframe中に次のpassを開始できること。
            clippedSprite.ThrowAfterNextDraw();
            graphics.BeginFrame(scissorClearColor);
            RequireThrowsExactly<std::runtime_error>(
                [&]
                {
                    neutralScene.Render2D();
                },
                "A neutral Scene Component failure did not propagate");
            // recoveredPass: 例外後に再利用するsprite pass。
            auto recoveredPass = graphics.BeginSpritePass();
            recoveredPass.End();
            graphics.EndFrame();
        }
        Require(
            neutralSceneWidth == Width
                && neutralSceneHeight == Height,
            "Neutral Scene test did not capture the back buffer");
        RequirePixelNear(
            neutralScenePixels,
            12u,
            12u,
            { 0u, 255u, 0u },
            "The ScrollView clipped a neutral Component inside its view");
        RequirePixelNear(
            neutralScenePixels,
            28u,
            12u,
            { 0u, 0u, 0u },
            "The neutral Component drew outside its ScrollView clip");
        RequirePixelNear(
            neutralScenePixels,
            44u,
            12u,
            { 255u, 0u, 0u },
            "Scene did not remove the scissor or use UIImage's white fallback");

        // modelPreviewRenderer: model preview用renderer factoryの結果。
        auto modelPreviewRenderer =
            LamaPon::CreateEditorModelPreviewRenderer(
                graphics.ActiveRenderingApi(),
                graphics);
        Require(
            modelPreviewRenderer != nullptr
                && modelPreviewRenderer->Api()
                    == LamaPon::RenderingApi::DirectX11,
            "The active API must create the DirectX 11 model preview renderer");
        // emptyModel: 空model時のpreview拒否を試すfixture。
        LamaPon::ModelAsset emptyModel;
        // previewMaterial: model preview用material。
        const LamaPon::LitMaterial previewMaterial{
            DirectX::XMFLOAT4{
                0.15f, 0.82f, 1.0f, 1.0f },
            {},
            {},
            0.8f };
        // identity: preview modelの初期transform。
        const auto identity = DirectX::XMMatrixIdentity();
        RequireThrowsExactly<std::invalid_argument>(
            [&]
            {
                modelPreviewRenderer->DrawModel(
                    emptyModel,
                    identity,
                    identity,
                    identity,
                    previewMaterial,
                    true);
            },
            "The model preview renderer must reject an empty model asset");

        // modelPath: preview対象modelのasset path。
        const auto modelPath =
            std::filesystem::path(LAMAPON_TEST_ASSET_DIR)
            / "models"
            / "arrow.cmo";
        // model: 読み込んだpreview model。
        const auto model = graphics.Assets().LoadModel(modelPath);
        Require(
            model != nullptr
                && model->model != nullptr
                && model->hasLocalBounds,
            "The checked-in static preview model must load with bounds");

        // bounds: 読み込んだPreview Modelの局所境界。
        const auto& bounds = model->localBounds;
        // preview camera配置に使うmodel bounds中心です。
        const DirectX::XMFLOAT3 modelCenter{
            (bounds.minimum.x + bounds.maximum.x) * 0.5f,
            (bounds.minimum.y + bounds.maximum.y) * 0.5f,
            (bounds.minimum.z + bounds.maximum.z) * 0.5f };
        // modelSpan: camera範囲を決めるmodel bounds寸法。
        const float modelSpan = std::max({
            bounds.maximum.x - bounds.minimum.x,
            bounds.maximum.y - bounds.minimum.y,
            bounds.maximum.z - bounds.minimum.z,
            0.1f });
        // modelDistance: boundsを収めるpreview camera距離。
        const float modelDistance = modelSpan * 3.0f + 1.0f;
        // modelFocus: preview cameraが向くbounds中心。
        const auto modelFocus = DirectX::XMLoadFloat3(&modelCenter);
        // modelView: model preview用camera view matrix。
        const auto modelView = DirectX::XMMatrixLookAtLH(
            DirectX::XMVectorSet(
                modelCenter.x + modelDistance,
                modelCenter.y + modelDistance * 0.75f,
                modelCenter.z - modelDistance,
                1.0f),
            modelFocus,
            DirectX::XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f));
        // modelProjection: model preview用projection matrix。
        const auto modelProjection = DirectX::XMMatrixOrthographicLH(
            modelSpan * 2.2f,
            modelSpan * 2.2f,
            0.01f,
            modelDistance * 4.0f);

        // modelTarget: model previewを描画するoffscreen target。
        LamaPon::RenderTarget modelTarget;
        graphics.ResizeOffscreenTarget(modelTarget, 64, 64);
        // model previewのframe clear color。
        constexpr float modelClear[]{
            0.035f, 0.045f, 0.06f, 1.0f };
        graphics.BeginOffscreenTarget(modelTarget, modelClear);
        modelPreviewRenderer->DrawModel(
            *model,
            identity,
            modelView,
            modelProjection,
            previewMaterial,
            true);
        graphics.PublishOffscreenTarget(modelTarget);

        renderer->NewFrame();
        ImGui::NewFrame();
        // modelTextureReference: preview modelが参照するtexture handle。
        const auto modelTextureReference =
            renderer->DisplayTextureReference(modelTarget);
        DrawImageWindow(
            "Model preview",
            ImVec2{ 28.0f, 8.0f },
            modelTextureReference);
        ImGui::Render();

        graphics.BeginFrame(clearColor);
        renderer->RenderDrawData(ImGui::GetDrawData());
        // modelPixels: model pixel列。
        const auto modelPixels = graphics.CaptureBackBuffer(
            capturedWidth,
            capturedHeight);
        graphics.EndFrame();

        // modelPixelCount: 描画閾値を超えたpixel数。
        std::size_t modelPixelCount{};
        // expectedModelClear: 描画外pixelと比較するclear color。
        constexpr std::array<int, 3> expectedModelClear{
            9, 11, 15 };
        // model preview中央領域のrowを走査します。
        for (std::uint32_t y = 10; y < 54; ++y)
        {
            // 各rowのpixelを走査します。
            for (std::uint32_t x = 30; x < 66; ++x)
            {
                // offset: RGBA buffer内の検証pixel先頭byte位置。
                const auto offset =
                    (static_cast<std::size_t>(y) * Width + x)
                    * 4u;
                // capture pixelとclear colorのchannel差です。
                const int difference =
                    std::abs(
                        static_cast<int>(modelPixels[offset])
                        - expectedModelClear[0])
                    + std::abs(
                        static_cast<int>(modelPixels[offset + 1u])
                        - expectedModelClear[1])
                    + std::abs(
                        static_cast<int>(modelPixels[offset + 2u])
                        - expectedModelClear[2]);
                // clear colorとの差が閾値を超えたpixelを数えます。
                if (difference > 20)
                {
                    ++modelPixelCount;
                }
            }
        }
        Require(
            modelPixelCount >= 8u,
            "The DirectX 11 model preview renderer must draw the static model");

        // rendererが保持する元ImGui context。
        auto* const ownerContext = ImGui::GetCurrentContext();
        // context不一致検査用に作る別ImGui context。
        auto* const alternateContext = ImGui::CreateContext();
        ImGui::SetCurrentContext(alternateContext);
        RequireThrows<std::logic_error>(
            [&] { renderer->NewFrame(); },
            "Editor GUI renderer must reject a different ImGui context");
        RequireThrows<std::logic_error>(
            [&]
            {
                static_cast<void>(
                    renderer->TextureReference(textureAsset));
            },
            "Asset texture conversion must reject a different ImGui context");
        RequireThrows<std::logic_error>(
            [&]
            {
                static_cast<void>(
                    renderer->DisplayTextureReference(displayTarget));
            },
            "Display texture conversion must reject a different ImGui context");
        renderer->Shutdown();
        Require(
            !renderer->IsInitialized()
                && ImGui::GetCurrentContext() == alternateContext,
            "Editor GUI shutdown must restore the caller's ImGui context");
        ImGui::DestroyContext(alternateContext);
        ImGui::SetCurrentContext(ownerContext);

        {
            // automaticRenderer: 自動生成rendererの初期化結果。
            auto automaticRenderer =
                LamaPon::CreateEditorGuiRenderer(
                    graphics.ActiveRenderingApi());
            automaticRenderer->Initialize(graphics);
            Require(ImGui::GetIO().BackendRendererUserData != nullptr,
                "Initialized editor GUI renderer must register backend data");
        }
        Require(ImGui::GetIO().BackendRendererUserData == nullptr,
            "Editor GUI renderer destructor must release backend data");
    }

    // CheckD3D12GuiLifecycle(): D3D12 GUI rendererのresource・thread・resize契約を検証します。
    void CheckD3D12GuiLifecycle()
    {
        // D3D12 renderer検査用のhidden window。
        HiddenWindow window;
        // graphics: lifecycleと描画状態を検証するGraphicsDevice。
        LamaPon::GraphicsDevice graphics;
        graphics.Initialize(
            window.Get(),
            Width,
            Height,
            LamaPon::RenderingApi::DirectX12Experimental);
        // D3D12が有効でなければdiagnostic付きで失敗させます。
        if (graphics.ActiveRenderingApi()
            != LamaPon::RenderingApi::DirectX12Experimental)
        {
            // entries: profilerのsection一覧。
            const auto entries = LamaPon::Logger::Instance().Snapshot();
            // message: 例外へ渡す診断message。
            std::string message{
                "DirectX 12 editor GUI test did not activate DirectX 12" };
            // 初期化diagnosticを例外messageへ追加します。
            for (const auto& entry : entries)
            {
                message += "\n";
                message += entry.message;
            }
            // 集めたdiagnosticを付けてtestを失敗させます。
            throw std::runtime_error(message);
        }
        Require(
            graphics.ActiveRenderingApi()
                == LamaPon::RenderingApi::DirectX12Experimental,
            "DirectX 12 editor GUI test did not activate DirectX 12");

        // D3D12 rendererが所有するImGui context。
        ImGuiContextScope imguiContext;
        // renderer: 現在のgraphics API用GUI renderer。
        auto renderer = LamaPon::CreateEditorGuiRenderer(
            graphics.ActiveRenderingApi());
        Require(
            renderer != nullptr
                && renderer->Api()
                    == LamaPon::RenderingApi::DirectX12Experimental
                && !renderer->IsInitialized(),
            "DirectX 12 editor GUI factory returned an invalid renderer");
        renderer->Initialize(graphics);
        Require(
            renderer->IsInitialized()
                && ImGui::GetIO().BackendRendererUserData != nullptr,
            "DirectX 12 Dear ImGui backend did not initialize");
        RequireThrowsExactly<std::logic_error>(
            [&] { renderer->Initialize(graphics); },
            "DirectX 12 editor GUI renderer accepted duplicate initialization");
        RequireThrowsExactly<std::logic_error>(
            [&]
            {
                graphics.Initialize(
                    window.Get(),
                    Width,
                    Height,
                    LamaPon::RenderingApi::DirectX11);
            },
            "DirectX 12 editor GUI renderer did not hold a graphics lease");

        // D3D12 GUI captureのframe clear color。
        constexpr float clearColor[]{ 0.0f, 0.0f, 0.0f, 1.0f };
        graphics.BeginFrame(clearColor);
        // debugLinePoints: profiler plotに描くline sample列。
        const std::array debugLinePoints{
            DirectX::XMFLOAT3{ -0.8f, 0.0f, 0.0f },
            DirectX::XMFLOAT3{ 0.8f, 0.0f, 0.0f }
        };
        graphics.Debug().DrawLines(
            debugLinePoints,
            DirectX::XMVectorSet(1.0f, 0.1f, 0.05f, 1.0f),
            DirectX::XMMatrixIdentity(),
            DirectX::XMMatrixIdentity());
        // capturedWidth: capture済み 幅。
        std::uint32_t capturedWidth{};
        // capturedHeight: capture済み 高さ。
        std::uint32_t capturedHeight{};
        // debugPixels: debug pixel列。
        const auto debugPixels = graphics.CaptureBackBuffer(
            capturedWidth,
            capturedHeight);
        graphics.EndFrame();
        // debugLinePixelCount: debug line色を含むpixel数。
        std::size_t debugLinePixelCount{};
        // expected debug line周辺のrowだけを検査します。
        for (std::uint32_t y = Height / 2u - 2u;
            y <= Height / 2u + 2u;
            ++y)
        {
            // 対象rowの全pixelを走査します。
            for (std::uint32_t x{}; x < Width; ++x)
            {
                // offset: RGBA buffer内の検証pixel先頭byte位置。
                const auto offset =
                    (static_cast<std::size_t>(y) * Width + x) * 4u;
                // 赤いdebug lineに一致するpixelを数えます。
                if (debugPixels[offset] > 180u
                    && debugPixels[offset + 1u] < 80u
                    && debugPixels[offset + 2u] < 80u)
                {
                    ++debugLinePixelCount;
                }
            }
        }
        Require(
            debugLinePixelCount >= Width / 3u,
            "DirectX 12 debug renderer did not draw the editor line");

        // texture: readback対象のtexture resource。
        auto texture = CreateSolidTexture(
            graphics,
            { 230u, 40u, 20u, 255u });
        renderer->NewFrame();
        ImGui::NewFrame();
        DrawImageWindow(
            "D3D12Image",
            ImVec2{ 8.0f, 8.0f },
            renderer->TextureReference(texture));
        ImGui::Render();

        graphics.BeginFrame(clearColor);
        renderer->RenderDrawData(ImGui::GetDrawData());
        // pixels: pixel列。
        const auto pixels = graphics.CaptureBackBuffer(
            capturedWidth,
            capturedHeight);
        Require(
            capturedWidth == Width
                && capturedHeight == Height
                && pixels.size()
                    == static_cast<std::size_t>(Width) * Height * 4u,
            "DirectX 12 editor GUI capture returned an invalid image");
        RequirePixelNear(
            pixels,
            20u,
            20u,
            { 230u, 40u, 20u },
            "DirectX 12 editor GUI did not sample the texture asset");
        graphics.EndFrame();

        graphics.Assets().SetAssetRoot(
            std::filesystem::path{ LAMAPON_TEST_ASSET_DIR });
        // modelPath: preview対象modelのasset path。
        const auto modelPath =
            std::filesystem::path{ LAMAPON_TEST_ASSET_DIR }
            / "models"
            / "arrow.cmo";
        // model: 読み込んだpreview model。
        const auto model = graphics.Assets().LoadModel(modelPath);
        Require(
            model != nullptr
                && model->skeletalModel != nullptr
                && model->hasLocalBounds,
            "The DirectX 12 editor preview model did not load neutral "
            "geometry");
        // modelRenderer: model previewを描画するrenderer。
        auto modelRenderer =
            LamaPon::CreateEditorModelPreviewRenderer(
                graphics.ActiveRenderingApi(),
                graphics);
        Require(
            modelRenderer != nullptr
                && modelRenderer->Api()
                    == LamaPon::RenderingApi::DirectX12Experimental,
            "DirectX 12 model preview factory returned an invalid renderer");
        // previewMaterial: model preview用material。
        const LamaPon::LitMaterial previewMaterial{
            DirectX::XMFLOAT4{ 0.15f, 0.82f, 1.0f, 1.0f },
            {},
            {},
            0.8f
        };
        // identity: preview modelの初期transform。
        const auto identity = DirectX::XMMatrixIdentity();
        // emptyModel: 空model時のpreview拒否を試すfixture。
        const LamaPon::ModelAsset emptyModel;
        RequireThrowsExactly<std::invalid_argument>(
            [&]
            {
                modelRenderer->DrawModel(
                    emptyModel,
                    identity,
                    identity,
                    identity,
                    previewMaterial,
                    true);
            },
            "DirectX 12 model preview accepted an empty model");

        // bounds: 読み込んだDirectX 12 Modelの局所境界。
        const auto& bounds = model->localBounds;
        // preview camera配置に使うmodel bounds中心です。
        const DirectX::XMFLOAT3 modelCenter{
            (bounds.minimum.x + bounds.maximum.x) * 0.5f,
            (bounds.minimum.y + bounds.maximum.y) * 0.5f,
            (bounds.minimum.z + bounds.maximum.z) * 0.5f
        };
        // modelSpan: camera範囲を決めるmodel bounds寸法。
        const float modelSpan = std::max({
            bounds.maximum.x - bounds.minimum.x,
            bounds.maximum.y - bounds.minimum.y,
            bounds.maximum.z - bounds.minimum.z,
            0.1f
        });
        // modelDistance: boundsを収めるpreview camera距離。
        const float modelDistance = modelSpan * 3.0f + 1.0f;
        // modelView: model preview用camera view matrix。
        const auto modelView = DirectX::XMMatrixLookAtLH(
            DirectX::XMVectorSet(
                modelCenter.x + modelDistance,
                modelCenter.y + modelDistance * 0.75f,
                modelCenter.z - modelDistance,
                1.0f),
            DirectX::XMLoadFloat3(&modelCenter),
            DirectX::XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f));
        // modelProjection: model preview用projection matrix。
        const auto modelProjection = DirectX::XMMatrixOrthographicLH(
            modelSpan * 2.2f,
            modelSpan * 2.2f,
            0.01f,
            modelDistance * 4.0f);
        // modelTarget: model previewを描画するoffscreen target。
        LamaPon::RenderTarget modelTarget;
        graphics.ResizeOffscreenTarget(modelTarget, 64u, 64u);
        // D3D12 model previewのframe clear color。
        constexpr float modelClear[]{ 0.035f, 0.045f, 0.06f, 1.0f };
        graphics.BeginOffscreenTarget(modelTarget, modelClear);
        modelRenderer->DrawModel(
            *model,
            identity,
            modelView,
            modelProjection,
            previewMaterial,
            true);
        graphics.PublishOffscreenTarget(modelTarget);

        renderer->NewFrame();
        ImGui::NewFrame();
        DrawImageWindow(
            "D3D12ModelPreview",
            ImVec2{ 28.0f, 8.0f },
            renderer->DisplayTextureReference(modelTarget));
        ImGui::Render();
        graphics.BeginFrame(clearColor);
        renderer->RenderDrawData(ImGui::GetDrawData());
        // modelPixels: model pixel列。
        const auto modelPixels = graphics.CaptureBackBuffer(
            capturedWidth,
            capturedHeight);
        graphics.EndFrame();

        // modelPixelCount: 描画閾値を超えたpixel数。
        std::size_t modelPixelCount{};
        // expectedModelClear: 描画外pixelと比較するclear color。
        constexpr std::array<int, 3> expectedModelClear{ 9, 11, 15 };
        // model preview中央領域のrowを走査します。
        for (std::uint32_t y = 10u; y < 54u; ++y)
        {
            // 各rowのpixelを走査します。
            for (std::uint32_t x = 30u; x < 66u; ++x)
            {
                // offset: RGBA buffer内の検証pixel先頭byte位置。
                const auto offset =
                    (static_cast<std::size_t>(y) * Width + x) * 4u;
                // difference: 実pixelと期待色の最大channel差。
                const int difference =
                    std::abs(static_cast<int>(modelPixels[offset])
                        - expectedModelClear[0])
                    + std::abs(static_cast<int>(modelPixels[offset + 1u])
                        - expectedModelClear[1])
                    + std::abs(static_cast<int>(modelPixels[offset + 2u])
                        - expectedModelClear[2]);
                // clear colorとの差が閾値を超えたpixelを数えます。
                if (difference > 20)
                {
                    ++modelPixelCount;
                }
            }
        }
        Require(
            modelPixelCount >= 8u,
            "The DirectX 12 model preview renderer did not draw the model");

        Require(
            graphics.Gpu().IsSupported(),
            "The DirectX 12 editor did not expose GPU timestamp profiling");
        // 連続する4 frameのGPU timingを収集します。
        for (std::size_t frame{}; frame < 4u; ++frame)
        {
            graphics.BeginFrame(clearColor);
            {
                // section: D3D12 profilerに登録されたsection。
                LamaPon::GpuProfiler::SectionScope section{
                    graphics.Gpu(), "D3D12EditorProfiler" };
                graphics.Debug().DrawLines(
                    debugLinePoints,
                    DirectX::XMVectorSet(1.0f, 0.1f, 0.05f, 1.0f),
                    DirectX::XMMatrixIdentity(),
                    DirectX::XMMatrixIdentity());
            }
            graphics.EndFrame();
        }
        // gpuSections: 直近FrameのGPU計測区間。
        const auto& gpuSections = graphics.Gpu().LatestSections();
        Require(
            std::ranges::any_of(
                gpuSections,
                [](const LamaPon::GpuProfiler::SectionTime& section)
                {
                    // D3D12 GUI profiler sectionの有効な計測を返します。
                    return section.name == "D3D12EditorProfiler"
                        && section.milliseconds >= 0.0f;
                }),
            "The DirectX 12 editor GPU profiler did not resolve its section");
        // pipelineStatistics: 直近のGPU Pipeline統計。
        const auto& pipelineStatistics =
            graphics.Gpu().LatestPipelineStatistics();
        Require(
            pipelineStatistics.valid
                && pipelineStatistics.inputAssemblerVertices >= 2u
                && pipelineStatistics.vertexShaderInvocations >= 2u,
            "The DirectX 12 editor GPU profiler did not resolve pipeline "
            "statistics");

        renderer->Shutdown();
        Require(
            !renderer->IsInitialized()
                && ImGui::GetIO().BackendRendererUserData == nullptr,
            "DirectX 12 editor GUI shutdown retained backend data");
        renderer->Shutdown();
        graphics.Initialize(
            window.Get(),
            Width,
            Height,
            LamaPon::RenderingApi::DirectX11);
        Require(
            graphics.ActiveRenderingApi()
                == LamaPon::RenderingApi::DirectX11,
            "DirectX 12 editor GUI shutdown retained its graphics lease");
    }
}

static_assert(!std::is_copy_constructible_v<
    LamaPon::GraphicsDeviceResourceLease>);
static_assert(!std::is_copy_assignable_v<
    LamaPon::GraphicsDeviceResourceLease>);
static_assert(std::is_nothrow_move_constructible_v<
    LamaPon::GraphicsDeviceResourceLease>);
static_assert(std::is_nothrow_move_assignable_v<
    LamaPon::GraphicsDeviceResourceLease>);
static_assert(std::is_nothrow_destructible_v<
    LamaPon::GraphicsDeviceResourceLease>);
static_assert(!std::is_copy_constructible_v<
    LamaPon::SpriteRenderPass>);
static_assert(!std::is_copy_assignable_v<
    LamaPon::SpriteRenderPass>);
static_assert(std::is_nothrow_move_constructible_v<
    LamaPon::SpriteRenderPass>);
static_assert(std::is_nothrow_move_assignable_v<
    LamaPon::SpriteRenderPass>);
static_assert(std::is_nothrow_destructible_v<
    LamaPon::SpriteRenderPass>);

// main(): GUI renderer lifecycle suiteを実行して成否を返します。
int main()
{
    // COM初期化結果から終了処理の要否を決めます。
    const HRESULT comResult =
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    // uninitialize: renderer終了経路を選ぶtest flag。
    const bool uninitialize = SUCCEEDED(comResult);
    // result: test suiteのfailure数。
    int result{};
    // 初期化済みdeviceが不要なtestを一括実行します。
    try
    {
        // graphics: lifecycleと描画状態を検証するGraphicsDevice。
        LamaPon::GraphicsDevice graphics;
        // shadowMap: shadow map初期化状態の検証参照。
        LamaPon::ShadowMap shadowMap;
        // offscreenTarget: offscreen targetの初期化状態の検証参照。
        LamaPon::RenderTarget offscreenTarget;
        // clusteredLighting: clustered lighting初期化状態の検証参照。
        LamaPon::LightingState clusteredLighting;
        // 別backend由来として拒否するoutput state。
        TestGraphicsOutputState foreignOutputState;
        // clusteredIdentity: clustered lighting用identity matrix。
        const auto clusteredIdentity =
            DirectX::XMMatrixIdentity();
        // offscreen targetのframe clear color。
        constexpr float offscreenClear[]{
            0.0f, 0.0f, 0.0f, 1.0f };
        // sprite pass前のcamera matrixを復元確認に使います。
        const DirectX::XMFLOAT4X4 historyViewProjection{
            1.0f, 2.0f, 3.0f, 4.0f,
            5.0f, 6.0f, 7.0f, 8.0f,
            9.0f, 10.0f, 11.0f, 12.0f,
            13.0f, 14.0f, 15.0f, 16.0f };
        // autoExposureSettings: auto exposureの既定設定。
        LamaPon::AutoExposureSettings autoExposureSettings{};
        autoExposureSettings.enabled = true;
        RequireThrowsExactly<std::logic_error>(
            [&]
            {
                graphics.BeginShadowMap(shadowMap, 0);
            },
            "Beginning a shadow map requires an initialized device");
        RequireThrowsExactly<std::logic_error>(
            [&]
            {
                graphics.EndShadowMap(shadowMap);
            },
            "Ending a shadow map requires an initialized device");
        RequireThrowsExactly<std::logic_error>(
            [&]
            {
                graphics.UpdateClusteredLights(
                    clusteredLighting,
                    clusteredIdentity,
                    clusteredIdentity,
                    1,
                    1);
            },
            "Updating clustered lights requires an initialized device");
        RequireThrowsExactly<std::logic_error>(
            [&]
            {
                static_cast<void>(
                    graphics.CaptureOutputState());
            },
            "Capturing output state requires an initialized device");
        RequireThrowsExactly<std::logic_error>(
            [&]
            {
                graphics.RestoreOutputState(
                    foreignOutputState);
            },
            "Restoring output state requires an initialized device");
        RequireThrowsExactly<std::logic_error>(
            [&]
            {
                graphics.ResizeOffscreenTarget(
                    offscreenTarget,
                    1,
                    1);
            },
            "Resizing an offscreen target requires an initialized device");
        RequireThrowsExactly<std::logic_error>(
            [&]
            {
                graphics.BeginOffscreenTarget(
                    offscreenTarget,
                    offscreenClear);
            },
            "Beginning an offscreen target requires an initialized device");
        RequireThrowsExactly<std::logic_error>(
            [&]
            {
                graphics.BindOffscreenTarget(offscreenTarget);
            },
            "Binding an offscreen target requires an initialized device");
        RequireThrowsExactly<std::logic_error>(
            [&]
            {
                graphics.PublishOffscreenTarget(
                    offscreenTarget);
            },
            "Publishing an offscreen target requires an initialized device");
        RequireThrowsExactly<std::logic_error>(
            [&]
            {
                graphics.BindOffscreenTargetDepthOnly(
                    offscreenTarget);
            },
            "Binding an offscreen depth target requires an initialized device");
        RequireThrowsExactly<std::logic_error>(
            [&]
            {
                graphics.CaptureOffscreenTargetDepth(
                    offscreenTarget);
            },
            "Capturing offscreen depth requires an initialized device");
        RequireThrowsExactly<std::logic_error>(
            [&]
            {
                graphics.CaptureOffscreenTargetColorHistory(
                    offscreenTarget,
                    historyViewProjection);
            },
            "Capturing offscreen color history requires an initialized device");
        RequireThrowsExactly<std::logic_error>(
            [&]
            {
                graphics.CaptureOffscreenTargetTemporalHistory(
                    offscreenTarget,
                    historyViewProjection);
            },
            "Capturing offscreen temporal history requires an initialized device");
        RequireThrowsExactly<std::logic_error>(
            [&]
            {
                static_cast<void>(
                    graphics.UpdateOffscreenTargetAutoExposure(
                        offscreenTarget,
                        autoExposureSettings,
                        1.0f / 60.0f));
            },
            "Updating offscreen auto exposure requires an initialized device");
        // modelPreviewRenderer: model preview用renderer factoryの結果。
        const auto modelPreviewRenderer =
            LamaPon::CreateEditorModelPreviewRenderer(
                LamaPon::RenderingApi::DirectX11,
                graphics);
        Require(
            modelPreviewRenderer != nullptr
                && modelPreviewRenderer->Api()
                    == LamaPon::RenderingApi::DirectX11,
            "DirectX 11 model preview factory must return a renderer");
        // emptyModel: 空model時のpreview拒否を試すfixture。
        const LamaPon::ModelAsset emptyModel;
        // previewMaterial: model preview用material。
        const LamaPon::LitMaterial previewMaterial;
        // identity: preview modelの初期transform。
        const auto identity = DirectX::XMMatrixIdentity();
        RequireThrowsExactly<std::logic_error>(
            [&]
            {
                modelPreviewRenderer->DrawModel(
                    emptyModel,
                    identity,
                    identity,
                    identity,
                    previewMaterial,
                    true);
            },
            "Model preview drawing requires an initialized graphics device");
        RequireModelPreviewFactoryRejected(
            LamaPon::RenderingApi::Auto,
            graphics,
            "Model preview factory must reject unresolved Auto");
        // uninitializedD3D12ModelPreview: 未初期化D3D12のmodel preview拒否fixture。
        const auto uninitializedD3D12ModelPreview =
            LamaPon::CreateEditorModelPreviewRenderer(
                LamaPon::RenderingApi::DirectX12Experimental,
                graphics);
        Require(
            uninitializedD3D12ModelPreview != nullptr
                && uninitializedD3D12ModelPreview->Api()
                    == LamaPon::RenderingApi::DirectX12Experimental,
            "Model preview factory must create a DirectX 12 renderer");
        RequireThrowsExactly<std::logic_error>(
            [&]
            {
                uninitializedD3D12ModelPreview->DrawModel(
                    emptyModel,
                    identity,
                    identity,
                    identity,
                    previewMaterial,
                    true);
            },
            "DirectX 12 model preview must reject an uninitialized device");
        RequireModelPreviewFactoryRejected(
            static_cast<LamaPon::RenderingApi>(-1),
            graphics,
            "Model preview factory must reject an unknown rendering API");
        // renderer: 現在のgraphics API用GUI renderer。
        const auto renderer = LamaPon::CreateEditorGuiRenderer(
            LamaPon::RenderingApi::DirectX11);
        Require(renderer != nullptr,
            "DirectX 11 editor GUI factory must return a renderer");
        Require(renderer->Api() == LamaPon::RenderingApi::DirectX11,
            "DirectX 11 editor GUI renderer must report DirectX 11");
        Require(!renderer->IsInitialized(),
            "A newly created editor GUI renderer must not be initialized");

        {
            // renderer初期化拒否を試すImGui context。
            ImGuiContextScope imguiContext;
            // 未初期化deviceでrenderer初期化が拒否されるか試します。
            try
            {
                renderer->Initialize(graphics);
                // 初期化成功は未初期化device拒否契約への違反です。
                throw std::runtime_error(
                    "Editor GUI initialization must reject an uninitialized device");
            }
            // 契約どおりinvalid_argumentで拒否されたことを確認します。
            catch (const std::invalid_argument&)
            {
            }
        }
        Require(!renderer->IsInitialized(),
            "Rejected initialization must leave the renderer uninitialized");
        renderer->Shutdown();

        RequireFactoryRejected(
            LamaPon::RenderingApi::Auto,
            "Editor GUI factory must reject unresolved Auto");
        // uninitializedD3D12Renderer: 未初期化D3D12 renderer拒否fixture。
        const auto uninitializedD3D12Renderer =
            LamaPon::CreateEditorGuiRenderer(
                LamaPon::RenderingApi::DirectX12Experimental);
        Require(
            uninitializedD3D12Renderer != nullptr
                && uninitializedD3D12Renderer->Api()
                    == LamaPon::RenderingApi::DirectX12Experimental
                && !uninitializedD3D12Renderer->IsInitialized(),
            "Editor GUI factory must create a DirectX 12 renderer");
        {
            // 未初期化D3D12 renderer検査用のImGui context。
            ImGuiContextScope imguiContext;
            RequireThrowsExactly<std::invalid_argument>(
                [&]
                {
                    uninitializedD3D12Renderer->Initialize(graphics);
                },
                "DirectX 12 editor GUI initialization must reject an "
                "uninitialized device");
        }
        RequireFactoryRejected(
            static_cast<LamaPon::RenderingApi>(-1),
            "Editor GUI factory must reject an unknown rendering API");

        CheckD3D11Lifecycle();
        CheckD3D12GuiLifecycle();
    }
    // 予期しないtest例外をfailureとして報告します。
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        result = 1;
    }
    // COM初期化に成功した場合だけ対応する終了処理を行います。
    if (uninitialize)
    {
        CoUninitialize();
    }
    // test suiteの成否をprocessへ返します。
    return result;
}
