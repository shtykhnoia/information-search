#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>

struct Term {
    char* text;
    unsigned long long count;
    std::uint64_t hash;
};

class FrequencyTable {
public:
    FrequencyTable() = default;
    FrequencyTable(const FrequencyTable&) = delete;
    FrequencyTable& operator=(const FrequencyTable&) = delete;

    ~FrequencyTable();
    bool add(const char* text);
    bool print(FILE* output) const;

private:
    static Term& locate(Term* table, size_t capacity, std::uint64_t hash, const char* text);

    bool grow();

    static int compare(const void* a, const void* b);

    Term* entries = nullptr;
    size_t capacity = 0;
    size_t size = 0;
};
