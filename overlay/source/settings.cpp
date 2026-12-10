#include "settings.hpp"

#include "minIni.h"

#include <algorithm>
#include <arpa/inet.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <netinet/in.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>

namespace
{
    // A libtesla NÃO monta o sdmc para stdio. Sem dispositivo padrão, o mkdir/rename/unlink
    // da libsysbase indexam devoptab_list[-1] e derrubam o overlay (o console inteiro trava).
    // Por isso toda escrita passa por este flag.
    bool s_sdMounted = false;

    // Índice em NacpStruct::lang[] para o idioma do sistema (lido em init_language()).
    int s_langIndex = 0;

    /// SetLanguage -> índice no NACP (mesma ordem da tabela interna da libnx).
    int nacp_index(SetLanguage lang)
    {
        switch (lang)
        {
            case SetLanguage_ENUS: return 0;
            case SetLanguage_ENGB: return 1;
            case SetLanguage_JA: return 2;
            case SetLanguage_FR: return 3;
            case SetLanguage_DE: return 4;
            case SetLanguage_ES419: return 5;
            case SetLanguage_ES: return 6;
            case SetLanguage_IT: return 7;
            case SetLanguage_NL: return 8;
            case SetLanguage_FRCA: return 9;
            case SetLanguage_PT: return 10;
            case SetLanguage_RU: return 11;
            case SetLanguage_KO: return 12;
            case SetLanguage_ZHTW:
            case SetLanguage_ZHHANT: return 13;
            case SetLanguage_ZHCN:
            case SetLanguage_ZHHANS: return 14;
            case SetLanguage_PTBR: return 15;
            default: return 0;
        }
    }

    /// Nome no idioma do sistema; se vazio, o primeiro idioma preenchido.
    /// Não usa nacpGetLanguageEntry(): ela abre o serviço set a cada chamada, e no
    /// overlay a libtesla já fechou a sessão com o sm (falhava e mostrava só o ID).
    const char *nacp_name(const NacpStruct &nacp)
    {
        if (nacp.lang[s_langIndex].name[0]) { return nacp.lang[s_langIndex].name; }
        for (const auto &entry : nacp.lang)
        {
            if (entry.name[0]) { return entry.name; }
        }
        return nullptr;
    }

    void ensure_dir()
    {
        if (!s_sdMounted) { return; }
        mkdir("/config", 0777);
        mkdir("/config/jksv-ftp", 0777);
    }

    void touch(const char *path)
    {
        if (!s_sdMounted) { return; }
        ensure_dir();
        FILE *f = std::fopen(path, "w");
        if (f) { std::fclose(f); }
    }

    std::string hex_id(u64 id)
    {
        char buf[17];
        std::snprintf(buf, sizeof(buf), "%016lX", id);
        return buf;
    }

    std::string read_str(const char *section, const char *key, const char *def, const char *file)
    {
        char buf[INI_BUFFERSIZE];
        ini_gets(section, key, def, buf, sizeof(buf), file);
        return buf;
    }
} // namespace

bool settings::mount_sd()
{
    s_sdMounted = R_SUCCEEDED(fsdevMountSdmc()); // também define o sdmc como dispositivo padrão
    return s_sdMounted;
}

void settings::unmount_sd()
{
    if (s_sdMounted) { fsdevUnmountDevice("sdmc"); }
    s_sdMounted = false;
}

bool settings::sd_mounted() { return s_sdMounted; }

void settings::init_language()
{
    if (R_FAILED(setInitialize())) { return; }
    u64 code          = 0;
    SetLanguage lang = SetLanguage_ENUS;
    if (R_SUCCEEDED(setGetSystemLanguage(&code)) && R_SUCCEEDED(setMakeLanguage(code, &lang))) { s_langIndex = nacp_index(lang); }
    setExit();
}

bool settings::get_bool(const char *section, const char *key, bool def)
{
    return ini_getbool(section, key, def, CONFIG_PATH) != 0;
}

long settings::get_long(const char *section, const char *key, long def) { return ini_getl(section, key, def, CONFIG_PATH); }

void settings::set_bool(const char *section, const char *key, bool value) { set_long(section, key, value ? 1 : 0); }

void settings::set_long(const char *section, const char *key, long value)
{
    if (!s_sdMounted) { return; }
    ensure_dir();
    ini_putl(section, key, value, CONFIG_PATH);
    request_reload();
}

void settings::request_reload() { touch(RELOAD_FLAG); }

void settings::request_backup_now() { touch(BACKUP_NOW_FLAG); }

bool settings::backup_now_pending()
{
    if (!s_sdMounted) { return false; }
    struct stat st;
    return stat(BACKUP_NOW_FLAG, &st) == 0;
}

