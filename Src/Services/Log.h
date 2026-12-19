#pragma once

#include <MiniMapLib/Services/Log.h>

namespace MiniMap::Services
{
    using MiniMapLib::Services::ILog;
    using MiniMapLib::Services::Level;
    using MiniMapLib::Services::Logf;
    // The selected bootstrap supplies its logger during native startup, and
    // the bound Runtime's logger during core initialization through shutdown.
    // Null before bootstrap entry and after teardown; never binds a Runtime.
    ILog* TryLog() noexcept;

    inline void LogMessage(Level level, std::string_view message) noexcept
    {
        if (auto* log = TryLog()) log->Write(level, message);
    }
}