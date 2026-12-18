#include "ir/tokenizer.hpp"

#include <cctype>
#include <fstream>
#include <string>

#include "ir/porter_stemmer.hpp"

namespace ir {
namespace {

std::string to_lower_ascii(std::string_view raw) {
    std::string out;
    out.reserve(raw.size());
    for (unsigned char ch : raw) {
        if (std::isalnum(ch)) {
            out.push_back(static_cast<char>(std::tolower(ch)));
        }
    }
    return out;
}

}  // namespace

bool Tokenizer::load_stopwords(const std::filesystem::path& path) {
    std::ifstream in(path);
    if (!in.is_open()) return false;
    std::string word;
    while (in >> word) {
        add_stopword(word);
    }
    return true;
}

void Tokenizer::add_stopword(std::string_view word) {
    std::string clean = to_lower_ascii(word);
    if (!clean.empty()) {
        stopwords_.insert(std::move(clean));
    }
}

bool Tokenizer::is_stopword(std::string_view lower_word) const {
    return stopwords_.find(std::string(lower_word)) != stopwords_.end();
}

std::string Tokenizer::normalize_term(std::string_view raw, bool filter_stopwords) const {
    std::string lower = to_lower_ascii(raw);
    if (lower.empty()) return {};
    if (filter_stopwords && is_stopword(lower)) return {};
    return porter_stem(lower);
}

std::vector<Token> Tokenizer::tokenize(std::string_view text, bool filter_stopwords) const {
    std::vector<Token> tokens;
    const size_t n = text.size();
    uint32_t word_pos = 0;
    size_t i = 0;

    while (i < n) {
        while (i < n && !std::isalnum(static_cast<unsigned char>(text[i]))) {
            ++i;
        }
        if (i >= n) break;

        size_t start = i;
        std::string lower;
        while (i < n && std::isalnum(static_cast<unsigned char>(text[i]))) {
            lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(text[i]))));
            ++i;
        }
        size_t len = i - start;

        if (!filter_stopwords || !is_stopword(lower)) {
            std::string stemmed = porter_stem(lower);
            if (!stemmed.empty()) {
                tokens.push_back(Token{
                    std::move(stemmed),
                    word_pos,
                    static_cast<uint32_t>(start),
                    static_cast<uint32_t>(len),
                });
            }
        }
        ++word_pos;
    }

    return tokens;
}

}  // namespace ir
