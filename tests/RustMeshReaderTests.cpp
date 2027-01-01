// The Rust reader for imported .mesh model files (rust/src/mesh_file.rs) against the C++ one
// (RobloxMesh::parseWithCpp): fed the same files, they must give exactly the same shapes,
// bit for bit, and the same error messages (docs/engine/rust.md, "the rules for moving a piece").
//
// The files: every version (text 1.00/1.01, binary 2 to 6, 7 without Draco), skinned and not,
// with several levels of detail, plus thousands of broken copies of them (bytes changed, cut
// short, sizes replaced with huge or zero numbers). Draco-compressed and hexadecimal files must
// be handed back to the C++ reader.
//
//   RustMeshReaderTests          run the checks
//   RustMeshReaderTests --bench  also time both readers on a big model (numbers for the pull request)
#include "scene/RobloxMesh.h"
#include <draco/attributes/geometry_attribute.h>
#include <draco/compression/encode.h>
#include <draco/core/encoder_buffer.h>
#include <draco/mesh/mesh.h>
#include <gb_rust.h>

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

namespace {

int failures = 0;
void fail(const std::string& what) {
    if (failures < 20) std::cerr << "FAIL: " << what << "\n";
    ++failures;
}

void u8(std::string& out, uint8_t v) { out.push_back((char)v); }
void u16(std::string& out, uint16_t v) { u8(out, (uint8_t)v); u8(out, (uint8_t)(v >> 8)); }
void u32(std::string& out, uint32_t v) { u16(out, (uint16_t)v); u16(out, (uint16_t)(v >> 16)); }
void f32(std::string& out, float v) { u32(out, std::bit_cast<uint32_t>(v)); }

struct Rng {
    uint64_t s;
    uint64_t next() { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return s; }
    float unit() { return (float)(next() % 100000) / 100000.0f; }
};

// A wavy grid of (n+1)^2 points and n*n*2 triangles: enough corners for welding, hard edges
// (every 7th normal bent) and odd colours/tangents to matter.
struct Grid {
    std::vector<std::array<float, 8>> verts;   // pos, normal, uv
    std::vector<std::array<uint8_t, 8>> extra; // tangent, colour
    std::vector<uint32_t> tris;
};
Grid grid(int n, uint64_t seed, bool plainExtras = false) {
    Grid g;
    Rng r{seed};
    for (int y = 0; y <= n; ++y)
        for (int x = 0; x <= n; ++x) {
            const float h = std::sin((float)x * 0.7f) * std::cos((float)y * 0.4f);
            const bool bent = (x * 31 + y) % 7 == 0;
            g.verts.push_back({(float)x * 0.37f - 2.0f, h, (float)y * 0.29f + 1.0f, bent ? 0.6f : 0.0f, 0.8f, bent ? 0.0f : 0.6f,
                               (float)x / (float)n, (float)y / (float)n});
            if (plainExtras) g.extra.push_back({127, 0, 0, 127, 255, 255, 255, 255});
            else g.extra.push_back({(uint8_t)(r.next() % 256), (uint8_t)(r.next() % 256), 0, (uint8_t)(r.next() % 256),
                                    (uint8_t)(r.next() % 256), 128, 64, 255});
        }
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            const uint32_t a = (uint32_t)(y * (n + 1) + x), b = a + 1, c = a + (uint32_t)n + 1, d = c + 1;
            g.tris.insert(g.tris.end(), {a, b, d, a, d, c});
        }
    return g;
}

void writeVerts(std::string& out, const Grid& g, int stride) {
    for (size_t i = 0; i < g.verts.size(); ++i) {
        for (float x : g.verts[i]) f32(out, x);
        for (int k = 0; k < stride - 32; ++k) u8(out, k < 8 ? g.extra[i][k] : 0);
    }
}
void writeTris(std::string& out, const std::vector<uint32_t>& tris) { for (uint32_t t : tris) u32(out, t); }

