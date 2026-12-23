#include "tokenizer.h"
#include "token_visit.h"
#include <gtest/gtest.h>

#include <stdexcept>
#include <string>
#include <vector>

TEST(Tokenizer, Lowercase) {
    const std::vector<std::string> expected{"ёжик", "в", "тумане", "the", "matrix"};
    EXPECT_EQ(tokenize("Ёжик в тумане / The Matrix"), expected);
}

TEST(Tokenizer, TitleWithPunctuation) {
    const std::vector<std::string> expected{"человек", "паук", "через", "вселенные", "3d"};
    EXPECT_EQ(tokenize("«Человек-паук: Через вселенные» (3D)"), expected);
}

TEST(Tokenizer, RepeatedWords) {
    const std::vector<std::string> expected{"кино", "о", "кино"};
    EXPECT_EQ(tokenize("Кино о кино"), expected);
}

TEST(Tokenizer, EmptyText) {
    EXPECT_TRUE(tokenize("").empty());
    EXPECT_TRUE(tokenize(" \n").empty());
}

TEST(Tokenizer, SeparatesWordsAcrossLines) {
    const std::vector<std::string> expected{"назад", "в", "будущее"};
    EXPECT_EQ(tokenize("Назад\r\nв\tбудущее"), expected);
}

TEST(Tokenizer, TitleWithYear) {
    const std::vector<std::string> expected{"матрица", "1999"};
    EXPECT_EQ(tokenize("Матрица (1999)"), expected);
}

TEST(Tokenizer, KeepsSingleLetterWords) {
    const std::vector<std::string> expected{"я", "и", "в", "у"};
    EXPECT_EQ(tokenize("Я и в у"), expected);
}

TEST(Tokenizer, SentenceKeepsWordOrder) {
    const std::vector<std::string> expected{"я", "его", "лепил", "из", "того", "что", "было"};
    EXPECT_EQ(tokenize("Я его лепил из того, что было."), expected);
}

TEST(Tokenizer, PunctuationOnlyGivesNoTokens) {
    EXPECT_TRUE(tokenize("...—?!»«").empty());
    EXPECT_TRUE(tokenize("\t \r\n").empty());
}

TEST(Tokenizer, PunctuationRunSplitsWords) {
    const std::vector<std::string> expected{"что", "где", "там"};
    EXPECT_EQ(tokenize("Что?.. Где!.. — Там…"), expected);
}

TEST(Tokenizer, LatinTitleWithDigits) {
    const std::vector<std::string> expected{"iphone", "15", "pro", "max"};
    EXPECT_EQ(tokenize("iPhone 15 Pro Max"), expected);
}

TEST(Tokenizer, DigitsInsideWordKeepItTogether) {
    const std::vector<std::string> expected{"1080p", "tear2024lines", "2x2", "4"};
    EXPECT_EQ(tokenize("1080p Tear2024lines 2x2=4"), expected);
}

TEST(Tokenizer, DecimalNumberSplitsIntoDigits) {
    const std::vector<std::string> expected{"7", "5", "миллионов", "12", "000"};
    EXPECT_EQ(tokenize("7,5 миллионов 12 000"), expected);
}

TEST(Tokenizer, HyphenAndApostropheSplit) {
    const std::vector<std::string> expected{"wi", "fi", "d", "artagnan"};
    EXPECT_EQ(tokenize("Wi-Fi d'Artagnan"), expected);
}

TEST(Tokenizer, AbbreviationsBecomeWords) {
    const std::vector<std::string> expected{"сша", "мхат", "нтв"};
    EXPECT_EQ(tokenize("США, МХАТ; НТВ."), expected);
}

TEST(Tokenizer, OnlyRussianAndLatinLettersCount) {
    const std::vector<std::string> expected{"caf", "ки", "в"};
    EXPECT_EQ(tokenize("café αβγ Київ"), expected);
}

TEST(Tokenizer, SymbolOutsideAlphabetIsSeparator) {
    const std::vector<std::string> expected{"фильм", "2024"};
    EXPECT_EQ(tokenize("фильм 😀 2024"), expected);
    const std::vector<std::string> em_dash{"тьфу", "ж"};
    EXPECT_EQ(tokenize("тьфу—ж"), em_dash);
}

TEST(Tokenizer, BrokenUtf8IsRejected) {
    EXPECT_THROW(tokenize(std::string("abc\xD0")), std::runtime_error);
    EXPECT_THROW(tokenize(std::string(" \xE2\x82")), std::runtime_error);
    EXPECT_THROW(tokenize(std::string("x\x80y")), std::runtime_error);
    EXPECT_THROW(tokenize(std::string("\xC0\xAF")), std::runtime_error);
}

TEST(Tokenizer, EncodedInvalidLetterIsRejected) {
    EXPECT_THROW(tokenize(std::string("\xED\xA0\x80")), std::runtime_error);
    EXPECT_THROW(tokenize(std::string("\xF4\x90\x80\x80")), std::runtime_error);
    EXPECT_THROW(tokenize(std::string("\xF5\x80\x80\x80")), std::runtime_error);
}

TEST(Tokenizer, ValidUtf8AroundWordsIsAccepted) {
    const std::vector<std::string> expected{"цена", "20", "евро"};
    EXPECT_EQ(tokenize("цена 20€ \xC2\xA0 евро"), expected);
}

namespace {

void remember(const char* token, void* context) {
    static_cast<std::vector<std::string>*>(context)->push_back(token);
}

}

TEST(Tokenizer, VisitTokensPassesEachWord) {
    const std::string text = "Космос && корабль";
    std::vector<std::string> tokens;
    ASSERT_TRUE(visit_tokens(text.data(), text.size(), remember, &tokens));
    const std::vector<std::string> expected{"космос", "корабль"};
    EXPECT_EQ(tokens, expected);
}

TEST(Tokenizer, VisitTokensReportsBrokenUtf8) {
    std::vector<std::string> tokens;
    EXPECT_FALSE(visit_tokens("\xD0", 1, remember, &tokens));
    EXPECT_TRUE(tokens.empty());
}
