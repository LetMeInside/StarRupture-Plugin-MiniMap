#pragma once

#include <MiniMapLib/Services/Log.h>

namespace MiniMap::Services
{
    using MiniMapLib::Services::ILog;
    using MiniMapLib::Services::Level;
    using MiniMapLib::Services::Logf;
#if !defined(MODLOADER_CLIENT_BUILD)
    ILog& Logger() noexcept;
#endif

    inline void LogMessage(Level level, std::string_view message) noexcept
    {
#if defined(MODLOADER_CLIENT_BUILD)
        if (ILog* const logger = MiniMapLib::Services::LoggerRegistration::GetRegisteredLogger())
        {
            logger->Write(level, message);
        }
#else
        Logger().Write(level, message);
#endif
    }
}