std::string textFile(bool v100, const Grid& g) {
    std::string out = v100 ? "version 1.00\n" : "version 1.01\n";
    out += std::to_string(g.tris.size() / 3) + "\n";
    char buf[160];
    for (uint32_t t : g.tris) {
        const auto& v = g.verts[t];
        std::snprintf(buf, sizeof buf, "[%g,%g,%g][%g, %g, %g][ %.9g,%g,0]", v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7]);
        out += buf;
    }
    out += "[1e5,-.5e-3,+2.][inf,0,0]";   // a stray corner group (not a multiple of 9 numbers)
    return out;
}

std::string v2File(const Grid& g, uint8_t stride) {
    std::string out = "version 2.00\n";
    u16(out, 12); u8(out, stride); u8(out, 12);
    u32(out, (uint32_t)g.verts.size()); u32(out, (uint32_t)g.tris.size() / 3);
    writeVerts(out, g, stride);
    writeTris(out, g.tris);
    return out;
}

// Version 3 with two levels of detail: the full grid, then a cruder copy of its first half.
std::string v3File(const Grid& g, bool minorOne) {
    std::string out = minorOne ? "version 3.01\n" : "version 3.00\n";
    std::vector<uint32_t> tris = g.tris;
    const uint32_t full = (uint32_t)tris.size() / 3;
    tris.insert(tris.end(), g.tris.begin(), g.tris.begin() + (long)(g.tris.size() / 2));
    u16(out, 16); u8(out, 40); u8(out, 12);
    u16(out, 4); u16(out, 3);
    u32(out, (uint32_t)g.verts.size()); u32(out, (uint32_t)tris.size() / 3);
    writeVerts(out, g, 40);
    writeTris(out, tris);
    u32(out, 0); u32(out, full); u32(out, (uint32_t)tris.size() / 3);
    return out;
}

// Skin bytes for each vertex: two subsets' slots and weights that need adding up and scaling.
void writeSkin(std::string& out, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        u8(out, 0); u8(out, (uint8_t)(i % 3)); u8(out, 1); u8(out, 9);   // slot 9 is past the subset's bones: skipped
        u8(out, 100); u8(out, (uint8_t)(i * 7 % 200)); u8(out, 55); u8(out, 30);
    }
}
void writeBones(std::string& out, int count, bool weirdNames) {
    for (int b = 0; b < count; ++b) {
        u32(out, weirdNames && b == 2 ? 999u : (uint32_t)(b * 5));   // bone 2's name is outside the table: "Bone2"
        u16(out, b == 0 ? 0xffff : (uint16_t)(b == 3 ? 77 : b - 1));    // 77 isn't a bone: a root
        u16(out, 0xffff); f32(out, 0);
        for (int k = 0; k < 9; ++k) f32(out, (float)((k * 3 + b) % 5) * 0.25f - 0.5f);
        f32(out, (float)b); f32(out, 0.5f * (float)b); f32(out, -1.0f);
    }
}
std::string boneNames(int count) {
    std::string t;
    for (int b = 0; b < count; ++b) {
        std::string n = b == 1 ? std::string("") : "Bn" + std::to_string(b) + "_";   // bone 1's name is empty: "Bone1"
        n.resize(4, '\0');
        t += n;
        t.push_back('\0');
    }
    return t;
}
void writeSubsets(std::string& out, size_t verts) {
    const uint32_t half = (uint32_t)(verts / 2);
    u32(out, 0); u32(out, 0); u32(out, 0); u32(out, half + 3); u32(out, 3);   // overlaps the second subset
    for (int i = 0; i < 26; ++i) u16(out, (uint16_t)(i < 3 ? i : 0));
    u32(out, 0); u32(out, 0); u32(out, half); u32(out, 0xfffffff0u); u32(out, 40);   // runs past the end; 40 slots means 26
    for (int i = 0; i < 26; ++i) u16(out, (uint16_t)(i == 1 ? 3 : (i == 2 ? 500 : 2)));   // bone 500 doesn't exist
}

