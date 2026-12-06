#ifndef YK_CONSTPYTHON_ERROR_HPP
#define YK_CONSTPYTHON_ERROR_HPP

#include <yk/constpython/detail/text.hpp>

#include <string>

namespace yk::constpython {

// A Python exception that escaped the program, or a syntax error that kept it from running
struct error {
  std::string type;  // the exception class name, such as "NameError"
  std::string message;
  int line = 0;  // 1-based, in the program's source

  [[nodiscard]] constexpr std::string what() const
  {
    std::string text = "line " + detail::to_decimal(line) + ": " + type;
    if (!message.empty()) text += ": " + message;
    return text;
  }
};

}  // namespace yk::constpython

#endif  // YK_CONSTPYTHON_ERROR_HPP
