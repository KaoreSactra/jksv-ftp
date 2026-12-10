#include "zipwriter.hpp"

#include <cstring>

namespace
{
    constexpr uint32_t SIG_LOCAL   = 0x04034b50;
    constexpr uint32_t SIG_CENTRAL = 0x02014b50;
    constexpr uint32_t SIG_END     = 0x06054b50;
    constexpr uint16_t VERSION     = 20;     // 2.0: deflate + pastas
    constexpr uint16_t FLAG_UTF8   = 0x0800; // nomes em UTF-8
    constexpr uint16_t METHOD_STORE   = 0;
    constexpr uint16_t METHOD_DEFLATE = 8;

    /// Monta campos little-endian num buffer.
    struct Bytes
    {
        uint8_t data[64];
        size_t size = 0;
        void u16(uint16_t v)
        {
            data[size++] = v & 0xFF;
            data[size++] = v >> 8;
        }
        void u32(uint32_t v)
        {
            u16(v & 0xFFFF);
            u16(v >> 16);
        }
    };
} // namespace

ZipWriter::~ZipWriter() { cleanup(); }

void ZipWriter::cleanup()
{
    if (m_zsReady) { deflateEnd(&m_zs); }
    m_zsReady = false;
    if (m_file) { std::fclose(m_file); }
    m_file = nullptr;
}

bool ZipWriter::write(const void *data, size_t size)
{
    if (size && std::fwrite(data, 1, size, m_file) != size) { m_ok = false; }
    return m_ok;
}

bool ZipWriter::open(const std::string &path, int level, uint8_t *inBuf, size_t inSize, uint8_t *outBuf, size_t outSize,
                     DosTime stamp)
{
    cleanup();
    m_entries.clear();
    m_in      = inBuf;
    m_inSize  = inSize;
    m_out     = outBuf;
    m_outSize = outSize;
    m_stamp   = stamp;

    if (level < 0 || level > 9) { level = Z_DEFAULT_COMPRESSION; }
    // windowBits negativo = deflate "cru", como o ZIP exige. Janela de 8 KB (13 bits) e memLevel 6:
    // (1<<(13+2)) + (1<<(6+9)) = 64 KB (+~6 KB) em vez de ~260 KB. Qualquer unzip lê janelas menores.
    if (deflateInit2(&m_zs, level, Z_DEFLATED, -13, 6, Z_DEFAULT_STRATEGY) != Z_OK) { return false; }
    m_zsReady = true;

    m_file = std::fopen(path.c_str(), "wb");
    m_ok   = m_file != nullptr;
    return m_ok;
}

bool ZipWriter::write_local_header(const Entry &e)
{
    Bytes b;
    b.u32(SIG_LOCAL);
    b.u16(VERSION);
    b.u16(FLAG_UTF8);
    b.u16(e.method);
    b.u16(m_stamp.time);
    b.u16(m_stamp.date);
    b.u32(e.crc);
    b.u32(e.compressed);
    b.u32(e.uncompressed);
    b.u16(static_cast<uint16_t>(e.name.size()));
    b.u16(0); // extra
    return write(b.data, b.size) && write(e.name.data(), e.name.size());
}

bool ZipWriter::add_directory(const std::string &name)
{
    if (!m_ok || m_entries.size() >= 0xFFFF) { return m_ok = false; }
    Entry e;
    e.name      = name.empty() || name.back() != '/' ? name + "/" : name;
    e.method    = METHOD_STORE;
    e.directory = true;
    e.offset    = static_cast<uint32_t>(std::ftell(m_file));
    if (!write_local_header(e)) { return false; }
    m_entries.push_back(std::move(e));
    return true;
}

