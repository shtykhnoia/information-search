#pragma once

#include "io.h"

#include <cstdint>
#include <cstring>

enum class PostingFormat : std::uint8_t { Documents, Positions, Compressed };

struct IndexVersion {
    bool stemming = false;
    PostingFormat format = PostingFormat::Documents;
};

constexpr char index_file[] = "index.bin";
constexpr char documents_file[] = "documents.bin";
constexpr char document_offsets_file[] = "document_offsets.bin";
constexpr char terms_file[] = "terms.bin";
constexpr char term_offsets_file[] = "term_offsets.bin";
constexpr char postings_file[] = "postings.bin";

inline char metadata_digit(IndexVersion version) {
    switch (version.format) {
    case PostingFormat::Documents:
        return version.stemming ? '2' : '1';
    case PostingFormat::Positions:
        return version.stemming ? '4' : '3';
    case PostingFormat::Compressed:
        return version.stemming ? '6' : '5';
    }
    return '0';
}

inline bool parse_metadata_digit(char digit, IndexVersion& version) {
    static const PostingFormat formats[] = {PostingFormat::Documents, PostingFormat::Positions,
                                            PostingFormat::Compressed};
    if (digit < '1' || digit > '6') return false;
    const int index = digit - '1';
    version.format = formats[index / 2];
    version.stemming = index % 2 == 1;
    return true;
}

inline char postings_digit(PostingFormat format) {
    return static_cast<char>('1' + static_cast<int>(format));
}

inline void encode_number(unsigned char* bytes, std::uint64_t value, unsigned width) {
    for (unsigned i = 0; i < width; ++i) {
        bytes[i] = static_cast<unsigned char>(value);
        value >>= 8;
    }
}

inline std::uint64_t decode_number(const unsigned char* bytes, unsigned width) {
    std::uint64_t value = 0;
    for (unsigned i = 0; i < width; ++i) {
        value |= static_cast<std::uint64_t>(bytes[i]) << (8 * i);
    }
    return value;
}

inline void write_number(FILE* file, std::uint64_t value, unsigned width) {
    unsigned char bytes[8];
    encode_number(bytes, value, width);
    write_bytes(file, bytes, width);
}

inline void write_string(FILE* file, const char* text) {
    const std::size_t length = std::strlen(text);
    if (length > UINT32_MAX) throw Error{"Index string is too long"};
    write_number(file, length, 4);
    write_bytes(file, text, length);
}

inline void write_signature(FILE* file, const char* prefix, char digit) {
    const char signature[] = {prefix[0], prefix[1], prefix[2], digit};
    write_bytes(file, signature, 4);
}

inline std::uint64_t read_number(FILE* file, unsigned width) {
    unsigned char bytes[8];
    read_bytes(file, bytes, width);
    return decode_number(bytes, width);
}

inline char* read_string(FILE* file) {
    const auto length = static_cast<std::size_t>(read_number(file, 4));
    auto* text = static_cast<char*>(std::malloc(length + 1));
    if (!text) throw Error{"Cannot allocate index string"};
    read_bytes(file, text, length);
    text[length] = '\0';
    return text;
}

inline char read_signature(FILE* file, const char* prefix) {
    char signature[4];
    read_bytes(file, signature, sizeof(signature));
    if (std::memcmp(signature, prefix, 3) != 0) throw Error{"Unsupported index format"};
    return signature[3];
}

inline void write_coordinate(FILE* file, std::uint32_t value, PostingFormat format) {
    if (format != PostingFormat::Compressed) {
        write_number(file, value, 4);
        return;
    }
    while (value >= 128) {
        const auto group = static_cast<unsigned char>((value & 127) | 128);
        write_bytes(file, &group, 1);
        value >>= 7;
    }
    const auto last = static_cast<unsigned char>(value);
    write_bytes(file, &last, 1);
}

inline std::uint32_t read_coordinate(FILE* file, PostingFormat format) {
    if (format != PostingFormat::Compressed) return static_cast<std::uint32_t>(read_number(file, 4));
    std::uint32_t value = 0;
    for (unsigned shift = 0; shift <= 28; shift += 7) {
        unsigned char byte = 0;
        read_bytes(file, &byte, 1);
        if (shift == 28 && byte > 15) throw Error{"Invalid compressed value"};
        value |= static_cast<std::uint32_t>(byte & 127) << shift;
        if (byte < 128) return value;
    }
    throw Error{"Invalid compressed value"};
}
