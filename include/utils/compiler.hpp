#pragma once

#if defined(_MSC_VER) && !defined(__clang__)
#define UTILS_NOINLINE __declspec(noinline)
#else
#define UTILS_NOINLINE [[gnu::noinline]]
#endif

// On the MSVC ABI (cl and clang targeting *-windows-msvc), the standard
// attribute is ignored and only the vendor one has an effect.
#if defined(_MSC_VER)
#define UTILS_NO_UNIQUE_ADDRESS [[msvc::no_unique_address]]
#else
#define UTILS_NO_UNIQUE_ADDRESS [[no_unique_address]]
#endif
