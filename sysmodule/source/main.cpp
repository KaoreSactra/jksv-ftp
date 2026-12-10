// jksv-ftp: sysmodule que junta o servidor FTP do sys-ftpd (cathery) com backups
// automáticos de saves no formato do JKSV (J-D-K).
#include <switch.h>

#include <cstdio>
#include <cstring>
#include <sys/stat.h>
#include <unistd.h>

extern "C"
{
#include "console.h"
#include "ftp.h"
#include "util.h"

    extern int LISTEN_PORT; // definido em ftp.c
}

#include "backup.hpp"
#include "config.hpp"
#include "log.hpp"
#include "minIni.h"
#include "status.hpp"

// O processo inteiro sai do pool de memória do sistema, o mesmo que o HOME/qlaunch usa ao
// trocar de applet: com 2 MB o console travava ao apertar HOME. Orçamento (nunca simultâneos
// os dois últimos): sys-ftpd ~0xA7000 (inclui o tmem dos sockets) + deflate ~70 KB + NACP 144 KB.
#define HEAP_SIZE 0x100000

extern "C"
{
    // Não somos um applet.
    u32 __nx_applet_type = AppletType_None;
    // Como o sys-ftpd: 1 sessão de fs (as threads compartilham; o kernel serializa).
    u32 __nx_fs_num_sessions = 1;

    char fake_heap[HEAP_SIZE];

    void __libnx_initheap(void)
    {
        extern char *fake_heap_start;
        extern char *fake_heap_end;
        fake_heap_start = fake_heap;
        fake_heap_end   = fake_heap + HEAP_SIZE;
    }

    void __appInit(void)
    {
        R_ASSERT(smInitialize());
        R_ASSERT(fsInitialize());
        R_ASSERT(fsdevMountSdmc());
        R_ASSERT(timeInitialize());
        R_ASSERT(setsysInitialize());
        SetSysFirmwareVersion fw;
        if (R_SUCCEEDED(setsysGetFirmwareVersion(&fw))) { hosversionSet(MAKEHOSVERSION(fw.major, fw.minor, fw.micro)); }
        setsysExit();

        static const SocketInitConfig socketInitConfig = {
            .tcp_tx_buf_size     = 0x800,
            .tcp_rx_buf_size     = 0x800,
            .tcp_tx_buf_max_size = 0x25000,
            .tcp_rx_buf_max_size = 0x25000,
            .udp_tx_buf_size     = 0,
            .udp_rx_buf_size     = 0,
            .sb_efficiency       = 1,
        };
        R_ASSERT(socketInitialize(&socketInitConfig));
        // Como o sys-ftpd: fecha o sm. Serviços usados depois (hid, ns, acc, pm) abrem um sm
        // temporário só para pegar a sessão.
        smExit();
    }

    void __appExit(void)
    {
        socketExit();
        hidsysExit();
        hidExit();
        timeExit();
        fsdevUnmountAll();
        fsExit();
    }
}

static loop_status_t run_loop(loop_status_t (*callback)(void))
{
    while (true)
    {
        svcSleepThread(10'000'000ULL);
        const loop_status_t status = callback();
        console_render();
        if (status != LOOP_CONTINUE) { return status; }
        if (isPaused()) { return LOOP_RESTART; }
        if (cfg::ftpRestartRequested.exchange(false)) { return LOOP_RESTART; }
    }
}

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    cfg::load();

    if (cfg::file_exists("/config/jksv-ftp/logs/ftpd_log_enabled"))
    {
        should_log = true;
        unlink("/config/jksv-ftp/logs/ftpd.log");
    }

    logger::write("jksv-ftp %s iniciado", cfg::VERSION);

    // hid só é aberto se a pausa por botões estiver ligada (padrão: desligada, como o
    // sys-ftpd-light), e hid:sys só para a pausa ou o LED ao conectar.
    const bool pauseEnabled = ini_getbool("ftp", "pause_enabled", 0, cfg::CONFIG_PATH);
    const bool ledEnabled   = ini_getbool("ftp", "led", 1, cfg::CONFIG_PATH);
    if ((pauseEnabled || ledEnabled) && R_SUCCEEDED(smInitialize()))
    {
        bool hidOk = !pauseEnabled || R_SUCCEEDED(hidInitialize());
        hidOk      = R_SUCCEEDED(hidsysInitialize()) && hidOk;
        smExit();

        if (pauseEnabled && hidOk)
        {
            initPads();
            const Result rc = pauseInit();
            if (R_FAILED(rc)) { logger::write("pausa por botoes indisponivel (0x%X)", rc); }
        }
    }

    if (R_FAILED(backup::start())) { logger::write("falha ao iniciar a thread de backup"); }

    ftp_pre_init();
    while (true)
    {
        cfg::ftpRestartRequested = false;
        const cfg::Config c      = cfg::get();

        if (!c.ftpEnabled || isPaused())
        {
            status::set_ftp(c.ftpEnabled ? status::Ftp::Paused : status::Ftp::Disabled, c.ftpPort);
            svcSleepThread(1'000'000'000ULL);
            continue;
        }

        if (ftp_init() == 0)
        {
            status::set_ftp(status::Ftp::Listening, LISTEN_PORT);
            run_loop(ftp_loop);
            ftp_exit();
        }
        else
        {
            // Porta ocupada / wifi desligado: tenta de novo em alguns segundos
            // (o sys-ftpd original encerrava o processo aqui).
            status::set_ftp(status::Ftp::Error, c.ftpPort);
            for (int i = 0; i < 50 && !cfg::ftpRestartRequested; i++) { svcSleepThread(100'000'000ULL); }
        }
    }

    // Nunca chega aqui; mantido para simetria com o sys-ftpd.
    ftp_post_exit();
    backup::stop();
    pauseExit();
    return 0;
}
