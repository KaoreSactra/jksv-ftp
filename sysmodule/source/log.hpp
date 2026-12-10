#pragma once
#include <string>
#include <switch.h>

namespace logger
{
    /// Escreve em /config/jksv-ftp/logs/backup.log (somente se a pasta logs/ existir).
    __attribute__((format(printf, 1, 2))) void write(const char *fmt, ...);

    /// Data/hora local no formato do JKSV: YYYY-MM-DD_HH-MM-SS
    std::string date_string();

    /// Data/hora local do console (fuso configurado).
    bool local_calendar(TimeCalendarTime &out);

    /// Data/hora local legível: YYYY-MM-DD HH:MM:SS
    std::string pretty_date();
} // namespace logger
