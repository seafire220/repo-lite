// A small zip writer, readable by any zip tool and by Lite's own reader: each file deflated as Python's zipfile does
// by default (zlib's level 6, with miniz's compressor), or stored as it is when it is compressed already (pictures,
// character files, zips) or would not shrink; with its CRC-32. No ZIP64: a backup stays far below 4 GB.
//
// It writes as it goes, to a sink (the page's download, a piece at a time), keeping only the list of names for the
// end: so a backup never has to fit in the board's memory whole, only its largest file.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace lite::core {

class ZipWriter {
public:
    using Sink = std::function<bool(std::string_view)>;   // false: nobody is taking it any more
    explicit ZipWriter(Sink sink) : sink_(std::move(sink)) {}

    bool add(std::string_view name, std::string_view bytes);
    bool finish();   // the list at the end; the writer is spent
    bool ok() const { return ok_; }

private:
    bool put(std::string_view piece);
    struct Entry {
        std::string name;
        uint32_t crc, packed, size, offset;
        uint16_t method;
    };
    Sink sink_;
    uint64_t written_ = 0;
    bool ok_ = true;
    std::vector<Entry> entries_;
};

// A whole zip in memory (tests, small ones).
class ZipInMemory {
public:
    ZipInMemory() : zip_([this](std::string_view piece) { out_ += piece; return true; }) {}
    void add(std::string_view name, std::string_view bytes) { zip_.add(name, bytes); }
    std::string finish() {
        zip_.finish();
        return std::move(out_);
    }

private:
    std::string out_;
    ZipWriter zip_;
};

}  // namespace lite::core
