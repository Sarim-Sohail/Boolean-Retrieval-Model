#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "ir/inverted_index.hpp"

namespace ir {

enum class QueryNodeKind {
    Term,
    Phrase,
    Proximity,
    Not,
    And,
    Or,
};

struct QueryNode {
    QueryNodeKind kind = QueryNodeKind::Term;
    std::string text;                   // Term: stemmed term; Proximity: left term
    std::string right_text;             // Proximity: right term
    uint32_t max_gap = 0;               // Proximity: max words between terms
    std::vector<std::pair<std::string, uint32_t>> phrase_terms;  // Phrase: (stemmed term, offset)
    std::unique_ptr<QueryNode> left;    // Unary (Not) or Binary (And/Or)
    std::unique_ptr<QueryNode> right;   // Binary (And/Or)

    std::string to_string() const;
};

struct QueryPlan {
    std::unique_ptr<QueryNode> root;
    std::vector<std::string> highlight_terms;
    bool has_boolean_ops = false;
};

/// Parse arbitrary Boolean / phrase / proximity expressions into an AST.
///
/// Supported syntax:
///   - Boolean operators (case-insensitive): NOT > AND > OR, plus parentheses (...)
///   - Quoted phrases: "information retrieval"
///   - Proximity (both inline and legacy): `neural /3 network` or `neural network /3`
///   - Implicit AND between adjacent terms/clauses (e.g. `neural network`)
QueryPlan parse_query(std::string_view input, const Tokenizer& tokenizer);

/// Evaluate a parsed Boolean AST against an InvertedIndex, returning sorted matching doc_ids.
std::vector<uint32_t> evaluate_boolean(const QueryNode& node, const InvertedIndex& index);

}  // namespace ir
