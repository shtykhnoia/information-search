#include "stemmer.h"

#include <cstdint>
#include <cstring>

namespace {

constexpr std::size_t letter_bytes = 2;
constexpr std::size_t minimum_stem_letters = 3;

const char* suffixes[] = {
    "иями", "ями", "ами", "ого", "его", "ому", "ему", "ыми", "ими",
    "иях", "ов", "ев", "ей", "ах", "ях", "ам", "ям",
    "ом", "ем", "ой", "ый", "ий", "ая", "яя", "ое", "ее", "ые", "ие",
    "а", "я", "у", "ю", "о", "е", "ё", "и", "ы", "ь"
};

std::uint32_t decode_letter(const char* letter) {
    const auto lead = static_cast<unsigned char>(letter[0]);
    const auto tail = static_cast<unsigned char>(letter[1]);
    if ((lead & 0xE0) != 0xC0 || (tail & 0xC0) != 0x80) return 0;
    return ((lead & 0x1F) << 6) | (tail & 0x3F);
}

bool is_russian_letter(std::uint32_t code) {
    return (code >= U'а' && code <= U'я') || code == U'ё';
}

bool is_vowel(std::uint32_t code) {
    switch (code) {
    case U'а':
    case U'е':
    case U'ё':
    case U'и':
    case U'о':
    case U'у':
    case U'ы':
    case U'э':
    case U'ю':
    case U'я':
        return true;
    default:
        return false;
    }
}

bool is_russian(const char* word, std::size_t length) {
    if (length % letter_bytes != 0) return false;
    for (std::size_t i = 0; i < length; i += letter_bytes) {
        if (!is_russian_letter(decode_letter(word + i))) return false;
    }
    return true;
}

std::size_t after_first_vowel(const char* word, std::size_t length) {
    for (std::size_t i = 0; i < length; i += letter_bytes) {
        if (is_vowel(decode_letter(word + i))) return i + letter_bytes;
    }
    return length;
}

bool ends_with(const char* word, std::size_t length, const char* suffix) {
    const std::size_t size = std::strlen(suffix);
    return length >= size && std::memcmp(word + length - size, suffix, size) == 0;
}

}

void stem(char* word) {
    const std::size_t length = std::strlen(word);
    if (!is_russian(word, length)) return;
    const std::size_t first_vowel_end = after_first_vowel(word, length);
    for (const char* suffix : suffixes) {
        if (!ends_with(word, length, suffix)) continue;
        const std::size_t stem_length = length - std::strlen(suffix);
        const std::size_t minimum = minimum_stem_letters * letter_bytes;
        if (stem_length >= minimum && stem_length >= first_vowel_end) {
            word[stem_length] = '\0';
            return;
        }
    }
}
