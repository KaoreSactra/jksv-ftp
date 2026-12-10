// Agendador de backups automáticos de saves.
// A lógica de montagem/cópia segue o JKSV (https://github.com/J-D-K/JKSV):
//   sdmc:/JKSV/<Título seguro>/<PREFIXO> - <Usuário> - YYYY-MM-DD_HH-MM-SS/
// Assim os backups aparecem e podem ser restaurados pelo próprio JKSV.
#include "backup.hpp"

#include "config.hpp"
#include "log.hpp"
#include "minIni.h"
#include "pathsafe.hpp"
#include "status.hpp"
#include "zipwriter.hpp"

#include <algorithm>
#include <iterator>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <map>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace
{
    constexpr const char *SAVE_DEVICE = "jksvftp";
    constexpr const char *SAVE_ROOT   = "jksvftp:/";

    constexpr u64 TICK_NS          = 100'000'000ULL; // 100 ms
    constexpr int TICKS_PER_CHECK  = 20;             // verifica o agendamento a cada 2 s
    constexpr time_t EXIT_DELAY_S  = 5;              // espera o jogo liberar o save após fechar
    constexpr time_t RETRY_DELAY_S = 60;             // nova tentativa quando o save está bloqueado
    constexpr time_t BOOT_DELAY_S  = 30;             // não faz backup logo no boot
    constexpr int MAX_EXIT_RETRIES = 3;

    enum class Result_ : int
    {
        Ok,
        Unchanged,
        NoSave,
        Locked,
        Failed,
    };

    const char *result_name(Result_ r)
    {
        switch (r)
        {
            case Result_::Ok: return "ok";
            case Result_::Unchanged: return "unchanged";
            case Result_::NoSave: return "no-save";
            case Result_::Locked: return "locked";
            case Result_::Failed: return "failed";
        }
        return "?";
    }

    Thread s_thread;
    std::atomic<bool> s_running{false};

    // Estado exibido no overlay.
    std::string s_lastTitle  = "-";
    std::string s_lastResult = "-";
    std::string s_lastTime   = "-";
    bool s_busy              = false;
    unsigned s_okCount       = 0;
    unsigned s_errorCount    = 0;

    std::map<u64, std::string> s_titleNames; // cache: application id -> nome seguro p/ pasta
    std::map<u64, time_t> s_nextRun;         // próximo backup por timer
    struct PendingExit
    {
        time_t when;
        int retries;
    };
    std::map<u64, PendingExit> s_pendingExit;

    // Buffers pequenos de propósito: memória de sysmodule é escassa (ver HEAP_SIZE em main.cpp).
    alignas(0x1000) u8 s_copyBuffer[0x8000];
    alignas(0x1000) u8 s_zipBuffer[0x4000]; // saída do deflate


    // ------------------------------------------------------------------ serviços

    // Serviços do sistema abertos SÓ na hora de usar e fechados logo depois. Manter ns/acc/pm
    // abertos para sempre num sysmodule disputa sessões com o HOME (qlaunch) e outros processos
    // do sistema; o console travava ao apertar HOME. Cada um é opcional: sem ns a pasta usa o
    // title ID, sem acc o usuário vira o UID, sem pm não há detecção de "jogo fechado".
    struct Service
    {
        const char *name;
        Result (*init)();
        void (*exit)();
        bool open   = false;
        bool failed = false; // última tentativa falhou
    };

    Service s_services[] = {
        {"ns", [] { return nsInitialize(); }, [] { nsExit(); }},
        {"acc", [] { return accountInitialize(AccountServiceType_System); }, [] { accountExit(); }},
        {"pmdmnt", [] { return pmdmntInitialize(); }, [] { pmdmntExit(); }},
        {"pminfo", [] { return pminfoInitialize(); }, [] { pminfoExit(); }},
    };
    enum : unsigned
    {
        SVC_NS     = 0,
        SVC_ACC    = 1,
        SVC_PMDMNT = 2,
        SVC_PMINFO = 3,
    };
    constexpr unsigned svc_bit(unsigned i) { return 1u << i; }
    constexpr unsigned SVC_BACKUP = svc_bit(SVC_NS) | svc_bit(SVC_ACC);
    constexpr unsigned SVC_PM     = svc_bit(SVC_PMDMNT) | svc_bit(SVC_PMINFO);

    bool svc(unsigned i) { return s_services[i].open; }

    /// Abre os serviços da máscara. O sm só fica aberto durante a abertura.
    void open_services(unsigned mask)
    {
        bool needed = false;
        for (unsigned i = 0; i < std::size(s_services); i++) { needed |= (mask & svc_bit(i)) && !s_services[i].open; }
        if (!needed || R_FAILED(smInitialize())) { return; }

        for (unsigned i = 0; i < std::size(s_services); i++)
        {
            Service &service = s_services[i];
            if (!(mask & svc_bit(i)) || service.open) { continue; }
            const Result rc = service.init();
            service.open    = R_SUCCEEDED(rc);
            if (!service.open && !service.failed) { logger::write("servico %s falhou (0x%X)", service.name, rc); }
            if (service.open && service.failed) { logger::write("servico %s ok", service.name); }
            if (service.failed != !service.open) { status::generation++; }
            service.failed = !service.open;
        }
        smExit();
    }

    void close_services(unsigned mask = ~0u)
    {
        for (unsigned i = 0; i < std::size(s_services); i++)
        {
            Service &service = s_services[i];
            if ((mask & svc_bit(i)) && service.open)
            {
                service.exit();
                service.open = false;
            }
        }
    }

    std::string services_string()
    {
        std::string out;
        for (const auto &service : s_services)
        {
            if (!out.empty()) { out += ','; }
            out += service.name;
            out += service.failed ? ":fail" : ":ok";
        }
        return out;
    }

    /// Application id do jogo em execução (0 se nenhum). Abre e fecha o pm a cada consulta.
    u64 running_application()
    {
        open_services(SVC_PM);
        u64 pid = 0, programId = 0;
        const bool ok = svc(SVC_PMDMNT) && svc(SVC_PMINFO) && R_SUCCEEDED(pmdmntGetApplicationProcessId(&pid)) &&
                        R_SUCCEEDED(pminfoGetProgramId(&programId, pid));
        close_services(SVC_PM);
        return ok ? programId : 0;
    }

    // ------------------------------------------------------------------ nomes

    std::string hex_id(u64 id)
    {
        char buf[17];
        std::snprintf(buf, sizeof(buf), "%016lX", id);
        return buf;
    }

    std::string safe_title(u64 tid, bool useTitleId)
    {
        if (useTitleId) { return hex_id(tid); }

        auto it = s_titleNames.find(tid);
        if (it != s_titleNames.end()) { return it->second; }

        // 1º: cache de nomes que o overlay grava (evita alocar os 144 KB do NACP).
        {
            char cached[0x200];
            ini_gets("names", hex_id(tid).c_str(), "", cached, sizeof(cached), cfg::TITLES_CACHE_PATH);
            std::string fromCache;
            if (cached[0] && pathsafe::sanitize(cached, fromCache))
            {
                s_titleNames[tid] = fromCache;
                return fromCache;
            }
        }

        if (!svc(SVC_NS)) { return hex_id(tid); } // sem cache: tenta o nome de novo depois

        std::string safe;
        auto *control = static_cast<NsApplicationControlData *>(std::malloc(sizeof(NsApplicationControlData)));
        if (control)
        {
            u64 size                 = 0;
            NacpLanguageEntry *entry = nullptr;
            const Result rc =
                nsGetApplicationControlData(NsApplicationControlSource_Storage, tid, control, sizeof(*control), &size);
            if (R_SUCCEEDED(rc))
            {
                // nacpGetLanguageEntry abre o serviço set por conta própria: precisa de sm aberto.
                const bool sm = R_SUCCEEDED(smInitialize());
                if (R_SUCCEEDED(nacpGetLanguageEntry(&control->nacp, &entry)) && entry)
                {
                    if (!pathsafe::sanitize(entry->name, safe)) { safe.clear(); }
                }
                if (sm) { smExit(); }
            }
            std::free(control);
        }

        if (safe.empty()) { safe = hex_id(tid); }
        s_titleNames[tid] = safe;
        return safe;
    }

    std::string safe_nickname(const FsSaveDataInfo &info)
    {
        if (info.save_data_type == FsSaveDataType_Device) { return "Device"; }

        AccountProfile profile;
        AccountProfileBase base{};
        std::string out;
        if (svc(SVC_ACC) && R_SUCCEEDED(accountGetProfile(&profile, info.uid)))
        {
            if (R_SUCCEEDED(accountProfileGet(&profile, nullptr, &base))) { pathsafe::sanitize(base.nickname, out); }
            accountProfileClose(&profile);
        }
        if (out.empty())
        {
            char buf[40];
            std::snprintf(buf, sizeof(buf), "%016lX%016lX", info.uid.uid[0], info.uid.uid[1]);
            out = buf;
        }
        return out;
    }

    // ------------------------------------------------------------------ arquivos

    bool is_dir(const std::string &path, const dirent *ent)
    {
        if (ent && ent->d_type != DT_UNKNOWN) { return ent->d_type == DT_DIR; }
        struct stat st;
        return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
    }

    void remove_tree(const std::string &path)
    {
        DIR *dir = opendir(path.c_str());
        if (!dir)
        {
            unlink(path.c_str());
            return;
        }
        while (dirent *ent = readdir(dir))
        {
            if (!std::strcmp(ent->d_name, ".") || !std::strcmp(ent->d_name, "..")) { continue; }
            const std::string child = path + "/" + ent->d_name;
            if (is_dir(child, ent)) { remove_tree(child); }
            else { unlink(child.c_str()); }
        }
        closedir(dir);
        rmdir(path.c_str());
    }

    bool copy_file(const std::string &src, const std::string &dst)
    {
        FILE *in = std::fopen(src.c_str(), "rb");
        if (!in) { return false; }
        FILE *out = std::fopen(dst.c_str(), "wb");
        if (!out)
        {
            std::fclose(in);
            return false;
        }

        bool ok = true;
        size_t n;
        while ((n = std::fread(s_copyBuffer, 1, sizeof(s_copyBuffer), in)) > 0)
        {
            if (std::fwrite(s_copyBuffer, 1, n, out) != n)
            {
                ok = false;
                break;
            }
        }
        ok = ok && !std::ferror(in);
        std::fclose(in);
        ok = (std::fclose(out) == 0) && ok;
        return ok;
    }

    /// Copia src (diretório, sem barra final exceto na raiz do device) para dst.
    bool copy_tree(const std::string &src, const std::string &dst)
    {
        if (mkdir(dst.c_str(), 0777) != 0 && errno != EEXIST) { return false; }

        DIR *dir = opendir(src.c_str());
        if (!dir) { return false; }

        bool ok = true;
        while (ok)
        {
            dirent *ent = readdir(dir);
            if (!ent) { break; }
            if (!std::strcmp(ent->d_name, ".") || !std::strcmp(ent->d_name, "..")) { continue; }

            const std::string from = (src.back() == '/' ? src : src + "/") + ent->d_name;
            const std::string to   = dst + "/" + ent->d_name;
            ok = is_dir(from, ent) ? copy_tree(from, to) : copy_file(from, to);
            if (!ok) { logger::write("  erro copiando %s", from.c_str()); }
        }
        closedir(dir);
        return ok;
    }

    /// Adiciona recursivamente `dir` ao zip, com nomes relativos a `rel` (ex.: "pasta/").
    bool zip_dir(ZipWriter &zip, const std::string &dir, const std::string &rel)
    {
        DIR *d = opendir(dir.c_str());
        if (!d) { return false; }

        bool ok = true;
        while (ok)
        {
            dirent *ent = readdir(d);
            if (!ent) { break; }
            if (!std::strcmp(ent->d_name, ".") || !std::strcmp(ent->d_name, "..")) { continue; }

            const std::string full = (dir.back() == '/' ? dir : dir + "/") + ent->d_name;
            const std::string name = rel + ent->d_name;
            if (is_dir(full, ent)) { ok = zip.add_directory(name + "/") && zip_dir(zip, full, name + "/"); }
            else { ok = zip.add_file(full, name); }
            if (!ok) { logger::write("  erro compactando %s", full.c_str()); }
        }
        closedir(d);
        return ok;
    }

    /// Compacta o save inteiro em `zipPath` (mesmo formato que o JKSV restaura).
    bool zip_tree(const char *src, const std::string &zipPath, int level)
    {
        ZipWriter::DosTime stamp;
        TimeCalendarTime t{};
        if (logger::local_calendar(t) && t.year >= 1980)
        {
            stamp.time = static_cast<u16>((t.hour << 11) | (t.minute << 5) | (t.second / 2));
            stamp.date = static_cast<u16>(((t.year - 1980) << 9) | (t.month << 5) | t.day);
        }

        ZipWriter zip;
        if (!zip.open(zipPath, level, s_copyBuffer, sizeof(s_copyBuffer), s_zipBuffer, sizeof(s_zipBuffer), stamp))
        {
            logger::write("  nao foi possivel criar %s", zipPath.c_str());
            return false;
        }
        const bool ok = zip_dir(zip, src, "");
        return zip.close() && ok;
    }

    bool dir_has_contents(const char *path)
    {
        DIR *dir = opendir(path);
        if (!dir) { return false; }
        bool any = false;
        while (dirent *ent = readdir(dir))
        {
            if (std::strcmp(ent->d_name, ".") && std::strcmp(ent->d_name, ".."))
            {
                any = true;
                break;
            }
        }
        closedir(dir);
        return any;
    }

    /// Mantém só os `keep` backups mais recentes com o prefixo dado (nomes ordenam por data).
    void prune(const std::string &titleDir, const std::string &namePrefix, int keep)
    {
        if (keep <= 0) { return; }

        std::vector<std::string> found;
        DIR *dir = opendir(titleDir.c_str());
        if (!dir) { return; }
        while (dirent *ent = readdir(dir))
        {
            const std::string name = ent->d_name;
            const bool isTmp       = name.size() > 4 && name.compare(name.size() - 4, 4, ".tmp") == 0;
            if (!isTmp && name.compare(0, namePrefix.size(), namePrefix) == 0) { found.push_back(name); }
        }
        closedir(dir);

        std::sort(found.begin(), found.end());
        for (size_t i = 0; i + keep < found.size(); i++)
        {
            logger::write("  removendo backup antigo: %s", found[i].c_str());
            remove_tree(titleDir + "/" + found[i]);
        }
    }

    // ------------------------------------------------------------------ backup

    std::vector<FsSaveDataInfo> list_saves(u64 tid, bool includeDevice)
    {
        std::vector<FsSaveDataInfo> saves;
        FsSaveDataInfoReader reader;
        if (R_FAILED(fsOpenSaveDataInfoReader(&reader, FsSaveDataSpaceId_User))) { return saves; }

        FsSaveDataInfo info;
        s64 count = 0;
        while (R_SUCCEEDED(fsSaveDataInfoReaderRead(&reader, &info, 1, &count)) && count > 0)
        {
            if (info.application_id != tid) { continue; }
            const bool account = info.save_data_type == FsSaveDataType_Account;
            const bool device  = includeDevice && info.save_data_type == FsSaveDataType_Device;
            if (account || device) { saves.push_back(info); }
        }
        fsSaveDataInfoReaderClose(&reader);
        return saves;
    }

    std::string commit_signature(const FsSaveDataInfo &info)
    {
        FsSaveDataExtraData extra{};
        if (R_FAILED(fsReadSaveDataFileSystemExtraDataBySaveDataSpaceId(&extra, sizeof(extra),
                                                                         static_cast<FsSaveDataSpaceId>(info.save_data_space_id),
                                                                         info.save_data_id)))
        {
            return {};
        }
        char buf[48];
        std::snprintf(buf, sizeof(buf), "%016lX:%016lX", extra.commit_id, extra.timestamp);
        return buf;
    }

    Result_ backup_save(const cfg::Config &c, u64 tid, const FsSaveDataInfo &info, bool force)
    {
        const std::string saveKey = hex_id(info.save_data_id);
        const std::string sig     = commit_signature(info);
        if (c.skipUnchanged && !force && !sig.empty())
        {
            char stored[48];
            ini_gets("commit", saveKey.c_str(), "", stored, sizeof(stored), cfg::STATE_PATH);
            if (sig == stored) { return Result_::Unchanged; }
        }

        FsSaveDataAttribute attr{};
        attr.application_id  = info.application_id;
        attr.uid             = info.uid;
        attr.save_data_type  = info.save_data_type;
        attr.save_data_rank  = info.save_data_rank;
        attr.save_data_index = info.save_data_index;

        FsFileSystem saveFs;
        Result rc = fsOpenReadOnlySaveDataFileSystem(&saveFs, FsSaveDataSpaceId_User, &attr);
        if (R_FAILED(rc)) { rc = fsOpenSaveDataFileSystem(&saveFs, FsSaveDataSpaceId_User, &attr); }
        if (R_FAILED(rc))
        {
            // Normalmente 0x7D402 (TargetLocked): o jogo está aberto usando o save.
            logger::write("  nao foi possivel montar o save %s (0x%X)", saveKey.c_str(), rc);
            return Result_::Locked;
        }
        if (fsdevMountDevice(SAVE_DEVICE, saveFs) == -1)
        {
            fsFsClose(&saveFs);
            return Result_::Failed;
        }

        Result_ result = Result_::Ok;
        if (!dir_has_contents(SAVE_ROOT)) { result = Result_::NoSave; }
        else
        {
            const std::string titleDir   = c.outputDir + "/" + safe_title(tid, c.useTitleId);
            const std::string nick       = safe_nickname(info);
            const std::string namePrefix = c.prefix + " - " + nick + " - ";
            const std::string finalPath  = titleDir + "/" + namePrefix + logger::date_string() + (c.zip ? ".zip" : "");
            const std::string tmpPath    = finalPath + ".tmp";

            cfg::mkdirs(titleDir);
            remove_tree(tmpPath);
            const bool copied = c.zip ? zip_tree(SAVE_ROOT, tmpPath, c.zipLevel) : copy_tree(SAVE_ROOT, tmpPath);
            if (copied && rename(tmpPath.c_str(), finalPath.c_str()) == 0)
            {
                logger::write("  backup criado: %s", finalPath.c_str());
                prune(titleDir, namePrefix, c.maxBackups);
                if (!sig.empty()) { ini_puts("commit", saveKey.c_str(), sig.c_str(), cfg::STATE_PATH); }
            }
            else
            {
                remove_tree(tmpPath);
                result = Result_::Failed;
            }
        }

        fsdevUnmountDevice(SAVE_DEVICE); // também fecha saveFs
        return result;
    }

    void write_status(const cfg::Config &c);

    /// Faz backup de todos os saves (usuários + device) de um jogo.
    Result_ backup_title(const cfg::Config &c, u64 tid, bool force)
    {
        s_busy = true;
        write_status(c); // overlay mostra "running" durante a cópia
        open_services(SVC_BACKUP);

        const auto saves = list_saves(tid, c.deviceSaves);
        logger::write("backup %016lX (%s): %zu save(s)%s", tid, safe_title(tid, c.useTitleId).c_str(), saves.size(),
                      force ? " [manual]" : "");

        Result_ overall = saves.empty() ? Result_::NoSave : Result_::Unchanged;
        for (const auto &info : saves)
        {
            const Result_ r = backup_save(c, tid, info, force);
            if (r == Result_::Ok && overall == Result_::Unchanged) { overall = Result_::Ok; }
            if (r == Result_::Locked || r == Result_::Failed) { overall = r; }
        }

        if (overall == Result_::Ok) { s_okCount++; }
        if (overall == Result_::Failed || overall == Result_::Locked) { s_errorCount++; }

        if (overall != Result_::Unchanged || force)
        {
            s_lastTitle  = safe_title(tid, c.useTitleId);
            s_lastResult = result_name(overall);
            s_lastTime   = logger::pretty_date();
        }
        if (overall == Result_::Ok || overall == Result_::Unchanged)
        {
            ini_putl("last_backup", hex_id(tid).c_str(), static_cast<long>(time(nullptr)), cfg::STATE_PATH);
        }

        close_services(SVC_BACKUP);
        s_busy = false;
        status::generation++;
        return overall;
    }

    // ------------------------------------------------------------------ status

    void write_status(const cfg::Config &c)
    {
        FILE *f = std::fopen(cfg::STATUS_PATH, "w");
        if (!f) { return; }
        std::fprintf(f,
                     "[status]\n"
                     "version=%s\n"
                     "ftp=%s\n"
                     "ftp_port=%d\n"
                     "backup=%s\n"
                     "titles=%zu\n"
                     "last_title=%s\n"
                     "last_result=%s\n"
                     "last_time=%s\n"
                     "ok=%u\n"
                     "errors=%u\n"
                     "services=%s\n",
                     cfg::VERSION,
                     status::ftp_name(status::ftpState.load()),
                     status::ftpPort.load(),
                     !c.backupEnabled ? "disabled" : (s_busy ? "running" : "idle"),
                     c.titles.size(),
                     s_lastTitle.c_str(),
                     s_lastResult.c_str(),
                     s_lastTime.c_str(),
                     s_okCount,
                     s_errorCount,
                     services_string().c_str());
        std::fclose(f);
    }

    time_t interval_seconds(const cfg::Config &c, int titleInterval)
    {
        const int minutes = titleInterval == cfg::INTERVAL_GLOBAL ? c.intervalMinutes : titleInterval;
        return static_cast<time_t>(minutes) * 60;
    }

    /// Recalcula o próximo backup de cada jogo a partir do último backup salvo em state.ini.
    void schedule_from_state(const cfg::Config &c, time_t now)
    {
        std::map<u64, time_t> next;
        for (const auto &[tid, titleInterval] : c.titles)
        {
            const time_t interval = interval_seconds(c, titleInterval);
            if (interval <= 0) { continue; }
            const time_t last = ini_getl("last_backup", hex_id(tid).c_str(), 0, cfg::STATE_PATH);
            next[tid]         = std::max(last + interval, now + BOOT_DELAY_S);
        }
        s_nextRun = std::move(next);
    }

    // ------------------------------------------------------------------ thread

    void thread_main(void *)
    {
        const time_t bootTime = time(nullptr);

        cfg::Config c = cfg::get();
        schedule_from_state(c, time(nullptr));

        u64 lastApp              = 0;
        unsigned lastGeneration  = ~0u;
        int tick                 = 0;

        while (s_running)
        {
            svcSleepThread(TICK_NS);
            if (++tick < TICKS_PER_CHECK) { continue; }
            tick = 0;

            const time_t now = time(nullptr);

            // Overlay pediu para recarregar a configuração.
            if (cfg::file_exists(cfg::RELOAD_FLAG))
            {
                unlink(cfg::RELOAD_FLAG);
                const int oldPort  = c.ftpPort;
                const bool oldFtp  = c.ftpEnabled;
                cfg::load();
                c = cfg::get();
                schedule_from_state(c, now);
                // Usuário/senha/anônimo são lidos a cada login; só a porta e o liga/desliga exigem reabrir.
                if (c.ftpPort != oldPort || c.ftpEnabled != oldFtp) { cfg::ftpRestartRequested = true; }
                logger::write("config recarregada (porta %d -> %d, ftp %d -> %d, %zu jogos)", oldPort, c.ftpPort, oldFtp,
                              c.ftpEnabled, c.titles.size());
                status::generation++;
            }

            // Detecção do jogo aberto a cada ~6 s (abre e fecha o pm em cada consulta).
            static int appCheck = 0;
            static u64 app      = 0;
            if (appCheck++ % 3 == 0) { app = running_application(); }

            // Jogo selecionado acabou de fechar -> agenda backup.
            if (lastApp != 0 && app != lastApp && c.backupEnabled && c.onGameExit && c.titles.count(lastApp))
            {
                s_pendingExit[lastApp] = {now + EXIT_DELAY_S, 0};
            }
            lastApp = app;

            // Backup manual de todos os jogos selecionados.
            if (cfg::file_exists(cfg::BACKUP_NOW_FLAG))
            {
                unlink(cfg::BACKUP_NOW_FLAG);
                logger::write("backup manual solicitado (%zu jogos)", c.titles.size());
                if (c.titles.empty())
                {
                    s_lastTitle  = "-";
                    s_lastResult = "no-titles";
                }
                else
                {
                    // Pior resultado: falhou > save em uso > ok > sem mudanças > sem save.
                    auto rank = [](Result_ r) {
                        switch (r)
                        {
                            case Result_::Failed: return 4;
                            case Result_::Locked: return 3;
                            case Result_::Ok: return 2;
                            case Result_::Unchanged: return 1;
                            default: return 0;
                        }
                    };
                    Result_ worst    = Result_::NoSave;
                    unsigned okCount = 0;
                    for (const auto &[tid, _] : c.titles)
                    {
                        const Result_ r = backup_title(c, tid, true);
                        okCount += r == Result_::Ok;
                        if (rank(r) > rank(worst)) { worst = r; }
                    }
                    if (c.titles.size() > 1)
                    {
                        s_lastTitle  = std::to_string(okCount) + "/" + std::to_string(c.titles.size()) + " jogos";
                        s_lastResult = result_name(worst);
                    }
                }
                s_lastTime = logger::pretty_date();
                status::generation++;
            }

            if (c.backupEnabled && now - bootTime >= BOOT_DELAY_S)
            {
                for (auto it = s_pendingExit.begin(); it != s_pendingExit.end();)
                {
                    if (it->second.when > now || it->first == app)
                    {
                        ++it;
                        continue;
                    }
                    const Result_ r = backup_title(c, it->first, false);
                    if (r == Result_::Locked && ++it->second.retries < MAX_EXIT_RETRIES)
                    {
                        it->second.when = now + EXIT_DELAY_S * 2;
                        ++it;
                        continue;
                    }
                    it = s_pendingExit.erase(it);
                }

                for (auto &[tid, nextRun] : s_nextRun)
                {
                    if (nextRun > now) { continue; }
                    const auto titleIt = c.titles.find(tid);
                    if (titleIt == c.titles.end()) { continue; }

                    // Com o jogo aberto o save fica bloqueado: tenta de novo mais tarde.
                    const Result_ r = tid == app ? Result_::Locked : backup_title(c, tid, false);
                    nextRun         = r == Result_::Locked ? now + RETRY_DELAY_S : now + interval_seconds(c, titleIt->second);
                }
            }

            if (status::generation.load() != lastGeneration)
            {
                lastGeneration = status::generation.load();
                write_status(c);
            }
        }

        close_services();
    }
} // namespace

Result backup::start()
{
    s_running = true;
    Result rc = threadCreate(&s_thread, thread_main, nullptr, nullptr, 0x8000, 0x3E, -2);
    if (R_SUCCEEDED(rc)) { rc = threadStart(&s_thread); }
    if (R_FAILED(rc)) { s_running = false; }
    return rc;
}

void backup::stop()
{
    if (!s_running) { return; }
    s_running = false;
    threadWaitForExit(&s_thread);
    threadClose(&s_thread);
}
