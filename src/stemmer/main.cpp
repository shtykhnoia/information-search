#include "io.h"
#include "stemmer.h"

#include <cstdio>

namespace {

int fail(const char* message) {
    std::fputs(message, stderr);
    return 1;
}

}

int main() {
    Line line;
    try {
        while (line.read(stdin)) {
            if (line.has_embedded_nul()) return fail("Unexpected NUL in token\n");
            stem(line.text);
            if (std::puts(line.text) == EOF) return fail("Cannot write output\n");
        }
    } catch (const Error& error) {
        return fail(error.message);
    }
    return std::fflush(stdout) == 0 ? 0 : 1;
}
