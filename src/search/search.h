#pragma once

#include "format.h"

struct ListStats {
    std::uint64_t terms = 0;
    std::uint64_t documents = 0;
    std::uint64_t positions = 0;
    std::uint64_t bytes = 0;
    double seconds = 0;
};

struct RankedHit {
    std::uint32_t document;
    double score;
};

struct Article {
    char* title = nullptr;
    char* url = nullptr;

    Article() = default;
    Article(const Article&) = delete;
    Article& operator=(const Article&) = delete;
    ~Article();

    void set(char* new_title, char* new_url);
};

class SearchIndex {
public:
    explicit SearchIndex(const char* directory);
    SearchIndex(const SearchIndex&) = delete;
    SearchIndex& operator=(const SearchIndex&) = delete;

    void search(const char* query, bool (*match)(std::uint32_t document, void* context),
                void* context) const;
    std::size_t rank(const char* query, RankedHit* hits, std::size_t capacity) const;
    void read_article(std::uint32_t id, Article& article) const;
    void measure_lists(ListStats (&groups)[3]) const;
    std::uint32_t size() const {
        return document_count;
    }

private:
    File terms;
    File term_offsets;
    File postings;
    File forward_index;
    File forward_offsets;
    std::uint32_t document_count = 0;
    std::uint64_t term_count = 0;
    IndexVersion version;
};
