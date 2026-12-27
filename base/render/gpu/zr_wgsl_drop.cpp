#include "zr_wgsl_drop.h"

#include <cctype>
#include <cstddef>
#include <set>
#include <vector>

namespace {

struct Function {
    std::string name;
    size_t attributes = 0; /* where its attributes begin, "fn" itself when it has none */
    size_t open = 0;       /* its parameters' ( and ) */
    size_t close = 0;
    size_t body = 0; /* its { and } */
    size_t end = 0;
    bool fragment = false;
};

bool word_char(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
}

/* The source with its comments as spaces, so that every place stays where it is. */
std::string without_comments(const std::string &s) {
    std::string out = s;
    for (size_t i = 0; i + 1 < out.size(); i++) {
        if (out[i] == '/' && out[i + 1] == '/') {
            while (i < out.size() && out[i] != '\n')
                out[i++] = ' ';
        } else if (out[i] == '/' && out[i + 1] == '*') {
            int depth = 0;
            do {
                if (out.compare(i, 2, "/*") == 0)
                    depth++;
                else if (out.compare(i, 2, "*/") == 0)
                    depth--;
                else {
                    if (out[i] != '\n')
                        out[i] = ' ';
                    i++;
                    continue;
                }
                out[i] = out[i + 1] = ' ';
                i += 2;
            } while (depth > 0 && i + 1 < out.size());
            i--;
        }
    }
    return out;
}

/* The place of the bracket that closes the one at from, or npos. */
size_t closing(const std::string &s, size_t from) {
    const char open = s[from], close = open == '(' ? ')' : '}';
    int depth = 0;
    for (size_t i = from; i < s.size(); i++) {
        if (s[i] == open)
            depth++;
        else if (s[i] == close && --depth == 0)
            return i;
    }
    return std::string::npos;
}

std::string trimmed(const std::string &s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a])))
        a++;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1])))
        b--;
    return s.substr(a, b - a);
}

/* Without the attributes at its beginning: "@builtin(position) p: vec4f" gives "p: vec4f". */
std::string without_attributes(std::string s) {
    s = trimmed(s);
    while (!s.empty() && s[0] == '@') {
        size_t i = 1;
        while (i < s.size() && word_char(s[i]))
            i++;
        while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i])))
            i++;
        if (i < s.size() && s[i] == '(') {
            i = closing(s, i);
            if (i == std::string::npos)
                return {};
            i++;
        }
        s = trimmed(s.substr(i));
    }
    return s;
}

/* The parts between the commas that stand in no bracket. */
std::vector<std::string> parts(const std::string &s) {
    std::vector<std::string> out;
    int depth = 0;
    size_t from = 0;
    for (size_t i = 0; i <= s.size(); i++) {
        if (i == s.size() || (s[i] == ',' && depth == 0)) {
            const std::string part = trimmed(s.substr(from, i - from));
            if (!part.empty())
                out.push_back(part);
            from = i + 1;
        } else if (s[i] == '(' || s[i] == '<') {
            depth++;
        } else if (s[i] == ')' || s[i] == '>') {
            depth--;
        }
    }
    return out;
}

/* Whether the name stands in the text as a word that is called. */
bool calls(const std::string &s, size_t from, size_t to, const std::string &name) {
    for (size_t at = s.find(name, from); at != std::string::npos && at < to; at = s.find(name, at + 1)) {
        const size_t after = at + name.size();
        if ((at == 0 || !word_char(s[at - 1])) && after < s.size() && s[after] == '(')
            return true;
    }
    return false;
}