std::string v4File(const Grid& g, int version, bool skinned, bool minorOne = false) {
    std::string out = version == 4 ? (minorOne ? "version 4.01\n" : "version 4.00\n") : "version 5.00\n";
    const int bones = skinned ? 4 : 0;
    const std::string names = boneNames(bones);
    const uint16_t header = version == 4 ? 24 : 32;
    u16(out, header); u16(out, 0);
    u32(out, (uint32_t)g.verts.size()); u32(out, (uint32_t)g.tris.size() / 3);
    u16(out, 2); u16(out, (uint16_t)bones); u32(out, (uint32_t)names.size()); u16(out, skinned ? 2 : 0);
    u8(out, 0); u8(out, 0);
    if (version == 5) { u32(out, 1); u32(out, 6); }
    writeVerts(out, g, 40);
    if (skinned) writeSkin(out, g.verts.size());
    writeTris(out, g.tris);
    u32(out, 0); u32(out, (uint32_t)g.tris.size() / 3 - 4);   // the first level of detail stops 4 triangles early
    writeBones(out, bones, true);
    out += names;
    if (skinned) writeSubsets(out, g.verts.size());
    if (version == 5) out += "FACS!!";
    return out;
}

void chunk(std::string& out, const char* name, const std::string& payload, uint32_t version = 1) {
    out.append(name, 8);
    u32(out, version);
    u32(out, (uint32_t)payload.size());
    out += payload;
}

std::string coreMesh(const Grid& g) {
    std::string core;
    u32(core, (uint32_t)g.verts.size());
    writeVerts(core, g, 40);
    u32(core, (uint32_t)g.tris.size() / 3);
    writeTris(core, g.tris);
    return core;
}
std::string skinning(size_t verts) {
    std::string s;
    u32(s, (uint32_t)verts);
    writeSkin(s, verts);
    u32(s, 4);
    writeBones(s, 4, true);
    const std::string names = boneNames(4);
    u32(s, (uint32_t)names.size());
    s += names;
    u32(s, 2);
    writeSubsets(s, verts);
    return s;
}
std::string lods(const std::vector<uint32_t>& l) {
    std::string s;
    u16(s, 0); u8(s, 0);
    u32(s, (uint32_t)l.size());
    for (uint32_t x : l) u32(s, x);
    return s;
}

std::string v6File(const Grid& g, int version, bool matchingSkin) {
    std::string out = version == 6 ? "version 6.00\n" : "version 7.00\n";
    chunk(out, "COREMESH", coreMesh(g));
    chunk(out, "LODS\0\0\0\0", lods({0, (uint32_t)g.tris.size() / 3 - 2, (uint32_t)g.tris.size() / 3}));
    chunk(out, "HSRAVIS\0", "ignored chunk");
    chunk(out, "SKINNING", skinning(matchingSkin ? g.verts.size() : g.verts.size() - 1));
    return out;
}

std::string dracoFile() {
    draco::Mesh mesh;
    mesh.set_num_points(3);
    mesh.SetNumFaces(1);
    draco::GeometryAttribute attr;
    attr.Init(draco::GeometryAttribute::POSITION, nullptr, 3, draco::DT_FLOAT32, false, 12, 0);
    const int pos = mesh.AddAttribute(attr, true, 3);
    const float p[3][3] = {{-1, 0, 0}, {1, 0, 0}, {0, 1, 0}};
    for (int i = 0; i < 3; ++i) mesh.attribute(pos)->SetAttributeValue(draco::AttributeValueIndex(i), p[i]);
    draco::Mesh::Face face;
    face[0] = draco::PointIndex(0); face[1] = draco::PointIndex(1); face[2] = draco::PointIndex(2);
    mesh.SetFace(draco::FaceIndex(0), face);
    draco::Encoder encoder;
    draco::EncoderBuffer buffer;
    if (!encoder.EncodeMeshToBuffer(mesh, &buffer).ok()) return {};
    std::string core;
    u32(core, (uint32_t)buffer.size());
    core.append(buffer.data(), buffer.size());
    std::string out = "version 7.00\n";
    chunk(out, "COREMESH", core, 2);
    return out;
}

