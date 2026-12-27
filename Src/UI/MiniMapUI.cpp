// Presents MiniMap layers and handles widget/input visibility, including the V2 building layer.
#include "BuildingMapLoadingTrace.h"
#include "Services/Viewport.h"
#include "../Map/Map.h"
#if defined(MODLOADER_CLIENT_BUILD)

#include "MiniMapUI.h"
#include "Config/Config.h"
#include <mutex>
#include "MapOverlays.h"
#include "DebugText.h"
#include "Input/MouseWheel.h"
#include "Map/FogOfWar/FogOfWar.h"
#include "Map/Foundables/Foundables.h"
#include "Map/AlienActors/AlienActors.h"
#include "Map/PointsOfInterest/PointsOfInterest.h"
#include "Map/Terrain/Terrain.h"
#include "Map/Terrain/NativeTerrainPresentation.h"
#include "BuildingLayer.h"
#include <MiniMapLib/Services/Map/Buildings/BuildingMapService.h>

#include "plugin.h"
#include "plugin_helpers.h"
#include "Services/Input.h"
#include "Services/Runtime.h"

#include <atomic>
#include <cstdint>
#include <exception>
#include <memory>
#include <vector>

namespace
{
    namespace S = MiniMap::Services;
    MiniMapLib::Services::Widget g_widget{};
    MiniMapLib::Services::Acceptance g_widgetAcceptance = MiniMapLib::Services::Acceptance::Rejected;

    std::atomic<bool> g_userVisible{false};
    std::atomic<uint32_t> g_blockingMenuMask{0};
    std::mutex g_bindingMutex;
    bool g_bindingsActive = false; // Protected by g_bindingMutex.
    std::atomic<bool> g_inputActive{false};
    MiniMapLib::Services::Registration g_toggleBinding{}, g_zoomInBinding{}, g_zoomOutBinding{};
    std::mutex g_buildingLayerMutex;
    std::shared_ptr<::MiniMapUI::BuildingLayer> g_buildingLayer;
    std::vector<std::shared_ptr<::MiniMapUI::BuildingLayer>> g_retiredBuildingLayers;
    bool g_buildingLayerViewportOpened = false;


    constexpr float kWindowWidth = 300.0f;
    constexpr float kWindowHeight = 300.0f;

    // Keep all map content slightly inside the widget boundary. This outer
    // strip is reserved for the current/future MiniMap frame.
    constexpr float kMapViewportInset = 4.0f;


    bool IsEffectivelyVisible()
    {
        return g_userVisible.load(std::memory_order_acquire) &&
            g_blockingMenuMask.load(std::memory_order_acquire) == 0;
    }

    /** Removes the overlay and reports whether every adapter callback has drained. */
    bool RemoveWidget()
    {
        if (!g_widget.id)
        {
            return true;
        }
        auto* viewport = S::TryViewport();
        if (viewport == nullptr)
        {
            return false;
        }
        const auto removal = viewport->Remove(g_widget);
        if (removal.core != MiniMapLib::Services::CoreDrain::Quiescent)
        {
            return false;
        }
        g_widget = {};
        g_widgetAcceptance = MiniMapLib::Services::Acceptance::Rejected;
        return true;
    }

