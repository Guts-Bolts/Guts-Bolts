// Unpacking binary place and model files (.rbxl / .rbxm) in Rust (rust/src/place_chunks.rs)
// against the C++ loop (docs/engine/rust.md): fed the same files, both must find the same
// chunks with the same bytes, and the same error; and the whole file must read the same.
//
// The files are small models made here (classes, properties of every common kind, parents,
// shared strings), with their chunks stored as is, LZ4-packed and zstd-packed, plus thousands
// of broken copies. Only Rust is fed chunks that claim to unpack to gigabytes (the C++ loop
// would try to make room for them): it must refuse them.
#include "scene/RobloxFile.h"
#include <gb_rust.h>

#include <bit>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <map>
#include <string>
#include <vector>

namespace {

int failures = 0;
void fail(const std::string& what) {
    if (failures < 20) std::cerr << "FAIL: " << what << "\n";
    ++failures;
}

void u8(std::string& o, uint8_t v) { o.push_back((char)v); }
void u32(std::string& o, uint32_t v) { for (int i = 0; i < 4; ++i) u8(o, (uint8_t)(v >> (8 * i))); }
void str(std::string& o, const std::string& s) { u32(o, (uint32_t)s.size()); o += s; }
void f32le(std::string& o, float f) { u32(o, std::bit_cast<uint32_t>(f)); }

// The binary format's arrays: big-endian, then "interleaved" (all first bytes, then all second...).
void interleave(std::string& o, const std::vector<uint32_t>& v) {
    for (int b = 3; b >= 0; --b)
        for (uint32_t x : v) u8(o, (uint8_t)(x >> (8 * b)));
}
uint32_t zigzag(int32_t v) { return ((uint32_t)v << 1) ^ (uint32_t)(v >> 31); }
void ints(std::string& o, const std::vector<int32_t>& v) {
    std::vector<uint32_t> z;
    for (int32_t x : v) z.push_back(zigzag(x));
    interleave(o, z);
}
void floats(std::string& o, const std::vector<float>& v) {
    std::vector<uint32_t> z;
    for (float f : v) { uint32_t u = std::bit_cast<uint32_t>(f); z.push_back((u << 1) | (u >> 31)); }
    interleave(o, z);
}
void referents(std::string& o, const std::vector<int32_t>& refs) {
    std::vector<int32_t> d;
    int32_t prev = 0;
    for (int32_t r : refs) { d.push_back(r - prev); prev = r; }
    ints(o, d);
}

// A simple LZ4 block packer (greedy, 4-byte matches).
std::string lz4(const std::string& s) {
    std::string out;
    const size_t n = s.size();
    std::map<uint32_t, size_t> seen;
    size_t i = 0, anchor = 0;
    auto lengthBytes = [&](size_t v) { while (v >= 255) { u8(out, 255); v -= 255; } u8(out, (uint8_t)v); };
    auto emit = [&](size_t litEnd, size_t offset, size_t len) {
        const size_t lit = litEnd - anchor;
        uint8_t token = (uint8_t)((lit >= 15 ? 15 : lit) << 4);
        if (len) token |= (uint8_t)(len - 4 >= 15 ? 15 : len - 4);
        u8(out, token);
        if (lit >= 15) lengthBytes(lit - 15);
        out.append(s, anchor, lit);
        if (len) {
            u8(out, (uint8_t)offset); u8(out, (uint8_t)(offset >> 8));
            if (len - 4 >= 15) lengthBytes(len - 4 - 15);
        }
    };
    while (i + 4 <= n) {
        uint32_t key;
        std::memcpy(&key, s.data() + i, 4);
        auto it = seen.find(key);
        if (it != seen.end() && i - it->second <= 65535) {
            const size_t from = it->second;
            size_t len = 4;
            while (i + len < n && s[from + len] == s[i + len]) ++len;   // may overlap: fine for LZ4
            emit(i, i - from, len);
            for (size_t k = i; k < i + len && k + 4 <= n; ++k) { uint32_t kk; std::memcpy(&kk, s.data() + k, 4); seen[kk] = k; }
            i += len;
            anchor = i;
            continue;
        }
        seen[key] = i;
        ++i;
    }
    if (anchor < n || out.empty()) emit(n, 0, 0);
    return out;
}

// A zstd frame made of "raw" (stored) blocks: real zstd, just not squeezed.
std::string zstdRaw(const std::string& s) {
    std::string out;
    u8(out, 0x28); u8(out, 0xB5); u8(out, 0x2F); u8(out, 0xFD);
    u8(out, 0xA0);               // single segment, 4-byte content size, no checksum
    u32(out, (uint32_t)s.size());
    size_t at = 0;
    do {
        const size_t len = std::min<size_t>(s.size() - at, 128 * 1024);
        const bool last = at + len >= s.size();
        const uint32_t head = (last ? 1u : 0u) | (uint32_t)(len << 3);   // block type 0 = raw
        u8(out, (uint8_t)head); u8(out, (uint8_t)(head >> 8)); u8(out, (uint8_t)(head >> 16));
        out.append(s, at, len);
        at += len;
    } while (at < s.size());
    return out;
}

enum class Pack { Stored, Lz4, Zstd };
void chunk(std::string& f, const char* name, const std::string& payload, Pack pack) {
    std::string packed = pack == Pack::Lz4 ? lz4(payload) : pack == Pack::Zstd ? zstdRaw(payload) : std::string();
    f.append(name, 4);
    u32(f, (uint32_t)packed.size());
    u32(f, (uint32_t)payload.size());
    u32(f, 0);
    f += pack == Pack::Stored ? payload : packed;
}

// A small model: a Model holding Parts (with names, booleans, numbers, positions, frames,
// links and a shared string), a Script, and a Folder at the top.
std::string model(Pack pack, int parts) {
    std::string f = "<roblox!";
    u8(f, 0x89); u8(f, 0xff); u8(f, 0x0d); u8(f, 0x0a); u8(f, 0x1a); u8(f, 0x0a);
    u8(f, 0); u8(f, 0);
    u32(f, 4); u32(f, (uint32_t)(parts + 3));
    f.append(8, '\0');

    std::string sstr; u32(sstr, 0); u32(sstr, 1); sstr.append(16, 'h'); str(sstr, "shared mesh data");
    chunk(f, "SSTR", sstr, pack);

    auto inst = [&](uint32_t classId, const std::string& name, const std::vector<int32_t>& refs) {
        std::string c; u32(c, classId); str(c, name); u8(c, 0); u32(c, (uint32_t)refs.size()); referents(c, refs);
        chunk(f, "INST", c, pack);
    };
    std::vector<int32_t> partRefs;
    for (int i = 0; i < parts; ++i) partRefs.push_back(10 + i * 3);
    inst(0, "Model", {1});
    inst(1, "Part", partRefs);
    inst(2, "Script", {2});
    inst(3, "Folder", {5000});

    auto prop = [&](uint32_t classId, const std::string& name, uint8_t type, const std::string& values) {
        std::string c; u32(c, classId); str(c, name); u8(c, type); c += values;
        chunk(f, "PROP", c, pack);
    };
    std::string names, anchored, sizes, frames, links, colors, meshes;
    std::vector<int32_t> bricks;
    std::vector<float> transparency, x, y, z, px, py, pz;
    for (int i = 0; i < parts; ++i) {
        str(names, "Part " + std::to_string(i));
        u8(anchored, (uint8_t)(i % 2));
        bricks.push_back(i * 7 - 3);
        transparency.push_back((float)i * 0.125f);
        x.push_back(1.0f + (float)i); y.push_back(2.0f); z.push_back(-0.5f * (float)i);
        px.push_back((float)i * 4.0f); py.push_back(10.0f); pz.push_back(-3.0f);
        if (i % 3 == 0) {   // a full rotation matrix
            u8(frames, 0);
            const float m[9] = {0.6f, 0, 0.8f, 0, 1, 0, -0.8f, 0, 0.6f};
            for (float v : m) f32le(frames, v);
        } else {
            u8(frames, (uint8_t)(2 + i % 30));   // one of the tidy rotations (some ids are out of range)
        }
    }
    prop(1, "Name", 0x01, names);
    prop(1, "Anchored", 0x02, anchored);
    std::string b; ints(b, bricks); prop(1, "BrickColor", 0x03, b);
    std::string t; floats(t, transparency); prop(1, "Transparency", 0x04, t);
    floats(sizes, x); floats(sizes, y); floats(sizes, z); prop(1, "size", 0x0E, sizes);
    floats(frames, px); floats(frames, py); floats(frames, pz); prop(1, "CFrame", 0x10, frames);
    std::vector<int32_t> linkRefs;
    for (int i = 0; i < parts; ++i) linkRefs.push_back(i % 2 ? -1 : 1);
    referents(links, linkRefs); prop(1, "Link", 0x13, links);
    std::vector<uint32_t> sh(parts, 0); interleave(meshes, sh); prop(1, "MeshData", 0x1C, meshes);
    std::string src; str(src, "print(\"hello\")\n"); prop(2, "Source", 0x01, src);
    prop(9, "Ghost", 0x01, src);   // a class nobody has: skipped

    std::string prnt; u8(prnt, 0);
    std::vector<int32_t> kids = partRefs, parents(parts, 1);
    kids.insert(kids.end(), {1, 2, 5000});
    parents.insert(parents.end(), {5000, 1, -1});
    u32(prnt, (uint32_t)kids.size()); referents(prnt, kids); referents(prnt, parents);
    chunk(f, "PRNT", prnt, pack);
    chunk(f, "END\0", "</roblox>", Pack::Stored);
    return f;
}

struct Rng {
    uint64_t s;
    uint64_t next() { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return s; }
};

// Would the C++ loop try to make room for a chunk bigger than Rust allows? (Then only Rust is
// fed it.) Returns how many chunks come before that one, or -1 if there's none.
int hugeChunkAt(const std::string& f) {
    if (f.size() < 32 || f.compare(0, 8, "<roblox!") != 0) return -1;
    size_t pos = 32;
    int index = 0;
    while (pos + 16 <= f.size()) {
        uint32_t clen, ulen;
        std::memcpy(&clen, f.data() + pos + 4, 4);
        std::memcpy(&ulen, f.data() + pos + 8, 4);
        const bool end = f.compare(pos, 3, "END") == 0 && f[pos + 3] == '\0';
        pos += 16;
        const size_t stored = clen ? clen : ulen;
        if (stored > f.size() - pos) return -1;
        if (clen != 0 && ulen > 512u * 1024u * 1024u) return index;
        if (end) return -1;
        pos += stored;
        ++index;
    }
    return -1;
}

void compareChunks(const std::string& f, const std::string& label, int& handedBack) {
    bool handled = false;
    const std::string c = RobloxFile::describeChunks(f, false);
    const std::string r = RobloxFile::describeChunks(f, true, &handled);
    if (!handled) { ++handedBack; return; }
    if (c != r) fail(label + ": chunks differ\n  C++:  " + c.substr(0, 300) + "\n  Rust: " + r.substr(0, 300));
}

} // namespace

