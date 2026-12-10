// Overlay do jksv-ftp para Ultrahand / Tesla Menu.
// Permite escolher a porta do FTP, os jogos com backup automático e o intervalo.
#define TESLA_INIT_IMPL
#include <tesla.hpp>

#include "settings.hpp"

#include <array>
#include <cstdio>

namespace
{
    // Intervalo global (minutos). 0 = só ao fechar o jogo.
    constexpr std::array<int, 9> GLOBAL_INTERVALS = {0, 15, 30, 60, 120, 240, 480, 720, 1440};
    // Intervalo por jogo.
    constexpr std::array<int, 11> TITLE_INTERVALS = {settings::TITLE_OFF, settings::TITLE_GLOBAL, 0, 15, 30, 60, 120, 240, 480, 720, 1440};
    // Quantidade de backups mantidos por jogo/usuário (0 = ilimitado).
    constexpr std::array<int, 8> MAX_BACKUPS = {1, 3, 5, 10, 20, 30, 50, 0};
    // Atalhos de porta no editor (X).
    constexpr std::array<int, 5> PORT_PRESETS = {5000, 2121, 21, 8021, 9000};

    template <size_t N>
    int cycle(const std::array<int, N> &values, int current, int step)
    {
        size_t idx = 0;
        for (size_t i = 0; i < N; i++)
        {
            if (values[i] == current)
            {
                idx = i;
                break;
            }
        }
        return values[(idx + N + step) % N];
    }

    /// A / Direita = próximo, Y / Esquerda = anterior.
    int cycle_step(u64 keys)
    {
        if (keys & (HidNpadButton_A | HidNpadButton_AnyRight)) { return 1; }
        if (keys & (HidNpadButton_Y | HidNpadButton_AnyLeft)) { return -1; }
        return 0;
    }

    std::string max_backups_label(int n) { return n == 0 ? "Ilimitado" : std::to_string(n); }
} // namespace

// ============================================================================ Porta

class PortGui : public tsl::Gui
{
  public:
    PortGui()
    {
        int port = settings::get_long("ftp", "port", 5000);
        for (int i = DIGITS - 1; i >= 0; i--)
        {
            m_digits[i] = port % 10;
            port /= 10;
        }
    }

    tsl::elm::Element *createUI() override
    {
        auto *frame = new tsl::elm::OverlayFrame("Porta do FTP", " Salvar   Atalhos   Voltar");
        frame->setContent(new tsl::elm::CustomDrawer([this](tsl::gfx::Renderer *r, s32 x, s32 y, s32 w, s32 h) {
            const s32 boxW = 56, gap = 10;
            const s32 total = DIGITS * boxW + (DIGITS - 1) * gap;
            const s32 startX = x + (w - total) / 2;
            const s32 boxY   = y + 120;

            for (int i = 0; i < DIGITS; i++)
            {
                const s32 bx = startX + i * (boxW + gap);
                const bool sel = i == m_cursor;
                r->drawRect(bx, boxY, boxW, 76, r->a(sel ? tsl::style::color::ColorHighlight : tsl::style::color::ColorFrame));
                r->drawRect(bx + 3, boxY + 3, boxW - 6, 70, r->a({0x1, 0x1, 0x1, 0xF}));
                char d[2] = {static_cast<char>('0' + m_digits[i]), 0};
                r->drawString(d, false, bx + 16, boxY + 54, 42, r->a(tsl::style::color::ColorText));
                if (sel) { r->drawRect(bx, boxY + 84, boxW, 4, r->a(tsl::style::color::ColorHighlight)); }
            }

            r->drawString("Cima/Baixo: muda o digito   Esq/Dir: move", false, x + 40, boxY + 170, 18,
                          r->a(tsl::style::color::ColorDescription));
            r->drawString("Portas validas: 1 - 65534", false, x + 40, boxY + 200, 18, r->a(tsl::style::color::ColorDescription));
            if (!m_message.empty())
            {
                r->drawString(m_message.c_str(), false, x + 40, boxY + 250, 20, r->a(m_messageColor));
            }
        }));
        return frame;
    }

