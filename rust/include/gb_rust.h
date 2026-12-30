/* The C interface to the Rust parts of the Guts & Bolts engine (rust/, docs/engine/rust.md).
 *
 * Only plain numbers and pointers cross the bridge. Rust never keeps a pointer it was
 * given after a call returns, and never lets a bug (a Rust "panic") cross into C++:
 * it comes back as GB_RUST_INTERNAL, and the caller uses its old C++ code instead.
 *
 * Only built when CMake found Rust (GB_HAS_RUST is then defined); code that calls
 * these must keep working without them (#if GB_HAS_RUST ... #else old path #endif).
 */
#ifndef GB_RUST_H
#define GB_RUST_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Bumped whenever this header changes (matches BRIDGE_VERSION in rust/src/lib.rs). */
#define GB_RUST_BRIDGE_VERSION 1u

/* Result codes. */
#define GB_RUST_OK        0  /* it worked */
#define GB_RUST_BAD_INPUT 1  /* the input wasn't valid (bad file, null pointer, sizes that don't add up) */
#define GB_RUST_INTERNAL  2  /* Rust hit a bug and stopped safely: use the old C++ code */

/* The library's bridge version; compare with GB_RUST_BRIDGE_VERSION. */
uint32_t gb_rust_bridge_version(void);

/* "gb_rust 0.1.0": a fixed string that lives for the whole program. */
const char* gb_rust_describe(void);

/* Adds up `len` bytes at `data` into *out_sum (a check that the bridge works).
 * GB_RUST_OK, or GB_RUST_BAD_INPUT for a null pointer. */
int32_t gb_rust_checksum(const uint8_t* data, size_t len, uint64_t* out_sum);

#ifdef __cplusplus
}
#endif

#endif /* GB_RUST_H */
