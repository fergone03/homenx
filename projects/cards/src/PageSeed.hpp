#pragma once
// Custom pages kept from sdmc:/config/CardsNX/page_seed.json (each start; "*": the rest):
// [{"name": "Coches", "match": ["mario kart", "rocket league"]}, ...]
// A rule matches whole words of a game's name. Only ASCII letters and digits
// count, so "Pokémon™" reads as "pok mon".
#include <string>
#include <vector>

namespace cards {

inline std::string seedWords(const std::string& text) {
    std::string out = " ";
    for (const unsigned char c : text) {
        const bool upper = c >= 'A' && c <= 'Z';
        if (upper || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) out += static_cast<char>(upper ? c + 32 : c);
        else if (out.back() != ' ') out += ' ';
    }
    if (out.back() != ' ') out += ' ';
    return out;
}

inline bool seedMatches(const std::string& name, const std::vector<std::string>& rules) {
    const std::string words = seedWords(name);
    for (const auto& rule : rules) {
        const std::string wanted = seedWords(rule);
        if (wanted.size() > 1 && words.find(wanted) != std::string::npos) return true;
    }
    return false;
}

} // namespace cards
