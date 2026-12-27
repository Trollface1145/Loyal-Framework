#pragma once
/*
 * Loyal LMSL blueprint parser (.loyalbp)
 *
 * This file only parses and validates blueprints.  It never interprets a
 * template at runtime.  loyal_cpp_engine.hpp turns the AST below into plain
 * C++17 functions/structs; the host remains a native Win32 executable.
 */
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <system_error>
#include <vector>
#include "loyal_types.hpp"

namespace loyal
{
    inline std::string bp_trim(const std::string &s)
    {
        size_t a = s.find_first_not_of(" \t\r\n");
        if (a == std::string::npos)
            return "";
        size_t b = s.find_last_not_of(" \t\r\n");
        return s.substr(a, b - a + 1);
    }

    inline std::string bp_lower(std::string s)
    {
        std::transform(s.begin(), s.end(), s.begin(),
                       [](unsigned char c)
                       { return (char)std::tolower(c); });
        return s;
    }

    inline bool bp_is_ident(const std::string &s)
    {
        if (s.empty())
            return false;
        if (!(std::isalpha((unsigned char)s[0]) || s[0] == '_'))
            return false;
        for (unsigned char c : s)
            if (!(std::isalnum(c) || c == '_'))
                return false;
        return true;
    }

    inline bool bp_is_name(const std::string &s)
    {
        if (s.empty())
            return false;
        for (unsigned char c : s)
            if (!(std::isalnum(c) || c == '_' || c == '-'))
                return false;
        return true;
    }

    inline bool bp_is_cpp_keyword(const std::string &s)
    {
        static const std::set<std::string> keywords = {
            "alignas", "alignof", "and", "and_eq", "asm", "auto", "bitand",
            "bitor", "bool", "break", "case", "catch", "char", "char16_t",
            "char32_t", "class", "compl", "concept", "const", "constexpr",
            "const_cast", "continue", "co_await", "co_return", "co_yield",
            "decltype", "default", "delete", "do", "double", "dynamic_cast",
            "else", "enum", "explicit", "export", "extern", "false", "float",
            "for", "friend", "goto", "if", "inline", "int", "long", "mutable",
            "namespace", "new", "noexcept", "not", "not_eq", "nullptr",
            "operator", "or", "or_eq", "private", "protected", "public",
            "register", "reinterpret_cast", "requires", "return", "short",
            "signed", "sizeof", "static", "static_assert", "static_cast",
            "struct", "switch", "template", "this", "thread_local", "throw",
            "true", "try", "typedef", "typeid", "typename", "union",
            "unsigned", "using", "virtual", "void", "volatile", "wchar_t",
            "while", "xor", "xor_eq"};
        return keywords.count(s) != 0;
    }

    inline bool bp_is_reserved_type_name(const std::string &s)
    {
        return bp_is_cpp_keyword(s) || s.rfind("loyal_", 0) == 0 ||
               s == "Context" || s == "RouteResult" || s == "RouteData";
    }

    inline std::string bp_error_text(const std::string &file, int line, int column,
                                     const std::string &msg)
    {
        std::ostringstream os;
        os << file << ":" << line << ":" << column << ": " << msg;
        return os.str();
    }

    inline void bp_add_error(std::vector<std::string> &errors, const std::string &file,
                             int line, int column, const std::string &msg,
                             const std::string &snippet = "")
    {
        std::string full = bp_error_text(file, line, column, msg);
        if (!snippet.empty())
            full += " (near \"" + snippet + "\")";
        errors.push_back(full);
    }

    /* Strip a trailing directive comment (; or //) outside double quotes. */
    /* Strip a C-style block comment from a directive line while carrying
     * the "inside a block comment" state across lines.  Template bodies are
     * read from the original lines, so HTML/CSS comments are preserved. */
    inline std::string bp_strip_block_comment_line(const std::string &s, bool &in_block)
    {
        std::string out;
        size_t i = 0;
        bool in_double = false;
        bool esc = false;
        while (i < s.size())
        {
            if (in_block)
            {
                size_t end = s.find("*/", i);
                if (end == std::string::npos)
                    return out;
                i = end + 2;
                in_block = false;
                continue;
            }
            char c = s[i];
            if (in_double)
            {
                out += c;
                i++;
                if (esc)
                    esc = false;
                else if (c == '\\')
                    esc = true;
                else if (c == '"')
                    in_double = false;
                continue;
            }
            if (c == '"')
            {
                in_double = true;
                out += c;
                i++;
                continue;
            }
            if (s.compare(i, 2, "/*") == 0)
            {
                in_block = true;
                i += 2;
                continue;
            }
            if (s.compare(i, 2, "//") == 0)
                break;
            out += s[i++];
        }
        return out;
    }

    inline std::string bp_strip_directive_comment(const std::string &s)
    {
        bool in_double = false;
        bool esc = false;
        for (size_t i = 0; i < s.size(); ++i)
        {
            char c = s[i];
            if (esc)
            {
                esc = false;
                continue;
            }
            if (in_double)
            {
                if (c == '\\')
                    esc = true;
                else if (c == '"')
                    in_double = false;
                continue;
            }
            if (c == '"')
            {
                in_double = true;
                continue;
            }
            if (c == ';')
                return s.substr(0, i);
            if (c == '/' && i + 1 < s.size() && s[i + 1] == '/')
                return s.substr(0, i);
        }
        return s;
    }

    inline bool bp_parse_quoted(const std::string &s, size_t &pos, std::string &out,
                                std::string &err)
    {
        while (pos < s.size() && std::isspace((unsigned char)s[pos]))
            pos++;
        if (pos >= s.size() || s[pos] != '"')
        {
            err = "expected a double-quoted string";
            return false;
        }
        pos++;
        out.clear();
        bool closed = false;
        while (pos < s.size())
        {
            char c = s[pos++];
            if (c == '\\')
            {
                if (pos >= s.size())
                {
                    err = "unterminated escape in string";
                    return false;
                }
                char n = s[pos++];
                if (n == 'n')
                    out += '\n';
                else if (n == 't')
                    out += '\t';
                else if (n == 'r')
                    out += '\r';
                else
                    out += n;
                continue;
            }
            if (c == '"')
            {
                closed = true;
                break;
            }
            out += c;
        }
        if (!closed)
        {
            err = "unterminated string (missing closing '\"')";
            return false;
        }
        return true;
    }

