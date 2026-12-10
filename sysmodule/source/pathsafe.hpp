#pragma once
#include <string>

namespace pathsafe
{
    /// Converte um nome (UTF-8) em nome de pasta seguro, seguindo as regras do JKSV:
    /// remove , / \ < > : " | ? * ™ © ®, troca letras acentuadas por ASCII e tira
    /// espaços/pontos do final. Retorna false se sobrar algum caractere não-ASCII
    /// (nesse caso o JKSV usa o title ID em hexadecimal).
    bool sanitize(const char *in, std::string &out);
} // namespace pathsafe
