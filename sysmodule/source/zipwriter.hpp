#pragma once
// Gravador de ZIP mínimo (deflate via zlib), compatível com o unzip do JKSV (minizip).
// Escreve o cabeçalho local, comprime o arquivo e depois volta para preencher CRC e tamanhos,
// sem descritor de dados. ZIP32: até 65535 entradas e 4 GB por arquivo (suficiente para saves).
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include <zlib.h>

class ZipWriter
{
  public:
    struct DosTime
    {
        uint16_t time = 0;
        uint16_t date = (1 << 5) | 1; // 1980-01-01
    };

    ZipWriter() = default;
    ~ZipWriter();
    ZipWriter(const ZipWriter &)            = delete;
    ZipWriter &operator=(const ZipWriter &) = delete;

    /// level: 0 (sem compressão) a 9. inBuf/outBuf são buffers de trabalho do chamador.
    bool open(const std::string &path, int level, uint8_t *inBuf, size_t inSize, uint8_t *outBuf, size_t outSize,
              DosTime stamp);

    /// Adiciona o arquivo `source` como `name` (caminho relativo com '/').
    bool add_file(const std::string &source, const std::string &name);

    /// Adiciona uma pasta (`name` terminando em '/').
    bool add_directory(const std::string &name);

    /// Grava o diretório central e fecha. Retorna false se algo falhou em qualquer etapa.
    bool close();

  private:
    struct Entry
    {
        std::string name;
        uint32_t crc = 0, compressed = 0, uncompressed = 0, offset = 0;
        uint16_t method = 0;
        bool directory  = false;
    };

    FILE *m_file = nullptr;
    z_stream m_zs{};
    bool m_zsReady = false;
    bool m_ok      = false;
    DosTime m_stamp;
    uint8_t *m_in = nullptr, *m_out = nullptr;
    size_t m_inSize = 0, m_outSize = 0;
    std::vector<Entry> m_entries;

    bool write_local_header(const Entry &e);
    bool write(const void *data, size_t size);
    void cleanup();
};
