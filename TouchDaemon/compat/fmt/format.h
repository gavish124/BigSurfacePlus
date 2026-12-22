// The only thing iptsd's touch code needs from fmt is filling "{}" in error texts.
#pragma once
#include <sstream>
#include <string>
namespace fmt {
inline std::string runtime(const std::string &s) { return s; }
inline std::string format(std::string s) { return s; }
template <class T, class... Rest>
std::string format(std::string s, const T &value, const Rest &...rest) {
    const size_t open = s.find('{');
    const size_t close = open == std::string::npos ? open : s.find('}', open);
    if (close == std::string::npos) return s;
    std::ostringstream text;
    text << value;
    return s.substr(0, open) + text.str() + format(s.substr(close + 1), rest...);
}
} // namespace fmt
