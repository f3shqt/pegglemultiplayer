// Compares the shots of an online pool game that two PCs have recorded (src/pool/pool_trace.h).
// Usage: pool_trace_diff <folder A> <folder B>: the `trace` folders of the two PCs.
// Exit code: 0 all the same, 1 something differs or is missing on one side, 2 nothing to compare.
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

namespace pool {
namespace tracediff {
using Lines = std::vector<std::string>;
struct Report { int code = 2; std::string text; };

inline std::map<std::string, Lines> Read(const std::filesystem::path& folder) {
    std::map<std::string, Lines> all; std::error_code error;
    for (const auto& f : std::filesystem::directory_iterator(folder, error)) {
        const std::string name = f.path().filename().string();
        if (name.rfind("pool-", 0) != 0 || f.path().extension() != ".txt" || !f.is_regular_file(error)) continue;
        std::ifstream in(f.path()); std::string line; Lines& lines = all[name];
        while (std::getline(in, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.rfind("here", 0) != 0) lines.push_back(line);
        }
    }
    return all;
}

inline Report Compare(const std::filesystem::path& a, const std::filesystem::path& b) {
    const auto x = Read(a), y = Read(b); Report r; int same = 0, different = 0, missing = 0;
    for (const auto& [name, lines] : x) {
        const auto other = y.find(name);
        if (other == y.end()) { ++missing; r.text += name + ": only in A\n"; continue; }
        if (lines == other->second) { ++same; continue; }
        ++different; r.text += name + ": DIFFERENT\n";
        for (size_t i = 0, shown = 0; i < std::max(lines.size(), other->second.size()) && shown < 6; ++i) {
            const std::string p = i < lines.size() ? lines[i] : "(nothing)", q = i < other->second.size() ? other->second[i] : "(nothing)";
            if (p != q) { ++shown; r.text += "    A " + p + "\n    B " + q + "\n"; }
        }
    }
    for (const auto& [name, lines] : y) if (!x.count(name)) { ++missing; r.text += name + ": only in B\n"; }
    r.text += std::to_string(same) + " shots the same, " + std::to_string(different) + " different, " + std::to_string(missing) + " on one side only\n";
    r.code = different || missing ? 1 : same ? 0 : 2;
    return r;
}
} // namespace tracediff
} // namespace pool

#ifndef POOL_TRACE_TEST
int main(int argc, char** argv) {
    if (argc != 3) { puts("pool_trace_diff <folder A> <folder B>"); return 2; }
    const pool::tracediff::Report r = pool::tracediff::Compare(argv[1], argv[2]);
    fputs(r.text.c_str(), stdout);
    return r.code;
}
#endif