    inline void bp_advance(const std::string &src, size_t from, size_t to,
                           int &line, int &column)
    {
        for (size_t i = from; i < to && i < src.size(); ++i)
        {
            if (src[i] == '\n')
            {
                line++;
                column = 1;
            }
            else
                column++;
        }
    }

    inline bool bp_parse_template(const std::string &src, const std::string &file,
                                  int start_line, int start_column,
                                  BlueprintTemplate &out,
                                  std::vector<std::string> &errors)
    {
        out.nodes.clear();
        out.line = start_line;
        out.column = start_column;

        size_t pos = 0;
        int line = start_line;
        int column = start_column;
        size_t text_start = 0;
        int text_line = line;
        int text_column = column;

        auto flush_text = [&](size_t end)
        {
            if (end > text_start)
            {
                BlueprintNode n;
                n.kind = BlueprintNodeKind::Text;
                n.text = src.substr(text_start, end - text_start);
                n.line = text_line;
                n.column = text_column;
                out.nodes.push_back(n);
            }
        };

        while (pos < src.size())
        {
            if (src.compare(pos, 3, "{{{") == 0)
            {
                flush_text(pos);
                size_t close = src.find("}}}", pos + 3);
                if (close == std::string::npos)
                {
                    bp_add_error(errors, file, line, column,
                                 "unterminated raw interpolation: expected '}}}'");
                    return false;
                }
                std::string expr = bp_trim(src.substr(pos + 3, close - (pos + 3)));
                if (!bp_is_ident(expr))
                {
                    bp_add_error(errors, file, line, column,
                                 "invalid raw interpolation name \"" + expr + "\"");
                    return false;
                }
                BlueprintNode n;
                n.kind = BlueprintNodeKind::Raw;
                n.text = expr;
                n.line = line;
                n.column = column;
                out.nodes.push_back(n);

                int ol = line, oc = column;
                bp_advance(src, pos, close + 3, line, column);
                (void)ol;
                (void)oc;
                pos = close + 3;
                text_start = pos;
                text_line = line;
                text_column = column;
                continue;
            }

            if (src.compare(pos, 2, "{{") == 0)
            {
                flush_text(pos);
                size_t close = src.find("}}", pos + 2);
                if (close == std::string::npos)
                {
                    bp_add_error(errors, file, line, column,
                                 "unterminated interpolation: expected '}}'");
                    return false;
                }
                std::string expr = bp_trim(src.substr(pos + 2, close - (pos + 2)));
                if (expr.empty())
                {
                    bp_add_error(errors, file, line, column, "empty '{{ }}' interpolation");
                    return false;
                }

                BlueprintNode n;
                n.line = line;
                n.column = column;

                if (expr.rfind("slot:", 0) == 0)
                {
                    std::string name = bp_trim(expr.substr(5));
                    if (!bp_is_ident(name))
                    {
                        bp_add_error(errors, file, line, column,
                                     "invalid slot name \"" + name + "\"");
                        return false;
                    }
                    n.kind = BlueprintNodeKind::Slot;
                    n.text = name;
                }
                else if (expr[0] == '>')
                {
                    std::string rest = bp_trim(expr.substr(1));
                    size_t p = 0;
                    while (p < rest.size() &&
                           (std::isalnum((unsigned char)rest[p]) || rest[p] == '_' || rest[p] == '-'))
                        p++;
                    std::string name = rest.substr(0, p);
                    if (!bp_is_name(name))
                    {
                        bp_add_error(errors, file, line, column,
                                     "invalid component name in '{{> ... }}'");
                        return false;
                    }
                    n.kind = BlueprintNodeKind::Component;
                    n.text = name;

                    while (p < rest.size())
                    {
                        while (p < rest.size() && std::isspace((unsigned char)rest[p]))
                            p++;
                        if (p >= rest.size())
                            break;
                        size_t ap = p;
                        while (p < rest.size() &&
                               (std::isalnum((unsigned char)rest[p]) || rest[p] == '_' || rest[p] == '-'))
                            p++;
                        std::string key = rest.substr(ap, p - ap);
                        if (!bp_is_name(key))
                        {
                            bp_add_error(errors, file, line, column,
                                         "invalid component argument name");
                            return false;
                        }
                        while (p < rest.size() && std::isspace((unsigned char)rest[p]))
                            p++;
                        if (p >= rest.size() || rest[p] != '=')
                        {
                            bp_add_error(errors, file, line, column,
                                         "component argument \"" + key + "\" needs '=\"value\"'");
                            return false;
                        }
                        p++;
                        std::string value;
                        std::string why;
                        if (!bp_parse_quoted(rest, p, value, why))
                        {
                            bp_add_error(errors, file, line, column,
                                         "component argument \"" + key + "\": " + why);
                            return false;
                        }
                        for (const auto &kv : n.args)
                        {
                            if (kv.first == key)
                            {
                                bp_add_error(errors, file, line, column,
                                             "duplicate component argument \"" + key + "\"");
                                return false;
                            }
                        }
                        n.args.push_back({key, value});
                    }
                }
                else
                {
                    if (!bp_is_ident(expr))
                    {
                        bp_add_error(errors, file, line, column,
                                     "invalid interpolation name \"" + expr +
                                         "\" (allowed: {{ name }}, {{{ name }}}, "
                                         "{{ slot:name }}, {{> component ... }})");
                        return false;
                    }
                    n.kind = BlueprintNodeKind::Var;
                    n.text = expr;
                }

                out.nodes.push_back(n);
                bp_advance(src, pos, close + 2, line, column);
                pos = close + 2;
                text_start = pos;
                text_line = line;
                text_column = column;
                continue;
            }

            pos++;
        }
        flush_text(src.size());
        return true;
    }

    inline bool bp_path_has_parent(const std::filesystem::path &p)
    {
        for (const auto &part : p)
        {
            if (part == "..")
                return true;
        }
        return false;
    }

