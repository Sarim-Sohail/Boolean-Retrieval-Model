#include "ir/query_parser.hpp"

#include <algorithm>
#include <cctype>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

namespace ir {
namespace {

enum class LexKind {
    Word,
    Phrase,
    ProxSlash,  // /N
    And,
    Or,
    Not,
    LParen,
    RParen,
    End,
};

struct LexToken {
    LexKind kind = LexKind::End;
    std::string text;
    uint32_t number = 0;
};

std::string upper_copy(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (unsigned char c : sv) out.push_back(static_cast<char>(std::toupper(c)));
    return out;
}

std::vector<LexToken> lex_query(std::string_view input) {
    std::vector<LexToken> out;
    size_t i = 0;
    const size_t n = input.size();

    while (i < n) {
        while (i < n && std::isspace(static_cast<unsigned char>(input[i]))) ++i;
        if (i >= n) break;

        char c = input[i];
        if (c == '(') {
            out.push_back(LexToken{LexKind::LParen, "(", 0});
            ++i;
        } else if (c == ')') {
            out.push_back(LexToken{LexKind::RParen, ")", 0});
            ++i;
        } else if (c == '"') {
            ++i;
            size_t start = i;
            while (i < n && input[i] != '"') ++i;
            out.push_back(LexToken{LexKind::Phrase, std::string(input.substr(start, i - start)), 0});
            if (i < n && input[i] == '"') ++i;
        } else if (c == '/') {
            ++i;
            uint32_t val = 0;
            bool has_digit = false;
            while (i < n && std::isdigit(static_cast<unsigned char>(input[i]))) {
                has_digit = true;
                val = val * 10 + static_cast<uint32_t>(input[i] - '0');
                ++i;
            }
            if (!has_digit) {
                throw std::runtime_error("Expected integer after '/' in proximity query (e.g. /3).");
            }
            out.push_back(LexToken{LexKind::ProxSlash, "/" + std::to_string(val), val});
        } else if (c == '!') {
            out.push_back(LexToken{LexKind::Not, "NOT", 0});
            ++i;
        } else if (c == '&') {
            if (i + 1 < n && input[i + 1] == '&') ++i;
            out.push_back(LexToken{LexKind::And, "AND", 0});
            ++i;
        } else if (c == '|') {
            if (i + 1 < n && input[i + 1] == '|') ++i;
            out.push_back(LexToken{LexKind::Or, "OR", 0});
            ++i;
        } else {
            size_t start = i;
            while (i < n) {
                unsigned char uc = static_cast<unsigned char>(input[i]);
                if (std::isspace(uc) || uc == '(' || uc == ')' || uc == '"' || uc == '/' ||
                    uc == '!' || uc == '&' || uc == '|') {
                    break;
                }
                ++i;
            }
            std::string word(input.substr(start, i - start));
            std::string up = upper_copy(word);
            if (up == "AND") {
                out.push_back(LexToken{LexKind::And, "AND", 0});
            } else if (up == "OR") {
                out.push_back(LexToken{LexKind::Or, "OR", 0});
            } else if (up == "NOT") {
                out.push_back(LexToken{LexKind::Not, "NOT", 0});
            } else {
                out.push_back(LexToken{LexKind::Word, std::move(word), 0});
            }
        }
    }

    out.push_back(LexToken{LexKind::End, "", 0});
    return out;
}

class Parser {
public:
    Parser(std::vector<LexToken> tokens, const Tokenizer& tokenizer)
        : tokens_(std::move(tokens)), tokenizer_(tokenizer) {}

    QueryPlan parse() {
        QueryPlan plan;
        if (peek().kind == LexKind::End) {
            return plan;
        }
        plan.root = parse_or();
        if (peek().kind != LexKind::End) {
            throw std::runtime_error("Unexpected token '" + peek().text + "' in query.");
        }
        plan.highlight_terms = std::move(highlight_terms_);
        plan.has_boolean_ops = has_boolean_ops_;
        return plan;
    }

private:
    const LexToken& peek(size_t offset = 0) const {
        size_t idx = std::min(pos_ + offset, tokens_.size() - 1);
        return tokens_[idx];
    }

    const LexToken& consume() {
        const LexToken& tok = peek();
        if (pos_ + 1 < tokens_.size()) ++pos_;
        return tok;
    }

