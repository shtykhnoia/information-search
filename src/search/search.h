#pragma once

#include <cstdint>
#include <cstdio>

struct SearchError { const char* message; };

struct ListStats {
    uint64_t terms = 0;
    uint64_t documents = 0;
    uint64_t positions = 0;
    uint64_t bytes = 0;
    double seconds = 0;
};

struct RankedHit {
    uint32_t document;
    double score;
};

struct Article {
    char* title = nullptr;
    char* url = nullptr;

    Article() = default;
    Article(const Article&) = delete;
    Article& operator=(const Article&) = delete;
    ~Article();
};

class SearchIndex {
public:
    explicit SearchIndex(const char* directory);
    SearchIndex(const SearchIndex&) = delete;
    SearchIndex& operator=(const SearchIndex&) = delete;
    ~SearchIndex();

    void search(const char* query, bool (*match)(uint32_t id, void* context), void* context);
    size_t rank(const char* query, RankedHit* hits, size_t capacity);
    uint32_t size() const { return document_count; }
    void read_article(uint32_t id, Article& article);
    void measure_lists(ListStats (&groups)[3]);

private:
    void close_files();
    FILE* terms = nullptr;
    FILE* term_offsets = nullptr;
    FILE* postings = nullptr;
    FILE* documents = nullptr;
    FILE* document_offsets = nullptr;
    uint32_t document_count = 0;
    uint64_t term_count = 0;
    bool stemming = false;
    int posting_format = 1;
};