    inline bool bp_path_within(const std::filesystem::path &child,
                               const std::filesystem::path &root)
    {
        std::error_code ec;
        auto rel = std::filesystem::relative(child, root, ec);
        if (ec || rel.empty())
            return false;
        auto it = rel.begin();
        if (it != rel.end() && *it == "..")
            return false;
        return true;
    }

    inline bool bp_resolve_path(const std::filesystem::path &base,
                                const std::string &rel_text,
                                const std::filesystem::path &root,
                                std::filesystem::path &canonical_out,
                                std::string &display_out,
                                std::string &err)
    {
        std::string rel = bp_trim(rel_text);
        if (rel.empty())
        {
            err = "blueprint path is empty";
            return false;
        }
        std::filesystem::path p(rel);
        if (p.is_absolute() || p.has_root_name() || p.has_root_directory())
        {
            err = "blueprint path must be relative (absolute paths are forbidden): \"" + rel + "\"";
            return false;
        }
        if (bp_path_has_parent(p))
        {
            err = "blueprint path must not contain '..': \"" + rel + "\"";
            return false;
        }
        std::string ext = bp_lower(p.extension().string());
        if (ext != ".loyalbp")
        {
            err = "blueprint file must use the .loyalbp extension: \"" + rel + "\"";
            return false;
        }

        std::error_code ec;
        auto candidate = std::filesystem::weakly_canonical(base / p, ec);
        if (ec)
            candidate = std::filesystem::absolute(base / p, ec).lexically_normal();
        if (!std::filesystem::exists(candidate))
        {
            err = "blueprint file not found: \"" + rel + "\"";
            return false;
        }
        if (!std::filesystem::is_regular_file(candidate))
        {
            err = "blueprint path is not a regular file: \"" + rel + "\"";
            return false;
        }
        if (!bp_path_within(candidate, root))
        {
            err = "blueprint path escapes the project directory: \"" + rel + "\"";
            return false;
        }
        canonical_out = candidate;
        std::error_code rec;
        auto disp = std::filesystem::relative(candidate, root, rec);
        display_out = rec ? rel : disp.generic_string();
        return true;
    }

    struct BPParseOutput
    {
        BlueprintDef def;
        std::string extends_path;
        int extends_line = 1;
        int extends_column = 1;
    };

    inline bool bp_parse_header_sequence(const std::string &rest, const std::string &file,
                                         int line, int column, std::string &out_name,
                                         std::vector<std::string> &errors)
    {
        std::string r = bp_trim(rest);
        size_t p = 0;
        while (p < r.size() && (std::isalnum((unsigned char)r[p]) || r[p] == '_' || r[p] == '-'))
            p++;
        out_name = r.substr(0, p);
        if (!bp_is_name(out_name))
        {
            bp_add_error(errors, file, line, column, "invalid blueprint name");
            return false;
        }
        if (!bp_trim(r.substr(p)).empty())
        {
            bp_add_error(errors, file, line, column,
                         "unexpected text after blueprint name \"" + out_name + "\"");
            return false;
        }
        return true;
    }

