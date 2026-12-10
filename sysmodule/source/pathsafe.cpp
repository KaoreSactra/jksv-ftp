#include "pathsafe.hpp"

#include <cstdint>
#include <cstring>

namespace
{
    constexpr uint32_t FORBIDDEN[] = {',', '/', '\\', '<', '>', ':', '"', '|', '?', '*', 0x2122 /*™*/, 0xA9 /*©*/, 0xAE /*®*/};

    struct Replacement
    {
        uint32_t codepoint;
        const char *ascii;
    };

    // Subconjunto da tabela de substituição do JKSV (Latin-1 + Latin Extended-A mais comuns).
    constexpr Replacement REPLACEMENTS[] = {
        {0xC0, "A"},  {0xC1, "A"},  {0xC2, "A"},  {0xC3, "A"},  {0xC4, "A"},  {0xC5, "A"},  {0xC6, "AE"}, {0xC7, "C"},
        {0xC8, "E"},  {0xC9, "E"},  {0xCA, "E"},  {0xCB, "E"},  {0xCC, "I"},  {0xCD, "I"},  {0xCE, "I"},  {0xCF, "I"},
        {0xD1, "N"},  {0xD2, "O"},  {0xD3, "O"},  {0xD4, "O"},  {0xD5, "O"},  {0xD6, "O"},  {0xD8, "O"},  {0xD9, "U"},
        {0xDA, "U"},  {0xDB, "U"},  {0xDC, "U"},  {0xDD, "Y"},  {0xDF, "ss"}, {0xE0, "a"},  {0xE1, "a"},  {0xE2, "a"},
        {0xE3, "a"},  {0xE4, "a"},  {0xE5, "a"},  {0xE6, "ae"}, {0xE7, "c"},  {0xE8, "e"},  {0xE9, "e"},  {0xEA, "e"},
        {0xEB, "e"},  {0xEC, "i"},  {0xED, "i"},  {0xEE, "i"},  {0xEF, "i"},  {0xF1, "n"},  {0xF2, "o"},  {0xF3, "o"},
        {0xF4, "o"},  {0xF5, "o"},  {0xF6, "o"},  {0xF8, "o"},  {0xF9, "u"},  {0xFA, "u"},  {0xFB, "u"},  {0xFC, "u"},
        {0xFD, "y"},  {0xFF, "y"},  {0x152, "OE"}, {0x153, "oe"}, {0x160, "S"}, {0x161, "s"}, {0x178, "Y"}, {0x17D, "Z"},
        {0x17E, "z"}, {0x2018, "'"}, {0x2019, "'"}, {0x201C, "\""}, {0x201D, "\""}, {0x2013, "-"}, {0x2014, "-"},
        {0x3000, " "}, // espaço ideográfico
    };

    int decode_utf8(const unsigned char *s, uint32_t &cp)
    {
        if (s[0] < 0x80)
        {
            cp = s[0];
            return 1;
        }
        if ((s[0] & 0xE0) == 0xC0 && (s[1] & 0xC0) == 0x80)
        {
            cp = ((s[0] & 0x1F) << 6) | (s[1] & 0x3F);
            return 2;
        }
        if ((s[0] & 0xF0) == 0xE0 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80)
        {
            cp = ((s[0] & 0x0F) << 12) | ((s[1] & 0x3F) << 6) | (s[2] & 0x3F);
            return 3;
        }
        if ((s[0] & 0xF8) == 0xF0 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80 && (s[3] & 0xC0) == 0x80)
        {
            cp = ((s[0] & 0x07) << 18) | ((s[1] & 0x3F) << 12) | ((s[2] & 0x3F) << 6) | (s[3] & 0x3F);
            return 4;
        }
        return -1;
    }
} // namespace

bool pathsafe::sanitize(const char *in, std::string &out)
{
    out.clear();
    const auto *s = reinterpret_cast<const unsigned char *>(in);

    while (*s)
    {
        uint32_t cp = 0;
        const int n = decode_utf8(s, cp);
        if (n <= 0) { return false; }
        s += n;

        bool skip = false;
        for (uint32_t f : FORBIDDEN) { skip |= (f == cp); }
        if (skip) { continue; }

        const char *rep = nullptr;
        for (const auto &r : REPLACEMENTS)
        {
            if (r.codepoint == cp)
            {
                rep = r.ascii;
                break;
            }
        }
        if (rep)
        {
            out += rep;
            continue;
        }

        if (cp < 0x20 || cp >= 0x7F) { return false; }
        out += static_cast<char>(cp);
    }

    while (!out.empty() && (out.back() == ' ' || out.back() == '.')) { out.pop_back(); }
    return !out.empty();
}
