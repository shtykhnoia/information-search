#include "frequency_table.h"

#include <cstdlib>
#include <cstring>

static std::uint64_t hash_token(const char* token) {
    constexpr std::uint64_t fnv_offset = 14695981039346656037ULL;
    constexpr std::uint64_t fnv_prime = 1099511628211ULL;

    std::uint64_t hash = fnv_offset;
    for (size_t i = 0; token[i] != '\0'; ++i) {
        const auto byte = static_cast<unsigned char>(token[i]);
        hash = (hash ^ byte) * fnv_prime;
    }
    return hash;
}

FrequencyTable::~FrequencyTable() {
    for (size_t i = 0; i < capacity; ++i) {
        std::free(entries[i].text);
    }
    std::free(entries);
}

bool FrequencyTable::add(const char* text) {
    if (size >= capacity / 2 && !grow()) {
        return false;
    }
    const auto hash = hash_token(text);
    auto& entry = locate(entries, capacity, hash, text);
    if (entry.text) {
        ++entry.count;
    } else {
        char* copy = strdup(text);
        if (!copy) {
            return false;
        }
        entry = {copy, 1, hash};
        ++size;
    }
    return true;
}

bool FrequencyTable::print(FILE* output) const {
    if (!size) {
        return false;
    }
    auto* ranked = static_cast<const Term**>(std::malloc(size * sizeof(const Term*)));
    if (!ranked) {
        return false;
    }
    size_t count = 0;
    for (size_t i = 0; i < capacity; ++i) {
        if (entries[i].text) {
            ranked[count++] = &entries[i];
        }
    }
    std::qsort(ranked, size, sizeof(*ranked), compare);
    std::fputs("rank\ttoken\tcount\tzipf\n", output);
    const double highest_frequency = ranked[0]->count;
    for (size_t i = 0; i < size; ++i) {
        const size_t rank = i + 1;
        const Term& term = *ranked[i];
        const double expected = highest_frequency / rank;
        std::fprintf(output, "%zu\t%s\t%llu\t%.10g\n", rank, term.text, term.count, expected);
    }
    std::free(ranked);
    return !std::ferror(output) && std::fflush(output) == 0;
}

Term& FrequencyTable::locate(Term* table, size_t capacity, std::uint64_t hash, const char* text) {
    size_t slot = hash % capacity;
    while (table[slot].text &&
           (table[slot].hash != hash || std::strcmp(table[slot].text, text) != 0)) {
        slot = (slot + 1) % capacity;
    }
    return table[slot];
}

bool FrequencyTable::grow() {
    if (capacity > SIZE_MAX / sizeof(Term) / 2) {
        return false;
    }
    const size_t next = capacity ? capacity * 2 : 1024;
    auto* table = static_cast<Term*>(std::calloc(next, sizeof(Term)));
    if (!table) {
        return false;
    }
    for (size_t i = 0; i < capacity; ++i) {
        const auto& entry = entries[i];
        if (entry.text) {
            locate(table, next, entry.hash, entry.text) = entry;
        }
    }
    std::free(entries);
    entries = table;
    capacity = next;
    return true;
}

int FrequencyTable::compare(const void* a, const void* b) {
    const auto* left = *static_cast<const Term* const*>(a);
    const auto* right = *static_cast<const Term* const*>(b);
    if (left->count != right->count) {
        return left->count > right->count ? -1 : 1;
    }
    return std::strcmp(left->text, right->text);
}