    inline bool bp_parse_file(const std::string &path, const std::string &display,
                              BPParseOutput &out, std::vector<std::string> &errors)
    {
        std::ifstream in(path, std::ios::binary);
        if (!in.is_open())
        {
            bp_add_error(errors, display, 1, 1, "cannot open blueprint file");
            return false;
        }
        std::vector<std::string> lines;
        std::string line;
        while (std::getline(in, line))
        {
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            lines.push_back(line);
        }

        BlueprintDef &def = out.def;
        def.file = display;
        bool has_name = false;
        bool has_mount = false;
        bool has_extends = false;
        bool ok = true;
        bool in_block_comment = false;

        auto dup_check = [&](const std::vector<BlueprintLayout> &v, const std::string &name,
                             int ln, int col, const char *kind)
        {
            for (const auto &x : v)
                if (x.name == name)
                {
                    bp_add_error(errors, display, ln, col,
                                 std::string("duplicate ") + kind + " \"" + name + "\"");
                    return true;
                }
            return false;
        };
        auto dup_view = [&](const std::string &name, int ln, int col)
        {
            for (const auto &x : def.views)
                if (x.name == name)
                {
                    bp_add_error(errors, display, ln, col, "duplicate view \"" + name + "\"");
                    return true;
                }
            return false;
        };
        auto dup_component = [&](const std::string &name, int ln, int col)
        {
            for (const auto &x : def.components)
                if (x.name == name)
                {
                    bp_add_error(errors, display, ln, col,
                                 "duplicate component \"" + name + "\"");
                    return true;
                }
            return false;
        };
        auto dup_class = [&](const std::string &name, int ln, int col)
        {
            for (const auto &x : def.classes)
                if (x.name == name)
                {
                    bp_add_error(errors, display, ln, col, "duplicate class \"" + name + "\"");
                    return true;
                }
            return false;
        };

        for (size_t i = 0; i < lines.size(); ++i)
        {
            int ln = (int)i + 1;
            std::string clean = bp_trim(bp_strip_directive_comment(
                bp_strip_block_comment_line(lines[i], in_block_comment)));
            if (clean.empty())
                continue;

            int col = 1;
            for (size_t k = 0; k < lines[i].size(); ++k)
            {
                if (!std::isspace((unsigned char)lines[i][k]))
                {
                    col = (int)k + 1;
                    break;
                }
            }

            if (clean.rfind("blueprint:", 0) == 0)
            {
                if (has_name)
                {
                    bp_add_error(errors, display, ln, col, "duplicate blueprint: declaration");
                    ok = false;
                    continue;
                }
                std::string name;
                if (bp_parse_header_sequence(clean.substr(10), display, ln,
                                             col + 10, name, errors))
                {
                    def.name = name;
                    has_name = true;
                }
                else
                    ok = false;
                continue;
            }

            if (clean.rfind("mount:", 0) == 0)
            {
                if (has_mount)
                {
                    bp_add_error(errors, display, ln, col, "duplicate mount: declaration");
                    ok = false;
                    continue;
                }
                size_t p = 6;
                std::string value, why;
                if (!bp_parse_quoted(clean, p, value, why))
                {
                    bp_add_error(errors, display, ln, col, "mount: " + why);
                    ok = false;
                    continue;
                }
                if (!bp_trim(clean.substr(p)).empty())
                {
                    bp_add_error(errors, display, ln, col,
                                 "unexpected text after mount value");
                    ok = false;
                    continue;
                }
                def.mount = bp_trim(value);
                has_mount = true;
                continue;
            }

            if (clean.rfind("extends", 0) == 0 &&
                (clean.size() == 7 || std::isspace((unsigned char)clean[7])))
            {
                if (has_extends)
                {
                    bp_add_error(errors, display, ln, col, "duplicate extends declaration");
                    ok = false;
                    continue;
                }
                size_t p = 7;
                while (p < clean.size() && std::isspace((unsigned char)clean[p]))
                    p++;
                if (clean.compare(p, 9, "blueprint") != 0)
                {
                    bp_add_error(errors, display, ln, col, "expected 'extends blueprint=\"...\"'");
                    ok = false;
                    continue;
                }
                p += 9;
                while (p < clean.size() && std::isspace((unsigned char)clean[p]))
                    p++;
                if (p >= clean.size() || clean[p] != '=')
                {
                    bp_add_error(errors, display, ln, col, "expected '=' after extends blueprint");
                    ok = false;
                    continue;
                }
                p++;
                std::string value, why;
                if (!bp_parse_quoted(clean, p, value, why))
                {
                    bp_add_error(errors, display, ln, col, "extends: " + why);
                    ok = false;
                    continue;
                }
                if (!bp_trim(clean.substr(p)).empty())
                {
                    bp_add_error(errors, display, ln, col,
                                 "unexpected text after extends value");
                    ok = false;
                    continue;
                }
                out.extends_path = bp_trim(value);
                out.extends_line = ln;
                out.extends_column = col;
                has_extends = true;
                continue;
            }

            /* Block headers: layout/view/component/class.  The block body is
             * every following line until a line that contains only '}'. */
            std::string kind;
            std::string rest;
            if (clean.rfind("layout:", 0) == 0)
            {
                kind = "layout";
                rest = clean.substr(7);
            }
            else if (clean.rfind("view:", 0) == 0)
            {
                kind = "view";
                rest = clean.substr(5);
            }
            else if (clean.rfind("component:", 0) == 0)
            {
                kind = "component";
                rest = clean.substr(10);
            }
            else if (clean.rfind("class:", 0) == 0)
            {
                kind = "class";
                rest = clean.substr(6);
            }

            if (!kind.empty())
            {
                size_t brace = rest.rfind('{');
                if (brace == std::string::npos || !bp_trim(rest.substr(brace + 1)).empty())
                {
                    bp_add_error(errors, display, ln, col,
                                 kind + ": block must end with '{' on the same line");
                    ok = false;
                    continue;
                }
                std::string head = bp_trim(rest.substr(0, brace));
                std::string name;
                std::string extends_layout;

                if (kind == "view")
                {
                    size_t p = 0;
                    while (p < head.size() &&
                           (std::isalnum((unsigned char)head[p]) || head[p] == '_' || head[p] == '-'))
                        p++;
                    name = head.substr(0, p);
                    std::string tail = bp_trim(head.substr(p));
                    if (!bp_is_name(name))
                    {
                        bp_add_error(errors, display, ln, col, "invalid view name");
                        ok = false;
                        continue;
                    }
                    if (!tail.empty())
                    {
                        if (tail.rfind("extends", 0) != 0)
                        {
                            bp_add_error(errors, display, ln, col,
                                         "unexpected text after view name \"" + name + "\"");
                            ok = false;
                            continue;
                        }
                        size_t q = 7;
                        while (q < tail.size() && std::isspace((unsigned char)tail[q]))
                            q++;
                        if (tail.compare(q, 6, "layout") != 0)
                        {
                            bp_add_error(errors, display, ln, col,
                                         "expected 'extends layout=\"name\"'");
                            ok = false;
                            continue;
                        }
                        q += 6;
                        while (q < tail.size() && std::isspace((unsigned char)tail[q]))
                            q++;
                        if (q >= tail.size() || tail[q] != '=')
                        {
                            bp_add_error(errors, display, ln, col,
                                         "expected '=' after extends layout");
                            ok = false;
                            continue;
                        }
                        q++;
                        std::string why;
                        if (!bp_parse_quoted(tail, q, extends_layout, why))
                        {
                            bp_add_error(errors, display, ln, col, "extends layout: " + why);
                            ok = false;
                            continue;
                        }
                        if (!bp_trim(tail.substr(q)).empty())
                        {
                            bp_add_error(errors, display, ln, col,
                                         "unexpected text after extends layout");
                            ok = false;
                            continue;
                        }
                    }
                }
                else
                {
                    name = bp_trim(head);
                    if (kind == "class")
                    {
                        if (!bp_is_ident(name) || bp_is_reserved_type_name(name))
                        {
                            bp_add_error(errors, display, ln, col,
                                         "class name must be a valid, non-reserved C++ identifier: \"" + name + "\"");
                            ok = false;
                            continue;
                        }
                    }
                    else if (!bp_is_name(name))
                    {
                        bp_add_error(errors, display, ln, col,
                                     "invalid " + kind + " name \"" + name + "\"");
                        ok = false;
                        continue;
                    }
                }

                std::vector<std::string> body;
                size_t j = i + 1;
                bool closed = false;
                int brace_depth = 0;
                for (; j < lines.size(); ++j)
                {
                    std::string raw_line = lines[j];
                    if (brace_depth == 0 && bp_trim(raw_line) == "}")
                    {
                        closed = true;
                        break;
                    }
                    for (char c : raw_line)
                    {
                        if (c == '{')
                            brace_depth++;
                        else if (c == '}')
                            brace_depth--;
                    }
                    if (brace_depth < 0)
                    {
                        bp_add_error(errors, display, (int)j + 1, 1,
                                     "unexpected '}' inside " + kind +
                                         " block (for a literal brace, keep it on the same line as text)");
                        ok = false;
                        break;
                    }
                    body.push_back(raw_line);
                }
                if (!closed)
                {
                    if (brace_depth >= 0)
                        bp_add_error(errors, display, ln, col,
                                     "unterminated " + kind + " block (expected '}' at column 1)");
                    ok = false;
                    break;
                }

                std::string body_src;
                for (size_t k = 0; k < body.size(); ++k)
                {
                    body_src += body[k];
                    if (k + 1 < body.size())
                        body_src += "\n";
                }

                if (kind == "class")
                {
                    BlueprintClass cls;
                    cls.name = name;
                    cls.file = display;
                    cls.line = ln;
                    cls.column = col;
                    std::set<std::string> field_names;
                    std::set<std::string> route_keys;
                    for (size_t k = 0; k < body.size(); ++k)
                    {
                        int bl = (int)j - (int)body.size() + (int)k + 1;
                        std::string b = bp_trim(bp_strip_directive_comment(body[k]));
                        if (b.empty())
                            continue;
                        if (b.rfind("field", 0) == 0 &&
                            (b.size() == 5 || std::isspace((unsigned char)b[5])))
                        {
                            std::istringstream is(b.substr(5));
                            std::string fname, ftype, extra;
                            is >> fname >> ftype >> extra;
                            if (fname.empty() || ftype.empty() || !extra.empty())
                            {
                                bp_add_error(errors, display, bl, 1,
                                             "field syntax is: field <name> <type>");
                                ok = false;
                                continue;
                            }
                            if (!bp_is_ident(fname))
                            {
                                bp_add_error(errors, display, bl, 1,
                                             "invalid field name \"" + fname + "\"");
                                ok = false;
                                continue;
                            }
                            if (bp_is_reserved_type_name(fname))
                            {
                                bp_add_error(errors, display, bl, 1,
                                             "field name is a reserved C++ identifier: \"" + fname + "\"");
                                ok = false;
                                continue;
                            }
                            static const std::map<std::string, std::string> types = {
                                {"ib", "int16_t"}, {"lib", "int64_t"}, {"fb", "float"},
                                {"db", "double"}, {"sb", "std::string"},
                                {"lsb", "std::wstring"}};
                            auto tit = types.find(ftype);
                            if (tit == types.end())
                            {
                                bp_add_error(errors, display, bl, 1,
                                             "unknown field type \"" + ftype +
                                                 "\" (allowed: ib, lib, fb, db, sb, lsb)");
                                ok = false;
                                continue;
                            }
                            if (!field_names.insert(fname).second)
                            {
                                bp_add_error(errors, display, bl, 1,
                                             "duplicate field \"" + fname + "\"");
                                ok = false;
                                continue;
                            }
                            BlueprintField f;
                            f.name = fname;
                            f.type = ftype;
                            f.cpp_type = tit->second;
                            cls.fields.push_back(f);
                            continue;
                        }

                        if (b.rfind("route", 0) == 0 &&
                            (b.size() == 5 || std::isspace((unsigned char)b[5])))
                        {
                            size_t p = 5;
                            while (p < b.size() && std::isspace((unsigned char)b[p]))
                                p++;
                            size_t ms = p;
                            while (p < b.size() && std::isalpha((unsigned char)b[p]))
                                p++;
                            std::string method = bp_lower(b.substr(ms, p - ms));
                            while (p < b.size() && std::isspace((unsigned char)b[p]))
                                p++;
                            if (p >= b.size() || b[p] != ':')
                            {
                                bp_add_error(errors, display, bl, 1,
                                             "route syntax is: route get:\"/path\" -> view:\"name\"");
                                ok = false;
                                continue;
                            }
                            p++;
                            std::string path_value, why;
                            if (!bp_parse_quoted(b, p, path_value, why))
                            {
                                bp_add_error(errors, display, bl, 1, "route path: " + why);
                                ok = false;
                                continue;
                            }
                            while (p < b.size() && std::isspace((unsigned char)b[p]))
                                p++;
                            if (b.compare(p, 2, "->") != 0)
                            {
                                bp_add_error(errors, display, bl, 1,
                                             "route syntax is: route get:\"/path\" -> view:\"name\"");
                                ok = false;
                                continue;
                            }
                            p += 2;
                            while (p < b.size() && std::isspace((unsigned char)b[p]))
                                p++;
                            if (b.compare(p, 4, "view") != 0)
                            {
                                bp_add_error(errors, display, bl, 1,
                                             "route target must be view:\"name\"");
                                ok = false;
                                continue;
                            }
                            p += 4;
                            while (p < b.size() && std::isspace((unsigned char)b[p]))
                                p++;
                            if (p >= b.size() || b[p] != ':')
                            {
                                bp_add_error(errors, display, bl, 1, "expected ':' after view");
                                ok = false;
                                continue;
                            }
                            p++;
                            std::string view_value;
                            if (!bp_parse_quoted(b, p, view_value, why))
                            {
                                bp_add_error(errors, display, bl, 1, "route view: " + why);
                                ok = false;
                                continue;
                            }
                            if (!bp_trim(b.substr(p)).empty())
                            {
                                bp_add_error(errors, display, bl, 1,
                                             "unexpected text after route view");
                                ok = false;
                                continue;
                            }
                            if (method != "get" && method != "post")
                            {
                                bp_add_error(errors, display, bl, 1,
                                             "route method must be get or post");
                                ok = false;
                                continue;
                            }
                            std::string key = method + " " + path_value;
                            if (!route_keys.insert(key).second)
                            {
                                bp_add_error(errors, display, bl, 1,
                                             "duplicate controller route \"" + key + "\"");
                                ok = false;
                                continue;
                            }
                            BlueprintRoute r;
                            r.method = method == "get" ? "GET" : "POST";
                            r.local_path = path_value;
                            r.view = view_value;
                            r.class_name = name;
                            r.file = display;
                            r.line = bl;
                            r.column = 1;
                            cls.routes.push_back(r);
                            continue;
                        }

                        bp_add_error(errors, display, bl, 1,
                                     "unknown class member (allowed: field, route)");
                        ok = false;
                    }
                    if (!dup_class(name, ln, col))
                        def.classes.push_back(cls);
                    else
                        ok = false;
                }
                else
                {
                    BlueprintTemplate tpl;
                    if (!bp_parse_template(body_src, display, (int)j - (int)body.size() + 1,
                                           1, tpl, errors))
                        ok = false;

                    if (kind == "layout")
                    {
                        BlueprintLayout x;
                        x.name = name;
                        x.body = tpl;
                        x.file = display;
                        x.line = ln;
                        x.column = col;
                        if (!dup_check(def.layouts, name, ln, col, "layout"))
                            def.layouts.push_back(x);
                        else
                            ok = false;
                    }
                    else if (kind == "view")
                    {
                        BlueprintView x;
                        x.name = name;
                        x.layout = extends_layout;
                        x.body = tpl;
                        x.file = display;
                        x.line = ln;
                        x.column = col;
                        if (!dup_view(name, ln, col))
                            def.views.push_back(x);
                        else
                            ok = false;
                    }
                    else if (kind == "component")
                    {
                        BlueprintComponent x;
                        x.name = name;
                        x.body = tpl;
                        x.file = display;
                        x.line = ln;
                        x.column = col;
                        if (!dup_component(name, ln, col))
                            def.components.push_back(x);
                        else
                            ok = false;
                    }
                }

                i = j;
                continue;
            }

            bp_add_error(errors, display, ln, col, "unknown top-level blueprint directive");
            ok = false;
        }

        if (!has_name)
        {
            bp_add_error(errors, display, 1, 1, "missing 'blueprint:<name>' declaration");
            ok = false;
        }
        /* Keep parsing/collecting diagnostics even when this file has errors;
         * bp_load_program() refuses to produce artifacts if any error exists. */
        (void)ok;
        return true;
    }

