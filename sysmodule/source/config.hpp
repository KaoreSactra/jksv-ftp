#pragma once
// Configuração compartilhada entre a thread do FTP e a thread de backup.
// O arquivo é escrito pelo overlay (Ultrahand/Tesla) e lido aqui.
#include <switch.h>

#include <atomic>
#include <map>
#include <string>

namespace cfg
{
    inline constexpr const char *DIR             = "/config/jksv-ftp";
    inline constexpr const char *LOG_DIR         = "/config/jksv-ftp/logs";
    inline constexpr const char *CONFIG_PATH     = "/config/jksv-ftp/config.ini";
    inline constexpr const char *STATE_PATH      = "/config/jksv-ftp/state.ini";
    inline constexpr const char *STATUS_PATH     = "/config/jksv-ftp/status.ini";
    inline constexpr const char *TITLES_CACHE_PATH = "/config/jksv-ftp/titles_cache.ini"; // gravado pelo overlay
    inline constexpr const char *RELOAD_FLAG     = "/config/jksv-ftp/reload.flag";
    inline constexpr const char *BACKUP_NOW_FLAG = "/config/jksv-ftp/backup_now.flag";

    inline constexpr const char *VERSION = "0.1.0";

    /// Valor usado em [titles] para "usar o intervalo global".
    inline constexpr int INTERVAL_GLOBAL = -1;

    struct Config
    {
        // [ftp]
        bool ftpEnabled = true;
        int ftpPort     = 5000;

        // [backup]
        bool backupEnabled  = true;
        int intervalMinutes = 60;   // 0 = sem timer (somente ao fechar o jogo / manual)
        bool onGameExit     = true; // backup logo após o jogo selecionado ser fechado
        int maxBackups      = 10;   // por jogo e por usuário; 0 = ilimitado
        bool skipUnchanged  = true; // pula se o save não mudou desde o último backup
        bool deviceSaves    = true; // inclui saves "Device" (sem usuário)
        bool useTitleId     = false;
        bool zip            = true; // .zip como o JKSV; false = pasta
        int zipLevel        = 6;    // 0 (sem compressão) a 9
        std::string outputDir = "/JKSV";
        std::string prefix    = "SYSAUTO";

        // [titles] application_id (hex) -> intervalo em minutos (INTERVAL_GLOBAL = global)
        std::map<u64, int> titles;
    };

    /// Lê o config.ini (cria um padrão se não existir).
    void load();

    /// Cópia thread-safe da configuração atual.
    Config get();

    /// Pedido de reinício do servidor FTP (porta/credenciais mudaram).
    extern std::atomic<bool> ftpRestartRequested;

    bool file_exists(const char *path);
    void mkdirs(const std::string &path);
} // namespace cfg
