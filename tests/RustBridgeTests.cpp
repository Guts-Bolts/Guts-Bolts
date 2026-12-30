// The C++ <-> Rust bridge (rust/include/gb_rust.h, docs/engine/rust.md): the Rust library
// links into a C++ program, its version matches the header, and calls work both ways
// round (good input, and input it has to refuse) without crashing.
#include <gb_rust.h>

#include <cstdint>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) {
        std::cerr << "FAIL: " << what << "\n";
        ++failures;
    }
}
} // namespace

int main() {
    check(gb_rust_bridge_version() == GB_RUST_BRIDGE_VERSION, "the Rust library was built from the same bridge header");

    const char* about = gb_rust_describe();
    check(about && std::strncmp(about, "gb_rust ", 8) == 0, "gb_rust_describe names the library");

    std::vector<uint8_t> bytes(100000);
    uint64_t expected = 0;
    for (size_t i = 0; i < bytes.size(); ++i) {
        bytes[i] = (uint8_t)(i * 31 + 7);
        expected += bytes[i];
    }
    uint64_t sum = 0;
    check(gb_rust_checksum(bytes.data(), bytes.size(), &sum) == GB_RUST_OK, "a buffer goes across the bridge");
    check(sum == expected, "Rust read every byte of the C++ buffer");

    sum = 42;
    check(gb_rust_checksum(nullptr, 10, &sum) == GB_RUST_BAD_INPUT, "a null buffer is refused");
    check(sum == 42, "a refused call leaves the answer alone");
    check(gb_rust_checksum(bytes.data(), bytes.size(), nullptr) == GB_RUST_BAD_INPUT, "a null answer pointer is refused");
    check(gb_rust_checksum(nullptr, 0, &sum) == GB_RUST_OK && sum == 0, "an empty buffer is fine");

    if (failures) {
        std::cerr << failures << " Rust bridge check(s) failed\n";
        return 1;
    }
    std::cout << "Rust bridge: all checks passed (" << about << ")\n";
    return 0;
}
