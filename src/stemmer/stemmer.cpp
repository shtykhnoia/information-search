#include "stemmer.h"

#include <cstring>

namespace {

bool is_russian(const unsigned char* word) {
    while (*word) {
        const auto first = *word++;
        const auto second = *word;
        const bool a_to_pe = first == 0xD0 && second >= 0xB0 && second <= 0xBF;
        const bool er_to_ya = first == 0xD1 && second >= 0x80 && second <= 0x8F;
        const bool yo = first == 0xD1 && second == 0x91;
        if (!a_to_pe && !er_to_ya && !yo) {
            return false;
        }
        ++word;
    }
    return true;
}

size_t after_first_vowel(const char* word, size_t length) {
    const char vowels[] = "аеёиоуыэюя";
    for (size_t letter = 0; letter < length; letter += 2) {
        for (size_t vowel = 0; vowels[vowel]; vowel += 2) {
            if (std::memcmp(word + letter, vowels + vowel, 2) == 0) {
                return letter + 2;
            }
        }
    }
    return length;
}

}

void stem(char* word) {
    if (!is_russian(reinterpret_cast<const unsigned char*>(word))) {
        return;
    }
    const char* suffixes[] = {
        "иями", "ями", "ами", "ого", "его", "ому", "ему", "ыми", "ими",
        "иях", "ов", "ев", "ей", "ах", "ях", "ам", "ям",
        "ом", "ем", "ой", "ый", "ий", "ая", "яя", "ое", "ее", "ые", "ие",
        "а", "я", "у", "ю", "о", "е", "ё", "и", "ы", "ь"
    };
    const auto length = std::strlen(word);
    const auto suffix_start = after_first_vowel(word, length);
    const size_t min_stem_bytes = 3 * 2;
    for (const auto* suffix : suffixes) {
        const auto size = std::strlen(suffix);
        if (length >= size + min_stem_bytes && length - size >= suffix_start &&
            std::memcmp(word + length - size, suffix, size) == 0) {
            word[length - size] = '\0';
            return;
        }
    }
}
