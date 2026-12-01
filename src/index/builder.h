#pragma once

#include <cstddef>

enum class PostingFormat { Documents, Positions, Compressed };

void build_index(const char* corpus, const char* output, std::size_t buffer_bytes,
                 bool stemming = false, PostingFormat format = PostingFormat::Documents);
