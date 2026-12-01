#include "manifest.h"

#include <cstring>

namespace {

bool blank(char ch) {
    return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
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

void append_utf8(char*& output, unsigned value) {
    if (value <= 0x7F) {
        *output++ = value;
        return;
    }
    const int continuation = value <= 0x7FF ? 1 : value <= 0xFFFF ? 2 : 3;
    const unsigned prefix[] = {0, 0xC0, 0xE0, 0xF0};
    *output++ = prefix[continuation] | (value >> (6 * continuation));
    for (int shift = 6 * (continuation - 1); shift >= 0; shift -= 6) {
        *output++ = 0x80 | ((value >> shift) & 0x3F);
    }
}

void read_string(const char*& cursor, char* output) {
    if (*cursor++ != '"') {
        throw Error{"Expected a string in manifest"};
    }
    while (*cursor && *cursor != '"') {
        if (*cursor != '\\') {
            *output++ = *cursor++;
            continue;
        }
        ++cursor;
        switch (*cursor++) {
        case '"': *output++ = '"'; break;
        case '\\': *output++ = '\\'; break;
        case '/': *output++ = '/'; break;
        case 'b': *output++ = '\b'; break;
        case 'f': *output++ = '\f'; break;
        case 'n': *output++ = '\n'; break;
        case 'r': *output++ = '\r'; break;
        case 't': *output++ = '\t'; break;
        case 'u': {
            unsigned value = read_hex(cursor);
            if (value >= 0xD800 && value <= 0xDBFF) {
                if (*cursor++ != '\\' || *cursor++ != 'u') {
                    throw Error{"Incomplete Unicode surrogate pair"};
                }
                const unsigned low = read_hex(cursor);
                if (low < 0xDC00 || low > 0xDFFF) {
                    throw Error{"Invalid Unicode surrogate pair"};
                }
                value = 0x10000 + (value - 0xD800) * 1024 + low - 0xDC00;
            }
            if (!value || (value >= 0xDC00 && value <= 0xDFFF)) {
                throw Error{"Unsupported character in manifest"};
            }
            append_utf8(output, value);
            break;
        }
        default: throw Error{"Invalid escape in manifest"};
        }
    }
    if (*cursor++ != '"') {
        throw Error{"Unterminated string in manifest"};
    }
    *output = '\0';
}

}

Document read_document(const char* cursor, char* strings) {
    Document doc;
    while (blank(*cursor)) ++cursor;
    if (*cursor++ != '{') throw Error{"Expected a manifest object"};
    while (true) {
        while (blank(*cursor)) ++cursor;
        if (*cursor == '}') break;
        char* key = strings;
        read_string(cursor, key);
        strings += std::strlen(key) + 1;
        while (blank(*cursor)) ++cursor;
        if (*cursor++ != ':') throw Error{"Expected a manifest field value"};
        while (blank(*cursor)) ++cursor;
        if (*cursor == '"') {
            read_string(cursor, strings);
            if (std::strcmp(key, "file") == 0) doc.filename = strings;
            if (std::strcmp(key, "title") == 0) doc.title = strings;
            if (std::strcmp(key, "url") == 0) doc.url = strings;
            strings += std::strlen(strings) + 1;
        } else {
            while (*cursor && *cursor != ',' && *cursor != '}') ++cursor;
        }
        while (blank(*cursor)) ++cursor;
        if (*cursor == '}') break;
        if (*cursor++ != ',') throw Error{"Expected a comma in manifest"};
    }
    if (!doc.filename || !doc.title || !doc.url ||
        std::strchr(doc.filename, '/') || std::strchr(doc.filename, '\\') ||
        std::strcmp(doc.filename, "..") == 0 || std::strcmp(doc.filename, ".") == 0) {
        throw Error{"Manifest needs file, title and URL"};
    }
    return doc;
}