    bool starts_primary(LexKind k) const {
        return k == LexKind::Word || k == LexKind::Phrase || k == LexKind::Not ||
               k == LexKind::LParen;
    }

    std::unique_ptr<QueryNode> parse_or() {
        auto lhs = parse_and();
        while (peek().kind == LexKind::Or) {
            consume();
            has_boolean_ops_ = true;
            auto rhs = parse_and();
            auto node = std::make_unique<QueryNode>();
            node->kind = QueryNodeKind::Or;
            node->left = std::move(lhs);
            node->right = std::move(rhs);
            lhs = std::move(node);
        }
        return lhs;
    }

    std::unique_ptr<QueryNode> parse_and() {
        auto lhs = parse_not();
        while (true) {
            if (peek().kind == LexKind::And) {
                consume();
                has_boolean_ops_ = true;
                auto rhs = parse_not();
                auto node = std::make_unique<QueryNode>();
                node->kind = QueryNodeKind::And;
                node->left = std::move(lhs);
                node->right = std::move(rhs);
                lhs = std::move(node);
            } else if (starts_primary(peek().kind)) {
                // Implicit AND between adjacent clauses
                auto rhs = parse_not();
                auto node = std::make_unique<QueryNode>();
                node->kind = QueryNodeKind::And;
                node->left = std::move(lhs);
                node->right = std::move(rhs);
                lhs = std::move(node);
            } else {
                break;
            }
        }
        return lhs;
    }

    std::unique_ptr<QueryNode> parse_not() {
        if (peek().kind == LexKind::Not) {
            consume();
            has_boolean_ops_ = true;
            auto node = std::make_unique<QueryNode>();
            node->kind = QueryNodeKind::Not;
            node->left = parse_not();
            return node;
        }
        return parse_primary();
    }

    std::unique_ptr<QueryNode> parse_primary() {
        const LexToken& tok = peek();

        if (tok.kind == LexKind::LParen) {
            consume();
            has_boolean_ops_ = true;
            auto inner = parse_or();
            if (peek().kind != LexKind::RParen) {
                throw std::runtime_error("Missing closing ')' in query.");
            }
            consume();
            return inner;
        }

        if (tok.kind == LexKind::Phrase) {
            std::string raw = consume().text;
            has_boolean_ops_ = true;
            auto toks = tokenizer_.tokenize(raw, true);
            auto node = std::make_unique<QueryNode>();
            node->kind = QueryNodeKind::Phrase;
            for (const auto& t : toks) {
                node->phrase_terms.emplace_back(t.term, t.position);
                highlight_terms_.push_back(t.term);
            }
            if (node->phrase_terms.empty()) {
                throw std::runtime_error("Quoted phrase contains only stopwords or is empty.");
            }
            return node;
        }

        if (tok.kind == LexKind::Word) {
            // Check inline proximity: `w1 /n w2`
            if (peek(1).kind == LexKind::ProxSlash && peek(2).kind == LexKind::Word) {
                std::string w1 = consume().text;
                uint32_t gap = consume().number;
                std::string w2 = consume().text;
                return make_proximity(w1, w2, gap);
            }
            // Check legacy trailing proximity: `w1 w2 /n`
            if (peek(1).kind == LexKind::Word && peek(2).kind == LexKind::ProxSlash) {
                std::string w1 = consume().text;
                std::string w2 = consume().text;
                uint32_t gap = consume().number;
                return make_proximity(w1, w2, gap);
            }

            std::string raw = consume().text;
            std::string stemmed = tokenizer_.normalize_term(raw, false);
            auto node = std::make_unique<QueryNode>();
            node->kind = QueryNodeKind::Term;
            node->text = stemmed;
            if (!stemmed.empty()) highlight_terms_.push_back(stemmed);
            return node;
        }

        throw std::runtime_error("Unexpected token '" + tok.text + "' while parsing query.");
    }

