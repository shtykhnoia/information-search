#include "search.h"

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fputs("Usage: measure_postings <index directory>\n", stderr);
        return 1;
    }
    try {
        SearchIndex index(argv[1]);
        ListStats groups[3];
        index.measure_lists(groups);
        const char* labels[] = {"1-10", "11-1000", "1001+"};
        std::puts("df\tterms\tdocuments\tpositions\tbytes\tseconds");
        for (int i = 0; i < 3; ++i) {
            const auto& group = groups[i];
            std::printf("%s\t%llu\t%llu\t%llu\t%llu\t%.3f\n", labels[i],
                        static_cast<unsigned long long>(group.terms),
                        static_cast<unsigned long long>(group.documents),
                        static_cast<unsigned long long>(group.positions),
                        static_cast<unsigned long long>(group.bytes), group.seconds);
        }
    } catch (const SearchError& error) {
        std::fprintf(stderr, "%s\n", error.message);
        return 1;
    }
    return 0;
}
