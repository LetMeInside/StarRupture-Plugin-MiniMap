#pragma once

#include <MiniMapLib/Services/Log.h>

namespace MiniMap::Services
{
    using MiniMapLib::Services::ILog;
    using MiniMapLib::Services::Level;
    using MiniMapLib::Services::Logf;
    // The selected bootstrap supplies one process-lifetime logger before shared services start.
    ILog& Logger() noexcept;

    inline void LogMessage(Level level, std::string_view message) noexcept
    {
        Logger().Write(level, message);
    }
}
