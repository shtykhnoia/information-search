#pragma once

#include "io.h"

struct Document {
    char* filename = nullptr;
    char* title = nullptr;
    char* url = nullptr;
};

Document read_document(const char* line, char* strings);
