#include "addons/json_lite.hpp"

#include <cstdlib>

namespace oge {

const JsonValue* JsonValue::Get(const std::string& key) const {
    if (type != Type::Object) return nullptr;
    for (const auto& m : members) {
        if (m.first == key) return &m.second;
    }
    return nullptr;
}

std::string JsonValue::GetString(const std::string& key, const std::string& fallback) const {
    const JsonValue* v = Get(key);
    return (v && v->type == Type::String) ? v->str : fallback;
}

double JsonValue::GetNumber(const std::string& key, double fallback) const {
    const JsonValue* v = Get(key);
    return (v && v->type == Type::Number) ? v->number : fallback;
}

namespace {

struct Parser {
    const std::string& s;
    size_t i = 0;
    std::string err;
    int depth = 0;

    void Ws() {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) ++i;
    }
    bool Fail(const char* m) {
        if (err.empty()) err = std::string(m) + " (posicion " + std::to_string(i) + ")";
        return false;
    }
    static void AppendUtf8(std::string& o, uint32_t cp) {
        if (cp < 0x80) {
            o.push_back(static_cast<char>(cp));
        } else if (cp < 0x800) {
            o.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            o.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp < 0x10000) {
            o.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            o.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            o.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else {
            o.push_back(static_cast<char>(0xF0 | (cp >> 18)));
            o.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            o.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            o.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }
    bool Hex4(uint32_t& out) {
        if (i + 4 > s.size()) return Fail("escape \\u incompleto");
        out = 0;
        for (int k = 0; k < 4; ++k) {
            const char c = s[i++];
            out <<= 4;
            if (c >= '0' && c <= '9') out |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') out |= static_cast<uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') out |= static_cast<uint32_t>(c - 'A' + 10);
            else return Fail("escape \\u invalido");
        }
        return true;
    }
    bool String(std::string& out) {
        ++i; // opening quote
        out.clear();
        while (i < s.size()) {
            const char c = s[i++];
            if (c == '"') return true;
            if (c != '\\') { out.push_back(c); continue; }
            if (i >= s.size()) break;
            const char e = s[i++];
            switch (e) {
            case '"': out.push_back('"'); break;
            case '\\': out.push_back('\\'); break;
            case '/': out.push_back('/'); break;
            case 'b': out.push_back('\b'); break;
            case 'f': out.push_back('\f'); break;
            case 'n': out.push_back('\n'); break;
            case 'r': out.push_back('\r'); break;
            case 't': out.push_back('\t'); break;
            case 'u': {
                uint32_t cp = 0;
                if (!Hex4(cp)) return false;
                if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < s.size() && s[i] == '\\' && s[i + 1] == 'u') {
                    i += 2;
                    uint32_t lo = 0;
                    if (!Hex4(lo)) return false;
                    if (lo >= 0xDC00 && lo <= 0xDFFF) cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                }
                AppendUtf8(out, cp);
                break;
            }
            default: return Fail("escape invalido");
            }
        }
        return Fail("texto sin cerrar");
    }
    bool Value(JsonValue& v) {
        Ws();
        if (i >= s.size()) return Fail("fin inesperado");
        if (++depth > 200) return Fail("demasiado anidado");
        bool ok = true;
        const char c = s[i];
        if (c == '{') {
            v.type = JsonValue::Type::Object;
            ++i;
            Ws();
            if (i < s.size() && s[i] == '}') { ++i; --depth; return true; }
            while (true) {
                Ws();
                if (i >= s.size() || s[i] != '"') { ok = Fail("se esperaba una clave"); break; }
                std::string key;
                if (!String(key)) { ok = false; break; }
                Ws();
                if (i >= s.size() || s[i] != ':') { ok = Fail("se esperaba ':'"); break; }
                ++i;
                v.members.emplace_back(std::move(key), JsonValue{});
                if (!Value(v.members.back().second)) { ok = false; break; }
                Ws();
                if (i < s.size() && s[i] == ',') { ++i; continue; }
                if (i < s.size() && s[i] == '}') { ++i; break; }
                ok = Fail("se esperaba ',' o '}'");
                break;
            }
        } else if (c == '[') {
            v.type = JsonValue::Type::Array;
            ++i;
            Ws();
            if (i < s.size() && s[i] == ']') { ++i; --depth; return true; }
            while (true) {
                v.items.emplace_back();
                if (!Value(v.items.back())) { ok = false; break; }
                Ws();
                if (i < s.size() && s[i] == ',') { ++i; continue; }
                if (i < s.size() && s[i] == ']') { ++i; break; }
                ok = Fail("se esperaba ',' o ']'");
                break;
            }
        } else if (c == '"') {
            v.type = JsonValue::Type::String;
            ok = String(v.str);
        } else if (s.compare(i, 4, "true") == 0) {
            v.type = JsonValue::Type::Bool; v.boolean = true; i += 4;
        } else if (s.compare(i, 5, "false") == 0) {
            v.type = JsonValue::Type::Bool; v.boolean = false; i += 5;
        } else if (s.compare(i, 4, "null") == 0) {
            v.type = JsonValue::Type::Null; i += 4;
        } else if (c == '-' || (c >= '0' && c <= '9')) {
            const char* begin = s.c_str() + i;
            char* end = nullptr;
            v.type = JsonValue::Type::Number;
            v.number = std::strtod(begin, &end);
            if (end == begin) ok = Fail("numero invalido");
            else i += static_cast<size_t>(end - begin);
        } else {
            ok = Fail("caracter inesperado");
        }
        --depth;
        return ok;
    }
};

} // namespace

bool ParseJson(const std::string& text, JsonValue& out, std::string* outError) {
    out = JsonValue{};
    Parser p{text};
    // Skip a UTF-8 BOM (Notepad likes to add one)
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF &&
        static_cast<unsigned char>(text[1]) == 0xBB && static_cast<unsigned char>(text[2]) == 0xBF) {
        p.i = 3;
    }
    bool ok = p.Value(out);
    if (ok) {
        p.Ws();
        if (p.i != text.size()) ok = p.Fail("texto sobrante");
    }
    if (!ok) {
        if (outError) *outError = "JSON invalido: " + p.err;
        out = JsonValue{};
    }
    return ok;
}

} // namespace oge
