#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "ir/tokenizer.hpp"

namespace ir {

struct Posting {
    uint32_t doc_id = 0;
    std::vector<uint32_t> positions;

    uint32_t tf() const { return static_cast<uint32_t>(positions.size()); }
};

struct DocumentInfo {
    uint32_t id = 0;
    std::string name;      // filename or title (e.g. "42.txt")
    uint32_t length = 0;   // total indexed token count
    std::string content;   // full text (for snippet extraction)
};

struct SearchHit {
    uint32_t doc_id = 0;
    double score = 0.0;
    std::string snippet;
};

struct IndexStats {
    size_t document_count = 0;
    size_t vocab_size = 0;
    size_t total_postings = 0;
    size_t total_tokens = 0;
    double avg_doc_length = 0.0;
};

class InvertedIndex {
public:
    explicit InvertedIndex(Tokenizer tokenizer = Tokenizer());

    /// Index a single document; doc_id must be unique.
    void add_document(uint32_t doc_id, std::string name, std::string content);

    /// Load all `.txt` files from a directory (sorted numerically when filenames are integers).
    size_t build_from_directory(const std::filesystem::path& dir);

    /// Finalize document stats (called automatically by build_from_directory).
    void finalize();

    const Tokenizer& tokenizer() const { return tokenizer_; }
    const std::vector<uint32_t>& all_doc_ids() const { return all_doc_ids_; }
    const DocumentInfo* get_document(uint32_t doc_id) const;
    const std::vector<Posting>* get_postings(const std::string& stemmed_term) const;

    /// Exact phrase search using positional merge join.
    /// Each entry is (stemmed_term, relative_position_offset).
    std::vector<uint32_t> match_phrase(
        const std::vector<std::pair<std::string, uint32_t>>& phrase_terms) const;

    /// Proximity search: term_a and term_b appear within `max_gap` words of each other.
    /// Matches both `a ... b` and `b ... a` (symmetric window |pos(a) - pos(b)| <= max_gap + 1).
    std::vector<uint32_t> match_proximity(
        const std::string& term_a,
        const std::string& term_b,
        uint32_t max_gap) const;

    /// Okapi BM25 scoring for a single document given normalized query terms.
    double bm25_score(
        uint32_t doc_id,
        const std::vector<std::string>& stemmed_terms,
        double k1 = 1.5,
        double b = 0.75) const;

    /// Rank a candidate set of doc_ids (or the full corpus when candidates is null) by BM25.
    std::vector<SearchHit> rank_bm25(
        const std::vector<std::string>& stemmed_terms,
        const std::vector<uint32_t>* candidates = nullptr,
        size_t top_k = 10,
        double k1 = 1.5,
        double b = 0.75) const;

    /// Build a compact highlighted excerpt around the first matching term in `doc_id`.
    std::string make_snippet(
        uint32_t doc_id,
        const std::vector<std::string>& stemmed_terms,
        size_t max_chars = 180) const;

    IndexStats stats() const;

    /// Binary persistence (header magic + docs + postings).
    bool save_binary(const std::filesystem::path& path) const;
    bool load_binary(const std::filesystem::path& path);

private:
    Tokenizer tokenizer_;
    std::unordered_map<uint32_t, DocumentInfo> docs_;
    std::vector<uint32_t> all_doc_ids_;
    std::unordered_map<std::string, std::vector<Posting>> postings_;
    double avg_doc_length_ = 0.0;
    size_t total_tokens_ = 0;
};

}  // namespace ir
