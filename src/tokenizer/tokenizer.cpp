#include "tokenizer.h"
#include "token_visit.h"

#include <cstdint>
#include <stdexcept>

namespace {

constexpr std::uint32_t ascii_limit = 128;
constexpr std::uint32_t unicode_maximum = 0x10FFFF;
constexpr std::uint32_t surrogate_first = 0xD800;
constexpr std::uint32_t surrogate_last = 0xDFFF;
constexpr unsigned char continuation_prefix = 0b10000000;
constexpr unsigned char continuation_prefix_mask = 0b11000000;
constexpr unsigned char continuation_data_mask = 0b00111111;
constexpr int continuation_data_bits = 6;

std::uint32_t read_codepoint(std::string_view text, std::size_t& offset) {
    const auto start = offset;
    const auto first = static_cast<unsigned char>(text[offset++]);
    if (first < ascii_limit) {
        return first;
    }

    const auto invalid = [start]() {
        return std::runtime_error("invalid UTF-8 at byte " + std::to_string(start + 1));
    };
    int remaining;
    std::uint32_t codepoint;
    std::uint32_t minimum;
    if (first >= 0xC2 && first <= 0xDF) {
        remaining = 1;
        codepoint = first & 0x1F;
        minimum = 0x80;
    } else if (first >= 0xE0 && first <= 0xEF) {
        remaining = 2;
        codepoint = first & 0x0F;
        minimum = 0x800;
    } else if (first >= 0xF0 && first <= 0xF4) {
        remaining = 3;
        codepoint = first & 0x07;
        minimum = 0x10000;
    } else {
        throw invalid();
    }
    if (text.size() - offset < static_cast<std::size_t>(remaining)) {
        throw invalid();
    }
    while (remaining-- > 0) {
        const auto byte = static_cast<unsigned char>(text[offset++]);
        if ((byte & continuation_prefix_mask) != continuation_prefix) {
            throw invalid();
        }
        codepoint = (codepoint << continuation_data_bits) | (byte & continuation_data_mask);
    }
    if (codepoint < minimum || codepoint > unicode_maximum ||
        (codepoint >= surrogate_first && codepoint <= surrogate_last)) {
        throw invalid();
    }
    return codepoint;
}

std::uint32_t lowercase(std::uint32_t ch) {
    if (ch >= U'A' && ch <= U'Z') {
        return ch + (U'a' - U'A');
    }
    if (ch >= U'А' && ch <= U'Я') {
        return ch + (U'а' - U'А');
    }
    return ch == U'Ё' ? U'ё' : ch;
}

bool is_token_character(std::uint32_t ch) {
    return (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') ||
           (ch >= U'а' && ch <= U'я') || ch == U'ё';
}

void append_token_character(std::string& token, std::uint32_t ch) {
    if (ch < ascii_limit) {
        token += static_cast<char>(ch);
    } else {
        token += static_cast<char>(0b11000000 | (ch >> continuation_data_bits));
        token += static_cast<char>(continuation_prefix | (ch & continuation_data_mask));
    }
}

}

std::vector<std::string> tokenize(std::string_view text) {
    std::vector<std::string> tokens;
    std::string token;
    std::size_t offset = 0;
    while (offset < text.size()) {
        const auto ch = lowercase(read_codepoint(text, offset));
        if (is_token_character(ch)) {
            append_token_character(token, ch);
        } else if (!token.empty()) {
            tokens.push_back(token);
            token.clear();
        }
    }
    if (!token.empty()) {
        tokens.push_back(token);
    }
    return tokens;
}

bool visit_tokens(const char* text, std::size_t size, void (*visit)(const char*, void*), void* context) {
    std::vector<std::string> tokens;
    try {
        tokens = tokenize(std::string_view(text, size));
    } catch (const std::runtime_error&) {
        return false;
    }
    for (const auto& token : tokens) {
        visit(token.c_str(), context);
    }
    return true;
}