    inline std::string bp_normalize_mount(const std::string &raw, std::string &err)
    {
        std::string s = bp_trim(raw);
        if (s.empty() || s == "/")
            return "";
        if (s[0] != '/')
        {
            err = "mount must start with '/': \"" + raw + "\"";
            return "";
        }
        std::vector<std::string> parts;
        std::string cur;
        for (size_t i = 0; i < s.size(); ++i)
        {
            char c = s[i];
            if (c == '/')
            {
                if (!cur.empty())
                {
                    parts.push_back(cur);
                    cur.clear();
                }
                continue;
            }
            if (c == '?' || c == '#' || std::isspace((unsigned char)c))
            {
                err = "mount contains a forbidden character: \"" + raw + "\"";
                return "";
            }
            cur += c;
        }
        if (!cur.empty())
            parts.push_back(cur);
        for (const auto &p : parts)
        {
            if (p == ".." || p == ".")
            {
                err = "mount must not contain '.' or '..' segments: \"" + raw + "\"";
                return "";
            }
        }
        std::string out;
        for (const auto &p : parts)
            out += "/" + p;
        return out;
    }

    inline std::string bp_normalize_route_path(const std::string &raw, std::string &err)
    {
        std::string s = bp_trim(raw);
        if (s.empty())
        {
            err = "route path is empty";
            return "";
        }
        if (s[0] != '/')
            s = "/" + s;
        std::vector<std::string> parts;
        std::string cur;
        for (size_t i = 0; i < s.size(); ++i)
        {
            char c = s[i];
            if (c == '/')
            {
                if (!cur.empty())
                {
                    parts.push_back(cur);
                    cur.clear();
                }
                continue;
            }
            if (c == '?' || c == '#' || std::isspace((unsigned char)c))
            {
                err = "route path contains a forbidden character: \"" + raw + "\"";
                return "";
            }
            cur += c;
        }
        if (!cur.empty())
            parts.push_back(cur);
        for (const auto &p : parts)
        {
            if (p == ".." || p == ".")
            {
                err = "route path must not contain '.' or '..' segments: \"" + raw + "\"";
                return "";
            }
        }
        std::string out;
        for (const auto &p : parts)
            out += "/" + p;
        return out.empty() ? "/" : out;
    }

