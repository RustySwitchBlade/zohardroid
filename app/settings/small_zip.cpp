#include "small_zip.h"

#define MINIZ_NO_ZLIB_COMPATIBLE_NAMES
#include <miniz.h>

#include <algorithm>

namespace {

const uint32_t kLocal = 0x04034B50, kCentral = 0x02014B50, kEnd = 0x06054B50;
const size_t kLocalSize = 30, kCentralSize = 46, kEndSize = 22;
const uint16_t kStored = 0, kDeflated = 8;
/* The first of January 1980, the earliest day of the format. */
const uint16_t kDay = (1 << 5) | 1;

uint32_t get16(const uint8_t *p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8);
}
uint32_t get32(const uint8_t *p) {
    return get16(p) | (get16(p + 2) << 16);
}
void put16(std::vector<uint8_t> *out, uint32_t v) {
    out->push_back(static_cast<uint8_t>(v));
    out->push_back(static_cast<uint8_t>(v >> 8));
}
void put32(std::vector<uint8_t> *out, uint32_t v) {
    put16(out, v & 0xFFFF);
    put16(out, v >> 16);
}

uint32_t crc_of(const std::vector<uint8_t> &bytes) {
    return bytes.empty() ? 0 : static_cast<uint32_t>(mz_crc32(MZ_CRC32_INIT, bytes.data(), bytes.size()));
}

/* The part that the entry in front of a file and the one in the list at the end have in common. */
void put_common(std::vector<uint8_t> *out, uint16_t method, uint32_t crc, size_t packed, size_t size, size_t name) {
    put16(out, 20); /* the version needed */
    put16(out, 0);
    put16(out, method);
    put16(out, 0);
    put16(out, kDay);
    put32(out, crc);
    put32(out, static_cast<uint32_t>(packed));
    put32(out, static_cast<uint32_t>(size));
    put16(out, static_cast<uint32_t>(name));
    put16(out, 0);
}

/* Where the end record is, or npos: it is the last thing in the file but for a comment. */
size_t find_end(const std::vector<uint8_t> &b) {
    if (b.size() < kEndSize)
        return std::string::npos;
    const size_t last = b.size() - kEndSize;
    for (size_t back = 0; back <= std::min<size_t>(last, 0xFFFF); back++)
        if (get32(&b[last - back]) == kEnd && get16(&b[last - back + 20]) <= back)
            return last - back;
    return std::string::npos;
}

/* One file. entry is its place in the list at the end, which was checked to be whole. */
bool unpack(const std::vector<uint8_t> &b, size_t entry, size_t largest, std::vector<uint8_t> *out) {
    const uint32_t flags = get16(&b[entry + 8]), method = get16(&b[entry + 10]);
    const size_t packed = get32(&b[entry + 20]), size = get32(&b[entry + 24]), local = get32(&b[entry + 42]);
    if ((flags & 1) || size > largest || local > b.size() || b.size() - local < kLocalSize ||
        get32(&b[local]) != kLocal)
        return false;
    const size_t data = local + kLocalSize + get16(&b[local + 26]) + get16(&b[local + 28]);
    if (data > b.size() || b.size() - data < packed)
        return false;
    if (method == kStored) {
        if (packed != size)
            return false;
        out->assign(b.begin() + static_cast<std::ptrdiff_t>(data),
                    b.begin() + static_cast<std::ptrdiff_t>(data + size));
    } else if (method == kDeflated) {
        /* Deflate makes at most 1032 bytes of one: no memory for a size that cannot be true. */
        if (size / 1032 > packed)
            return false;
        out->resize(size);
        uint8_t none = 0;
        if (tinfl_decompress_mem_to_mem(size ? out->data() : &none, size, &b[0] + data, packed, 0) != size)
            return false;
    } else {
        return false;
    }
    return crc_of(*out) == get32(&b[entry + 16]);
}

} // namespace

