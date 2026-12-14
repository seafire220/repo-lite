// Files on the microSD card (on the board, FAT through ESP-IDF's file system layer; on a computer, a folder), as the
// core keeps them: written so that a power cut leaves the old file or the new one, never half of one.
//
// FAT cannot rename a file onto another, so a file is replaced in steps: the new text is written beside it
// ("NAME.new") and flushed to the card, the old file is moved aside ("NAME.old"), the new one takes its name, and the
// old one goes. Reading after a power cut part-way finds whichever whole version is left.
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace lite::core::files {

bool read(const std::string& path, std::string& out);   // false if there is no such file (or no whole version)
bool write(const std::string& path, std::string_view data);
bool append(const std::string& path, std::string_view data);
bool exists(const std::string& path);
// Which version of a file read() would give, as its size and when it was written ("" if there is none): a way to see
// that a large file changed without reading it.
std::string stamp(const std::string& path);
bool remove(const std::string& path);   // the file and anything left of an unfinished write
bool make_dirs(const std::string& path);
bool is_dir(const std::string& path);
bool rename(const std::string& from, const std::string& to);   // a file or a folder, to a name not taken
bool remove_tree(const std::string& path);                     // a folder and all in it (true if it was there)
std::vector<std::string> list(const std::string& dir);   // names in a folder, sorted (no "." or "..")
std::string join(const std::string& dir, const std::string& name);

}  // namespace lite::core::files
