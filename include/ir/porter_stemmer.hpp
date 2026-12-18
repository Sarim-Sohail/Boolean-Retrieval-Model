#pragma once

#include <string>
#include <string_view>

namespace ir {

/// Classic Porter stemming algorithm (1980) for lowercase ASCII English words.
std::string porter_stem(std::string_view word);

}  // namespace ir