    void Render(void*, MiniMapLib::Services::ICanvas& ui)
    {
        if (!IsEffectivelyVisible())
        {
            return;
        }


        const auto position = ui.WindowPosition();
        const auto size = ui.WindowSize();
        const float windowX = position.x;
        const float windowY = position.y;
        const float windowWidth = size.x;
        const float windowHeight = size.y;

        if (windowWidth <= 1.0f ||
            windowHeight <= 1.0f)
        {
            return;
        }

        const float viewportX =
            windowX +
            kMapViewportInset;

        const float viewportY =
            windowY +
            kMapViewportInset;

        const float viewportWidth =
            windowWidth -
            kMapViewportInset *
            2.0f;

        const float viewportHeight =
            windowHeight -
            kMapViewportInset *
            2.0f;

        if (viewportWidth <= 1.0f ||
            viewportHeight <= 1.0f)
        {
            return;
        }

        /*
         * Reserve the complete content area.
         *
         * Although the visible widget is painted through the draw list,
         * ImGui still needs an item covering the window so that the
         * window behaves as a normal draggable widget.
         */
        const auto available = ui.ContentAvailable();
        if (available.x > 0.0f && available.y > 0.0f)
            ui.ReserveContent(available);

        MiniMapLib::Services::DrawLayer drawList =
            MiniMapLib::Services::DrawLayer::Window;

        /*
         * Stage 1 placeholder.
         *
         * These colors use ImGui's packed ABGR representation:
         * 0xAABBGGRR.
         */
        constexpr uint32_t backgroundColor =
            0xD0201818u;

        constexpr uint32_t borderColor =
            0x80606060u;

        constexpr float rounding = 8.0f;

        ui.FilledRect(drawList, {windowX, windowY}, {windowX + windowWidth, windowY + windowHeight}, backgroundColor, rounding);

        const auto settings = MiniMapConfig::GetRenderSettings();
        MiniMapMap::Transform transform = {};

        if (MiniMapTerrain::Render(
            ui,
            viewportX,
            viewportY,
            viewportWidth,
            viewportHeight,
            transform,
            settings))
        {
            std::shared_ptr<::MiniMapUI::BuildingLayer> buildingLayer;
            {
                std::lock_guard<std::mutex> lock(g_buildingLayerMutex);
                buildingLayer = g_buildingLayer;
            }
            // BuildingMap sprites carry no FE floor selection and otherwise project surface buildings indoors.
            if (buildingLayer != nullptr && !transform.InForgottenEngine)
            {
                buildingLayer->Render(ui, transform, settings.Buildings.ShowLayer
#if defined(_DEBUG)
                    , settings.ShowBuildingSectionGrid
#endif
                );
            }
            MiniMapFogOfWar::Render(
                ui,
                transform, settings.Fog);

            MiniMapAlienActors::SetViewport(transform);

            MiniMapTerrainSource::NativeTerrainPresentation::SelectionObservation selectionObservation;

            if (settings.Foundables.ShowLayer)
            {
                MiniMapFoundables::Render(
                    ui,
                    transform, settings.Foundables, settings.Fog, selectionObservation.GetCoverage());
            }

            if (settings.POI.ShowLayer)
            {
                MiniMapPointsOfInterest::Render(
                    ui,
                    transform, settings.POI, settings.Fog);
            }

            if (settings.ShowAlienActors)
            {
                MiniMapAlienActors::Render(ui, transform, settings.Fog, selectionObservation.GetCoverage());
            }

            MiniMapOverlays::Render(
                ui,
                transform, false, settings.CoordsInUEUnits, settings.ShowCompass, settings.Fog);
        }

        if (settings.ShowCoordinates)
        {
            MiniMapOverlays::RenderCoordinates(ui, transform, settings.CoordsInUEUnits);
        }

        ui.Rect(drawList, {windowX, windowY}, {windowX + windowWidth, windowY + windowHeight}, borderColor, rounding, 1.0f);

#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        const auto debugText = MiniMapDebugText::GetDebugText();
        if (debugText && !debugText->empty())
        {
            float textWidth = 0.0f, textHeight = 0.0f;
            { const auto measured = ui.MeasureText(debugText->c_str(), false, -1.0f); textWidth = measured.x; textHeight = measured.y; };
            const float x = windowX + kMapViewportInset;
            const float y = windowY + windowHeight + kMapViewportInset;
            const auto debugDrawList = MiniMapLib::Services::DrawLayer::Foreground;
            ui.FilledRect(debugDrawList, {x - 4.0f, y - 4.0f}, {x + textWidth + 4.0f, y + textHeight + 4.0f}, 0xC0202020, 3.0f);
            ui.Text(debugDrawList, {x, y}, 0xFFE0E0E0, debugText->c_str());
        }
#endif
    }

