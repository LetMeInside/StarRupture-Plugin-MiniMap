#include "Viewport.h"
#if defined(MODLOADER_CLIENT_BUILD)
#include "plugin_helpers.h"
#include "Bootstrap.h"
#include "Textures.h"
#include "Services/Log.h"
#include <exception>
#include <limits>
#include <stdexcept>
#include <vector>

namespace
{
    namespace S = MiniMap::Services;
    thread_local const void* g_renderingEntry = nullptr;

    class Canvas final : public MiniMapLib::Services::ICanvas
    {
        IModLoaderImGui& Ui;
        std::array<std::size_t, 2> Clips{};
        std::vector<PluginDrawVertex> TexturedTriangleVertices;
        PluginDrawList List(MiniMapLib::Services::DrawLayer layer) const
        { return layer == MiniMapLib::Services::DrawLayer::Window ? Ui.GetWindowDrawList() : Ui.GetForegroundDrawList(); }
    public:
        explicit Canvas(IModLoaderImGui& ui) : Ui(ui)
        {
            // The current host initializes this complete table before dispatch.
            // A partial table cannot satisfy the approved canvas operation set.
            if (!Ui.GetWindowPos || !Ui.GetWindowSize || !Ui.GetContentRegionAvail || !Ui.Dummy ||
                !Ui.CalcTextSize || !Ui.GetWindowDrawList || !Ui.GetForegroundDrawList ||
                !Ui.DL_PushClipRect || !Ui.DL_PopClipRect || !Ui.DL_AddImage || !Ui.DL_AddImageQuad ||
                !Ui.DL_AddRectFilled || !Ui.DL_AddRect || !Ui.DL_AddCircleFilled ||
                !Ui.DL_AddTriangle || !Ui.DL_AddTriangleFilled || !Ui.DL_AddText)
                throw std::runtime_error("MiniMap: incomplete host canvas");
            if (!Ui.DL_AddTexturedTriangles)
                throw std::runtime_error("MiniMap: bulk textured-triangle callback unavailable");
        }
        ~Canvas() override
        {
            // Normally zero: retain the existing explicit push/pop order.
            // Also restore known pushes if a core draw throws before its pop.
            for (std::size_t i = 0; i < Clips.size(); ++i)
                while (Clips[i])
                {
                    --Clips[i];
                    try { Ui.DL_PopClipRect(List(i == 0 ? MiniMapLib::Services::DrawLayer::Window : MiniMapLib::Services::DrawLayer::Foreground)); }
                    catch (...)
                    {
                        try
                        {
                            throw;
                        }
                        catch (const std::exception& exception)
                        {
                            LOG_ERROR("MiniMap: AlienX canvas cleanup failed operation = DL_PopClipRect, layer = %u, reason = %s",
                                static_cast<unsigned int>(i), exception.what());
                        }
                        catch (...)
                        {
                            LOG_ERROR("MiniMap: AlienX canvas cleanup failed operation = DL_PopClipRect, layer = %u, reason = unknown exception",
                                static_cast<unsigned int>(i));
                        }
                        break;
                    }
                }
        }
        MiniMapLib::Services::Vec2 WindowPosition() const override
        { MiniMapLib::Services::Vec2 v{}; Ui.GetWindowPos(&v.x, &v.y); return v; }
        MiniMapLib::Services::Vec2 WindowSize() const override
        { MiniMapLib::Services::Vec2 v{}; Ui.GetWindowSize(&v.x, &v.y); return v; }
        MiniMapLib::Services::Vec2 ContentAvailable() const override
        { MiniMapLib::Services::Vec2 v{}; Ui.GetContentRegionAvail(&v.x, &v.y); return v; }
        void ReserveContent(MiniMapLib::Services::Vec2 v) override { Ui.Dummy(v.x, v.y); }
        MiniMapLib::Services::Vec2 MeasureText(std::string_view text, bool hide, float wrap) const override
        { const std::string copy(text); MiniMapLib::Services::Vec2 v{}; Ui.CalcTextSize(copy.c_str(), &v.x, &v.y, hide, wrap); return v; }
        void PushClip(MiniMapLib::Services::DrawLayer l, MiniMapLib::Services::Vec2 a, MiniMapLib::Services::Vec2 b, bool intersect) override
        { Ui.DL_PushClipRect(List(l), a.x, a.y, b.x, b.y, intersect); ++Clips[l == MiniMapLib::Services::DrawLayer::Window ? 0 : 1]; }
        void PopClip(MiniMapLib::Services::DrawLayer l) override
        { Ui.DL_PopClipRect(List(l)); auto& count = Clips[l == MiniMapLib::Services::DrawLayer::Window ? 0 : 1]; if (count) --count; }
        void Image(MiniMapLib::Services::DrawLayer l, MiniMapLib::Services::Texture t, MiniMapLib::Services::Vec2 a, MiniMapLib::Services::Vec2 b,
            MiniMapLib::Services::Vec2 u, MiniMapLib::Services::Vec2 v, MiniMapLib::Services::Color c) override
        {
            MiniMap::Adapters::AlienX::GetTextures().Image(Ui, List(l), t, a, b, u, v, c);
        }
        void ImageQuad(MiniMapLib::Services::DrawLayer l, MiniMapLib::Services::Texture t, const MiniMapLib::Services::Quad& p, const MiniMapLib::Services::Quad& u, MiniMapLib::Services::Color c) override
        {
            MiniMap::Adapters::AlienX::GetTextures().ImageQuad(Ui, List(l), t, p, u, c);
        }
        MiniMapLib::Services::TexturedTriangleResult TexturedTriangles(
            MiniMapLib::Services::DrawLayer l, MiniMapLib::Services::Texture t,
            std::span<const MiniMapLib::Services::TexturedTriangleVertex> vertices,
            std::span<const std::uint16_t> indices) override
        {
            if (vertices.empty() || vertices.size() > 65535 || indices.empty() || indices.size() % 3 != 0 ||
                indices.size() > (std::numeric_limits<std::uint32_t>::max)())
            {
                LOG_ERROR("MiniMap canvas submission failed operation = TexturedTriangles, texture = %llu, reason = invalid vertex or triangle index count",
                    static_cast<unsigned long long>(t.id));
                return MiniMapLib::Services::TexturedTriangleResult::Failed;
            }

            TexturedTriangleVertices.resize(vertices.size());
            for (std::size_t index = 0; index < vertices.size(); ++index)
            {
                const auto& source = vertices[index];
                TexturedTriangleVertices[index] = {source.positionX, source.positionY, source.u, source.v, source.color};
            }
            const auto result = MiniMap::Adapters::AlienX::GetTextures().TexturedTriangles(Ui, List(l), t,
                TexturedTriangleVertices.data(), static_cast<std::uint32_t>(TexturedTriangleVertices.size()),
                indices.data(), static_cast<std::uint32_t>(indices.size()));
            if (result != PluginDrawResult_Ok)
            {
                LOG_ERROR("MiniMap canvas submission failed operation = TexturedTriangles, texture = %llu, reason = host rejected the batch, hostResult = %u",
                    static_cast<unsigned long long>(t.id), static_cast<unsigned int>(result));
                return MiniMapLib::Services::TexturedTriangleResult::Failed;
            }
            return MiniMapLib::Services::TexturedTriangleResult::Recorded;
        }
        void FilledRect(MiniMapLib::Services::DrawLayer l, MiniMapLib::Services::Vec2 a, MiniMapLib::Services::Vec2 b, MiniMapLib::Services::Color c, float r) override
        { Ui.DL_AddRectFilled(List(l), a.x,a.y,b.x,b.y,c,r,PluginDrawFlags_RoundCornersAll); }
        void Rect(MiniMapLib::Services::DrawLayer l, MiniMapLib::Services::Vec2 a, MiniMapLib::Services::Vec2 b, MiniMapLib::Services::Color c, float r, float thickness) override
        { Ui.DL_AddRect(List(l), a.x,a.y,b.x,b.y,c,r,PluginDrawFlags_RoundCornersAll,thickness); }
        void FilledCircle(MiniMapLib::Services::DrawLayer l, MiniMapLib::Services::Vec2 a, float r, MiniMapLib::Services::Color c, int segments) override
        { Ui.DL_AddCircleFilled(List(l),a.x,a.y,r,c,segments); }
        void Triangle(MiniMapLib::Services::DrawLayer l, const std::array<MiniMapLib::Services::Vec2,3>& p, MiniMapLib::Services::Color c, float thickness) override
        { Ui.DL_AddTriangle(List(l),p[0].x,p[0].y,p[1].x,p[1].y,p[2].x,p[2].y,c,thickness); }
        void FilledTriangle(MiniMapLib::Services::DrawLayer l, const std::array<MiniMapLib::Services::Vec2,3>& p, MiniMapLib::Services::Color c) override
        { Ui.DL_AddTriangleFilled(List(l),p[0].x,p[0].y,p[1].x,p[1].y,p[2].x,p[2].y,c); }
        void Text(MiniMapLib::Services::DrawLayer l, MiniMapLib::Services::Vec2 p, MiniMapLib::Services::Color c, std::string_view text) override
        { const std::string copy(text); Ui.DL_AddText(List(l),p.x,p.y,c,copy.c_str()); }
    };
}