int main() {
    if (gb_rust_bridge_version() != GB_RUST_BRIDGE_VERSION) {
        std::cerr << "FAIL: the Rust library and gb_rust.h don't match\n";
        return 1;
    }
    int handedBack = 0;
    std::vector<std::pair<std::string, std::string>> files;
    for (Pack p : {Pack::Stored, Pack::Lz4, Pack::Zstd})
        for (int parts : {1, 5, 40, 700}) {
            const char* how = p == Pack::Stored ? "stored" : p == Pack::Lz4 ? "lz4" : "zstd";
            files.push_back({std::string(how) + " x" + std::to_string(parts), model(p, parts)});
        }

    for (const auto& [name, f] : files) {
        compareChunks(f, name, handedBack);
        bool handled = false;
        const std::string c = RobloxFile::describeBinary(f, false);
        const std::string r = RobloxFile::describeBinary(f, true, &handled);
        if (!handled) fail(name + ": Rust handed a good file back");
        else if (c != r) fail(name + ": the files read differently");
        if (c.rfind("error", 0) == 0 || c.find("Part #10 parent 1") == std::string::npos ||
            c.find("roots 5000") == std::string::npos)
            fail(name + ": the model didn't read as made: " + c.substr(0, 200));
    }
    // The three packings read the same model the same way.
    if (RobloxFile::describeBinary(files[3].second, true) != RobloxFile::describeBinary(files[7].second, true) ||
        RobloxFile::describeBinary(files[3].second, true) != RobloxFile::describeBinary(files[11].second, true))
        fail("stored, LZ4 and zstd copies of one model read differently");

    // Broken copies: bytes changed, cut short, bits flipped, sizes swapped for nasty numbers.
    Rng rng{0xfeedface12345678ull};
    int compared = 0, onlyRust = 0;
    for (const auto& [name, base] : files) {
        if (base.size() > 200000) continue;
        for (int i = 0; i < 2500; ++i) {
            std::string f = base;
            const int edits = (int)(rng.next() % 4) + 1;
            for (int e = 0; e < edits && !f.empty(); ++e) {
                const size_t k = rng.next() % f.size();
                switch (rng.next() % 6) {
                    case 0: f[k] = (char)rng.next(); break;
                    case 1: f.resize(k); break;
                    case 2: f.insert(f.begin() + (long)k, (char)rng.next()); break;
                    case 3: f[k] ^= (char)(1 << (rng.next() % 8)); break;
                    default: {
                        static const uint32_t nasty[] = {0, 1, 3, 4, 15, 16, 255, 256, 65535, 0x7fffffff, 0xffffffffu, 600000000};
                        const uint32_t v = nasty[rng.next() % 12];
                        for (int b = 0; b < 4 && k + (size_t)b < f.size(); ++b) f[k + (size_t)b] = (char)(v >> (8 * b));
                    }
                }
            }
            if (const int at = hugeChunkAt(f); at >= 0) {
                // Rust stops at that chunk with "too big", unless an earlier chunk already
                // failed (then it stops there, before reaching it).
                ++onlyRust;
                bool handled = false;
                const std::string r = RobloxFile::describeChunks(f, true, &handled);
                int lines = 0;
                for (char ch : r) lines += ch == '\n';
                const bool failedEarlier = r.find("error: couldn't unpack") != std::string::npos;
                if (handled && !failedEarlier && (lines != at + 1 || r.find("error: part of the file is too big to unpack") == std::string::npos))
                    fail(name + " broken #" + std::to_string(i) + ": Rust didn't refuse a chunk bigger than 512 MiB: " + r.substr(0, 200));
                continue;
            }
            ++compared;
            compareChunks(f, name + " broken #" + std::to_string(i), handedBack);
        }
    }

    // A chunk that says it unpacks to 3 GB: Rust refuses it (the C++ loop would try to make room).
    std::string huge = files[0].second.substr(0, 32);
    chunk(huge, "PROP", "x", Pack::Lz4);
    const uint32_t big = 3000000000u;
    std::memcpy(huge.data() + 32 + 8, &big, 4);
    if (RobloxFile::describeChunks(huge, true).find("error: part of the file is too big to unpack") == std::string::npos)
        fail("a 3 GB chunk wasn't refused");

    if (handedBack) fail(std::to_string(handedBack) + " file(s) handed back to C++ (Rust never should here)");
    std::cout << "Rust chunk unpacking: " << files.size() << " models read the same as C++, " << compared
              << " broken copies unpacked the same, " << onlyRust << " oversized ones refused by Rust\n";
    if (failures) {
        std::cerr << failures << " difference(s) between the Rust and C++ chunk unpacking\n";
        return 1;
    }
    return 0;
}
