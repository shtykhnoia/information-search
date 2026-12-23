#include "search.h"

#include <cstdlib>
#include <cstring>

int run_cli(const char* directory, bool ranked);
int run_web();

int main(int argc, char** argv) {
    if (std::getenv("GATEWAY_INTERFACE")) return run_web();
    const bool ranked = argc == 3 && std::strcmp(argv[2], "--ranked") == 0;
    if (argc != 2 && !ranked) {
        std::fputs("Usage: boolean_search <index directory> [--ranked] < queries.txt\n", stderr);
        return 1;
    }
    return run_cli(argv[1], ranked);
}
