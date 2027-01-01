// This file is part of the mcl project.
// Copyright (c) 2022 merryhime
// SPDX-License-Identifier: MIT

#include "mcl/assert.hpp"

#include <cstdio>
#include <exception>

#include <fmt/format.h>

namespace mcl::detail {

namespace {
thread_local bool g_throw_on_assert = false;
}  // namespace

ScopedAssertToException::ScopedAssertToException()
    : prev(g_throw_on_assert)
{
    g_throw_on_assert = true;
}

ScopedAssertToException::~ScopedAssertToException()
{
    g_throw_on_assert = prev;
}

[[noreturn]] void assert_terminate_impl(const char* expr_str, fmt::string_view msg, fmt::format_args args)
{
    if (g_throw_on_assert) {
        throw AssertError{fmt::format("assertion failed: {}: {}", expr_str, fmt::vformat(msg, args))};
    }
    fmt::print(stderr, "assertion failed: {}\nMessage:", expr_str);
    fmt::vprint(stderr, msg, args);
    std::fflush(stderr);
    std::terminate();
}

}  // namespace mcl::detail