    void ApplyVisibility()
    {
        MiniMapMouseWheel::RefreshVisibility();
        // Reopening must wait for a fresh game-thread sample, even if no tick
        // occurred during a hidden interval. No native reads on this UI path.
        MiniMapTerrain::InvalidatePresentation();
        const bool visible = g_userVisible.load(std::memory_order_acquire);
        const bool effectiveVisible = visible &&
            g_blockingMenuMask.load(std::memory_order_acquire) == 0;
        if (g_widget.id) if (auto* viewport = S::TryViewport())
            viewport->SetVisible(g_widget, effectiveVisible);

#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        LOG_INFO(
            effectiveVisible
            ? "MiniMap: widget shown"
            : "MiniMap: widget hidden");
#endif
    }


    void OnToggleKeyPressed(void*)
    {
        if (!g_inputActive.load(std::memory_order_acquire)) return;
        bool visible = g_userVisible.load(std::memory_order_acquire);
        while (!g_userVisible.compare_exchange_weak(
            visible, !visible, std::memory_order_acq_rel, std::memory_order_acquire))
        {
        }
        ApplyVisibility();
    }

    void OnManualZoom(float delta)
    {
        const bool active = g_inputActive.load(std::memory_order_acquire);
        const bool visible = IsEffectivelyVisible();
        const bool ready = MiniMapMap::GameplayReady();
        if (active && visible && ready)
        {
            MiniMapTerrain::AdjustZoom(delta);
        }
    }
    void OnZoomIn(void*)
    {
        OnManualZoom(1.0f);
    }
    void OnZoomOut(void*)
    {
        OnManualZoom(-1.0f);
    }
    bool RegisterAbsent(const MiniMapConfig::Keybind& binding,
        MiniMapLib::Services::Registration& token, S::SettingName preference, S::ActionFn callback)
    {
        if (token.id || !binding[0]) return true;
        auto* input = S::TryInput();
        if (!input)
        {
            LOG_ERROR("MiniMap: input service unavailable while binding action section = %.*s, key = %.*s",
                static_cast<int>(preference.section.size()), preference.section.data(),
                static_cast<int>(preference.key.size()), preference.key.data());
            return false;
        }
        const auto receipt = input->BindAction({preference, binding.data()}, callback, nullptr);
        token = receipt.token; // Retain cancellation identity even on ambiguous submission.
        const bool accepted = receipt.acceptance == MiniMapLib::Services::Acceptance::AcceptedUnverified ||
            receipt.acceptance == MiniMapLib::Services::Acceptance::VerifiedOperational;
        if (!accepted)
        {
            LOG_ERROR("MiniMap: key action binding failed section = %.*s, key = %.*s, acceptance = %u, error = %u, detail = %s, token = %llu",
                static_cast<int>(preference.section.size()), preference.section.data(),
                static_cast<int>(preference.key.size()), preference.key.data(),
                static_cast<unsigned int>(receipt.acceptance),
                static_cast<unsigned int>(receipt.status.error), receipt.status.detail.c_str(),
                static_cast<unsigned long long>(receipt.token.id));
        }
        return accepted;
    }

}

namespace MiniMapUI
{
    bool BeginBuildingLayerSession(
        ::MiniMapLib::Services::Map::Buildings::BuildingMapService& service)
    {
        std::shared_ptr<BuildingLayer> layer;
        try
        {
            layer = std::make_shared<::MiniMapUI::BuildingLayer>(service);
        }
        catch (const std::exception& exception)
        {
            LOG_ERROR("MiniMap: BuildingLayer construction failed: %s", exception.what());
            return false;
        }
        std::lock_guard<std::mutex> lock(g_buildingLayerMutex);
        if (g_buildingLayer != nullptr)
        {
            return false;
        }
        g_buildingLayer = std::move(layer);
        g_buildingLayerViewportOpened = false;
#if defined(_DEBUG) && defined(MODLOADER_CLIENT_BUILD) && MINIMAP_DEVELOPMENT_DIAGNOSTICS
        ::MiniMapLib::Diagnostics::BuildingMapLoadingTrace::Arm();
#endif
        return true;
    }

