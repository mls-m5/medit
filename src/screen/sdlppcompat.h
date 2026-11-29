#pragma once

// sdlpp's keyboard.hpp (lib/matrix-screen/lib/sdlpp) returns a
// std::basic_string_view<Uint8>, which needs std::char_traits<unsigned char>.
// libc++ 19 (used by emscripten) no longer has it. Until sdlpp uses a
// std::span, this is the minimum std::basic_string_view needs, only there.
// Include it before any sdlpp header.

#include <cstddef>
#include <cstring>
#include <string>

#if defined(_LIBCPP_VERSION) && _LIBCPP_VERSION >= 190000

namespace std {

template <>
struct char_traits<unsigned char> {
    using char_type = unsigned char;
    using int_type = unsigned int;
    using off_type = streamoff;
    using pos_type = streampos;
    using state_type = mbstate_t;

    static constexpr void assign(char_type &a, const char_type &b) noexcept {
        a = b;
    }
    static constexpr bool eq(char_type a, char_type b) noexcept {
        return a == b;
    }
    static constexpr bool lt(char_type a, char_type b) noexcept {
        return a < b;
    }
    static constexpr int compare(const char_type *a,
                                 const char_type *b,
                                 size_t n) noexcept {
        for (size_t i = 0; i < n; ++i) {
            if (a[i] != b[i]) {
                return a[i] < b[i] ? -1 : 1;
            }
        }
        return 0;
    }
    static constexpr size_t length(const char_type *s) noexcept {
        auto n = size_t{0};
        while (s[n]) {
            ++n;
        }
        return n;
    }
    static constexpr const char_type *find(const char_type *s,
                                           size_t n,
                                           const char_type &c) noexcept {
        for (size_t i = 0; i < n; ++i) {
            if (s[i] == c) {
                return s + i;
            }
        }
        return nullptr;
    }
    static char_type *move(char_type *to, const char_type *from, size_t n) {
        return static_cast<char_type *>(std::memmove(to, from, n));
    }
    static char_type *copy(char_type *to, const char_type *from, size_t n) {
        return static_cast<char_type *>(std::memcpy(to, from, n));
    }
    static char_type *assign(char_type *s, size_t n, char_type c) {
        return static_cast<char_type *>(std::memset(s, c, n));
    }
    static constexpr int_type not_eof(int_type c) noexcept {
        return c == eof() ? 0 : c;
    }
    static constexpr char_type to_char_type(int_type c) noexcept {
        return static_cast<char_type>(c);
    }
    static constexpr int_type to_int_type(char_type c) noexcept {
        return c;
    }
    static constexpr bool eq_int_type(int_type a, int_type b) noexcept {
        return a == b;
    }
    static constexpr int_type eof() noexcept {
        return static_cast<int_type>(-1);
    }
};

} // namespace std

#endif
