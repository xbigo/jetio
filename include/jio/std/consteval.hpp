#pragma once

// JIO_CONSTEVAL_LITERAL: consteval for the operators of user-defined literals that give a class
// (`"text"_str`, `"a/b"_path`). MSVC cannot make the constant of such a class, so there it is
// constexpr: the literal is checked at compile time only in a constant expression.

#if defined(_MSC_VER) && !defined(__clang__)
#define JIO_CONSTEVAL_LITERAL constexpr
#else
#define JIO_CONSTEVAL_LITERAL consteval
#endif
