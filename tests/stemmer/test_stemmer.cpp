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

TEST(Stemmer, VerbForms) {
    expect_stem("играл", "играл");
    expect_stem("играла", "играл");
    expect_stem("играли", "играл");
}

TEST(Stemmer, FormsOfTheSameNounShareStem) {
    expect_stem("учитель", "учител");
    expect_stem("учителя", "учител");
    expect_stem("учителей", "учител");
    expect_stem("учителям", "учител");
}

TEST(Stemmer, NounFormsAfterVowel) {
    expect_stem("героя", "геро");
    expect_stem("герою", "геро");
    expect_stem("героям", "геро");
    expect_stem("героями", "геро");
    expect_stem("героях", "геро");
}

TEST(Stemmer, ArticleForms) {
    expect_stem("статья", "стать");
    expect_stem("статьи", "стать");
    expect_stem("статью", "стать");
}

TEST(Stemmer, ParticipleForms) {
    expect_stem("снятый", "снят");
    expect_stem("снятого", "снят");
    expect_stem("снятые", "снят");
}

TEST(Stemmer, CutsOnlyOneEnding) {
    expect_stem("воробьев", "воробь");
    expect_stem("здания", "здани");
    expect_stem("семья", "семь");
}

TEST(Stemmer, LongestMatchingEndingWins) {
    expect_stem("линиями", "лин");
    expect_stem("зданиями", "здан");
    expect_stem("полями", "пол");
}

TEST(Stemmer, ShortStemKeepsEnding) {
    expect_stem("дня", "дня");
    expect_stem("два", "два");
    expect_stem("чая", "чая");
    expect_stem("дно", "дно");
}

TEST(Stemmer, ShortWordsStayWhole) {
    expect_stem("", "");
    expect_stem("я", "я");
    expect_stem("и", "и");
    expect_stem("в", "в");
    expect_stem("на", "на");
    expect_stem("но", "но");
}

TEST(Stemmer, SoftSignIsAnEnding) {
    expect_stem("ночь", "ноч");
    expect_stem("мышь", "мыш");
    expect_stem("тень", "тен");
}

TEST(Stemmer, WordsWithoutEndingStay) {
    expect_stem("стол", "стол");
    expect_stem("дом", "дом");
    expect_stem("слон", "слон");
}

TEST(Stemmer, YoIsAVowelAndALetter) {
    expect_stem("щёки", "щёк");
    expect_stem("мёд", "мёд");
    expect_stem("всё", "всё");
    expect_stem("ёжик", "ёжик");
}

TEST(Stemmer, EndingNotInListStays) {
    expect_stem("прекрасным", "прекрасным");
    expect_stem("главным", "главным");
}

TEST(Stemmer, UppercaseIsLeftAlone) {
    expect_stem("Фильмы", "Фильмы");
    expect_stem("ФИЛЬМЫ", "ФИЛЬМЫ");
    expect_stem("Ёж", "Ёж");
}

TEST(Stemmer, MixedScriptWordsAreLeftAlone) {
    expect_stem("1фильм", "1фильм");
    expect_stem("фильм2", "фильм2");
    expect_stem("filmы", "filmы");
}

TEST(Stemmer, SecondPassChangesNothing) {
    char word[64] = "учителей";
    char once[64];
    stem(word);
    std::snprintf(once, sizeof(once), "%s", word);
    stem(word);
    EXPECT_STREQ(word, once);
}
