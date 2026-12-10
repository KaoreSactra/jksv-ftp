#pragma once
#include <switch.h>

namespace backup
{
    /// Inicia a thread do agendador de backups.
    Result start();

    /// Para a thread (usado no encerramento).
    void stop();
} // namespace backup