bool read_functions(const std::string &s, std::vector<Function> *out) {
    size_t last = 0; /* the end of the declaration before */
    for (size_t at = s.find("fn "); at != std::string::npos; at = s.find("fn ", at + 1)) {
        if (at > 0 && word_char(s[at - 1]))
            continue;
        Function f;
        size_t i = at + 3;
        while (i < s.size() && s[i] == ' ')
            i++;
        const size_t name = i;
        while (i < s.size() && word_char(s[i]))
            i++;
        f.name = s.substr(name, i - name);
        f.open = i;
        if (f.name.empty() || f.open >= s.size() || s[f.open] != '(')
            return false;
        f.close = closing(s, f.open);
        if (f.close == std::string::npos)
            return false;
        f.body = s.find('{', f.close);
        if (f.body == std::string::npos)
            return false;
        f.end = closing(s, f.body);
        if (f.end == std::string::npos)
            return false;
        /* The attributes stand between the end of what comes before and "fn". */
        f.attributes = at;
        for (size_t k = at; k-- > last;) {
            if (s[k] == ';' || s[k] == '}')
                break;
            if (s[k] == '@')
                f.attributes = k;
        }
        f.fragment = s.substr(f.attributes, at - f.attributes).find("@fragment") != std::string::npos;
        last = f.end;
        at = f.end;
        out->push_back(f);
    }
    return true;
}

} // namespace

std::string zr_wgsl_drop::at_end(const std::string &source, const std::string &guard, std::string *problem) {
    static const std::string kDiscard = "discard;";
    const std::string plain = without_comments(source);
    if (plain.find(kDiscard) == std::string::npos)
        return source;
    std::vector<Function> functions;
    if (!read_functions(plain, &functions)) {
        *problem = "a function could not be read";
        return source;
    }
    /* The functions that drop, and those that call one. */
    std::set<std::string> dropping;
    for (const Function &f : functions)
        if (const size_t at = plain.find(kDiscard, f.body); at != std::string::npos && at < f.end)
            dropping.insert(f.name);
    for (bool more = true; more;) {
        more = false;
        for (const Function &f : functions) {
            if (dropping.count(f.name))
                continue;
            for (const std::string &name : dropping) {
                if (calls(plain, f.body, f.end, name)) {
                    dropping.insert(f.name);
                    more = true;
                    break;
                }
            }
        }
    }
    const bool guarded = !guard.empty() && plain.find("override " + guard + ":") != std::string::npos;
    std::string out, stages, leave;
    size_t at = 0;
    /* What stands from at to to, with each discard as a note. In the body of a stage itself the stage ends there too
     * (leave), as it did with the discard: most effects drop what they do not change before their costly part. */
    auto copy = [&](size_t to) {
        while (at < to) {
            const size_t found = plain.find(kDiscard, at);
            if (found == std::string::npos || found >= to) {
                out += source.substr(at, to - at);
                at = to;
            } else {
                out += source.substr(at, found - at) + "dropped = true;" + leave;
                at = found + kDiscard.size();
            }
        }
    };
    for (const Function &f : functions) {
        if (!f.fragment || !dropping.count(f.name))
            continue;
        std::string parameters, arguments;
        for (const std::string &part : parts(plain.substr(f.open + 1, f.close - f.open - 1))) {
            const std::string bare = without_attributes(part);
            const size_t colon = bare.find(':');
            if (colon == std::string::npos) {
                *problem = "the parameters of " + f.name;
                return source;
            }
            parameters += (parameters.empty() ? "" : ", ") + bare;
            arguments += (arguments.empty() ? "" : ", ") + trimmed(bare.substr(0, colon));
        }
        std::string result = trimmed(plain.substr(f.close + 1, f.body - f.close - 1));
        if (!result.empty() && result.compare(0, 2, "->") != 0) {
            *problem = "the result of " + f.name;
            return source;
        }
        const std::string type = result.empty() ? "" : without_attributes(result.substr(2));
        copy(f.attributes);
        out += "fn " + f.name + "_kept(" + parameters + ")" + (type.empty() ? "" : " -> " + type) + " ";
        at = f.body;
        leave = type.empty() ? " return;" : " return " + type + "();";
        copy(f.end + 1);
        leave.clear();
        stages += "\n@fragment\nfn " + f.name + "(" + trimmed(source.substr(f.open + 1, f.close - f.open - 1)) + ")" +
                  (result.empty() ? "" : " " + result) + " {\n    " + (type.empty() ? "" : "let kept = ") + f.name +
                  "_kept(" + arguments + ");\n    if (" + (guarded ? guard + " && " : "") +
                  "dropped) {\n        discard;\n    }\n" + (type.empty() ? "" : "    return kept;\n") + "}\n";
    }
    copy(source.size());
    return out + "\nvar<private> dropped: bool = false;\n" + stages;
}
