#include "html.h"
#include "search.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

constexpr std::size_t page_size = 50;

struct Page {
    SearchIndex& index;
    std::size_t skip = 0;
    std::size_t skipped = 0;
    std::size_t shown = 0;
    bool has_next = false;
};

bool is_safe_link(const char* url) {
    return std::strncmp(url, "https://", 8) == 0 || std::strncmp(url, "http://", 7) == 0;
}

void print_hit(SearchIndex& index, std::uint32_t id) {
    Article article;
    index.read_article(id, article);
    const char* title = *article.title ? article.title : article.url;
    const bool linked = is_safe_link(article.url);
    std::fputs("<li>", stdout);
    if (linked) {
        std::fputs("<a href=\"", stdout);
        escape_html(article.url, stdout);
        std::fputs("\">", stdout);
    }
    escape_html(title, stdout);
    if (linked) std::fputs("</a>", stdout);
    std::fputs("</li>\n", stdout);
}

bool page_hit(std::uint32_t id, void* context) {
    Page& page = *static_cast<Page*>(context);
    if (page.skipped < page.skip) {
        ++page.skipped;
        return true;
    }
    if (page.shown == page_size) {
        page.has_next = true;
        return false;
    }
    print_hit(page.index, id);
    ++page.shown;
    return true;
}

void print_ranked_page(SearchIndex& index, const char* query, std::size_t first, Page& page) {
    const std::size_t limit = first + page_size;
    const std::size_t capacity = limit < index.size() ? limit : index.size();
    Memory memory(capacity * sizeof(RankedHit));
    RankedHit* hits = memory.as<RankedHit>();
    const std::size_t found = index.rank(query, hits, capacity);
    for (std::size_t i = first; i < found && i < limit; ++i) {
        print_hit(index, hits[i].document);
        ++page.shown;
    }
    page.has_next = found > limit;
}

void print_form(const char* query, bool ranked) {
    std::fputs("Content-Type: text/html; charset=UTF-8\r\n\r\n"
               "<!doctype html><html lang=\"ru\"><meta charset=\"utf-8\">"
               "<title>Поиск по фильмам</title><h1>Поиск по фильмам</h1>"
               "<form method=\"get\"><label>Запрос <input name=\"q\" value=\"",
               stdout);
    escape_html(query, stdout);
    std::fputs("\"></label> <label><input type=\"checkbox\" name=\"mode\" value=\"ranked\"", stdout);
    if (ranked) std::fputs(" checked", stdout);
    std::fputs(">TF-IDF</label> <button>Найти</button></form>\n", stdout);
}

void print_next_link(const char* query, bool ranked, unsigned long next_page) {
    std::fputs("<p><a href=\"?q=", stdout);
    encode_url(query, stdout);
    if (ranked) std::fputs("&amp;mode=ranked", stdout);
    std::printf("&amp;page=%lu\">Следующие 50 результатов</a></p>\n", next_page);
}

unsigned long read_page_number(const char* page_text) {
    char* end;
    const unsigned long page = std::strtoul(page_text, &end, 10);
    if (*end || page > UINT32_MAX / page_size) throw Error{"Invalid page"};
    return page;
}

struct Request {
    char query[8192] = {};
    char failure[sizeof(Error::message)] = {};
    bool ranked = false;
    unsigned long page = 0;
};

Request read_request() {
    Request request;
    char page_text[16];
    char mode[16];
    const char* parameters = std::getenv("QUERY_STRING");
    const char* fields = parameters ? parameters : "";
    try {
        read_form_field(fields, "q", request.query, sizeof(request.query));
        read_form_field(fields, "page", page_text, sizeof(page_text));
        read_form_field(fields, "mode", mode, sizeof(mode));
        request.ranked = std::strcmp(mode, "ranked") == 0;
        request.page = read_page_number(page_text);
    } catch (const Error& error) {
        request.query[0] = '\0';
        std::snprintf(request.failure, sizeof(request.failure), "%s", error.message);
    }
    return request;
}

}

int run_web() {
    Request request = read_request();
    print_form(request.query, request.ranked);
    if (*request.query && !*request.failure) {
        try {
            const char* directory = std::getenv("SEARCH_INDEX");
            SearchIndex index(directory ? directory : "../index");
            Page page{index};
            page.skip = request.page * page_size;
            std::fputs("<ol>\n", stdout);
            if (request.ranked) print_ranked_page(index, request.query, page.skip, page);
            else index.search(request.query, page_hit, &page);
            std::fputs("</ol>\n", stdout);
            if (page.shown == 0) std::fputs("<p>Нет результатов.</p>\n", stdout);
            if (page.has_next) print_next_link(request.query, request.ranked, request.page + 1);
        } catch (const Error& error) {
            std::fputs("</ol>\n", stdout);
            std::snprintf(request.failure, sizeof(request.failure), "%s", error.message);
        }
    }
    if (*request.failure) {
        std::fputs("<p>", stdout);
        escape_html(request.failure, stdout);
        std::fputs("</p>\n", stdout);
    }
    std::fputs("</html>\n", stdout);
    return 0;
}
