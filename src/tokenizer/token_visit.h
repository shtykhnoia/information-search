#pragma once

#include <cstddef>

bool visit_tokens(const char* text, std::size_t size, void (*visit)(const char*, void*), void* context);
