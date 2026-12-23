#pragma once

#include "format.h"

struct IndexStats {
    std::uint32_t documents = 0;
    std::uint64_t tokens = 0;
    std::uint64_t terms = 0;
    std::uint64_t pairs = 0;
    double mean_term_length = 0;
    double seconds = 0;
};

IndexStats build_index(const char* corpus, const char* output, std::size_t buffer_bytes,
                       IndexVersion version = {});
