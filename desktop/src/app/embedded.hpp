// Files from assets/, built into the executable by cmake/embed.cmake.
#pragma once

#include <cstddef>
#include <span>
#include <string_view>

namespace hd::embedded {
// The bytes of assets/<name> (e.g. "cards.png", "img/icon.png"); empty if missing.
std::span<const unsigned char> find(std::string_view name);
} // namespace hd::embedded