    bool handleInput(u64 keysDown, u64, const HidTouchState &, HidAnalogStickState, HidAnalogStickState) override
    {
        if (keysDown & HidNpadButton_AnyLeft) { m_cursor = (m_cursor + DIGITS - 1) % DIGITS; }
        else if (keysDown & HidNpadButton_AnyRight) { m_cursor = (m_cursor + 1) % DIGITS; }
        else if (keysDown & HidNpadButton_AnyUp) { m_digits[m_cursor] = (m_digits[m_cursor] + 1) % 10; }
        else if (keysDown & HidNpadButton_AnyDown) { m_digits[m_cursor] = (m_digits[m_cursor] + 9) % 10; }
        else if (keysDown & HidNpadButton_X) { set_port(cycle(PORT_PRESETS, value(), 1)); }
        else if (keysDown & HidNpadButton_A) { save(); }
        else { return false; } // B volta (tratado pela libtesla)
        return true;
    }

  private:
    static constexpr int DIGITS = 5;
    std::array<int, DIGITS> m_digits{};
    int m_cursor = DIGITS - 1;
    std::string m_message;
    tsl::Color m_messageColor = tsl::style::color::ColorText;

    int value() const
    {
        int v = 0;
        for (int d : m_digits) { v = v * 10 + d; }
        return v;
    }

    void set_port(int port)
    {
        for (int i = DIGITS - 1; i >= 0; i--)
        {
            m_digits[i] = port % 10;
            port /= 10;
        }
    }

    void save()
    {
        const int port = value();
        if (port < 1 || port > 65534)
        {
            m_message      = "Porta invalida";
            m_messageColor = {0xF, 0x4, 0x4, 0xF};
            return;
        }
        settings::set_long("ftp", "port", port);
        m_message      = "Salvo! O FTP reinicia em ~2 s na porta " + std::to_string(port);
        m_messageColor = tsl::style::color::ColorHighlight;
    }
};

// ============================================================================ Jogos

class GamesGui : public tsl::Gui
{
  public:
    GamesGui() : m_games(settings::load_games()) {}

    tsl::elm::Element *createUI() override
    {
        auto *frame = new tsl::elm::OverlayFrame("Jogos com backup", "/Dir proximo   /Esq anterior");
        auto *list  = new tsl::elm::List();

        if (m_games.empty())
        {
            list->addItem(new tsl::elm::ListItem("Nenhum jogo instalado encontrado"));
        }

        list->addItem(new tsl::elm::CategoryHeader("Intervalo por jogo  (Global = valor do menu principal)", true));
        for (auto &game : m_games)
        {
            auto *item = new tsl::elm::ListItem(game.name, settings::interval_label(game.interval));
            item->setValue(settings::interval_label(game.interval), game.interval == settings::TITLE_OFF);
            item->setClickListener([item, &game](u64 keys) {
                const int step = cycle_step(keys);
                if (step == 0) { return false; }
                game.interval = cycle(TITLE_INTERVALS, game.interval, step);
                settings::set_game_interval(game.id, game.interval);
                item->setValue(settings::interval_label(game.interval), game.interval == settings::TITLE_OFF);
                return true;
            });
            list->addItem(item);
        }

        frame->setContent(list);
        return frame;
    }

  private:
    std::vector<settings::Game> m_games; // referenciado pelos listeners: não redimensionar
};

// ============================================================================ Principal

