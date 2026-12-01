#include "stemmer.h"

#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <sys/types.h>

int main() {
    char* line = nullptr;
    size_t capacity = 0;
    ssize_t length;
    bool ok = true;
    while ((length = getline(&line, &capacity, stdin)) >= 0) {
        while (length > 0 && (line[length - 1] == '\n' || line[length - 1] == '\r')) {
            line[--length] = '\0';
        }
        if (std::memchr(line, '\0', length)) {
            std::fputs("Unexpected NUL in token\n", stderr);
            ok = false;
            break;
        }
        stem(line);
        if (std::puts(line) == EOF) {
            ok = false;
            break;
        }
    }
    std::free(line);
    return ok && std::feof(stdin) && !std::ferror(stdin) && std::fflush(stdout) == 0 ? 0 : 1;
}
