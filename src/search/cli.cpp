#include "search.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace {

constexpr std::size_t ranked_limit = 50;

bool print_hit(std::uint32_t id, void* context) {
    auto& index = *static_cast<SearchIndex*>(context);
    Article article;
    index.read_article(id, article);
    std::printf("%u\t%s\t%s\n", id, article.title, article.url);
    return true;
}

void print_ranked(SearchIndex& index, const char* query) {
    RankedHit hits[ranked_limit];
    const std::size_t found = index.rank(query, hits, ranked_limit);
    for (std::size_t i = 0; i < found && i < ranked_limit; ++i) {
        Article article;
        index.read_article(hits[i].document, article);
        std::printf("%u\t%.6f\t%s\t%s\n", hits[i].document, hits[i].score, article.title, article.url);
    }
}

}

int run_cli(const char* directory, bool ranked) {
    try {
        SearchIndex index(directory);
        Line query;
        bool ok = true;
        while (query.read(stdin)) {
            if (query.length == 0) continue;
            std::printf("Query: %s\n", query.text);
            try {
                if (ranked) print_ranked(index, query.text);
                else index.search(query.text, print_hit, &index);
            } catch (const Error& error) {
                std::fprintf(stderr, "%s: %s\n", query.text, error.message);
                ok = false;
            }
            std::putchar('\n');
        }
        return ok && std::fflush(stdout) == 0 ? 0 : 1;
    } catch (const Error& error) {
        std::fprintf(stderr, "%s\n", error.message);
        return 1;
    }
}