class MainGui : public tsl::Gui
{
  public:
    tsl::elm::Element *createUI() override
    {
        auto *frame = new tsl::elm::OverlayFrame("jksv-ftp", "FTP + backup automatico de saves");
        auto *list  = new tsl::elm::List();

        // ---- Status
        list->addItem(new tsl::elm::CustomDrawer([this](tsl::gfx::Renderer *r, s32 x, s32 y, s32 w, s32 h) {
            const auto &s       = m_status;
            const auto ok       = r->a(tsl::style::color::ColorHighlight);
            const auto bad      = r->a({0xF, 0x4, 0x4, 0xF});
            const auto descript = r->a(tsl::style::color::ColorDescription);

            if (!settings::sd_mounted())
            {
                r->drawString("Erro: cartao SD nao montado, nada sera salvo", false, x + 5, y + 25, 18, bad);
                return;
            }
            if (!s.sysmoduleRunning)
            {
                r->drawString("Sysmodule parado (ative-o no Ultrahand)", false, x + 5, y + 25, 18, bad);
                return;
            }
            r->drawString(("Sysmodule ativo  v" + s.version).c_str(), false, x + 5, y + 25, 18, ok);

            std::string ftp;
            bool ftpOk = false;
            if (s.ftp == "listening")
            {
                const std::string ip = m_ip.empty() ? "<sem wifi>" : m_ip;
                ftp                  = "FTP: ftp://" + ip + ":" + std::to_string(s.ftpPort);
                ftpOk                = true;
            }
            else if (s.ftp == "disabled") { ftp = "FTP: desligado"; }
            else if (s.ftp == "paused") { ftp = "FTP: pausado (combo de botoes)"; }
            else if (s.ftp == "error") { ftp = "FTP: erro ao abrir a porta " + std::to_string(s.ftpPort); }
            else { ftp = "FTP: iniciando..."; }
            r->drawString(ftp.c_str(), false, x + 5, y + 50, 18, ftpOk ? r->a(tsl::style::color::ColorText) : bad);

            std::string last = "Ultimo backup: " + s.lastTitle;
            if (s.lastResult != "-") { last += " (" + settings::result_label(s.lastResult) + ")"; }
            r->drawString(last.c_str(), false, x + 5, y + 75, 16, descript, w - 10);
            r->drawString((s.backup == "running" ? "Copiando agora...  " + s.lastTime : s.lastTime).c_str(), false, x + 5,
                          y + 97, 16, descript);
        }), 110);

        // ---- FTP
        list->addItem(new tsl::elm::CategoryHeader("FTP"));

        auto *ftpToggle = new tsl::elm::ToggleListItem("Servidor FTP", settings::get_bool("ftp", "enabled", true), "Ligado", "Desligado");
        ftpToggle->setStateChangedListener([](bool on) { settings::set_bool("ftp", "enabled", on); });
        list->addItem(ftpToggle);

        m_portItem = new tsl::elm::ListItem("Porta", std::to_string(settings::get_long("ftp", "port", 5000)));
        m_portItem->setClickListener([](u64 keys) {
            if (!(keys & HidNpadButton_A)) { return false; }
            tsl::changeTo<PortGui>();
            return true;
        });
        list->addItem(m_portItem);

        auto *anon = new tsl::elm::ToggleListItem("Login anonimo", settings::get_bool("ftp", "anonymous", false), "Sim", "Nao");
        anon->setStateChangedListener([](bool on) { settings::set_bool("ftp", "anonymous", on); });
        list->addItem(anon);

        // ---- Backup
        list->addItem(new tsl::elm::CategoryHeader("Backup automatico"));

        auto *backupToggle =
            new tsl::elm::ToggleListItem("Backup automatico", settings::get_bool("backup", "enabled", true), "Ligado", "Desligado");
        backupToggle->setStateChangedListener([](bool on) { settings::set_bool("backup", "enabled", on); });
        list->addItem(backupToggle);

        m_gamesItem = new tsl::elm::ListItem("Jogos selecionados", std::to_string(settings::selected_game_count()));
        m_gamesItem->setClickListener([](u64 keys) {
            if (!(keys & HidNpadButton_A)) { return false; }
            tsl::changeTo<GamesGui>();
            return true;
        });
        list->addItem(m_gamesItem);

        const int interval  = settings::get_long("backup", "interval", 60);
        auto *intervalItem  = new tsl::elm::ListItem("Intervalo", settings::interval_label(interval));
        intervalItem->setClickListener([intervalItem](u64 keys) {
            const int step = cycle_step(keys);
            if (step == 0) { return false; }
            const int next = cycle(GLOBAL_INTERVALS, settings::get_long("backup", "interval", 60), step);
            settings::set_long("backup", "interval", next);
            intervalItem->setValue(settings::interval_label(next));
            return true;
        });
        list->addItem(intervalItem);

        auto *onExit = new tsl::elm::ToggleListItem("Backup ao fechar o jogo", settings::get_bool("backup", "on_exit", true), "Sim", "Nao");
        onExit->setStateChangedListener([](bool on) { settings::set_bool("backup", "on_exit", on); });
        list->addItem(onExit);

        auto *maxItem = new tsl::elm::ListItem("Manter backups", max_backups_label(settings::get_long("backup", "max_backups", 10)));
        maxItem->setClickListener([maxItem](u64 keys) {
            const int step = cycle_step(keys);
            if (step == 0) { return false; }
            const int next = cycle(MAX_BACKUPS, settings::get_long("backup", "max_backups", 10), step);
            settings::set_long("backup", "max_backups", next);
            maxItem->setValue(max_backups_label(next));
            return true;
        });
        list->addItem(maxItem);

        auto *skip = new tsl::elm::ToggleListItem("Pular save sem mudancas", settings::get_bool("backup", "skip_unchanged", true), "Sim", "Nao");
        skip->setStateChangedListener([](bool on) { settings::set_bool("backup", "skip_unchanged", on); });
        list->addItem(skip);

        auto *zip = new tsl::elm::ToggleListItem("Formato do backup", settings::get_bool("backup", "zip", true), "ZIP", "Pasta");
        zip->setStateChangedListener([](bool on) { settings::set_bool("backup", "zip", on); });
        list->addItem(zip);

        auto *now = new tsl::elm::ListItem("Fazer backup agora", "");
        m_nowItem = now;
        now->setClickListener([this](u64 keys) {
            if (!(keys & HidNpadButton_A) || m_nowPending) { return false; }
            settings::request_backup_now();
            m_nowPending      = true;
            m_nowStartFrame   = m_frame;
            m_nowPreviousTime = m_status.lastTime;
            m_nowItem->setValue("Solicitado");
            return true;
        });
        list->addItem(now);

        list->addItem(new tsl::elm::CategoryHeader("Backups em /JKSV/<jogo>/SYSAUTO - <usuario> - <data>[.zip]", true));

        frame->setContent(list);
        refresh();
        return frame;
    }