bool sameFloat(float a, float b) { return std::bit_cast<uint32_t>(a) == std::bit_cast<uint32_t>(b); }
template <int N> bool sameVec(const glm::vec<N, float>& a, const glm::vec<N, float>& b) {
    for (int i = 0; i < N; ++i) if (!sameFloat(a[i], b[i])) return false;
    return true;
}
template <int N> bool sameVecs(const std::vector<glm::vec<N, float>>& a, const std::vector<glm::vec<N, float>>& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) if (!sameVec(a[i], b[i])) return false;
    return true;
}

// What's different between the two readers' answers ("" = nothing).
std::string difference(const RobloxMesh::Shape& c, const std::string& ce, const RobloxMesh::Shape& r, const std::string& re) {
    if (ce != re) return "error \"" + ce + "\" (C++) vs \"" + re + "\" (Rust)";
    if (!c.mesh != !r.mesh) return c.mesh ? "only C++ read a shape" : "only Rust read a shape";
    if (!c.mesh) return "";
    const EditMesh& a = *c.mesh;
    const EditMesh& b = *r.mesh;
    if (!sameVec(c.center, r.center) || !sameVec(c.size, r.size)) return "centre or size";
    if (!sameVecs(a.verts, b.verts)) return "points";
    if (!sameVecs(a.normals, b.normals)) return "normals";
    if (!sameVecs(a.colors, b.colors)) return "colours";
    if (!sameVecs(a.tangents, b.tangents)) return "tangents";
    if (a.faces != b.faces) return "faces";
    if (a.smooth != b.smooth) return "smooth";
    if (a.uvs.size() != b.uvs.size()) return "uv count";
    for (size_t i = 0; i < a.uvs.size(); ++i) if (!sameVecs(a.uvs[i], b.uvs[i])) return "uvs";
    if (a.bones != b.bones || a.bind != b.bind) return "mesh bones";
    if (a.weights.size() != b.weights.size()) return "weight count";
    for (size_t i = 0; i < a.weights.size(); ++i) {
        if (a.weights[i].size() != b.weights[i].size()) return "weights per point";
        for (size_t k = 0; k < a.weights[i].size(); ++k)
            if (a.weights[i][k].bone != b.weights[i][k].bone || !sameFloat(a.weights[i][k].w, b.weights[i][k].w)) return "weights";
    }
    if (c.bones.size() != r.bones.size()) return "bone count";
    for (size_t i = 0; i < c.bones.size(); ++i) {
        const auto& x = c.bones[i];
        const auto& y = r.bones[i];
        if (x.name != y.name || x.parent != y.parent || !sameVec(x.position, y.position)) return "bone " + std::to_string(i);
        for (int k = 0; k < 3; ++k) if (!sameVec(x.rotation[k], y.rotation[k])) return "bone rotation " + std::to_string(i);
    }
    return "";
}

struct Tally { int handled = 0, handedBack = 0, shapes = 0; };

// Both readers on one file. `mustHandle`: Rust has to read it itself (not hand it back).
void compare(const std::string& bytes, const std::string& label, Tally& t, bool mustHandle) {
    std::string ce = "(unset)", re = "(unset)";
    RobloxMesh::Shape c = RobloxMesh::parseWithCpp(bytes, &ce);
    bool handled = false;
    RobloxMesh::Shape r = RobloxMesh::parseWithRust(bytes, &re, &handled);
    if (!handled) {
        ++t.handedBack;
        if (mustHandle) fail(label + ": Rust handed a file it should read back to C++");
        if (r.mesh || re != "(unset)") fail(label + ": Rust handed the file back but still answered");
        // parse() then uses the C++ reader: check that's what happens.
        std::string pe = "(unset)";
        RobloxMesh::Shape p = RobloxMesh::parse(bytes, &pe);
        if (std::string d = difference(c, ce, p, pe); !d.empty()) fail(label + ": parse() didn't fall back to C++: " + d);
        return;
    }
    ++t.handled;
    if (c.mesh) ++t.shapes;
    if (std::string d = difference(c, ce, r, re); !d.empty()) fail(label + ": " + d);
}

