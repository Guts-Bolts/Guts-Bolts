# Moving the engine to Rust, one piece at a time

The engine is C++. We're moving pieces of it to Rust **bit by bit**: one piece at a time,
while everything else keeps working in C++, instead of a big rewrite.

## Why, honestly

- **Safety is the real win.** Rust checks, before the program even runs, that code never
  reads or writes outside its own memory. In C++ a single wrong size in a file reader is
  enough for a broken (or deliberately evil) file to crash the game or worse. So the first
  pieces to move are the ones that **read things other people made**: downloaded model
  files, game files, messages from other players.
- **Speed is about the same.** Rust and C++ both compile to fast machine code. Moving a
  piece to Rust doesn't make it faster by itself; making it do less work does (like the 3x
  faster Play in 0.8.4). Every piece we move gets measured before and after, and the pull
  request says plainly when Rust brought no speed or memory gain.
- **Memory** gets better where the Rust version can avoid copies (reading straight from the
  file's bytes instead of building temporary strings), not because of the language itself.

## How the two languages talk

```
rust/                  the Rust code (one library, "gb_rust")
  Cargo.toml
  src/lib.rs           a module per piece
  include/gb_rust.h    the C interface the C++ side includes
cmake/GbRust.cmake     builds rust/ with cargo and makes the CMake target gb_rust
tests/RustBridgeTests.cpp, tests/rust-link-check/
                       checks the bridge links and works on every platform
```

- Only plain numbers and pointers cross the bridge (a C interface). Rust never keeps a
  pointer after a call returns.
- **A Rust bug never crashes the game.** Every function catches Rust "panics" and returns
  `GB_RUST_INTERNAL`; the C++ side then uses its old code. (The web build can't catch them
  yet, so there a panic stops the page, like a C++ crash would.)
- **Rust is optional while pieces move.** `-DGB_RUST=AUTO` (the default) uses Rust when it's
  installed and builds without it when it isn't, keeping the C++ code. `ON` makes Rust
  required, `OFF` turns it off. Code that calls Rust looks like:

  ```cpp
  #if GB_HAS_RUST
      // the Rust version
  #else
      // the old C++ version
  #endif
  ```

- No outside Rust crates yet: nothing to download at build time, nothing that phones home.
  Adding one needs a reason in the pull request (and it must work offline, with no telemetry).

### Platforms

| Platform | Rust target | Notes |
| --- | --- | --- |
| Linux | the computer's own | |
| Windows | `x86_64-pc-windows-gnu` | MSYS2's Rust (`mingw-w64-ucrt-x86_64-rust`), to match the MinGW compiler |
| macOS | the computer's own | |
| iOS | `aarch64-apple-ios`, `aarch64-apple-ios-sim` | |
| Android | `aarch64-linux-android`, `armv7-linux-androideabi`, `x86_64-linux-android` | |
| Web | `wasm32-unknown-emscripten` | panics stop the page (see above) |

Install Rust from <https://rustup.rs>, then add a target with `rustup target add <name>`.
GitHub's build computers always build with Rust (`GB_RUST=ON`). The home runners build with
it only if it's already installed there; nothing gets installed on them.

### Checks

- `.github/workflows/rust.yml` runs on every pull request that touches the Rust parts:
  formatting, Clippy (warnings are errors), the Rust tests, a build with the oldest
  supported Rust (1.70), and a small C++ program linked against the library on Linux,
  Windows, macOS, iOS, Android and the web. (The full Build workflow only builds macOS,
  iOS, Android and the web on `main`, so this catches a platform that won't link first.)
- The full build's CTest suite runs `RustBridgeTests`, and each moved piece adds a test
  that feeds the **same inputs to the old C++ code and the new Rust code** and fails if
  their answers differ.

## The rules for moving a piece

1. Read the C++ piece first, and write down what it does, including its limits and error
   messages.
2. Write the Rust version with the same behaviour, plus its own tests (and broken or
   random inputs, which must never crash it).
3. Keep the C++ version. Add a test that runs both on the same inputs and compares.
4. Switch the engine to the Rust version (falling back to C++ if Rust says
   `GB_RUST_INTERNAL`, or isn't built in).
5. Measure speed and memory before and after, and put the numbers in the pull request.
6. Only once the Rust version has matched in tests for a while (and shipped in a release),
   delete the C++ version in its own pull request.

Small pull requests, one piece each, so they don't clash with the other work going on.

## The order

| # | Piece | Where it is now | Why this order |
| --- | --- | --- | --- |
| 1 | **The reader for imported `.mesh` model files** (the binary model format behind accessories and MeshParts, versions 1 to 6, and 7 without Draco) | `src/scene/RobloxMesh.cpp` (`parse`) | Reads files downloaded from the internet, byte by byte: exactly where Rust's memory checks matter. Self-contained (bytes in, triangles out), easy to compare old and new. Draco-compressed shapes stay in C++ (Draco is its own C++ library). |
| 2 | **The reader for imported place and model files** (the binary and XML game formats) | `src/scene/RobloxFile.cpp` | The biggest untrusted-file reader (about 3,000 lines). Moves in parts: the chunk container and decompression first, then each kind of property. |
| 3 | **Saved game files (`.gbscene`) and Team Create / multiplayer messages: the checks on what comes in** | `src/scene/Serializer.cpp`, `src/net/NetGame.cpp` | Other players send these. Needs a JSON reader in Rust, so it waits until we pick one (it must build offline and have no telemetry). |
| 4 | **The C++ server's request checks** (sizes, names, uploads, and the missing rate limits) | `src/server/` | Every request comes from the internet. Moves check by check, matching `worker/server.js`. |
| 5 | **Other small readers**: `.obj` models, `.gbanim` animations, texture packs | `src/scene/ObjImport.cpp`, ... | Small, quick wins once the pattern is settled. |
| 6 | **Physics on several cores**, then other hot loops (streaming) | `src/scene/RigidBodies.cpp`, ... | The physics ran on one core. Rust lets the work be shared between cores without two cores ever changing the same part at once. Moved up after the place reader's first part. |

## Where each piece stands

- **1. `.mesh` reader: moved** (`rust/src/mesh_file.rs`). `RobloxMesh::parse` uses it, and the
  C++ reader (`parseWithCpp`) for Draco shapes, hexadecimal numbers and builds without Rust.
  `tests/RustMeshReaderTests.cpp` checks both give the same shapes, bit for bit, and the
  same errors, on every version and on 50,000+ broken copies. Speed: the same on versions 2
  and 4, about 13% faster on version 6 (`RustMeshReaderTests --bench`, a 160,000-point model:
  most of the time is the shared step that welds corners, which is still C++). Memory: the
  same at its peak (the welding reads Rust's corners where they are, without a copy).
  The C++ reader stays until the Rust one has shipped in a release.
- **2. Place and model file reader: part 1 moved** (`rust/src/place_chunks.rs`): walking a
  binary file's chunks and unpacking them (stored, LZ4, and zstd through the engine's own C
  zstd library). It refuses a chunk that claims to unpack to more than 512 MiB (the C++
  loop tried to make room for up to 4 GB), stops LZ4 as soon as it passes the promised
  size, and reads stored chunks straight from the file. `readBinary` uses it and falls back
  to the C++ loop (kept) if Rust hands a file back. `tests/RustPlaceChunksTests.cpp`: the
  same chunks, bytes and errors as the C++ loop on models packed all three ways and 30,000
  broken copies. Next parts: what's inside the chunks (classes, the property types, parents;
  this is also where a huge object count in a broken file can still exhaust memory today),
  then the XML files.
- **6. Physics on several cores: part 1 moved** (`rust/src/contact_solver.rs`). The contact
  solver (the eight passes that push touching parts apart, about 60% of the physics time in
  big games) runs in Rust. It splits the contacts into groups of parts touching each other
  (a tower, a pile, a car) and solves each group on its own core, in the same order as the C++
  loop, so every part ends up exactly where it did before, bit for bit
  (`tests/PhysicsCoresTests.cpp` plays three big games with both and compares every part).
  Joints stay in C++: the Rust side calls back between passes. Each part's turning weight is
  also worked out once per step instead of six times per contact (C++ could do that too).
  Speed on 4 cores (`PhysicsCoresTests --bench --frames 240`): 48 towers of 25 crates
  52 ms -> 24 ms a frame (2.2x); one pile of 600 crates 36 -> 27 ms (1.3x: one big group can
  only use one core); a mix of balls, logs, welds, ropes and hinges 6.2 -> 5.1 ms (1.2x).
  Phones and Macs with Arm chips may round the last digit differently from the C++ loop
  (their compilers fuse some multiply-adds); the physics is just as right, only not
  bit-identical there. The web has no threads, so there it runs on one core.
  Part 2: finding which parts touch (about 20% of the time) is shared between cores too.
  The C++ checks stay as they are; Rust's helper threads run them (`gb_parallel_for` in
  `rust/src/parallel_ffi.rs`). Each core lists the touches of a run of parts, and the lists
  are put back together in order, so the contacts come out exactly as before. Used from 256
  loose parts. On the same games: towers about 20.6 -> 18.4 ms a frame (2.3x faster than
  C++ in all), the pile about 22.6 -> 19.3 ms (1.5x in all), the mix unchanged (too few
  parts). What's left on one core: getting each contact ready and the warm start (about 15%),
  and the solver inside one big touching group.

**Staying in C++** (no gain worth the risk): the renderer (OpenGL), the Lua scripting, the
editor's windows (ImGui), and outside libraries we use as they are (Draco, zstd, mbedTLS,
ufbx, cgltf).
