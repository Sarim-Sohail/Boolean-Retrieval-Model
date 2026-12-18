#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace ir {

struct Token {
    std::string term;      // normalized + stemmed term
    uint32_t position;     // 0-based token index in original document (preserves phrase/proximity gaps)
    uint32_t byte_offset;  // start byte in original text
    uint32_t byte_length;  // length in original text
};

class Tokenizer {
public:
    Tokenizer() = default;

    /// Load whitespace-separated stopwords from disk.
    bool load_stopwords(const std::filesystem::path& path);

    void add_stopword(std::string_view word);
    bool is_stopword(std::string_view lower_word) const;
    size_t stopword_count() const { return stopwords_.size(); }

    /// Normalize and stem a single query term (returns empty if stopword or non-alphanumeric).
    std::string normalize_term(std::string_view raw, bool filter_stopwords = true) const;

    /// Tokenize a full text document, keeping original word positions for phrase/proximity matching.
    std::vector<Token> tokenize(std::string_view text, bool filter_stopwords = true) const;

private:
    std::unordered_set<std::string> stopwords_;
};

}  // namespace ir