    void UpdateBuildingLayerSession()
    {
        std::shared_ptr<BuildingLayer> layer;
        std::vector<std::shared_ptr<BuildingLayer>> retiredLayers;
        {
            std::lock_guard<std::mutex> lock(g_buildingLayerMutex);
            layer = g_buildingLayer;
            retiredLayers = g_retiredBuildingLayers;
        }
        for (const auto& retired : retiredLayers)
        {
            if (retired == nullptr || retired->Shutdown())
            {
                std::lock_guard<std::mutex> lock(g_buildingLayerMutex);
                std::erase(g_retiredBuildingLayers, retired);
            }
        }
        if (layer == nullptr)
        {
            return;
        }
        double x1, y1, x2, y2;
        if (!MiniMapTerrain::TryGetVisibleWorldBounds(x1, y1, x2, y2))
        {
            return;
        }
#if defined(_DEBUG) && defined(MODLOADER_CLIENT_BUILD) && MINIMAP_DEVELOPMENT_DIAGNOSTICS
        ::MiniMapLib::Diagnostics::BuildingMapLoadingTrace trace;
#endif
        bool viewportOpened = false;
        {
            std::lock_guard<std::mutex> lock(g_buildingLayerMutex);
            viewportOpened = g_buildingLayerViewportOpened;
        }
        if (!viewportOpened && BM124D_RUN("OpenViewport", layer->OpenViewport(x1, y1, x2 - x1, y2 - y1)))
        {
            std::lock_guard<std::mutex> lock(g_buildingLayerMutex);
            if (g_buildingLayer == layer)
            {
                g_buildingLayerViewportOpened = true;
            }
            viewportOpened = true;
        }
        if (!viewportOpened)
        {
            return;
        }
        const auto settings = MiniMapConfig::GetRenderSettings();
        layer->SetRenderDroneRails(settings.Buildings.RenderDroneRails);
        BM124D_RUN("BuildingLayer::Update", layer->Update(x1, y1, x2 - x1, y2 - y1));
    }

    bool EndBuildingLayerSession()
    {
        std::shared_ptr<BuildingLayer> layer;
        {
            std::lock_guard<std::mutex> lock(g_buildingLayerMutex);
            layer = std::move(g_buildingLayer);
            g_buildingLayerViewportOpened = false;
        }
        if (layer != nullptr && !layer->Shutdown())
        {
            std::lock_guard<std::mutex> lock(g_buildingLayerMutex);
            g_retiredBuildingLayers.push_back(std::move(layer));
            return false;
        }
        std::lock_guard<std::mutex> lock(g_buildingLayerMutex);
        return g_retiredBuildingLayers.empty();
    }

#if defined(MODLOADER_CLIENT_BUILD) && MINIMAP_DEVELOPMENT_DIAGNOSTICS
    bool TakeBuildingLayerDiagnosticsSnapshot(BuildingLayer::DiagnosticsSnapshot& output) noexcept
    {
        std::shared_ptr<BuildingLayer> layer;
        {
            std::lock_guard<std::mutex> lock(g_buildingLayerMutex);
            layer = g_buildingLayer;
        }
        return layer != nullptr && layer->TakeDiagnosticsSnapshot(output);
    }
#endif

    bool Initialize(
        IPluginSelf* self)
    {
        auto* viewport = S::TryViewport();
        if (!viewport)
        {
            LOG_ERROR("MiniMap: UI initialization failed: viewport service unavailable");
            return false;
        }
        if (g_widget.id)
            return g_widgetAcceptance == MiniMapLib::Services::Acceptance::AcceptedUnverified ||
                g_widgetAcceptance == MiniMapLib::Services::Acceptance::VerifiedOperational;
        g_userVisible.store(false, std::memory_order_release);
        const auto receipt = viewport->CreateOverlay(
            {"MiniMap", {kWindowWidth, kWindowHeight}, std::nullopt}, &Render, nullptr);
        g_widget = receipt.token; // Also retain cancellation identity on ambiguity.
        g_widgetAcceptance = receipt.acceptance;
        if (receipt.acceptance != MiniMapLib::Services::Acceptance::AcceptedUnverified &&
            receipt.acceptance != MiniMapLib::Services::Acceptance::VerifiedOperational)
        {
            LOG_ERROR("MiniMap: overlay registration failed acceptance = %u, error = %u, detail = %s, token = %llu",
                static_cast<unsigned int>(receipt.acceptance),
                static_cast<unsigned int>(receipt.status.error), receipt.status.detail.c_str(),
                static_cast<unsigned long long>(receipt.token.id));
            RemoveWidget();
            return false;
        }
        // Registration is separate from gameplay visibility, exactly as before.
        const auto visibilityStatus = viewport->SetVisible(g_widget, false);
        if (visibilityStatus.error != MiniMapLib::Services::Error::None)
        {
            LOG_ERROR("MiniMap: overlay initial visibility submission failed token = %llu, error = %u, detail = %s",
                static_cast<unsigned long long>(g_widget.id),
                static_cast<unsigned int>(visibilityStatus.error), visibilityStatus.detail.c_str());
        }

        if (!S::TryInput() || !MiniMap::Adapters::AlienX::KeyInputAvailable())
        {
            LOG_ERROR("MiniMap: UI key input service unavailable during initialization");
            RemoveWidget();

            return false;
        }

        {
            std::lock_guard lock(g_bindingMutex);
            g_bindingsActive = true;
            g_inputActive.store(true, std::memory_order_release);
        }
        if (!RefreshKeybinds())
        {
            StopInput();
            RemoveWidget();
            return false;
        }

        if (!MiniMapMouseWheel::Initialize(
            self))
        {
            LOG_ERROR(
                "MiniMap: mouse-wheel input initialization failed");

            StopInput();

            RemoveWidget();

            return false;
        }

#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        LOG_INFO(
            "MiniMap: UI initialized");
#endif

