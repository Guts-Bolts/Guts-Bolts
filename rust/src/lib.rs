//! The Rust parts of the Guts & Bolts engine.
//!
//! The engine is C++. Pieces move here one at a time (docs/engine/rust.md), starting
//! with the ones that read files and messages from other people, where Rust's
//! guarantee that nothing reads or writes outside its memory matters most, and the
//! physics, where Rust makes sharing work between cores safe.
//!
//! Every function the C++ side calls is `extern "C"`, takes plain numbers and
//! pointers, and never lets a Rust panic cross into C++: a bug here comes back as an
//! error code, and the C++ caller then uses its old code instead.

#![deny(unsafe_op_in_unsafe_fn)]
#![warn(missing_docs)]

pub mod contact_solver;
pub mod contact_solver_ffi;
pub mod ffi;
pub mod mesh_file;
pub mod mesh_file_ffi;
pub mod parallel_ffi;
pub mod place_chunks;
pub mod place_chunks_ffi;
pub mod workers;

/// The bridge's version: bumped whenever `include/gb_rust.h` changes, so the C++ side
/// can check it was built against the same header as the library it links.
pub const BRIDGE_VERSION: u32 = 5;