bool ZipWriter::add_file(const std::string &source, const std::string &name)
{
    if (!m_ok || m_entries.size() >= 0xFFFF) { return m_ok = false; }

    FILE *in = std::fopen(source.c_str(), "rb");
    if (!in) { return m_ok = false; }

    Entry e;
    e.name   = name;
    e.method = METHOD_DEFLATE;
    e.offset = static_cast<uint32_t>(std::ftell(m_file));
    if (!write_local_header(e)) // CRC e tamanhos ainda zerados
    {
        std::fclose(in);
        return false;
    }

    deflateReset(&m_zs);
    uint32_t crc = crc32(0L, Z_NULL, 0);
    uint64_t usize = 0, csize = 0;
    int flush = Z_NO_FLUSH;

    do
    {
        const size_t n = std::fread(m_in, 1, m_inSize, in);
        if (std::ferror(in))
        {
            m_ok = false;
            break;
        }
        crc = crc32(crc, m_in, static_cast<uInt>(n));
        usize += n;
        flush         = std::feof(in) ? Z_FINISH : Z_NO_FLUSH;
        m_zs.next_in  = m_in;
        m_zs.avail_in = static_cast<uInt>(n);

        int rc;
        do
        {
            m_zs.next_out  = m_out;
            m_zs.avail_out = static_cast<uInt>(m_outSize);
            rc             = deflate(&m_zs, flush);
            if (rc == Z_STREAM_ERROR)
            {
                m_ok = false;
                break;
            }
            const size_t produced = m_outSize - m_zs.avail_out;
            csize += produced;
            if (!write(m_out, produced)) { break; }
        } while (m_zs.avail_out == 0);
    } while (m_ok && flush != Z_FINISH);
    std::fclose(in);

    if (!m_ok) { return false; }
    if (usize > 0xFFFFFFFFull || csize > 0xFFFFFFFFull) { return m_ok = false; } // precisaria de ZIP64

    e.crc          = crc;
    e.uncompressed = static_cast<uint32_t>(usize);
    e.compressed   = static_cast<uint32_t>(csize);

    // Volta ao cabeçalho local e preenche CRC/tamanhos (offset 14).
    const long end = std::ftell(m_file);
    Bytes b;
    b.u32(e.crc);
    b.u32(e.compressed);
    b.u32(e.uncompressed);
    if (std::fseek(m_file, static_cast<long>(e.offset) + 14, SEEK_SET) != 0 || !write(b.data, b.size) ||
        std::fseek(m_file, end, SEEK_SET) != 0)
    {
        return m_ok = false;
    }

    m_entries.push_back(std::move(e));
    return true;
}

bool ZipWriter::close()
{
    if (!m_file) { return false; }

    if (m_ok)
    {
        const uint32_t cdStart = static_cast<uint32_t>(std::ftell(m_file));
        for (const auto &e : m_entries)
        {
            Bytes b;
            b.u32(SIG_CENTRAL);
            b.u16(VERSION); // feito por: MS-DOS/FAT, 2.0
            b.u16(VERSION);
            b.u16(FLAG_UTF8);
            b.u16(e.method);
            b.u16(m_stamp.time);
            b.u16(m_stamp.date);
            b.u32(e.crc);
            b.u32(e.compressed);
            b.u32(e.uncompressed);
            b.u16(static_cast<uint16_t>(e.name.size()));
            b.u16(0);                        // extra
            b.u16(0);                        // comentário
            b.u16(0);                        // disco
            b.u16(0);                        // atributos internos
            b.u32(e.directory ? 0x10 : 0x20); // atributos externos (pasta / arquivo)
            b.u32(e.offset);
            if (!write(b.data, b.size) || !write(e.name.data(), e.name.size())) { break; }
        }
        const uint32_t cdSize = static_cast<uint32_t>(std::ftell(m_file)) - cdStart;

        Bytes b;
        b.u32(SIG_END);
        b.u16(0);
        b.u16(0);
        b.u16(static_cast<uint16_t>(m_entries.size()));
        b.u16(static_cast<uint16_t>(m_entries.size()));
        b.u32(cdSize);
        b.u32(cdStart);
        b.u16(0); // comentário
        write(b.data, b.size);
    }

    const bool closed = std::fclose(m_file) == 0;
    m_file            = nullptr;
    if (m_zsReady) { deflateEnd(&m_zs); }
    m_zsReady = false;
    return m_ok && closed;
}