    void update() override
    {
        // Atualiza status ~1x por segundo (60 fps).
        // Mais rápido enquanto um backup manual está em andamento.
        if (++m_frame % (m_nowPending ? 20 : 60) == 0) { refresh(); }
    }

  private:
    settings::Status m_status;
    std::string m_ip;
    u32 m_frame                    = 0;
    tsl::elm::ListItem *m_portItem  = nullptr;
    tsl::elm::ListItem *m_gamesItem = nullptr;

    // "Fazer backup agora": acompanha o pedido até o sysmodule responder.
    tsl::elm::ListItem *m_nowItem = nullptr;
    bool m_nowPending             = false;
    u32 m_nowStartFrame           = 0;
    std::string m_nowPreviousTime;

    void update_backup_now()
    {
        if (!m_nowPending || !m_nowItem) { return; }

        const u32 elapsed = m_frame - m_nowStartFrame;
        if (settings::backup_now_pending())
        {
            // O sysmodule verifica o pedido a cada 2 s.
            if (elapsed > 60 * 10)
            {
                m_nowItem->setValue("Sysmodule nao respondeu", true);
                m_nowPending = false;
            }
            return;
        }

        if (m_status.backup == "running")
        {
            m_nowItem->setValue("Copiando...");
            return;
        }

        // Pedido consumido e cópia terminada: mostra o resultado quando o status for regravado.
        if (m_status.lastTime != m_nowPreviousTime || elapsed > 60 * 30)
        {
            m_nowItem->setValue(settings::result_label(m_status.lastResult), m_status.lastResult != "ok");
            m_nowPending = false;
        }
    }

    void refresh()
    {
        m_status = settings::read_status();
        m_ip     = settings::ip_address();
        if (m_portItem) { m_portItem->setValue(std::to_string(settings::get_long("ftp", "port", 5000))); }
        if (m_gamesItem) { m_gamesItem->setValue(std::to_string(settings::selected_game_count())); }
        update_backup_now();
    }
};

// ============================================================================ Overlay

class JksvFtpOverlay : public tsl::Overlay
{
  public:
    // libtesla inicializa fs, hid, pl, pmdmnt, hid:sys e set:sys, mas NÃO monta o sdmc para stdio.
    void initServices() override
    {
        settings::mount_sd();
        settings::init_language();
        nsInitialize();
        nifmInitialize(NifmServiceType_User);
    }

    void exitServices() override
    {
        nifmExit();
        nsExit();
        settings::unmount_sd();
    }

    std::unique_ptr<tsl::Gui> loadInitialGui() override { return initially<MainGui>(); }
};

int main(int argc, char **argv) { return tsl::loop<JksvFtpOverlay>(argc, argv); }
