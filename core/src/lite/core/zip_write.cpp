#include "lite/core/zip_write.hpp"

#include <cctype>

#include "miniz/miniz.h"   // the pinned copy (third_party/miniz): its CRC-32 and its compressor

namespace lite::core {

namespace {

void u16(std::string& o, uint32_t v) {
    o += static_cast<char>(v & 0xff);
    o += static_cast<char>((v >> 8) & 0xff);
}
void u32(std::string& o, uint32_t v) {
    u16(o, v & 0xffff);
    u16(o, v >> 16);
}

// Already compressed: kept as they are.
bool packed_already(std::string_view name) {
    std::string end(name.substr(name.size() > 6 ? name.size() - 6 : 0));
    for (auto& c : end) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    for (std::string_view kind : {".png", ".jpg", ".jpeg", ".webp", ".char", ".zip", ".gz", ".mp3", ".ogg", ".opus"})
        if (end.size() >= kind.size() && end.compare(end.size() - kind.size(), kind.size(), kind) == 0) return true;
    return false;
}

constexpr uint32_t kUtf8Names = 1u << 11;   // general purpose flag: the names are UTF-8
constexpr uint32_t kDosDate = (46u << 9) | (1u << 5) | 1u;   // 1 January 2026: the files' own dates are not kept

}  // namespace

bool ZipWriter::put(std::string_view piece) {
    if (!ok_) return false;
    ok_ = sink_(piece);
    written_ += piece.size();
    return ok_;
}

bool ZipWriter::add(std::string_view name, std::string_view bytes) {
    if (written_ + bytes.size() + name.size() + 30 > 0xFFFFFFFFull) return ok_ = false;   // no ZIP64
    const uint32_t crc = static_cast<uint32_t>(mz_crc32(MZ_CRC32_INIT, reinterpret_cast<const unsigned char*>(bytes.data()), bytes.size()));
    // Deflated (raw, as zips hold it: zlib's level 6 is miniz's default probes, without its header), unless it is
    // compressed already or does not shrink. One file at a time in memory, and the compressor's ~300 KB.
    std::string_view data = bytes;
    uint16_t method = 0;
    size_t packed_size = 0;
    void* packed = nullptr;
    if (bytes.size() >= 64 && !packed_already(name))
        packed = tdefl_compress_mem_to_heap(bytes.data(), bytes.size(), &packed_size, TDEFL_DEFAULT_MAX_PROBES);
    struct Free {
        void* p;
        ~Free() { mz_free(p); }
    } free_it{packed};
    if (packed && packed_size < bytes.size()) {
        data = std::string_view(static_cast<const char*>(packed), packed_size);
        method = 8;
    }
    entries_.push_back(Entry{std::string(name), crc, static_cast<uint32_t>(data.size()), static_cast<uint32_t>(bytes.size()),
                             static_cast<uint32_t>(written_), method});
    std::string head;
    u32(head, 0x04034b50);
    u16(head, method ? 20 : 10);   // version needed: deflate, or stored
    u16(head, kUtf8Names);
    u16(head, method);
    u16(head, 0);            // time
    u16(head, kDosDate);
    u32(head, crc);
    u32(head, static_cast<uint32_t>(data.size()));
    u32(head, static_cast<uint32_t>(bytes.size()));
    u16(head, static_cast<uint32_t>(name.size()));
    u16(head, 0);
    head += name;
    return put(head) && put(data);
}

bool ZipWriter::finish() {
    const uint32_t start = static_cast<uint32_t>(written_);
    std::string out;
    for (const auto& e : entries_) {
        u32(out, 0x02014b50);
        u16(out, 20);   // made by
        u16(out, e.method ? 20 : 10);
        u16(out, kUtf8Names);
        u16(out, e.method);
        u16(out, 0);
        u16(out, kDosDate);
        u32(out, e.crc);
        u32(out, e.packed);
        u32(out, e.size);
        u16(out, static_cast<uint32_t>(e.name.size()));
        u16(out, 0);
        u16(out, 0);
        u16(out, 0);
        u16(out, 0);
        u32(out, 0);
        u32(out, e.offset);
        out += e.name;
    }
    const uint32_t size = static_cast<uint32_t>(out.size());
    u32(out, 0x06054b50);
    u16(out, 0);
    u16(out, 0);
    u16(out, static_cast<uint32_t>(entries_.size()));
    u16(out, static_cast<uint32_t>(entries_.size()));
    u32(out, size);
    u32(out, start);
    u16(out, 0);
    entries_.clear();
    return put(out);
}

}  // namespace lite::core
