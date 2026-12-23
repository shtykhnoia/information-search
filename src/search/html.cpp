#include "html.h"

#include <cstring>

namespace {

int hex_digit(char ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    return -1;
}

void append(char* output, std::size_t& size, std::size_t capacity, char value) {
    if (size + 1 == capacity) throw Error{"Parameter is too long"};
    output[size++] = value;
}

void decode_value(const char* begin, const char* end, char* output, std::size_t capacity) {
    std::size_t size = 0;
    for (const char* symbol = begin; symbol < end; ++symbol) {
        if (*symbol == '%') {
            if (end - symbol < 3) throw Error{"Invalid URL encoding"};
            const int high = hex_digit(symbol[1]);
            const int low = hex_digit(symbol[2]);
            if (high < 0 || low < 0 || (high == 0 && low == 0)) throw Error{"Invalid URL encoding"};
            append(output, size, capacity, static_cast<char>(16 * high + low));
            symbol += 2;
        } else {
            append(output, size, capacity, *symbol == '+' ? ' ' : *symbol);
        }
    }
    output[size] = '\0';
}

}

void escape_html(const char* text, FILE* out) {
    for (; *text; ++text) {
        switch (*text) {
        case '&': std::fputs("&amp;", out); break;
        case '<': std::fputs("&lt;", out); break;
        case '>': std::fputs("&gt;", out); break;
        case '"': std::fputs("&quot;", out); break;
        default: std::putc(static_cast<unsigned char>(*text), out);
        }
    }
}

void encode_url(const char* text, FILE* out) {
    for (; *text; ++text) {
        const auto byte = static_cast<unsigned char>(*text);
        const bool plain = (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') ||
                           (byte >= '0' && byte <= '9');
        if (plain) std::putc(byte, out);
        else std::fprintf(out, "%%%02X", byte);
    }
}

void read_form_field(const char* query_string, const char* name, char* output, std::size_t capacity) {
    output[0] = '\0';
    const std::size_t name_length = std::strlen(name);
    const char* field = query_string;
    while (*field) {
        const char* end = std::strchr(field, '&');
        if (!end) end = field + std::strlen(field);
        const bool matches = static_cast<std::size_t>(end - field) > name_length &&
                             std::strncmp(field, name, name_length) == 0 && field[name_length] == '=';
        if (matches) {
            decode_value(field + name_length + 1, end, output, capacity);
            return;
        }
        field = *end ? end + 1 : end;
    }
}
