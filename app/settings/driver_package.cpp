#include "driver_package.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <map>

namespace {

/* Turnip has 13 MB, the maker's own driver in parts more than 100. */
const size_t kLargestLibrary = size_t{160} << 20, kLargestPackage = size_t{320} << 20;
const size_t kMostLibraries = 32;
const size_t kLongestText = 80;

/* The texts and numbers of a JSON object's own fields. Fields that are lists or objects are passed over, and anything
 * that is no JSON object gives false. */
class Fields {
  public:
    explicit Fields(const std::string &json) : text_(json) {}
    bool read(std::map<std::string, std::string> *out) {
        if (text_.compare(0, 3, "\xEF\xBB\xBF") == 0)
            at_ = 3;
        if (!take('{'))
            return false;
        if (take('}'))
            return true;
        do {
            std::string name, value;
            space();
            if (!word(&name) || !take(':') || !any(&value, 0))
                return false;
            (*out)[name] = value;
        } while (take(','));
        return take('}');
    }

  private:
    void space() {
        while (at_ < text_.size() && std::strchr(" \t\r\n", text_[at_]) && text_[at_])
            at_++;
    }
    bool take(char c) {
        space();
        if (at_ >= text_.size() || text_[at_] != c)
            return false;
        at_++;
        return true;
    }
    bool word(std::string *out) {
        if (at_ >= text_.size() || text_[at_] != '"')
            return false;
        for (at_++; at_ < text_.size() && text_[at_] != '"'; at_++) {
            char c = text_[at_];
            if (c != '\\') {
                *out += c;
                continue;
            }
            if (++at_ >= text_.size())
                return false;
            c = text_[at_];
            if (c == 'u') {
                /* Letters beyond ASCII come as they are in these files; the rare other one is not worth more. */
                if (text_.size() - at_ < 5)
                    return false;
                const long code = std::strtol(text_.substr(at_ + 1, 4).c_str(), nullptr, 16);
                *out += code >= 32 && code < 127 ? static_cast<char>(code) : '?';
                at_ += 4;
            } else {
                *out += c == 'n' || c == 't' || c == 'r' || c == 'b' || c == 'f' ? ' ' : c;
            }
        }
        if (at_ >= text_.size())
            return false;
        at_++;
        return true;
    }
    /* A value. A text or a number is kept, a list or an object only gone through. */
    bool any(std::string *out, int depth) {
        space();
        if (at_ >= text_.size() || depth > 16)
            return false;
        const char c = text_[at_];
        if (c == '"')
            return word(out);
        if (c == '{' || c == '[') {
            const char end = c == '{' ? '}' : ']';
            at_++;
            if (take(end))
                return true;
            do {
                std::string unused;
                space();
                if (c == '{' && (!word(&unused) || !take(':')))
                    return false;
                if (!any(&unused, depth + 1))
                    return false;
            } while (take(','));
            return take(end);
        }
        while (at_ < text_.size() &&
               (std::isalnum(static_cast<unsigned char>(text_[at_])) || (text_[at_] && std::strchr("+-.", text_[at_]))))
            *out += text_[at_++];
        return !out->empty();
    }
    const std::string &text_;
    size_t at_ = 0;
};

/* One line for a screen: no control characters, and not cut within a letter. */
std::string shown(const std::string &text) {
    std::string out;
    for (const char c : text)
        out += static_cast<unsigned char>(c) < 32 || c == 127 ? ' ' : c;
    if (out.size() > kLongestText) {
        size_t end = kLongestText;
        while (end > 0 && (static_cast<unsigned char>(out[end]) & 0xC0) == 0x80)
            end--;
        out.resize(end);
    }
    while (!out.empty() && out.back() == ' ')
        out.pop_back();
    return out;
}

bool ends_with(const std::string &text, const char *tail) {
    const size_t n = std::strlen(tail);
    return text.size() >= n && text.compare(text.size() - n, n, tail) == 0;
}

/* A library's name as a file's, with nothing in it that a path or the system's linker reads as more. */
bool library_name(const std::string &name) {
    return name.size() > 3 && name.size() <= 100 && name[0] != '.' && ends_with(name, ".so") &&
           std::all_of(name.begin(), name.end(), [](char c) {
               return std::isalnum(static_cast<unsigned char>(c)) || (c && std::strchr("._-+@", c));
           });
}

/* A shared library for arm64, by its header. */
bool for_this_chip(const std::vector<uint8_t> &b) {
    return b.size() > 64 &&
           std::memcmp(b.data(),
                       "\x7F"
                       "ELF\2\1",
                       6) == 0 &&
           b[16] == 3 && b[17] == 0 && b[18] == 183 && b[19] == 0;
}

} // namespace

int driver_package_read(const std::vector<uint8_t> &zip, DriverPackage *out) {
    *out = {};
    if (!small_zip_is(zip))
        return DRIVER_PACKAGE_NO_ZIP;
    std::string meta;
    size_t total = 0;
    bool damaged = false, too_many = false;
    const bool whole = small_zip_read(
        zip, kLargestLibrary, kLargestPackage, kMostLibraries + 2,
        [](const std::string &name) { return name == "meta.json" || library_name(name); },
        [&](const std::string &name, const std::vector<uint8_t> *content) {
            damaged = damaged || !content;
            if (!content || too_many)
                return;
            total += content->size();
            if (name == "meta.json") {
                if (content->size() <= 65536)
                    meta.assign(content->begin(), content->end());
                return;
            }
            too_many = out->files.size() >= kMostLibraries || total > kLargestPackage;
            if (!too_many)
                out->files.push_back({name, *content});
        });
    if (!whole)
        return DRIVER_PACKAGE_NO_ZIP;
    if (damaged)
        return DRIVER_PACKAGE_DAMAGED;
    std::map<std::string, std::string> fields;
    if (too_many || out->files.empty() || !Fields(meta).read(&fields))
        return DRIVER_PACKAGE_UNKNOWN;
    out->name = shown(fields["name"]);
    out->version = shown(fields["driverVersion"]);
    out->author = shown(fields["author"]);
    out->min_api = std::atoi(fields["minApi"].c_str());
    out->library = fields["libraryName"];
    if (out->library.empty() && out->files.size() == 1)
        out->library = out->files[0].name; /* the field may be missing */
    const auto main = std::find_if(out->files.begin(), out->files.end(),
                                   [&](const SmallZipFile &file) { return file.name == out->library; });
    if (main == out->files.end() || out->name.empty())
        return DRIVER_PACKAGE_UNKNOWN;
    for (const SmallZipFile &file : out->files)
        if (!for_this_chip(file.bytes))
            return DRIVER_PACKAGE_CHIP;
    return DRIVER_PACKAGE_OK;
}