std::string settings::result_label(const std::string &code)
{
    if (code == "ok") { return "Concluido"; }
    if (code == "unchanged") { return "Sem mudancas"; }
    if (code == "no-save") { return "Sem save"; }
    if (code == "locked") { return "Save em uso (jogo aberto)"; }
    if (code == "failed") { return "Falhou (veja o log)"; }
    if (code == "no-titles") { return "Nenhum jogo selecionado"; }
    if (code == "no-services") { return "Servicos do sistema indisponiveis"; }
    return code;
}

settings::Status settings::read_status()
{
    Status s{};
    u64 pid            = 0;
    s.sysmoduleRunning = R_SUCCEEDED(pmdmntGetProcessId(&pid, SYSMODULE_ID)) && pid != 0;

    s.version    = read_str("status", "version", "?", STATUS_PATH);
    s.ftp        = read_str("status", "ftp", "?", STATUS_PATH);
    s.ftpPort    = ini_getl("status", "ftp_port", 0, STATUS_PATH);
    s.backup     = read_str("status", "backup", "?", STATUS_PATH);
    s.lastTitle  = read_str("status", "last_title", "-", STATUS_PATH);
    s.lastResult = read_str("status", "last_result", "-", STATUS_PATH);
    s.lastTime   = read_str("status", "last_time", "-", STATUS_PATH);
    return s;
}

std::string settings::ip_address()
{
    u32 ip = 0;
    if (R_FAILED(nifmGetCurrentIpAddress(&ip)) || ip == 0) { return ""; }
    char buf[16]; // "255.255.255.255"
    struct in_addr addr;
    addr.s_addr = ip;
    return inet_ntop(AF_INET, &addr, buf, sizeof(buf)) ? buf : "";
}

std::vector<settings::Game> settings::load_games()
{
    std::vector<Game> games;

    // 1. Jogos instalados.
    NsApplicationRecord records[64];
    s32 offset = 0, count = 0;
    while (R_SUCCEEDED(nsListApplicationRecord(records, 64, offset, &count)) && count > 0)
    {
        for (s32 i = 0; i < count; i++) { games.push_back({records[i].application_id, "", TITLE_OFF}); }
        offset += count;
    }

    // 2. Nomes (cache primeiro, ns depois).
    NsApplicationControlData *control = nullptr;
    for (auto &g : games)
    {
        const std::string key = hex_id(g.id);
        g.name                = read_str("names", key.c_str(), "", CACHE_PATH);
        if (!g.name.empty()) { continue; }

        if (!control) { control = static_cast<NsApplicationControlData *>(std::malloc(sizeof(NsApplicationControlData))); }
        u64 size         = 0;
        const char *name = nullptr;
        if (control &&
            R_SUCCEEDED(nsGetApplicationControlData(NsApplicationControlSource_Storage, g.id, control, sizeof(*control), &size)) &&
            (name = nacp_name(control->nacp)) != nullptr)
        {
            g.name = name;
            if (s_sdMounted)
            {
                ensure_dir();
                ini_puts("names", key.c_str(), g.name.c_str(), CACHE_PATH);
            }
        }
        if (g.name.empty()) { g.name = key; }
    }
    std::free(control);

    // 3. Seleção atual em [titles].
    for (auto &g : games)
    {
        const std::string key = hex_id(g.id);
        const std::string v   = read_str("titles", key.c_str(), "", CONFIG_PATH);
        if (v.empty()) { g.interval = TITLE_OFF; }
        else if (v[0] >= '0' && v[0] <= '9') { g.interval = std::atoi(v.c_str()); }
        else { g.interval = TITLE_GLOBAL; }
    }

    // Selecionados primeiro, depois ordem alfabética.
    std::sort(games.begin(), games.end(), [](const Game &a, const Game &b) {
        const bool sa = a.interval != TITLE_OFF, sb = b.interval != TITLE_OFF;
        if (sa != sb) { return sa; }
        return strcasecmp(a.name.c_str(), b.name.c_str()) < 0;
    });
    return games;
}

void settings::set_game_interval(u64 id, int interval)
{
    if (!s_sdMounted) { return; }
    ensure_dir();
    const std::string key = hex_id(id);
    if (interval == TITLE_OFF) { ini_puts("titles", key.c_str(), nullptr, CONFIG_PATH); }
    else if (interval == TITLE_GLOBAL) { ini_puts("titles", key.c_str(), "global", CONFIG_PATH); }
    else { ini_putl("titles", key.c_str(), interval, CONFIG_PATH); }
    request_reload();
}

int settings::selected_game_count()
{
    char key[32];
    int n = 0;
    while (ini_getkey("titles", n, key, sizeof(key), CONFIG_PATH) > 0) { n++; }
    return n;
}

std::string settings::interval_label(int minutes)
{
    if (minutes == TITLE_OFF) { return "Desligado"; }
    if (minutes == TITLE_GLOBAL) { return "Global"; }
    if (minutes == 0) { return "Ao fechar"; }
    if (minutes % 60 == 0) { return std::to_string(minutes / 60) + " h"; }
    return std::to_string(minutes) + " min";
}
