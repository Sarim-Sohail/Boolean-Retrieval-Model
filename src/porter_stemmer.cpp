#include "ir/porter_stemmer.hpp"

#include <cctype>
#include <string>
#include <string_view>

namespace ir {
namespace {

bool is_consonant(const std::string& w, size_t i) {
    char c = w[i];
    if (c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u') return false;
    if (c == 'y') return (i == 0) ? true : !is_consonant(w, i - 1);
    return true;
}

// Measure m = number of VC sequences in w[0..end_exclusive)
int measure(const std::string& w, size_t end_exclusive) {
    int m = 0;
    size_t i = 0;
    while (i < end_exclusive && is_consonant(w, i)) ++i;
    while (i < end_exclusive) {
        while (i < end_exclusive && !is_consonant(w, i)) ++i;
        if (i >= end_exclusive) break;
        ++m;
        while (i < end_exclusive && is_consonant(w, i)) ++i;
    }
    return m;
}

bool contains_vowel(const std::string& w, size_t end_exclusive) {
    for (size_t i = 0; i < end_exclusive; ++i) {
        if (!is_consonant(w, i)) return true;
    }
    return false;
}

bool ends_double_consonant(const std::string& w, size_t len) {
    if (len < 2) return false;
    return w[len - 1] == w[len - 2] && is_consonant(w, len - 1);
}

// cvc: ends consonant-vowel-consonant where last char is not w, x, or y
bool ends_cvc(const std::string& w, size_t len) {
    if (len < 3) return false;
    char c = w[len - 1];
    if (c == 'w' || c == 'x' || c == 'y') return false;
    return is_consonant(w, len - 1) && !is_consonant(w, len - 2) && is_consonant(w, len - 3);
}

bool ends_with(const std::string& w, std::string_view suffix) {
    return w.size() >= suffix.size() &&
           w.compare(w.size() - suffix.size(), suffix.size(), suffix) == 0;
}

bool replace_suffix_if_m(std::string& w, std::string_view suffix, std::string_view repl, int min_m) {
    if (!ends_with(w, suffix)) return false;
    size_t stem_len = w.size() - suffix.size();
    if (measure(w, stem_len) > min_m) {
        w.replace(stem_len, suffix.size(), repl.data(), repl.size());
    }
    return true;
}

}  // namespace

std::string porter_stem(std::string_view input) {
    std::string w;
    w.reserve(input.size());
    for (unsigned char ch : input) {
        w.push_back(static_cast<char>(std::tolower(ch)));
    }
    if (w.size() <= 2) return w;

    // Step 1a
    if (ends_with(w, "sses")) {
        w.resize(w.size() - 2);
    } else if (ends_with(w, "ies")) {
        w.resize(w.size() - 2);
    } else if (!ends_with(w, "ss") && ends_with(w, "s")) {
        w.pop_back();
    }

    // Step 1b
    bool step1b_extra = false;
    if (ends_with(w, "eed")) {
        size_t stem_len = w.size() - 3;
        if (measure(w, stem_len) > 0) w.pop_back();
    } else if (ends_with(w, "ed") && contains_vowel(w, w.size() - 2)) {
        w.resize(w.size() - 2);
        step1b_extra = true;
    } else if (ends_with(w, "ing") && contains_vowel(w, w.size() - 3)) {
        w.resize(w.size() - 3);
        step1b_extra = true;
    }

    if (step1b_extra) {
        if (ends_with(w, "at") || ends_with(w, "bl") || ends_with(w, "iz")) {
            w.push_back('e');
        } else if (ends_double_consonant(w, w.size())) {
            char last = w.back();
            if (last != 'l' && last != 's' && last != 'z') {
                w.pop_back();
            }
        } else if (measure(w, w.size()) == 1 && ends_cvc(w, w.size())) {
            w.push_back('e');
        }
    }

    // Step 1c
    if (ends_with(w, "y") && contains_vowel(w, w.size() - 1)) {
        w.back() = 'i';
    }

    // Step 2
    if (w.size() >= 3) {
        switch (w[w.size() - 2]) {
            case 'a':
                if (replace_suffix_if_m(w, "ational", "ate", 0)) break;
                replace_suffix_if_m(w, "tional", "tion", 0);
                break;
            case 'c':
                if (replace_suffix_if_m(w, "enci", "ence", 0)) break;
                replace_suffix_if_m(w, "anci", "ance", 0);
                break;
            case 'e':
                replace_suffix_if_m(w, "izer", "ize", 0);
                break;
            case 'l':
                if (replace_suffix_if_m(w, "bli", "ble", 0)) break;
                if (replace_suffix_if_m(w, "alli", "al", 0)) break;
                if (replace_suffix_if_m(w, "entli", "ent", 0)) break;
                if (replace_suffix_if_m(w, "eli", "e", 0)) break;
                replace_suffix_if_m(w, "ousli", "ous", 0);
                break;
            case 'o':
                if (replace_suffix_if_m(w, "ization", "ize", 0)) break;
                if (replace_suffix_if_m(w, "ation", "ate", 0)) break;
                replace_suffix_if_m(w, "ator", "ate", 0);
                break;
            case 's':
                if (replace_suffix_if_m(w, "alism", "al", 0)) break;
                if (replace_suffix_if_m(w, "iveness", "ive", 0)) break;
                if (replace_suffix_if_m(w, "fulness", "ful", 0)) break;
                replace_suffix_if_m(w, "ousness", "ous", 0);
                break;
            case 't':
                if (replace_suffix_if_m(w, "aliti", "al", 0)) break;
                if (replace_suffix_if_m(w, "iviti", "ive", 0)) break;
                replace_suffix_if_m(w, "biliti", "ble", 0);
                break;
            case 'g':
                replace_suffix_if_m(w, "logi", "log", 0);
                break;
            default:
                break;
        }
    }

    // Step 3
    if (!w.empty()) {
        switch (w.back()) {
            case 'e':
                if (replace_suffix_if_m(w, "icate", "ic", 0)) break;
                if (replace_suffix_if_m(w, "ative", "", 0)) break;
                replace_suffix_if_m(w, "alize", "al", 0);
                break;
            case 'i':
                replace_suffix_if_m(w, "iciti", "ic", 0);
                break;
            case 'l':
                if (replace_suffix_if_m(w, "ical", "ic", 0)) break;
                replace_suffix_if_m(w, "ful", "", 0);
                break;
            case 's':
                replace_suffix_if_m(w, "ness", "", 0);
                break;
            default:
                break;
        }
    }

    // Step 4
    if (w.size() >= 3) {
        switch (w[w.size() - 2]) {
            case 'a':
                replace_suffix_if_m(w, "al", "", 1);
                break;
            case 'c':
                if (replace_suffix_if_m(w, "ance", "", 1)) break;
                replace_suffix_if_m(w, "ence", "", 1);
                break;
            case 'e':
                replace_suffix_if_m(w, "er", "", 1);
                break;
            case 'i':
                replace_suffix_if_m(w, "ic", "", 1);
                break;
            case 'l':
                if (replace_suffix_if_m(w, "able", "", 1)) break;
                replace_suffix_if_m(w, "ible", "", 1);
                break;
            case 'n':
                if (replace_suffix_if_m(w, "ant", "", 1)) break;
                if (replace_suffix_if_m(w, "ement", "", 1)) break;
                if (replace_suffix_if_m(w, "ment", "", 1)) break;
                replace_suffix_if_m(w, "ent", "", 1);
                break;
            case 'o':
                if (ends_with(w, "ion") && w.size() >= 4) {
                    char prev = w[w.size() - 4];
                    if ((prev == 's' || prev == 't') && measure(w, w.size() - 3) > 1) {
                        w.resize(w.size() - 3);
                        break;
                    }
                }
                replace_suffix_if_m(w, "ou", "", 1);
                break;
            case 's':
                replace_suffix_if_m(w, "ism", "", 1);
                break;
            case 't':
                if (replace_suffix_if_m(w, "ate", "", 1)) break;
                replace_suffix_if_m(w, "iti", "", 1);
                break;
            case 'u':
                replace_suffix_if_m(w, "ous", "", 1);
                break;
            case 'v':
                replace_suffix_if_m(w, "ive", "", 1);
                break;
            case 'z':
                replace_suffix_if_m(w, "ize", "", 1);
                break;
            default:
                break;
        }
    }

    // Step 5a
    if (ends_with(w, "e")) {
        size_t stem_len = w.size() - 1;
        int m = measure(w, stem_len);
        if (m > 1 || (m == 1 && !ends_cvc(w, stem_len))) {
            w.pop_back();
        }
    }

    // Step 5b
    if (w.size() >= 2 && w.back() == 'l' && ends_double_consonant(w, w.size()) &&
        measure(w, w.size() - 1) > 1) {
        w.pop_back();
    }

    return w;
}

}  // namespace ir
