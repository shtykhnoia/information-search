#include "stemmer.h"
#include <gtest/gtest.h>

#include <cstdio>

void expect_stem(const char* input, const char* expected) {
    char word[64];
    ASSERT_LT(std::snprintf(word, sizeof(word), "%s", input), static_cast<int>(sizeof(word)));
    stem(word);
    EXPECT_STREQ(word, expected) << "Input: " << input;
}

TEST(Stemmer, NounForms) {
    expect_stem("фильм", "фильм");
    expect_stem("фильмы", "фильм");
    expect_stem("фильмов", "фильм");
    expect_stem("фильмами", "фильм");
}

TEST(Stemmer, AdjectiveForms) {
    expect_stem("главный", "главн");
    expect_stem("главного", "главн");
    expect_stem("главному", "главн");
}

TEST(Stemmer, PreservesYo) {
    expect_stem("актёрами", "актёр");
}

TEST(Stemmer, StemLength) {
    expect_stem("мир", "мир");
    expect_stem("льда", "льда");
    expect_stem("мгла", "мгла");
}

TEST(Stemmer, MixedTokens) {
    expect_stem("neo", "neo");
    expect_stem("1999", "1999");
    expect_stem("3d", "3d");
    expect_stem("4фильма", "4фильма");
}