    inline std::string bp_join_mount(const std::string &mount, const std::string &route)
    {
        if (mount.empty())
            return route;
        if (route == "/")
            return mount;
        return mount + route;
    }

    inline BlueprintLayout *bp_find_layout(std::vector<BlueprintLayout> &v, const std::string &name)
    {
        for (auto &x : v)
            if (x.name == name)
                return &x;
        return nullptr;
    }
    inline BlueprintView *bp_find_view(std::vector<BlueprintView> &v, const std::string &name)
    {
        for (auto &x : v)
            if (x.name == name)
                return &x;
        return nullptr;
    }
    inline BlueprintComponent *bp_find_component(std::vector<BlueprintComponent> &v,
                                                 const std::string &name)
    {
        for (auto &x : v)
            if (x.name == name)
                return &x;
        return nullptr;
    }
    inline BlueprintClass *bp_find_class(std::vector<BlueprintClass> &v, const std::string &name)
    {
        for (auto &x : v)
            if (x.name == name)
                return &x;
        return nullptr;
    }

    inline void bp_merge_def(BlueprintDef &base, const BlueprintDef &child)
    {
        std::string mount = child.mount.empty() ? base.mount : child.mount;
        std::vector<BlueprintLayout> layouts = base.layouts;
        std::vector<BlueprintView> views = base.views;
        std::vector<BlueprintComponent> components = base.components;
        std::vector<BlueprintClass> classes = base.classes;

        for (const auto &x : child.layouts)
        {
            if (auto *old = bp_find_layout(layouts, x.name))
                *old = x;
            else
                layouts.push_back(x);
        }
        for (const auto &x : child.views)
        {
            if (auto *old = bp_find_view(views, x.name))
                *old = x;
            else
                views.push_back(x);
        }
        for (const auto &x : child.components)
        {
            if (auto *old = bp_find_component(components, x.name))
                *old = x;
            else
                components.push_back(x);
        }
        for (const auto &x : child.classes)
        {
            if (auto *old = bp_find_class(classes, x.name))
                *old = x;
            else
                classes.push_back(x);
        }

        base.layouts = layouts;
        base.views = views;
        base.components = components;
        base.classes = classes;
        base.mount = mount;
        base.name = child.name;
        base.file = child.file;
    }

