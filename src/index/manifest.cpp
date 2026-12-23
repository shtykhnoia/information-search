#include "manifest.h"

#include <cstdint>
#include <cstring>

namespace {

void skip_blank(const char*& cursor) {
    while (*cursor == ' ' || *cursor == '\t' || *cursor == '\r' || *cursor == '\n') ++cursor;
}

unsigned hex_digit(char ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    throw Error{"Invalid Unicode escape in manifest"};
}

unsigned read_hex(const char*& cursor) {
    unsigned value = 0;
    for (int i = 0; i < 4; ++i) {
        value = value * 16 + hex_digit(*cursor++);
    }
    return value;
}

std::uint32_t read_unicode_escape(const char*& cursor) {
    unsigned value = read_hex(cursor);
    if (value >= 0xD800 && value <= 0xDBFF) {
        if (*cursor++ != '\\' || *cursor++ != 'u') throw Error{"Incomplete Unicode surrogate pair"};
        const unsigned low = read_hex(cursor);
        if (low < 0xDC00 || low > 0xDFFF) throw Error{"Invalid Unicode surrogate pair"};
        value = 0x10000 + (value - 0xD800) * 1024 + low - 0xDC00;
    }
    if (!value || (value >= 0xDC00 && value <= 0xDFFF)) throw Error{"Unsupported character in manifest"};
    return value;
}

std::uint32_t read_escape(const char*& cursor) {
    switch (*cursor++) {
    case '"': return '"';
    case '\\': return '\\';
    case '/': return '/';
    case 'b': return '\b';
    case 'f': return '\f';
    case 'n': return '\n';
    case 'r': return '\r';
    case 't': return '\t';
    case 'u': return read_unicode_escape(cursor);
    default: throw Error{"Invalid escape in manifest"};
    }
}

void append_utf8(char*& output, std::uint32_t value) {
    if (value <= 0x7F) {
        *output++ = static_cast<char>(value);
        return;
    }
    const int continuation = value <= 0x7FF ? 1 : value <= 0xFFFF ? 2 : 3;
    const unsigned prefix[] = {0, 0xC0, 0xE0, 0xF0};
    *output++ = static_cast<char>(prefix[continuation] | (value >> (6 * continuation)));
    for (int shift = 6 * (continuation - 1); shift >= 0; shift -= 6) {
        *output++ = static_cast<char>(0x80 | ((value >> shift) & 0x3F));
    }
}

void read_string(const char*& cursor, char*& output) {
    if (*cursor++ != '"') throw Error{"Expected a string in manifest"};
    while (*cursor && *cursor != '"') {
        if (*cursor == '\\') {
            ++cursor;
            append_utf8(output, read_escape(cursor));
        } else {
            *output++ = *cursor++;
        }
    }
    if (*cursor++ != '"') throw Error{"Unterminated string in manifest"};
    *output++ = '\0';
}

void remember(Document& document, const char* key, char* value) {
    if (std::strcmp(key, "file") == 0) document.filename = value;
    if (std::strcmp(key, "title") == 0) document.title = value;
    if (std::strcmp(key, "url") == 0) document.url = value;
}

void validate(const Document& document) {
    if (!document.filename || !document.title || !document.url ||
        std::strchr(document.filename, '/') || std::strchr(document.filename, '\\') ||
        std::strcmp(document.filename, "..") == 0 || std::strcmp(document.filename, ".") == 0) {
        throw Error{"Manifest needs file, title and URL"};
    }
}

}

Document read_document(const char* cursor, char* strings) {
    Document document;
    skip_blank(cursor);
    if (*cursor++ != '{') throw Error{"Expected a manifest object"};
    while (true) {
        skip_blank(cursor);
        if (*cursor == '}') break;
        char* key = strings;
        read_string(cursor, strings);
        skip_blank(cursor);
        if (*cursor++ != ':') throw Error{"Expected a manifest field value"};
        skip_blank(cursor);
        if (*cursor == '"') {
            char* value = strings;
            read_string(cursor, strings);
            remember(document, key, value);
        } else {
            while (*cursor && *cursor != ',' && *cursor != '}') ++cursor;
        }
        skip_blank(cursor);
        if (*cursor == '}') break;
        if (*cursor++ != ',') throw Error{"Expected a comma in manifest"};
    }
    validate(document);
    return document;
}
