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
#include "core/json.h"

#include <cmath>
#include <cstdlib>

namespace sm2::json {

std::string Value::string_or(std::string_view fallback) const
{
    return m_type == Type::String ? m_string : std::string(fallback);
}

double Value::number_or(double fallback) const
{
    return m_type == Type::Number ? m_number : fallback;
}

u64 Value::u64_or(u64 fallback) const
{
    if (m_type != Type::Number || m_number < 0.0 || m_number != std::floor(m_number) ||
        m_number > 9007199254740992.0) {
        return fallback;
    }
    return static_cast<u64>(m_number);
}

bool Value::bool_or(bool fallback) const
{
    return m_type == Type::Bool ? m_bool : fallback;
}

const Value& Value::operator[](std::string_view key) const
{
    static const Value null_value;
    for (const auto& member : m_members) {
        if (member.first == key) return member.second;
    }
    return null_value;
}

class Parser {
public:
    explicit Parser(std::string_view text) : m_text(text) {}

    [[nodiscard]] bool document(Value* out)
    {
        if (!value(out, 0)) return false;
        skip_space();
        return m_at == m_text.size();
    }

private:
    static constexpr int kMaxDepth = 64;

    void skip_space()
    {
        while (m_at < m_text.size()) {
            const char c = m_text[m_at];
            if (c != ' ' && c != '\t' && c != '\n' && c != '\r') break;
            ++m_at;
        }
    }

    [[nodiscard]] bool literal(std::string_view word)
    {
        if (m_text.substr(m_at, word.size()) != word) return false;
        m_at += word.size();
        return true;
    }

    [[nodiscard]] bool value(Value* out, int depth)
    {
        if (depth > kMaxDepth) return false;
        skip_space();
        if (m_at >= m_text.size()) return false;
        switch (m_text[m_at]) {
        case '{': return object(out, depth);
        case '[': return array(out, depth);
        case '"':
            out->m_type = Value::Type::String;
            return string(&out->m_string);
        case 't':
            out->m_type = Value::Type::Bool;
            out->m_bool = true;
            return literal("true");
        case 'f':
            out->m_type = Value::Type::Bool;
            out->m_bool = false;
            return literal("false");
        case 'n':
            out->m_type = Value::Type::Null;
            return literal("null");
        default: return number(out);
        }
    }

    [[nodiscard]] bool object(Value* out, int depth)
    {
        out->m_type = Value::Type::Object;
        ++m_at;  // {
        skip_space();
        if (m_at < m_text.size() && m_text[m_at] == '}') {
            ++m_at;
            return true;
        }
        while (true) {
            skip_space();
            std::string key;
            if (m_at >= m_text.size() || m_text[m_at] != '"' || !string(&key)) return false;
            skip_space();
            if (m_at >= m_text.size() || m_text[m_at] != ':') return false;
            ++m_at;
            Value member;
            if (!value(&member, depth + 1)) return false;
            out->m_members.emplace_back(std::move(key), std::move(member));
            skip_space();
            if (m_at >= m_text.size()) return false;
            if (m_text[m_at] == ',') {
                ++m_at;
                continue;
            }
            if (m_text[m_at] == '}') {
                ++m_at;
                return true;
            }
            return false;
        }
    }

    [[nodiscard]] bool array(Value* out, int depth)
    {
        out->m_type = Value::Type::Array;
        ++m_at;  // [
        skip_space();
        if (m_at < m_text.size() && m_text[m_at] == ']') {
            ++m_at;
            return true;
        }
        while (true) {
            Value item;
            if (!value(&item, depth + 1)) return false;
            out->m_items.push_back(std::move(item));
            skip_space();
            if (m_at >= m_text.size()) return false;
            if (m_text[m_at] == ',') {
                ++m_at;
                continue;
            }
            if (m_text[m_at] == ']') {
                ++m_at;
                return true;
            }
            return false;
        }
    }

    [[nodiscard]] bool hex4(unsigned* out)
    {
        if (m_at + 4 > m_text.size()) return false;
        unsigned code = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = m_text[m_at++];
            code <<= 4;
            if (c >= '0' && c <= '9') code |= static_cast<unsigned>(c - '0');
            else if (c >= 'a' && c <= 'f') code |= static_cast<unsigned>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') code |= static_cast<unsigned>(c - 'A' + 10);
            else return false;
        }
        *out = code;
        return true;
    }

    static void append_utf8(std::string* out, unsigned code)
    {
        if (code < 0x80) {
            out->push_back(static_cast<char>(code));
        } else if (code < 0x800) {
            out->push_back(static_cast<char>(0xc0 | (code >> 6)));
            out->push_back(static_cast<char>(0x80 | (code & 0x3f)));
        } else if (code < 0x10000) {
            out->push_back(static_cast<char>(0xe0 | (code >> 12)));
            out->push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3f)));
            out->push_back(static_cast<char>(0x80 | (code & 0x3f)));
        } else {
            out->push_back(static_cast<char>(0xf0 | (code >> 18)));
            out->push_back(static_cast<char>(0x80 | ((code >> 12) & 0x3f)));
            out->push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3f)));
            out->push_back(static_cast<char>(0x80 | (code & 0x3f)));
        }
    }

    [[nodiscard]] bool string(std::string* out)
    {
        ++m_at;  // opening quote
        while (m_at < m_text.size()) {
            const char c = m_text[m_at++];
            if (c == '"') return true;
            if (static_cast<unsigned char>(c) < 0x20) return false;
            if (c != '\\') {
                out->push_back(c);
                continue;
            }
            if (m_at >= m_text.size()) return false;
            switch (m_text[m_at++]) {
            case '"': out->push_back('"'); break;
            case '\\': out->push_back('\\'); break;
            case '/': out->push_back('/'); break;
            case 'b': out->push_back('\b'); break;
            case 'f': out->push_back('\f'); break;
            case 'n': out->push_back('\n'); break;
            case 'r': out->push_back('\r'); break;
            case 't': out->push_back('\t'); break;
            case 'u': {
                unsigned code = 0;
                if (!hex4(&code)) return false;
                if (code >= 0xd800 && code < 0xdc00) {  // a surrogate pair
                    unsigned low = 0;
                    if (!literal("\\u") || !hex4(&low) || low < 0xdc00 || low > 0xdfff) return false;
                    code = 0x10000 + ((code - 0xd800) << 10) + (low - 0xdc00);
                }
                append_utf8(out, code);
                break;
            }
            default: return false;
            }
        }
        return false;
    }

    [[nodiscard]] bool number(Value* out)
    {
        const size_t start = m_at;
        if (m_at < m_text.size() && m_text[m_at] == '-') ++m_at;
        while (m_at < m_text.size()) {
            const char c = m_text[m_at];
            const bool part = (c >= '0' && c <= '9') || c == '.' || c == 'e' || c == 'E' || c == '+' || c == '-';
            if (!part) break;
            ++m_at;
        }
        if (m_at == start) return false;
        const std::string digits(m_text.substr(start, m_at - start));
        char*             end = nullptr;
        out->m_number = std::strtod(digits.c_str(), &end);
        if (end == nullptr || *end != '\0') return false;
        out->m_type = Value::Type::Number;
        return true;
    }

    std::string_view m_text;
    size_t           m_at = 0;
};

bool parse(std::string_view text, Value* out)
{
    Value  parsed;
    Parser parser(text);
    if (!parser.document(&parsed)) {
        *out = Value();
        return false;
    }
    *out = std::move(parsed);
    return true;
}

}  // namespace sm2::json