    inline bool bp_load_file(const std::filesystem::path &canonical,
                             const std::string &display,
                             const std::filesystem::path &root,
                             std::vector<std::string> &stack,
                             std::vector<std::string> &errors,
                             BlueprintDef &out)
    {
        std::string key = canonical.string();
        for (const auto &x : stack)
        {
            if (x == key)
            {
                std::string chain;
                for (const auto &s : stack)
                    chain += std::filesystem::path(s).filename().string() + " -> ";
                chain += canonical.filename().string();
                bp_add_error(errors, display, 1, 1,
                             "circular blueprint extends/include detected: " + chain);
                return false;
            }
        }
        stack.push_back(key);

        BPParseOutput raw;
        bool ok = bp_parse_file(key, display, raw, errors);

        if (!raw.extends_path.empty())
        {
            std::filesystem::path parent = canonical.parent_path();
            std::filesystem::path base_canonical;
            std::string base_display;
            std::string why;
            if (!bp_resolve_path(parent, raw.extends_path, root, base_canonical,
                                 base_display, why))
            {
                bp_add_error(errors, display, raw.extends_line, raw.extends_column,
                             "extends: " + why);
                ok = false;
            }
            else
            {
                BlueprintDef base;
                if (!bp_load_file(base_canonical, base_display, root, stack, errors, base))
                    ok = false;
                else
                    bp_merge_def(base, raw.def);
                if (ok)
                    out = base;
            }
        }
        else
            out = raw.def;

        stack.pop_back();
        return ok;
    }

    inline void bp_validate_template_refs(const BlueprintDef &def,
                                          const std::vector<BlueprintLayout> &layouts,
                                          const std::vector<BlueprintView> &views,
                                          const std::vector<BlueprintComponent> &components,
                                          std::vector<std::string> &errors)
    {
        (void)def;
        auto layout_exists = [&](const std::string &n)
        {
            for (const auto &x : layouts)
                if (x.name == n)
                    return true;
            return false;
        };
        auto view_exists = [&](const std::string &n)
        {
            for (const auto &x : views)
                if (x.name == n)
                    return true;
            return false;
        };
        auto component_exists = [&](const std::string &n)
        {
            for (const auto &x : components)
                if (x.name == n)
                    return true;
            return false;
        };

        for (const auto &l : layouts)
        {
            for (const auto &n : l.body.nodes)
            {
                if (n.kind == BlueprintNodeKind::Component && !component_exists(n.text))
                    bp_add_error(errors, l.file, n.line, n.column,
                                 "unknown component \"" + n.text + "\"");
                if (n.kind == BlueprintNodeKind::Slot && n.text != "content")
                    bp_add_error(errors, l.file, n.line, n.column,
                                 "unknown layout slot \"" + n.text +
                                     "\" (only slot:content is supported)");
            }
        }

        for (const auto &v : views)
        {
            const BlueprintLayout *layout = nullptr;
            if (!v.layout.empty())
            {
                for (const auto &l : layouts)
                    if (l.name == v.layout)
                    {
                        layout = &l;
                        break;
                    }
                if (!layout)
                {
                    bp_add_error(errors, v.file, v.line, v.column,
                                 "unknown layout \"" + v.layout + "\"");
                }
            }

            bool has_content_slot = false;
            if (layout)
                for (const auto &n : layout->body.nodes)
                    if (n.kind == BlueprintNodeKind::Slot && n.text == "content")
                        has_content_slot = true;
            if (layout && !has_content_slot)
                bp_add_error(errors, v.file, v.line, v.column,
                             "layout \"" + v.layout + "\" has no {{ slot:content }}");

            for (const auto &n : v.body.nodes)
            {
                if (n.kind == BlueprintNodeKind::Component && !component_exists(n.text))
                    bp_add_error(errors, v.file, n.line, n.column,
                                 "unknown component \"" + n.text + "\"");
                if (n.kind == BlueprintNodeKind::Slot)
                    bp_add_error(errors, v.file, n.line, n.column,
                                 "view cannot declare {{ slot:" + n.text +
                                     " }}; only layouts may declare slots");
            }
        }

        for (const auto &c : components)
        {
            for (const auto &n : c.body.nodes)
            {
                if (n.kind == BlueprintNodeKind::Component && !component_exists(n.text))
                    bp_add_error(errors, c.file, n.line, n.column,
                                 "unknown component \"" + n.text + "\"");
                if (n.kind == BlueprintNodeKind::Slot)
                    bp_add_error(errors, c.file, n.line, n.column,
                                 "component cannot declare slots");
            }
        }

        for (const auto &cls : def.classes)
            for (const auto &r : cls.routes)
                if (!view_exists(r.view))
                    bp_add_error(errors, r.file, r.line, r.column,
                                 "controller route targets unknown view \"" + r.view + "\"");
    }

