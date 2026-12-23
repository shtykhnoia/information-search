#pragma once

#include "io.h"

void escape_html(const char* text, FILE* out);
void encode_url(const char* text, FILE* out);
void read_form_field(const char* query_string, const char* name, char* output, std::size_t capacity);
