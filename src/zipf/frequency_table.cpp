#include "frequency_table.h"

#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace {

std::uint64_t hash_token(const char* token) {
    constexpr std::uint64_t fnv_offset = 14695981039346656037ULL;
    constexpr std::uint64_t fnv_prime = 1099511628211ULL;

    std::uint64_t hash = fnv_offset;
    for (std::size_t i = 0; token[i] != '\0'; ++i) {
        const auto byte = static_cast<unsigned char>(token[i]);
        hash = (hash ^ byte) * fnv_prime;
    }
    return hash;
}

}

FrequencyTable::~FrequencyTable() {
    for (std::size_t i = 0; i < capacity; ++i) {
        std::free(entries[i].text);
    }
    std::free(entries);
}

bool FrequencyTable::add(const char* text) {
    if (count >= capacity / 2 && !grow()) {
        return false;
    }
    const auto hash = hash_token(text);
    Term& entry = locate(entries, capacity, hash, text);
    if (entry.text) {
        ++entry.count;
        return true;
    }
    char* copy = strdup(text);
    if (!copy) {
        return false;
    }
    entry = {copy, 1, hash};
    ++count;
    return true;
}

bool FrequencyTable::print(FILE* output) const {
    if (!count) {
        return false;
    }
    auto* ranked = static_cast<const Term**>(std::malloc(count * sizeof(const Term*)));
    if (!ranked) {
        return false;
    }
    std::size_t listed = 0;
    for (std::size_t i = 0; i < capacity; ++i) {
        if (entries[i].text) ranked[listed++] = &entries[i];
    }
    std::qsort(ranked, count, sizeof(*ranked), compare);
    std::fputs("rank\ttoken\tcount\tzipf\n", output);
    const double highest_frequency = static_cast<double>(ranked[0]->count);
    for (std::size_t i = 0; i < count; ++i) {
        const Term& term = *ranked[i];
        const double expected = highest_frequency / (i + 1);
        std::fprintf(output, "%zu\t%s\t%llu\t%.10g\n", i + 1, term.text,
                     static_cast<unsigned long long>(term.count), expected);
    }
    std::free(ranked);
    return !std::ferror(output) && std::fflush(output) == 0;
}

Term& FrequencyTable::locate(Term* table, std::size_t capacity, std::uint64_t hash, const char* text) {
    std::size_t slot = hash % capacity;
    while (table[slot].text && (table[slot].hash != hash || std::strcmp(table[slot].text, text) != 0)) {
        slot = (slot + 1) % capacity;
    }
    return table[slot];
}

bool FrequencyTable::grow() {
    if (capacity > SIZE_MAX / sizeof(Term) / 2) {
        return false;
    }
    const std::size_t next = capacity ? capacity * 2 : 1024;
    auto* table = static_cast<Term*>(std::calloc(next, sizeof(Term)));
    if (!table) {
        return false;
    }
    for (std::size_t i = 0; i < capacity; ++i) {
        const Term& entry = entries[i];
        if (entry.text) locate(table, next, entry.hash, entry.text) = entry;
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
