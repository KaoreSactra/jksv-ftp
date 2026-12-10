#pragma once
// Estado em tempo de execução, escrito em /config/jksv-ftp/status.ini para o overlay exibir.
#include <atomic>

namespace status
{
    enum class Ftp : int
    {
        Starting  = 0,
        Listening = 1,
        Disabled  = 2,
        Paused    = 3,
        Error     = 4,
    };

    inline std::atomic<int> ftpState{static_cast<int>(Ftp::Starting)};
    inline std::atomic<int> ftpPort{0};
    /// Incrementado sempre que algo muda, para a thread de backup regravar status.ini.
    inline std::atomic<unsigned> generation{0};

    inline void set_ftp(Ftp state, int port)
    {
        const int s = static_cast<int>(state);
        if (ftpState.exchange(s) != s || ftpPort.exchange(port) != port) { generation++; }
    }

    inline const char *ftp_name(int s)
    {
        switch (static_cast<Ftp>(s))
        {
            case Ftp::Starting: return "starting";
            case Ftp::Listening: return "listening";
            case Ftp::Disabled: return "disabled";
            case Ftp::Paused: return "paused";
            case Ftp::Error: return "error";
        }
        return "?";
    }
} // namespace status
