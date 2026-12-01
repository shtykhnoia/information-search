#include "search.h"

#include <cstdlib>
#include <cstring>

void print_html(const char* text) {
    for (; *text; ++text) {
        switch (*text) {
        case '&': std::fputs("&amp;", stdout); break;
        case '<': std::fputs("&lt;", stdout); break;
        case '>': std::fputs("&gt;", stdout); break;
        case '"': std::fputs("&quot;", stdout); break;
        default: std::putchar(static_cast<unsigned char>(*text));
        }
    }
}

void print_encoded(const char* text) {
    for (; *text; ++text) {
        const auto byte = static_cast<unsigned char>(*text);
        if ((byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') ||
            (byte >= '0' && byte <= '9')) {
            std::putchar(byte);
        } else {
            std::printf("%%%02X", static_cast<unsigned>(byte));
        }
    }
}

int hex_digit(char ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    return -1;
}

void form_field(const char* parameters, const char* name, char* output, size_t capacity) {
    const size_t name_length = std::strlen(name);
    output[0] = '\0';
    while (*parameters) {
        const char* end = std::strchr(parameters, '&');
        if (!end) end = parameters + std::strlen(parameters);
        if (static_cast<size_t>(end - parameters) > name_length &&
            std::strncmp(parameters, name, name_length) == 0 && parameters[name_length] == '=') {
            size_t size = 0;
            for (const char* value = parameters + name_length + 1; value < end; ++value) {
                if (size + 1 == capacity) throw SearchError{"Parameter is too long"};
                if (*value == '%') {
                    if (end - value < 3) throw SearchError{"Invalid URL encoding"};
                    const int high = hex_digit(value[1]);
                    const int low = hex_digit(value[2]);
                    if (high < 0 || low < 0 || (high == 0 && low == 0)) {
                        throw SearchError{"Invalid URL encoding"};
                    }
                    output[size++] = static_cast<char>(16 * high + low);
                    value += 2;
                } else {
                    output[size++] = *value == '+' ? ' ' : *value;
                }
            }
            output[size] = '\0';
            return;
        }
        parameters = *end ? end + 1 : end;
    }
}

struct Page {
    SearchIndex& index;
    unsigned long skip;
    unsigned shown = 0;
    bool has_next = false;
};

bool html_match(uint32_t id, void* context) {
    auto& page = *static_cast<Page*>(context);
    if (page.skip) {
        --page.skip;
        return true;
    }
    if (page.shown == 50) {
        page.has_next = true;
        return false;
    }
    Article article;
    page.index.read_article(id, article);
    const char* title = *article.title ? article.title : article.url;
    std::fputs("<li>", stdout);
    const bool safe_url = std::strncmp(article.url, "https://", 8) == 0 ||
                          std::strncmp(article.url, "http://", 7) == 0;
    if (safe_url) {
        std::fputs("<a href=\"", stdout);
        print_html(article.url);
        std::fputs("\">", stdout);
    }
    print_html(title);
    if (safe_url) std::fputs("</a>", stdout);
    std::puts("</li>");
    ++page.shown;
    return true;
}

void ranked_page(const char* query, Page& page) {
    const size_t first = page.skip;
    const size_t requested = first + 50;
    const size_t capacity = requested < page.index.size() ? requested : page.index.size();
    auto* hits = static_cast<RankedHit*>(std::malloc(capacity * sizeof(RankedHit)));
    if (!hits && capacity) throw SearchError{"Cannot allocate ranked results"};
    try {
        const size_t found = page.index.rank(query, hits, capacity);
        const size_t end = found < capacity ? found : capacity;
        page.skip = 0;
        for (size_t i = first; i < end; ++i) html_match(hits[i].document, &page);
        page.has_next = found > requested;
    } catch (...) {
        std::free(hits);
        throw;
    }
    std::free(hits);
}

int run_web() {
    char query[8192]{};
    char page_text[16];
    char mode[16];
    bool ranked = false;
    unsigned long page_number = 0;
    const char* parameters = std::getenv("QUERY_STRING");
    const char* failure = nullptr;
    try {
        form_field(parameters ? parameters : "", "q", query, sizeof(query));
        form_field(parameters ? parameters : "", "page", page_text, sizeof(page_text));
        form_field(parameters ? parameters : "", "mode", mode, sizeof(mode));
        ranked = std::strcmp(mode, "ranked") == 0;
        char* end;
        page_number = std::strtoul(page_text, &end, 10);
        if (*end || page_number > UINT32_MAX / 50) throw SearchError{"Invalid page"};
    } catch (const SearchError& error) {
        query[0] = '\0';
        failure = error.message;
    }

    std::puts("Content-Type: text/html; charset=UTF-8\r\n\r\n"
              "<!doctype html><html lang=\"ru\"><meta charset=\"utf-8\">"
              "<title>Поиск по фильмам</title><h1>Поиск по фильмам</h1>"
              "<form method=\"get\"><label>Запрос <input name=\"q\" value=\"");
    print_html(query);
    std::fputs("\"></label> <label><input type=\"checkbox\" name=\"mode\" value=\"ranked\"", stdout);
    if (ranked) std::fputs(" checked", stdout);
    std::puts(">TF-IDF</label> <button>Найти</button></form>");
    if (*query && !failure) {
        try {
            const char* directory = std::getenv("SEARCH_INDEX");
            SearchIndex index(directory ? directory : "../index");
            Page page{index, page_number * 50};
            std::puts("<ol>");
            try {
                if (ranked) ranked_page(query, page);
                else index.search(query, html_match, &page);
            } catch (...) {
                std::puts("</ol>");
                throw;
            }
            std::puts("</ol>");
            if (!page.shown) std::puts("<p>Нет результатов.</p>");
            if (page.has_next) {
                std::fputs("<p><a href=\"?q=", stdout);
                print_encoded(query);
                if (ranked) std::fputs("&amp;mode=ranked", stdout);
                std::printf("&amp;page=%lu\">Следующие 50 результатов</a></p>\n", page_number + 1);
            }
        } catch (const SearchError& error) {
            failure = error.message;
        }
    }
    if (failure) {
        std::fputs("<p>", stdout);
        print_html(failure);
        std::puts("</p>");
    }
    std::puts("</html>");
    return 0;
}

bool print_match(uint32_t id, void* context) {
    auto& index = *static_cast<SearchIndex*>(context);
    Article article;
    index.read_article(id, article);
    std::printf("%u\t%s\t%s\n", id, article.title, article.url);
    return true;
}

int main(int argc, char** argv) {
    if (std::getenv("GATEWAY_INTERFACE")) return run_web();
    const bool ranked = argc == 3 && std::strcmp(argv[2], "--ranked") == 0;
    if (argc != 2 && !ranked) {
        std::fputs("Usage: boolean_search <index directory> [--ranked] < queries.txt\n", stderr);
        return 1;
    }

    try {
        SearchIndex index(argv[1]);
        char* query = nullptr;
        size_t capacity = 0;
        ssize_t length;
        bool ok = true;
        while ((length = getline(&query, &capacity, stdin)) >= 0) {
            while (length && (query[length - 1] == '\r' || query[length - 1] == '\n')) {
                query[--length] = '\0';
            }
            if (!length) continue;
            std::printf("Query: %s\n", query);
            try {
                if (ranked) {
                    RankedHit hits[50];
                    const size_t found = index.rank(query, hits, 50);
                    for (size_t i = 0; i < found && i < 50; ++i) {
                        Article article;
                        index.read_article(hits[i].document, article);
                        std::printf("%u\t%.6f\t%s\t%s\n", hits[i].document, hits[i].score,
                                    article.title, article.url);
                    }
                } else {
                    index.search(query, print_match, &index);
                }
            } catch (const SearchError& error) {
                std::fprintf(stderr, "%s: %s\n", query, error.message);
                ok = false;
            }
            std::putchar('\n');
        }
        std::free(query);
        return ok && std::feof(stdin) && std::fflush(stdout) == 0 ? 0 : 1;
    } catch (const SearchError& error) {
        std::fprintf(stderr, "%s\n", error.message);
        return 1;
    }
}
