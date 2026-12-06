// ██╗  ██╗███████╗██╗███████╗██╗  ██╗ ██████╗
// ██║ ██╔╝██╔════╝██║██╔════╝██║  ██║██╔═══██╗
// █████╔╝ █████╗  ██║███████╗███████║██║   ██║
// ██╔═██╗ ██╔══╝  ██║╚════██║██╔══██║██║   ██║
// ██║  ██╗███████╗██║███████║██║  ██║╚██████╔╝
// ╚═╝  ╚═╝╚══════╝╚═╝╚══════╝╚═╝  ╚═╝ ╚═════╝
//            継 承  ( k e i s h ō )
//
// A Sega Model 1, 2 & 3 arcade emulator.
// Copyright (c) 2025+ Daniel Martin (dmanlfc)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// This header must not be removed. Keisho is licensed under the GNU General
// Public License, version 3 or later, with additional terms under section 7 of
// that licence. See LICENSE and NOTICE.
//
#pragma once

#include "core/types.h"

#include <string>
#include <string_view>
#include <utility>
#include <vector>

/// A small JSON reader for the documents Keisho takes from the network (the
/// update manifest, web API answers). It builds the whole tree; it does not
/// write JSON.
namespace sm2::json {

class Value {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };

    [[nodiscard]] Type type() const { return m_type; }
    [[nodiscard]] bool is_object() const { return m_type == Type::Object; }
    [[nodiscard]] bool is_array() const { return m_type == Type::Array; }
    [[nodiscard]] bool is_string() const { return m_type == Type::String; }

    /// The string, or `fallback` when this is not one.
    [[nodiscard]] std::string string_or(std::string_view fallback = {}) const;
    /// The number, or `fallback` when this is not one.
    [[nodiscard]] double number_or(double fallback = 0.0) const;
    /// The number as an unsigned integer, or `fallback` when this is not a
    /// whole number of at least zero.
    [[nodiscard]] u64 u64_or(u64 fallback = 0) const;
    [[nodiscard]] bool bool_or(bool fallback = false) const;

    /// A member of an object; a null value when absent or not an object.
    [[nodiscard]] const Value& operator[](std::string_view key) const;
    /// The elements of an array; empty when this is not one.
    [[nodiscard]] const std::vector<Value>& items() const { return m_items; }
    /// The members of an object, in document order; empty when not one.
    [[nodiscard]] const std::vector<std::pair<std::string, Value>>& members() const { return m_members; }

private:
    friend class Parser;
    Type                                       m_type   = Type::Null;
    bool                                       m_bool   = false;
    double                                     m_number = 0.0;
    std::string                                m_string;
    std::vector<Value>                         m_items;
    std::vector<std::pair<std::string, Value>> m_members;
};

/// Parses `text`; false (with `out` left null) when it is not valid JSON.
[[nodiscard]] bool parse(std::string_view text, Value* out);

}  // namespace sm2::json
