// Stands in for the original's fmt, a version of 2019 that doesn't compile with today's standard library, which has the same by now.
#pragma once

#include <format>
#include <string>
#include <string_view>

namespace fmt
{
template <typename... Arguments>
std::string format (std::string_view text, const Arguments&... arguments)
{
    return std::vformat (text, std::make_format_args (arguments...));
}
} // namespace fmt
