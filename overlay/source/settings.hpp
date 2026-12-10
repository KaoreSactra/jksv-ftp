#pragma once
// Leitura/escrita do /config/jksv-ftp/config.ini (o mesmo arquivo que o sysmodule lê).
#include <switch.h>

#include <string>
#include <vector>

namespace settings
{
    inline constexpr u64 SYSMODULE_ID = 0x4200000000004A5F;

    inline constexpr const char *CONFIG_PATH     = "/config/jksv-ftp/config.ini";
    inline constexpr const char *STATUS_PATH     = "/config/jksv-ftp/status.ini";
    inline constexpr const char *CACHE_PATH      = "/config/jksv-ftp/titles_cache.ini";
    inline constexpr const char *RELOAD_FLAG     = "/config/jksv-ftp/reload.flag";
    inline constexpr const char *BACKUP_NOW_FLAG = "/config/jksv-ftp/backup_now.flag";

    /// Valores especiais de intervalo por jogo.
    inline constexpr int TITLE_OFF    = -2; // jogo não selecionado (chave removida do ini)
    inline constexpr int TITLE_GLOBAL = -1; // usa o intervalo global

    /// Monta o sdmc para stdio (a libtesla não monta). Chamar em initServices().
    bool mount_sd();
    void unmount_sd();
    bool sd_mounted();

    /// Lê o idioma do sistema (precisa de sessão com o sm: chamar em initServices()).
    void init_language();

    /// true enquanto o sysmodule ainda não consumiu o backup_now.flag.
    bool backup_now_pending();

    /// Texto em português para os códigos de resultado do status.ini.
    std::string result_label(const std::string &code);

    bool get_bool(const char *section, const char *key, bool def);
    long get_long(const char *section, const char *key, long def);

    /// Grava e avisa o sysmodule para recarregar.
    void set_bool(const char *section, const char *key, bool value);
    void set_long(const char *section, const char *key, long value);

    void request_reload();
    void request_backup_now();

    struct Status
    {
        bool sysmoduleRunning = false;
        std::string version, ftp, backup, lastTitle, lastResult, lastTime;
        int ftpPort = 0;
    };
    Status read_status();

    /// IP do console no Wi-Fi ("" se desconectado).
    std::string ip_address();

    struct Game
    {
        u64 id;
        std::string name;
        int interval; // TITLE_OFF, TITLE_GLOBAL ou minutos (0 = só ao fechar o jogo)
    };

    /// Jogos instalados + seleção atual. Usa cache de nomes para abrir rápido.
    std::vector<Game> load_games();
    void set_game_interval(u64 id, int interval);
    int selected_game_count();

    std::string interval_label(int minutes);
} // namespace settings