void mutate(std::string& f, Rng& rng) {
    const int edits = (int)(rng.next() % 4) + 1;
    for (int e = 0; e < edits && !f.empty(); ++e) {
        const size_t k = rng.next() % f.size();
        switch (rng.next() % 7) {
            case 0: f[k] = (char)rng.next(); break;
            case 1: f.resize(k); break;
            case 2: f.insert(f.begin() + (long)k, (char)rng.next()); break;
            case 3: f.erase(k, std::min<size_t>(rng.next() % 9, f.size() - k)); break;
            case 4: case 5: {   // a size or index replaced with a nasty number
                static const uint32_t nasty[] = {0, 1, 2, 3, 0xffff, 0x10000, 0xffffffffu, 0x7fffffff, 5'000'001, 26, 27, 60, 72, 4096, 4097};
                const uint32_t v = nasty[rng.next() % (sizeof nasty / sizeof nasty[0])];
                for (int i = 0; i < 4 && k + (size_t)i < f.size(); ++i) f[k + (size_t)i] = (char)(v >> (8 * i));
                break;
            }
            default: f[k] ^= (char)(1 << (rng.next() % 8)); break;
        }
    }
}

double ms(std::chrono::steady_clock::duration d) { return std::chrono::duration<double, std::milli>(d).count(); }

void bench() {
    const Grid g = grid(400, 99);   // 160,801 points, 320,000 triangles
    struct Case { const char* name; std::string bytes; };
    const Case cases[] = {{"version 4 (skinned)", v4File(g, 4, true)}, {"version 6 (chunks)", v6File(g, 6, true)},
                          {"version 2", v2File(g, 36)}};
    for (const Case& c : cases) {
        // Best of 7 (after a warm-up run), alternating which reader goes first.
        const int runs = 7;
        double cppMs = 1e9, rustMs = 1e9, readMs = 1e9;
        RobloxMesh::parseWithCpp(c.bytes);
        for (int i = 0; i < runs; ++i) {
            bool handled = false;
            auto timeCpp = [&] {
                auto t0 = std::chrono::steady_clock::now();
                RobloxMesh::Shape a = RobloxMesh::parseWithCpp(c.bytes);
                cppMs = std::min(cppMs, ms(std::chrono::steady_clock::now() - t0));
                if (!a.mesh) fail(std::string("bench ") + c.name + " didn't read in C++");
            };
            auto timeRust = [&] {
                auto t0 = std::chrono::steady_clock::now();
                RobloxMesh::Shape b = RobloxMesh::parseWithRust(c.bytes, nullptr, &handled);
                rustMs = std::min(rustMs, ms(std::chrono::steady_clock::now() - t0));
                if (!b.mesh || !handled) fail(std::string("bench ") + c.name + " didn't read in Rust");
            };
            if (i % 2) { timeCpp(); timeRust(); } else { timeRust(); timeCpp(); }
            auto t2 = std::chrono::steady_clock::now();
            GbMeshFile* file = nullptr;
            GbMeshFileView v{};
            gb_mesh_file_read(reinterpret_cast<const uint8_t*>(c.bytes.data()), c.bytes.size(), &file, &v);
            readMs = std::min(readMs, ms(std::chrono::steady_clock::now() - t2));
            gb_mesh_file_free(file);
        }
        std::cout << "  " << c.name << " (" << c.bytes.size() / 1024 << " KB): C++ " << cppMs << " ms, Rust " << rustMs
                  << " ms (of which reading the bytes " << readMs << " ms; the rest is the shared build step)\n";
    }
}

} // namespace