    inline bool bp_load_program(ParseResult &result, const std::string &entry_file)
    {
        if (result.blueprint_includes.empty())
            return true;

        std::error_code ec;
        std::filesystem::path entry = std::filesystem::absolute(entry_file, ec);
        std::filesystem::path root = entry.parent_path();
        if (root.empty())
            root = std::filesystem::current_path(ec);
        root = std::filesystem::weakly_canonical(root, ec);
        if (ec)
            root = std::filesystem::absolute(root, ec).lexically_normal();

        bool all_ok = true;
        BlueprintProgram program;
        std::set<std::string> loaded_paths;
        std::set<std::string> blueprint_names;
        std::vector<BlueprintDef> loaded_defs;

        for (const auto &inc : result.blueprint_includes)
        {
            std::filesystem::path canonical;
            std::string display;
            std::string why;
            if (!bp_resolve_path(root, inc.path, root, canonical, display, why))
            {
                bp_add_error(result.errors, entry.filename().string(), inc.line, inc.column,
                             "include blueprint: " + why);
                all_ok = false;
                continue;
            }
            std::string key = canonical.string();
            if (loaded_paths.count(key))
                continue; /* duplicate import: keep the first declaration only */
            loaded_paths.insert(key);

            std::vector<std::string> stack;
            BlueprintDef def;
            if (!bp_load_file(canonical, display, root, stack, result.errors, def))
            {
                all_ok = false;
                continue;
            }

            std::string mount_err;
            std::string normalized_mount = bp_normalize_mount(def.mount, mount_err);
            if (!mount_err.empty())
            {
                bp_add_error(result.errors, def.file, 1, 1, mount_err);
                all_ok = false;
                continue;
            }
            def.mount = normalized_mount;

            if (!blueprint_names.insert(def.name).second)
            {
                bp_add_error(result.errors, def.file, 1, 1,
                             "duplicate blueprint name \"" + def.name + "\"");
                all_ok = false;
                continue;
            }

            /* Namespace merge: separate top-level blueprints must not silently
             * shadow each other.  Overrides are only allowed through extends. */
            auto add_layouts = [&](const std::vector<BlueprintLayout> &items)
            {
                for (const auto &x : items)
                {
                    if (bp_find_layout(program.layouts, x.name))
                    {
                        bp_add_error(result.errors, x.file, x.line, x.column,
                                     "duplicate layout \"" + x.name + "\" across blueprints");
                        all_ok = false;
                    }
                    else
                        program.layouts.push_back(x);
                }
            };
            auto add_views = [&](const std::vector<BlueprintView> &items)
            {
                for (const auto &x : items)
                {
                    if (bp_find_view(program.views, x.name))
                    {
                        bp_add_error(result.errors, x.file, x.line, x.column,
                                     "duplicate view \"" + x.name + "\" across blueprints");
                        all_ok = false;
                    }
                    else
                        program.views.push_back(x);
                }
            };
            auto add_components = [&](const std::vector<BlueprintComponent> &items)
            {
                for (const auto &x : items)
                {
                    if (bp_find_component(program.components, x.name))
                    {
                        bp_add_error(result.errors, x.file, x.line, x.column,
                                     "duplicate component \"" + x.name + "\" across blueprints");
                        all_ok = false;
                    }
                    else
                        program.components.push_back(x);
                }
            };
            auto add_classes = [&](const std::vector<BlueprintClass> &items)
            {
                for (const auto &x : items)
                {
                    if (bp_find_class(program.classes, x.name))
                    {
                        bp_add_error(result.errors, x.file, x.line, x.column,
                                     "duplicate class \"" + x.name + "\" across blueprints");
                        all_ok = false;
                    }
                    else
                        program.classes.push_back(x);
                }
            };

            add_layouts(def.layouts);
            add_views(def.views);
            add_components(def.components);
            add_classes(def.classes);
            loaded_defs.push_back(def);
        }

        /* Validate template references only after every imported blueprint is
         * known, so a component/view declared in a later blueprint is visible. */
        for (const auto &def : loaded_defs)
            bp_validate_template_refs(def, program.layouts, program.views,
                                      program.components, result.errors);

        /* Controller routes live on class objects.  A child blueprint that
         * overrides a class drops the parent's routes with it, which is the
         * intended single-level inheritance behavior.  Apply each included
         * blueprint's effective mount to its own controller routes. */
        for (const auto &def : loaded_defs)
        {
            for (const auto &cls : def.classes)
            {
                for (const auto &r : cls.routes)
                {
                    std::string perr;
                    std::string local = bp_normalize_route_path(r.local_path, perr);
                    if (!perr.empty())
                    {
                        bp_add_error(result.errors, r.file, r.line, r.column, perr);
                        all_ok = false;
                        continue;
                    }
                    BlueprintRoute mapped = r;
                    mapped.local_path = bp_join_mount(def.mount, local);
                    program.routes.push_back(mapped);
                }
            }
        }

        std::set<std::string> route_keys;
        std::set<std::string> route_paths;
        for (const auto &r : program.routes)
        {
            std::string key = r.method + " " + r.local_path;
            if (!route_keys.insert(key).second || !route_paths.insert(r.local_path).second)
            {
                bp_add_error(result.errors, r.file, r.line, r.column,
                             "duplicate blueprint route path \"" + r.local_path + "\"");
                all_ok = false;
            }
            if (result.routes.count(r.local_path))
            {
                bp_add_error(result.errors, r.file, r.line, r.column,
                             "blueprint route \"" + r.local_path +
                                 "\" conflicts with an existing .loyal route");
                all_ok = false;
            }
        }

        if (!all_ok || !result.errors.empty())
            return false;

        for (const auto &r : program.routes)
        {
            RouteData rd;
            rd.cpp_code = "    loyal_render(\"" + r.view + "\", {});\n";
            rd.method = r.method;
            result.routes[r.local_path] = rd;
        }

        result.blueprints = program;
        return true;
    }

    /* Used by loyal_parser.hpp to recognize the top-level directive. */
    inline bool bp_is_include_line(const std::string &line)
    {
        static const std::string kw = "include blueprint";
        if (line.rfind(kw, 0) != 0)
            return false;
        return line.size() == kw.size() ||
               std::isspace((unsigned char)line[kw.size()]) ||
               line[kw.size()] == '=';
    }

    inline bool bp_parse_include(const std::string &line, std::string &out_path,
                                 std::string &out_error)
    {
        static const std::string kw = "include blueprint";
        size_t p = kw.size();
        while (p < line.size() && std::isspace((unsigned char)line[p]))
            p++;
        if (p >= line.size() || line[p] != '=')
        {
            out_error = "expected '=' (syntax: include blueprint=\"blueprints/admin.loyalbp\")";
            return false;
        }
        p++;
        std::string why;
        if (!bp_parse_quoted(line, p, out_path, why))
        {
            out_error = "blueprint path: " + why;
            return false;
        }
        if (!bp_trim(line.substr(p)).empty())
        {
            out_error = "unexpected text after blueprint path";
            return false;
        }
        out_path = bp_trim(out_path);
        if (out_path.empty())
        {
            out_error = "blueprint path is empty";
            return false;
        }
        std::filesystem::path bp(out_path);
        if (bp.is_absolute() || bp.has_root_name() || bp.has_root_directory())
        {
            out_error = "blueprint path must be relative to the .loyal file";
            return false;
        }
        if (bp_path_has_parent(bp))
        {
            out_error = "blueprint path must not contain '..'";
            return false;
        }
        if (bp_lower(bp.extension().string()) != ".loyalbp")
        {
            out_error = "blueprint file must use the .loyalbp extension";
            return false;
        }
        return true;
    }
}