        return true;
    }

    bool RefreshKeybinds()
    {
        const auto settings = MiniMapConfig::Get(); // Before the registration lock.
        std::lock_guard lock(g_bindingMutex);
        if (!g_bindingsActive) return true;
        const bool toggle = RegisterAbsent(settings.ToggleMiniMap, g_toggleBinding, {"General", "ToggleMiniMap"}, &OnToggleKeyPressed);
        const bool zoomIn = RegisterAbsent(settings.ZoomInKey, g_zoomInBinding, {"Zoom", "ZoomInKey"}, &OnZoomIn);
        const bool zoomOut = RegisterAbsent(settings.ZoomOutKey, g_zoomOutBinding, {"Zoom", "ZoomOutKey"}, &OnZoomOut);
        return toggle && zoomIn && zoomOut;
    }

    void StopInput()
    {
        g_inputActive.store(false, std::memory_order_release);
        MiniMapMouseWheel::Shutdown();
        std::lock_guard lock(g_bindingMutex);
        g_bindingsActive = false;
        auto unregister = [](MiniMapLib::Services::Registration& token)
        {
            if (token.id) if (auto* input = S::TryInput()) input->Remove(token);
            token = {};
        };
        unregister(g_toggleBinding);
        unregister(g_zoomInBinding);
        unregister(g_zoomOutBinding);
    }

    /** Hides and removes the overlay before releasing its render-owned layer state. */
    bool Shutdown()
    {
        g_userVisible.store(false, std::memory_order_release);
        if (g_widget.id) if (auto* viewport = S::TryViewport())
            viewport->SetVisible(g_widget, false);
        const bool widgetRemoved = RemoveWidget();
        const bool layerRetired = EndBuildingLayerSession();
        return widgetRemoved && layerRetired;
    }

    void Show()
    {
        if (!S::TryViewport() || !g_widget.id) return;

        g_userVisible.store(true, std::memory_order_release);

        ApplyVisibility();
    }

    void Hide()
    {
        g_userVisible.store(false, std::memory_order_release);

        ApplyVisibility();
    }

    void RefreshVisibility(){ApplyVisibility();}

    uint32_t SetBlockingMenuActive(uint32_t menuBit, bool active)
    {
        const uint32_t previous = active
            ? g_blockingMenuMask.fetch_or(menuBit, std::memory_order_acq_rel)
            : g_blockingMenuMask.fetch_and(~menuBit, std::memory_order_acq_rel);
        const uint32_t current = active
            ? previous | menuBit
            : previous & ~menuBit;

        if (current != previous)
        {
            ApplyVisibility();
        }

        return current;
    }

    uint32_t ClearBlockingMenuSuppression()
    {
        return g_blockingMenuMask.exchange(0, std::memory_order_acq_rel);
    }

    bool IsVisible()
    {
        return IsEffectivelyVisible();
    }
}

#endif
