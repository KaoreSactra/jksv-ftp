#include "log.hpp"

#include "config.hpp"

#include <cstdarg>
#include <cstdio>
#include <sys/stat.h>
#include <switch.h>

namespace
{
    Mutex s_mutex = 0;
    constexpr const char *LOG_PATH = "/config/jksv-ftp/logs/backup.log";
    constexpr long MAX_LOG_SIZE    = 256 * 1024;

    bool local_time(TimeCalendarTime &out)
    {
        u64 posix = 0;
        if (R_FAILED(timeGetCurrentTime(TimeType_LocalSystemClock, &posix))) { return false; }
        TimeCalendarAdditionalInfo info{};
        return R_SUCCEEDED(timeToCalendarTimeWithMyRule(posix, &out, &info));
    }
} // namespace

bool logger::local_calendar(TimeCalendarTime &out) { return local_time(out); }

std::string logger::date_string()
{
    TimeCalendarTime t{};
    char buf[32];
    if (!local_time(t)) { return "0000-00-00_00-00-00"; }
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d_%02d-%02d-%02d", t.year, t.month, t.day, t.hour, t.minute, t.second);
    return buf;
}

std::string logger::pretty_date()
{
    TimeCalendarTime t{};
    char buf[32];
    if (!local_time(t)) { return "?"; }
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d %02d:%02d:%02d", t.year, t.month, t.day, t.hour, t.minute, t.second);
    return buf;
}

void logger::write(const char *fmt, ...)
{
    if (!cfg::file_exists(cfg::LOG_DIR)) { return; }

    mutexLock(&s_mutex);

    struct stat st;
    if (stat(LOG_PATH, &st) == 0 && st.st_size > MAX_LOG_SIZE) { std::remove(LOG_PATH); }

    FILE *f = std::fopen(LOG_PATH, "a");
    if (f)
    {
        std::fprintf(f, "[%s] ", pretty_date().c_str());
        va_list args;
        va_start(args, fmt);
        std::vfprintf(f, fmt, args);
        va_end(args);
        std::fputc('\n', f);
        std::fclose(f);
    }

    mutexUnlock(&s_mutex);
}