namespace MiniMap::Adapters::AlienX
{
    void Viewport::LogOperationException(const char* operation, std::uint64_t token,
        std::exception_ptr exception) noexcept
    {
        try
        {
            std::rethrow_exception(exception);
        }
        catch (const std::exception& exception)
        {
            MiniMapLib::Services::Logf(MiniMapLib::Services::Level::Error,
                "MiniMap: viewport operation failed, operation = %s, token = %llu, reason = %s",
                operation, static_cast<unsigned long long>(token), exception.what());
        }
        catch (...)
        {
            MiniMapLib::Services::Logf(MiniMapLib::Services::Level::Error,
                "MiniMap: viewport operation failed, operation = %s, token = %llu, reason = unknown exception",
                operation, static_cast<unsigned long long>(token));
        }
    }

    MiniMapLib::Services::RegistrationReceipt<MiniMapLib::Services::Widget> Viewport::CreateOverlay(const MiniMapLib::Services::OverlaySpec& spec,
        MiniMapLib::Services::RenderFn render, void* user)
    {
        auto* self = GetSelf();
        auto* ui = self && self->hooks ? self->hooks->UI : nullptr;
        if (!render || spec.persistentName.empty() || spec.persistentName.find('\0') != std::string_view::npos)
            return {{}, MiniMapLib::Services::Acceptance::Rejected, {MiniMapLib::Services::Error::InvalidArgument, "Invalid overlay descriptor"}};
        if (!ui || !ui->RegisterWidget || !ui->UnregisterWidget || !ui->SetWidgetVisible)
            return {{}, MiniMapLib::Services::Acceptance::Rejected, {MiniMapLib::Services::Error::Unavailable, "Widget operations unavailable"}};
        Entry* entry;
        {
            std::lock_guard lock(Mutex);
            if (!NextToken || (Current && (Current->Admitting || Current->InFlight ||
                Current->Registry != MiniMapLib::Services::RegistryRemoval::RequestReturned ||
                Current->Render != render || Current->User != user || Current->Name != spec.persistentName)))
                return {{}, MiniMapLib::Services::Acceptance::Rejected, {MiniMapLib::Services::Error::Capacity, "MiniMap widget endpoint already assigned"}};
            Entries.emplace_back(); entry = &Entries.back();
            entry->Token = {NextToken++}; entry->Name = spec.persistentName;
            entry->Render = render; entry->User = user;
            entry->Hints = {spec.firstUseSize.x, spec.firstUseSize.y,
                spec.firstUsePosition ? spec.firstUsePosition->x : -1.0f,
                spec.firstUsePosition ? spec.firstUsePosition->y : -1.0f,
                0.0f, 0.0f, 4, 4,
                PluginWindowFlags_NoTitleBar | PluginWindowFlags_NoScrollbar | PluginWindowFlags_NoBackground};
            entry->Description = {entry->Name.c_str(), &RenderThunk, &entry->Hints};
            entry->Detach = ui->UnregisterWidget; entry->Visible = ui->SetWidgetVisible;
            Current = entry; // All callback-visible state prepared before host submission.
        }
        try
        {
            const auto handle = ui->RegisterWidget(&entry->Description);
            std::lock_guard lock(Mutex); entry->Handle = handle;
            if (!handle)
            {
                entry->Admitting = false; Current = nullptr;
                entry->Registry = MiniMapLib::Services::RegistryRemoval::ConfirmedAbsent;
                return {{}, MiniMapLib::Services::Acceptance::Rejected, {MiniMapLib::Services::Error::BackendFailure, "Widget rejected"}};
            }
            return {entry->Token, MiniMapLib::Services::Acceptance::AcceptedUnverified, {}};
        }
        catch (...)
        {
            LogOperationException("RegisterWidget", entry->Token.id, std::current_exception());
            std::lock_guard lock(Mutex); entry->Admitting = false;
            entry->Registry = MiniMapLib::Services::RegistryRemoval::Unknown;
            return {entry->Token, MiniMapLib::Services::Acceptance::BackendUnknown, {MiniMapLib::Services::Error::BackendFailure, "Widget submission interrupted"}};
        }
    }
    MiniMapLib::Services::Status Viewport::SetVisible(MiniMapLib::Services::Widget token, bool visible)
    {
        WidgetHandle handle = nullptr; void (*set)(WidgetHandle,bool) = nullptr;
        {
            std::lock_guard lock(Mutex);
            for (auto& entry : Entries) if (entry.Token.id == token.id && entry.Admitting)
            { handle = entry.Handle; set = entry.Visible; break; }
        }
        if (!handle || !set) return {MiniMapLib::Services::Error::Unavailable, "Widget unavailable"};
        try { set(handle, visible); return {}; }
        catch (...)
        {
            LogOperationException(visible ? "SetWidgetVisible(true)" : "SetWidgetVisible(false)",
                token.id, std::current_exception());
            return {MiniMapLib::Services::Error::BackendFailure, "Widget visibility submission interrupted"};
        }
    }
    MiniMapLib::Services::Removal Viewport::Remove(MiniMapLib::Services::Widget token)
    {
        Entry* entry = nullptr; WidgetHandle handle = nullptr; void (*detach)(WidgetHandle) = nullptr;
        {
            std::lock_guard lock(Mutex);
            if (!token.id) return {true,MiniMapLib::Services::RegistryRemoval::NotRequested,MiniMapLib::Services::CoreDrain::Quiescent,{}};
            for (auto& e : Entries) if (token.id && e.Token.id == token.id) { entry = &e; break; }
            if (!entry) return {false,MiniMapLib::Services::RegistryRemoval::NotRequested,MiniMapLib::Services::CoreDrain::Unknown,{MiniMapLib::Services::Error::InvalidArgument,{}}};
            entry->Admitting = false;
            if (!entry->RemovalRequested)
            {
                entry->RemovalRequested = true; handle = entry->Handle; detach = entry->Detach;
                if (entry->Registry != MiniMapLib::Services::RegistryRemoval::ConfirmedAbsent) entry->Registry = MiniMapLib::Services::RegistryRemoval::Unknown;
                entry->RemovalError = MiniMapLib::Services::Error::OwnershipUncertain;
            }
        }
        if (handle && detach)
        {
            try
            {
                detach(handle);
                std::lock_guard lock(Mutex);
                entry->Registry = MiniMapLib::Services::RegistryRemoval::RequestReturned;
                entry->RemovalError = MiniMapLib::Services::Error::None;
            }
            catch (...)
            {
                LogOperationException("UnregisterWidget", token.id, std::current_exception());
                std::lock_guard lock(Mutex); entry->RemovalError = MiniMapLib::Services::Error::BackendFailure;
            } // Unknown, never blindly resubmit an interrupted unregister.
        }
        std::unique_lock lock(Mutex);
        if (g_renderingEntry == entry)
            return {true,entry->Registry,MiniMapLib::Services::CoreDrain::Pending,{entry->RemovalError,{}}};
        Drained.wait(lock, [&]{return entry->InFlight == 0;});
        // Only the same core owner can subsequently use this native endpoint.
        return {true,entry->Registry,MiniMapLib::Services::CoreDrain::Quiescent,{entry->RemovalError,{}}};
    }
    void Viewport::RenderThunk(IModLoaderImGui* ui) noexcept { GetViewport().Dispatch(ui); }
    void Viewport::Dispatch(IModLoaderImGui* ui) noexcept
    {
        Entry* entry;
        {
            std::lock_guard lock(Mutex); entry = Current;
            if (!ui || !entry || !entry->Admitting) return;
            ++entry->InFlight;
        }
        const auto* previous = g_renderingEntry; g_renderingEntry = entry;
        try { TextureRenderScope rendering; Canvas frame(*ui); entry->Render(entry->User,frame); }
        catch (...)
        {
            LogOperationException("RenderViewportFrame", entry->Token.id, std::current_exception());
        }
        g_renderingEntry = previous;
        { std::lock_guard lock(Mutex); --entry->InFlight; }
        Drained.notify_all();
    }
}
#endif