std::vector<uint8_t> small_zip_write(const std::vector<SmallZipFile> &files) {
    std::vector<uint8_t> out, list;
    if (files.size() >= 0xFFFF)
        return {};
    for (const SmallZipFile &file : files) {
        const size_t at = out.size();
        if (file.name.empty() || file.name.size() > 0xFFFF || file.bytes.size() >= 0x7FFFFFFF || at >= 0x7FFFFFFF)
            return {};
        size_t size = 0;
        /* Negative window bits: the bare stream, as a .zip has it. */
        const int how = static_cast<int>(
            tdefl_create_comp_flags_from_zip_params(MZ_DEFAULT_LEVEL, -MZ_DEFAULT_WINDOW_BITS, MZ_DEFAULT_STRATEGY));
        void *small = tdefl_compress_mem_to_heap(file.bytes.data(), file.bytes.size(), &size, how);
        const bool packed = small && size < file.bytes.size();
        const uint8_t *const data = packed ? static_cast<const uint8_t *>(small) : file.bytes.data();
        const size_t length = packed ? size : file.bytes.size();
        const uint32_t crc = crc_of(file.bytes);
        put32(&out, kLocal);
        put_common(&out, packed ? kDeflated : kStored, crc, length, file.bytes.size(), file.name.size());
        out.insert(out.end(), file.name.begin(), file.name.end());
        if (length)
            out.insert(out.end(), data, data + length);
        mz_free(small);
        put32(&list, kCentral);
        put16(&list, 20); /* the version that made it */
        put_common(&list, packed ? kDeflated : kStored, crc, length, file.bytes.size(), file.name.size());
        put16(&list, 0);
        put16(&list, 0);
        put16(&list, 0);
        put32(&list, 0);
        put32(&list, static_cast<uint32_t>(at));
        list.insert(list.end(), file.name.begin(), file.name.end());
    }
    const size_t at = out.size(), size = list.size();
    if (at >= 0x7FFFFFFF)
        return {};
    out.insert(out.end(), list.begin(), list.end());
    put32(&out, kEnd);
    put32(&out, 0);
    put16(&out, static_cast<uint32_t>(files.size()));
    put16(&out, static_cast<uint32_t>(files.size()));
    put32(&out, static_cast<uint32_t>(size));
    put32(&out, static_cast<uint32_t>(at));
    put16(&out, 0);
    return out;
}

bool small_zip_is(const std::vector<uint8_t> &bytes) {
    return bytes.size() >= 4 && (get32(bytes.data()) == kLocal || get32(bytes.data()) == kEnd);
}

bool small_zip_read(const std::vector<uint8_t> &bytes, size_t largest, size_t total, size_t most_files,
                    const std::function<bool(const std::string &name)> &wanted,
                    const std::function<void(const std::string &name, const std::vector<uint8_t> *content)> &visit) {
    const size_t end = find_end(bytes);
    if (end == std::string::npos)
        return false;
    const size_t files = get16(&bytes[end + 10]);
    const size_t size = get32(&bytes[end + 12]), start = get32(&bytes[end + 16]);
    if (start > end || end - start < size || files == 0xFFFF)
        return false;
    /* The whole list is looked at before a file is given out. */
    std::vector<size_t> entries;
    for (size_t i = 0, at = start; i < files; i++) {
        if (end - at < kCentralSize || get32(&bytes[at]) != kCentral)
            return false;
        const size_t length = kCentralSize + get16(&bytes[at + 28]) + get16(&bytes[at + 30]) + get16(&bytes[at + 32]);
        if (end - at < length)
            return false;
        entries.push_back(at);
        at += length;
    }
    size_t taken = 0, unpacked = 0;
    for (const size_t entry : entries) {
        const char *const text = reinterpret_cast<const char *>(&bytes[entry]) + kCentralSize;
        const std::string name(text, get16(&bytes[entry + 28]));
        if (!wanted(name))
            continue;
        if (taken++ >= most_files)
            break;
        std::vector<uint8_t> content;
        const bool whole = unpack(bytes, entry, std::min(largest, total - unpacked), &content);
        unpacked += whole ? content.size() : 0;
        visit(name, whole ? &content : nullptr);
    }
    return true;
}