int main(int argc, char** argv) {
    if (gb_rust_bridge_version() != GB_RUST_BRIDGE_VERSION) {
        std::cerr << "FAIL: the Rust library and gb_rust.h don't match\n";
        return 1;
    }
    struct Fixture { std::string name, bytes; bool rustReads; };
    std::vector<Fixture> fixtures;
    const Grid small = grid(5, 1), tiny = grid(1, 2, true);
    for (const Grid* g : {&small, &tiny}) {
        const std::string tag = g == &small ? " (grid)" : " (one quad)";
        fixtures.push_back({"text 1.00" + tag, textFile(true, *g), true});
        fixtures.push_back({"text 1.01" + tag, textFile(false, *g), true});
        fixtures.push_back({"v2 stride 32" + tag, v2File(*g, 32), true});
        fixtures.push_back({"v2 stride 36" + tag, v2File(*g, 36), true});
        fixtures.push_back({"v2 stride 44" + tag, v2File(*g, 44), true});
        fixtures.push_back({"v3.00" + tag, v3File(*g, false), true});
        fixtures.push_back({"v3.01" + tag, v3File(*g, true), true});
        fixtures.push_back({"v4 static" + tag, v4File(*g, 4, false), true});
        fixtures.push_back({"v4 skinned" + tag, v4File(*g, 4, true), true});
        fixtures.push_back({"v4.01 skinned" + tag, v4File(*g, 4, true, true), true});
        fixtures.push_back({"v5 skinned" + tag, v4File(*g, 5, true), true});
        fixtures.push_back({"v6" + tag, v6File(*g, 6, true), true});
        fixtures.push_back({"v6 skin count off" + tag, v6File(*g, 6, false), true});
        fixtures.push_back({"v7 without Draco" + tag, v6File(*g, 7, true), true});
    }
    fixtures.push_back({"empty", "", true});
    fixtures.push_back({"not a mesh", "hello", true});
    fixtures.push_back({"no line end", "version 2.00", true});
    fixtures.push_back({"unknown version", "version 8.00\nxx", true});
    fixtures.push_back({"odd version text", "version \xff\x01 9\r\n", true});
    fixtures.push_back({"text with NaN", "version 1.01\n1\n[nan,0,0][0,0,1][0,0,0][1,0,0][0,0,1][1,0,0][0,1,0][0,0,1][0,1,0]", true});
    fixtures.push_back({"text, hexadecimal", "version 1.01\n1\n[0x1p0,0,0][0,0,1][0,0,0]", false});
    const std::string draco = dracoFile();
    if (draco.empty()) fail("couldn't make the Draco file");
    else fixtures.push_back({"v7 Draco", draco, false});

    Tally exact;
    for (const Fixture& f : fixtures) compare(f.bytes, f.name, exact, f.rustReads);
    if (exact.shapes < 28) fail("too few fixtures read as shapes (" + std::to_string(exact.shapes) + "): the fixtures are broken");

    Tally broken;
    Rng rng{0x9e3779b97f4a7c15ull};
    const int perFixture = 1500;
    for (const Fixture& f : fixtures) {
        if (f.bytes.empty()) continue;
        for (int i = 0; i < perFixture; ++i) {
            std::string m = f.bytes;
            mutate(m, rng);
            compare(m, f.name + " broken #" + std::to_string(i), broken, false);
        }
    }
    if (broken.handled < broken.handedBack * 10) fail("Rust handed back too many broken files to C++");

    std::cout << "Rust .mesh reader: " << exact.handled << " files read the same as C++ (" << exact.handedBack
              << " handed back), " << broken.handled << " broken copies answered the same (" << broken.shapes
              << " still had a shape), " << broken.handedBack << " handed back\n";
    if (argc > 1 && std::strcmp(argv[1], "--bench") == 0) bench();
    if (failures) {
        std::cerr << failures << " difference(s) between the Rust and C++ .mesh readers\n";
        return 1;
    }
    return 0;
}
