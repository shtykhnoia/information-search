#pragma once

struct Error { const char* message; };

struct Document {
    char* filename = nullptr;
    char* title = nullptr;
    char* url = nullptr;
};

Document read_document(const char* cursor, char* strings);
