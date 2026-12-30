//! Helpers for the C interface (`include/gb_rust.h`).

use std::panic::{catch_unwind, UnwindSafe};

/// Everything went fine.
pub const GB_RUST_OK: i32 = 0;
/// The input wasn't valid (a bad file, a null pointer, a size that doesn't add up).
pub const GB_RUST_BAD_INPUT: i32 = 1;
/// Rust hit a bug (a panic) and stopped safely. The caller should use its old C++ code.
pub const GB_RUST_INTERNAL: i32 = 2;
/// The input is fine, but uses something this Rust piece leaves to the C++ code.
pub const GB_RUST_UNSUPPORTED: i32 = 3;

/// Run `f`, turning a panic into [`GB_RUST_INTERNAL`] instead of letting it unwind into C++
/// (which would end the whole program).
pub fn guard<F: FnOnce() -> i32 + UnwindSafe>(f: F) -> i32 {
    catch_unwind(f).unwrap_or(GB_RUST_INTERNAL)
}

/// Borrow `len` bytes at `ptr` as a slice. A null pointer is only fine with `len == 0`.
///
/// # Safety
/// `ptr` must point at `len` readable bytes that stay alive and unchanged while the slice is used.
pub unsafe fn bytes<'a>(ptr: *const u8, len: usize) -> Option<&'a [u8]> {
    if len == 0 {
        return Some(&[]);
    }
    if ptr.is_null() || len > isize::MAX as usize {
        return None;
    }
    // SAFETY: the caller promises `ptr` points at `len` readable bytes.
    Some(unsafe { std::slice::from_raw_parts(ptr, len) })
}

/// The bridge's version ([`crate::BRIDGE_VERSION`]). The C++ side checks it against
/// `GB_RUST_BRIDGE_VERSION` in the header it was compiled with.
#[no_mangle]
pub extern "C" fn gb_rust_bridge_version() -> u32 {
    crate::BRIDGE_VERSION
}

/// A short, fixed description of this library ("gb_rust 0.1.0"), as a C string that
/// lives for the whole program. Shown in logs so a bug report says which build it was.
#[no_mangle]
pub extern "C" fn gb_rust_describe() -> *const std::os::raw::c_char {
    concat!("gb_rust ", env!("CARGO_PKG_VERSION"), "\0").as_ptr().cast()
}

/// A tiny round trip that exercises the whole bridge: a C++ byte buffer in, a sum out,
/// panics caught, null pointers refused. The build checks and tests call it to prove
/// the library is linked the right way on every platform.
///
/// Adds up `len` bytes at `data` into `*out_sum`. Returns [`GB_RUST_OK`], or
/// [`GB_RUST_BAD_INPUT`] for a null pointer.
///
/// # Safety
/// `data` must point at `len` readable bytes (or be null with `len == 0`), and `out_sum`
/// must be null or point at a writable `u64`.
#[no_mangle]
pub unsafe extern "C" fn gb_rust_checksum(data: *const u8, len: usize, out_sum: *mut u64) -> i32 {
    guard(|| {
        if out_sum.is_null() {
            return GB_RUST_BAD_INPUT;
        }
        // SAFETY: the caller promises `data`/`len` describe readable memory.
        let Some(input) = (unsafe { bytes(data, len) }) else {
            return GB_RUST_BAD_INPUT;
        };
        let sum = input.iter().map(|&b| u64::from(b)).sum::<u64>();
        // SAFETY: checked non-null above; the caller promises it is writable.
        unsafe { out_sum.write(sum) };
        GB_RUST_OK
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn checksum_adds_bytes() {
        let data = [1u8, 2, 3, 250];
        let mut sum = 0u64;
        assert_eq!(
            unsafe { gb_rust_checksum(data.as_ptr(), data.len(), &mut sum) },
            GB_RUST_OK
        );
        assert_eq!(sum, 256);
    }

    #[test]
    fn checksum_refuses_null() {
        let mut sum = 7u64;
        assert_eq!(
            unsafe { gb_rust_checksum(std::ptr::null(), 4, &mut sum) },
            GB_RUST_BAD_INPUT
        );
        assert_eq!(sum, 7);
        assert_eq!(unsafe { gb_rust_checksum(std::ptr::null(), 0, &mut sum) }, GB_RUST_OK);
        assert_eq!(sum, 0);
        assert_eq!(
            unsafe { gb_rust_checksum(std::ptr::null(), 0, std::ptr::null_mut()) },
            GB_RUST_BAD_INPUT
        );
    }

    #[test]
    fn guard_catches_panics() {
        let hook = std::panic::take_hook();
        std::panic::set_hook(Box::new(|_| {}));
        let code = guard(|| panic!("a bug"));
        std::panic::set_hook(hook);
        assert_eq!(code, GB_RUST_INTERNAL);
    }

    #[test]
    fn describe_is_a_c_string() {
        let s = unsafe { std::ffi::CStr::from_ptr(gb_rust_describe()) };
        assert!(s.to_str().unwrap().starts_with("gb_rust "));
    }
}
