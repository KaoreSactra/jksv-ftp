# jksv-ftp

Sysmodule para Nintendo Switch (Atmosphère) que junta:

- **Servidor FTP**, baseado no [sys-ftpd](https://github.com/cathery/sys-ftpd) (cathery). A porta é escolhida pelo overlay no **Ultrahand**.
- **Backup automático de saves**, no formato do [JKSV](https://github.com/J-D-K/JKSV) (J-D-K). Você escolhe **quais jogos** entram no backup e **de quanto em quanto tempo** ele roda (um intervalo global ou um por jogo).

Os backups ficam onde o JKSV procura, então dá para restaurar pelo próprio JKSV:

```
sdmc:/JKSV/<Nome do jogo>/SYSAUTO - <Usuário> - 2026-11-30_14-05-00.zip
```

## Componentes

| Pasta | O que é | Vai para o SD em |
|---|---|---|
| `sysmodule/` | Processo em segundo plano (FTP + agendador de backup) | `/atmosphere/contents/4200000000004A5F/exefs.nsp` |
| `overlay/` | Menu Tesla/Ultrahand (`.ovl`) | `/switch/.overlays/jksv-ftp.ovl` |
| `sd_card/` | `toolbox.json` (o Ultrahand/ovl-sysmodules usa para ligar e desligar o sysmodule) | `/atmosphere/contents/4200000000004A5F/` |

## Como funciona

```
 Overlay (Ultrahand)                         Sysmodule (sempre rodando)
 ───────────────────                         ──────────────────────────
 grava /config/jksv-ftp/config.ini  ───────► thread de backup lê reload.flag (a cada 2 s)
 cria  /config/jksv-ftp/reload.flag          ├─ recarrega a config
 cria  /config/jksv-ftp/backup_now.flag      ├─ pede para a thread do FTP reabrir na porta nova
 lê    /config/jksv-ftp/status.ini  ◄─────── └─ grava o status (FTP, último backup...)
```

### Quando o backup roda

1. **Por intervalo**: cada jogo selecionado é salvo a cada *N* minutos (o global ou o do próprio jogo).
2. **Ao fechar o jogo** (`on_exit`): uns 5 s depois de você sair de um jogo selecionado.
3. **Manual**: com "Fazer backup agora" no overlay.

> ⚠️ **O save fica bloqueado enquanto o jogo está aberto.** O Horizon não deixa outro processo montar o save de um jogo em execução. Por isso o sysmodule não tenta copiar o jogo que está aberto; ele espera e faz o backup assim que o jogo fecha. Na prática, "Backup ao fechar o jogo" é o gatilho mais útil, e o intervalo cobre os jogos que não estão abertos.

Outros detalhes:

- **Pular save sem mudanças**: compara o `commit_id` e o timestamp do save (extra data) com os do último backup. Se forem iguais, não cria uma pasta nova.
- **Rotação**: mantém só os *N* backups mais recentes por jogo e por usuário. Só apaga pastas com o prefixo `SYSAUTO`; backups manuais do JKSV nunca são tocados.
- **ZIP ou pasta**: por padrão o backup é um `.zip` (deflate), como o *Export to ZIP* do JKSV; dá para trocar por pasta no overlay (`zip=0`).
- **Cópia atômica**: o backup é gravado como `<nome>.tmp` e só é renomeado quando termina, então um backup pela metade nunca fica parecendo válido.
- Inclui saves de **usuário** e de **Device** (opcional), igual ao JKSV.
- **Leve com o sistema**: o sysmodule ocupa ~1,6 MB e só abre os serviços ns/acc/pm na hora de usar (backup ou checagem do jogo aberto, a cada ~6 s), fechando logo em seguida. Com eles abertos o tempo todo, o console travava ao apertar HOME.

## Configuração (`/config/jksv-ftp/config.ini`)

O arquivo é criado na primeira execução. Normalmente você mexe nele pelo overlay. Se editar à mão, crie `reload.flag` na mesma pasta para aplicar.

```ini
[ftp]
enabled=1
port=5000
user=
password=
anonymous=0        ; 1 = sem senha (só em rede confiável!)
led=1
pause_enabled=0    ; 1 = combinação de botões pausa o FTP (usa hid em segundo plano)
pause_keycombo=PLUS+MINUS+X

[backup]
enabled=1
interval=60        ; minutos; 0 = só ao fechar o jogo / manual
on_exit=1
max_backups=10     ; 0 = ilimitado
skip_unchanged=1
device_saves=1
use_title_id=0     ; 1 = pasta com o title ID em vez do nome
zip=1              ; 1 = .zip (como o JKSV), 0 = pasta
zip_level=6        ; 0 (sem compressão) a 9
output_dir=/JKSV
prefix=SYSAUTO

[titles]
; <application id>=<global | minutos>
0100F2C0115B6000=global
01006F8002326000=30
```

> O overlay não tem teclado, então **usuário e senha do FTP** são definidos direto no `config.ini` (por exemplo, pelo próprio FTP com `anonymous=1` na primeira vez). Depois volte para `anonymous=0`.

Logs: o `backup.log` fica em `/config/jksv-ftp/logs/` e é ligado por padrão (reinicia ao passar de 256 KB). Ele registra cada backup e os serviços do sistema que falharem, com o código de erro. Para o log do FTP, crie também `/config/jksv-ftp/logs/ftpd_log_enabled`.

## Overlay

- **Status**: se o sysmodule está rodando, o endereço `ftp://IP:porta` e o último backup.
- **FTP**: liga e desliga o servidor, abre o editor de **porta** (Cima/Baixo muda o dígito, Esq/Dir move, X percorre os atalhos 5000/2121/21/8021/9000, A salva) e liga o login anônimo.
- **Backup automático**: liga e desliga, escolhe o intervalo global (Ao fechar, 15 min … 24 h), quantos backups manter, se pula saves sem mudança, o formato (ZIP ou pasta) e dá o "Fazer backup agora".
- **Jogos selecionados**: a lista dos jogos instalados. Em cada jogo, A/Direita avança e Y/Esquerda volta entre `Desligado → Global → Ao fechar → 15 min → … → 24 h`.

## Compilando

Precisa do [devkitPro](https://devkitpro.org/wiki/Getting_Started) com `switch-dev` (libnx) e `switch-zlib`.

```sh
git clone --recursive <repo>
make            # gera out/ pronto para copiar para a raiz do SD
```

No Windows, com o MSYS2 (`C:\msys64`) e o repositório do devkitPro (`pacman -S switch-dev switch-zlib`):

```powershell
$env:MSYSTEM='MSYS'; C:\msys64\usr\bin\bash.exe -lc "source /etc/profile.d/devkit-env.sh && cd /c/Users/Gus/Documents/Prog/jksv-ftp && make -j8"
```

Sem toolchain local: faça push para o GitHub e o workflow `.github/workflows/build.yml` compila no container `devkitpro/devkita64` e publica `out/` como artefato. Também dá para usar Docker:

```sh
docker run --rm -v "$PWD":/src -w /src devkitpro/devkita64 make
```

## Instalação

1. Copie o conteúdo de `out/` para a raiz do cartão SD.
2. Reinicie o console. O `boot2.flag` faz o sysmodule subir no boot.
3. Abra o Ultrahand (L + D-pad baixo + R3, por padrão) e entre em **jksv-ftp**.

## Créditos e licença

- FTP: [sys-ftpd](https://github.com/cathery/sys-ftpd) por cathery, derivado do [ftpd](https://github.com/mtheall/ftpd) de mtheall (GPLv3).
- Formato e lógica de backup: [JKSV](https://github.com/J-D-K/JKSV) por J-D-K (GPLv3).
- Overlay: [libtesla](https://github.com/WerWolv/libtesla) por WerWolv (GPLv2).
- [minIni](https://github.com/compuphase/minIni) (Apache 2.0).
- [zlib](https://zlib.net) (licença zlib), usada no `zipwriter` próprio do sysmodule.

Distribuído sob a GPLv3 (veja `LICENSE`).