    std::unique_ptr<QueryNode> make_proximity(
        const std::string& raw_a, const std::string& raw_b, uint32_t gap) {
        has_boolean_ops_ = true;
        auto node = std::make_unique<QueryNode>();
        node->kind = QueryNodeKind::Proximity;
        node->text = tokenizer_.normalize_term(raw_a, false);
        node->right_text = tokenizer_.normalize_term(raw_b, false);
        node->max_gap = gap;
        if (!node->text.empty()) highlight_terms_.push_back(node->text);
        if (!node->right_text.empty()) highlight_terms_.push_back(node->right_text);
        return node;
    }

    std::vector<LexToken> tokens_;
    const Tokenizer& tokenizer_;
    size_t pos_ = 0;
    std::vector<std::string> highlight_terms_;
    bool has_boolean_ops_ = false;
};

std::vector<uint32_t> intersect_sorted(
    const std::vector<uint32_t>& a, const std::vector<uint32_t>& b) {
    std::vector<uint32_t> out;
    out.reserve(std::min(a.size(), b.size()));
    std::set_intersection(a.begin(), a.end(), b.begin(), b.end(), std::back_inserter(out));
    return out;
}

std::vector<uint32_t> union_sorted(
    const std::vector<uint32_t>& a, const std::vector<uint32_t>& b) {
    std::vector<uint32_t> out;
    out.reserve(a.size() + b.size());
    std::set_union(a.begin(), a.end(), b.begin(), b.end(), std::back_inserter(out));
    return out;
}

std::vector<uint32_t> complement_sorted(
    const std::vector<uint32_t>& universe, const std::vector<uint32_t>& subset) {
    std::vector<uint32_t> out;
    out.reserve(universe.size());
    std::set_difference(
        universe.begin(), universe.end(), subset.begin(), subset.end(), std::back_inserter(out));
    return out;
}

}  // namespace

std::string QueryNode::to_string() const {
    switch (kind) {
        case QueryNodeKind::Term:
            return text;
        case QueryNodeKind::Phrase: {
            std::string s = "\"";
            for (size_t i = 0; i < phrase_terms.size(); ++i) {
                if (i > 0) s += ' ';
                s += phrase_terms[i].first;
            }
            s += '"';
            return s;
        }
        case QueryNodeKind::Proximity:
            return "PROX(" + text + " /" + std::to_string(max_gap) + " " + right_text + ")";
        case QueryNodeKind::Not:
            return "(NOT " + (left ? left->to_string() : "") + ")";
        case QueryNodeKind::And:
            return "(" + (left ? left->to_string() : "") + " AND " +
                   (right ? right->to_string() : "") + ")";
        case QueryNodeKind::Or:
            return "(" + (left ? left->to_string() : "") + " OR " +
                   (right ? right->to_string() : "") + ")";
    }
    return {};
}

QueryPlan parse_query(std::string_view input, const Tokenizer& tokenizer) {
    auto lexed = lex_query(input);
    Parser parser(std::move(lexed), tokenizer);
    return parser.parse();
}

std::vector<uint32_t> evaluate_boolean(const QueryNode& node, const InvertedIndex& index) {
    switch (node.kind) {
        case QueryNodeKind::Term: {
            const auto* plist = index.get_postings(node.text);
            if (!plist) return {};
            std::vector<uint32_t> ids;
            ids.reserve(plist->size());
            for (const auto& p : *plist) ids.push_back(p.doc_id);
            return ids;
        }
        case QueryNodeKind::Phrase:
            return index.match_phrase(node.phrase_terms);
        case QueryNodeKind::Proximity:
            return index.match_proximity(node.text, node.right_text, node.max_gap);
        case QueryNodeKind::Not: {
            auto inner = node.left ? evaluate_boolean(*node.left, index) : std::vector<uint32_t>{};
            return complement_sorted(index.all_doc_ids(), inner);
        }
        case QueryNodeKind::And: {
            auto l = node.left ? evaluate_boolean(*node.left, index) : std::vector<uint32_t>{};
            if (l.empty()) return {};
            auto r = node.right ? evaluate_boolean(*node.right, index) : std::vector<uint32_t>{};
            return intersect_sorted(l, r);
        }
        case QueryNodeKind::Or: {
            auto l = node.left ? evaluate_boolean(*node.left, index) : std::vector<uint32_t>{};
            auto r = node.right ? evaluate_boolean(*node.right, index) : std::vector<uint32_t>{};
            return union_sorted(l, r);
        }
    }
    return {};
}

}  // namespace ir
