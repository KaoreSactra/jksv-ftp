#include "config.hpp"

#include "minIni.h"

#include <cstdio>
#include <cstdlib>
#include <sys/stat.h>

namespace
{
    Mutex s_mutex = 0;
    cfg::Config s_config{};

    constexpr const char *DEFAULT_CONFIG =
        "; jksv-ftp - editado pelo overlay (Ultrahand) ou manualmente.\n"
        "; Depois de editar manualmente, crie o arquivo reload.flag nesta pasta\n"
        "; (ou reinicie o console) para aplicar.\n"
        "\n"
        "[ftp]\n"
        "enabled=1\n"
        "port=5000\n"
        "user=\n"
        "password=\n"
        "; anonymous=1 -> qualquer um conecta (perigoso!)\n"
        "anonymous=0\n"
        "led=1\n"
        "; pause_enabled=1 -> combinacao de botoes pausa o FTP (usa hid em segundo plano)\n"
        "pause_enabled=0\n"
        "pause_keycombo=PLUS+MINUS+X\n"
        "\n"
        "[backup]\n"
        "enabled=1\n"
        "; minutos entre backups automaticos (0 = somente ao fechar o jogo)\n"
        "interval=60\n"
        "on_exit=1\n"
        "max_backups=10\n"
        "skip_unchanged=1\n"
        "device_saves=1\n"
        "use_title_id=0\n"
        "; zip=1 -> backup em .zip (como o JKSV); zip=0 -> pasta\n"
        "zip=1\n"
        "zip_level=6\n"
        "output_dir=/JKSV\n"
        "prefix=SYSAUTO\n"
        "\n"
        "; Jogos com backup automatico: <application id>=<minutos | global>\n"
        "[titles]\n";

    int clamp(long v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : static_cast<int>(v)); }
} // namespace

std::atomic<bool> cfg::ftpRestartRequested{false};

bool cfg::file_exists(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0;
}

void cfg::mkdirs(const std::string &path)
{
    for (size_t i = 1; i <= path.size(); i++)
    {
        if (i == path.size() || path[i] == '/') { mkdir(path.substr(0, i).c_str(), 0777); }
    }
}

void cfg::load()
{
    mkdirs(LOG_DIR); // cria também DIR; com logs/ existente o backup.log fica ligado (máx. 256 KB)
    if (!file_exists(CONFIG_PATH))
    {
        FILE *f = std::fopen(CONFIG_PATH, "w");
        if (f)
        {
            std::fputs(DEFAULT_CONFIG, f);
            std::fclose(f);
        }
    }

    Config c{};
    c.ftpEnabled = ini_getbool("ftp", "enabled", 1, CONFIG_PATH);
    c.ftpPort    = clamp(ini_getl("ftp", "port", 5000, CONFIG_PATH), 1, 65534);

    c.backupEnabled   = ini_getbool("backup", "enabled", 1, CONFIG_PATH);
    c.intervalMinutes = clamp(ini_getl("backup", "interval", 60, CONFIG_PATH), 0, 7 * 24 * 60);
    c.onGameExit      = ini_getbool("backup", "on_exit", 1, CONFIG_PATH);
    c.maxBackups      = clamp(ini_getl("backup", "max_backups", 10, CONFIG_PATH), 0, 999);
    c.skipUnchanged   = ini_getbool("backup", "skip_unchanged", 1, CONFIG_PATH);
    c.deviceSaves     = ini_getbool("backup", "device_saves", 1, CONFIG_PATH);
    c.useTitleId      = ini_getbool("backup", "use_title_id", 0, CONFIG_PATH);
    c.zip             = ini_getbool("backup", "zip", 1, CONFIG_PATH);
    c.zipLevel        = clamp(ini_getl("backup", "zip_level", 6, CONFIG_PATH), 0, 9);

    char buf[INI_BUFFERSIZE];
    ini_gets("backup", "output_dir", "/JKSV", buf, sizeof(buf), CONFIG_PATH);
    c.outputDir = buf;
    while (c.outputDir.size() > 1 && c.outputDir.back() == '/') { c.outputDir.pop_back(); }
    if (c.outputDir.empty() || c.outputDir[0] != '/') { c.outputDir = "/" + c.outputDir; }

    ini_gets("backup", "prefix", "SYSAUTO", buf, sizeof(buf), CONFIG_PATH);
    c.prefix = buf[0] ? buf : "SYSAUTO";

    for (int i = 0; ini_getkey("titles", i, buf, sizeof(buf), CONFIG_PATH) > 0; i++)
    {
        char *end     = nullptr;
        const u64 tid = std::strtoull(buf, &end, 16);
        if (tid == 0 || (end && *end != '\0')) { continue; }

        char value[32];
        ini_gets("titles", buf, "global", value, sizeof(value), CONFIG_PATH);
        int interval = INTERVAL_GLOBAL;
        if (value[0] >= '0' && value[0] <= '9') { interval = clamp(std::strtol(value, nullptr, 10), 0, 7 * 24 * 60); }
        c.titles[tid] = interval;
    }

    mutexLock(&s_mutex);
    s_config = c;
    mutexUnlock(&s_mutex);
}

cfg::Config cfg::get()
{
    mutexLock(&s_mutex);
    Config c = s_config;
    mutexUnlock(&s_mutex);
    return c;
}
