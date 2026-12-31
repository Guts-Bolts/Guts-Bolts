//! The C interface to [`crate::place_chunks`] (`gb_place_chunks_*` in `include/gb_rust.h`).

use crate::ffi::{bytes, GB_RUST_BAD_INPUT, GB_RUST_INTERNAL, GB_RUST_OK};
use crate::place_chunks::{ChunkBytes, Chunks, Step};
use std::os::raw::{c_char, c_void};
use std::panic::{catch_unwind, AssertUnwindSafe};
use std::ptr;

/// The C++ side's zstd unpacker: writes `src` unpacked into `dst` and returns how many bytes
/// it wrote, or `SIZE_MAX` if it couldn't.
pub type GbZstdUnpack = Option<unsafe extern "C" fn(*mut c_void, usize, *const c_void, usize) -> usize>;

/// One chunk, as the C++ side sees it.
#[repr(C)]
pub struct GbPlaceChunk {
    /// The chunk's name ("INST", "PROP"...), zero-terminated.
    pub name: [c_char; 5],
    /// Its unpacked bytes: valid until the next call or `gb_place_chunks_free`.
    pub bytes: *const u8,
    /// How many.
    pub len: usize,
    /// 1 when there are no more chunks (then `bytes` is null).
    pub done: i32,
}

/// A file being read chunk by chunk; the C++ side keeps the file's bytes alive until
/// `gb_place_chunks_free`.
pub struct GbPlaceChunks {
    chunks: Chunks<'static>,
    zstd: GbZstdUnpack,
}

fn message(out: *mut *const c_char, why: &'static str) {
    // The reasons are fixed texts; give them a zero byte to end on.
    let text: &'static [u8] = match why {
        "not a Roblox file" => b"not a Roblox file\0",
        "part of the file is too big to unpack" => b"part of the file is too big to unpack\0",
        "couldn't unpack part of the file (zstd)" => b"couldn't unpack part of the file (zstd)\0",
        "couldn't unpack part of the file (lz4)" => b"couldn't unpack part of the file (lz4)\0",
        _ => b"couldn't read the file\0",
    };
    if !out.is_null() {
        // SAFETY: checked non-null; the caller promises it is writable.
        unsafe { out.write(text.as_ptr().cast()) };
    }
}

/// Start reading the binary place or model file in `len` bytes at `data`.
///
/// `GB_RUST_OK` with `*out` set, `GB_RUST_BAD_INPUT` (not such a file; `*why` says so) or
/// `GB_RUST_INTERNAL`. Free `*out` with [`gb_place_chunks_free`].
///
/// # Safety
/// `data` must point at `len` readable bytes that stay alive and unchanged until
/// `gb_place_chunks_free`; `out` must point at writable memory; `why` may be null.
#[no_mangle]
pub unsafe extern "C" fn gb_place_chunks_open(
    data: *const u8,
    len: usize,
    zstd: GbZstdUnpack,
    out: *mut *mut GbPlaceChunks,
    why: *mut *const c_char,
) -> i32 {
    if out.is_null() {
        return GB_RUST_BAD_INPUT;
    }
    // SAFETY: checked non-null.
    unsafe { out.write(ptr::null_mut()) };
    let r = catch_unwind(|| {
        // SAFETY: the caller keeps `data` alive and unchanged until `gb_place_chunks_free`,
        // which drops the only thing that holds this slice.
        let input: &'static [u8] = match unsafe { bytes(data, len) } {
            Some(b) => unsafe { std::slice::from_raw_parts(b.as_ptr(), b.len()) },
            None => return Err("couldn't read the file"),
        };
        Chunks::new(input).map(|chunks| Box::new(GbPlaceChunks { chunks, zstd }))
    });
    match r {
        Ok(Ok(handle)) => {
            // SAFETY: checked non-null above.
            unsafe { out.write(Box::into_raw(handle)) };
            GB_RUST_OK
        }
        Ok(Err(reason)) => {
            message(why, reason);
            GB_RUST_BAD_INPUT
        }
        Err(_) => GB_RUST_INTERNAL,
    }
}

/// The next chunk, unpacked, in `*out` (`out->done` = 1 when there are no more).
/// `GB_RUST_OK`, `GB_RUST_BAD_INPUT` (the file can't be read; `*why` says why, in the same
/// words as the C++ reader) or `GB_RUST_INTERNAL` (a bug: read the file with the C++ code).
///
/// # Safety
/// `chunks` must come from [`gb_place_chunks_open`] and not be freed; `out` must point at
/// writable memory; `why` may be null.
#[no_mangle]
pub unsafe extern "C" fn gb_place_chunks_next(
    chunks: *mut GbPlaceChunks,
    out: *mut GbPlaceChunk,
    why: *mut *const c_char,
) -> i32 {
    if chunks.is_null() || out.is_null() {
        return GB_RUST_BAD_INPUT;
    }
    // SAFETY: both checked non-null; the caller promises they're valid and writable.
    let (handle, out) = unsafe { (&mut *chunks, &mut *out) };
    out.name = [0; 5];
    out.bytes = ptr::null();
    out.len = 0;
    out.done = 1;
    let r = catch_unwind(AssertUnwindSafe(|| {
        let unpack = handle.zstd;
        let mut zstd = |dst: &mut [u8], src: &[u8]| -> Option<usize> {
            let f = unpack?;
            // SAFETY: the C++ side's function writes at most `dst.len()` bytes into `dst`.
            let got = unsafe { f(dst.as_mut_ptr().cast(), dst.len(), src.as_ptr().cast(), src.len()) };
            if got == usize::MAX || got > dst.len() {
                None
            } else {
                Some(got)
            }
        };
        match handle.chunks.next(&mut zstd) {
            Step::Chunk(name, data) => {
                for (k, &b) in name.iter().take(4).enumerate() {
                    out.name[k] = b as c_char;
                }
                let (p, n) = match data {
                    ChunkBytes::File(b) => (b.as_ptr(), b.len()),
                    ChunkBytes::Unpacked => (handle.chunks.buffer.as_ptr(), handle.chunks.buffer.len()),
                };
                out.bytes = p;
                out.len = n;
                out.done = 0;
                Ok(())
            }
            Step::Done => Ok(()),
            Step::Bad(reason) => Err(reason),
        }
    }));
    match r {
        Ok(Ok(())) => GB_RUST_OK,
        Ok(Err(reason)) => {
            message(why, reason);
            GB_RUST_BAD_INPUT
        }
        Err(_) => GB_RUST_INTERNAL,
    }
}

/// Free what [`gb_place_chunks_open`] returned (null is fine).
///
/// # Safety
/// `chunks` must be null or from `gb_place_chunks_open`, freed once.
#[no_mangle]
pub unsafe extern "C" fn gb_place_chunks_free(chunks: *mut GbPlaceChunks) {
    if !chunks.is_null() {
        // SAFETY: the caller promises it came from `gb_place_chunks_open` and is freed once.
        let _ = catch_unwind(|| drop(unsafe { Box::from_raw(chunks) }));
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::ffi::CStr;

    unsafe extern "C" fn fake_zstd(dst: *mut c_void, cap: usize, _src: *const c_void, _n: usize) -> usize {
        unsafe { ptr::write_bytes(dst.cast::<u8>(), b'z', cap) };
        cap
    }

    #[test]
    fn walk_a_file() {
        let mut f = b"<roblox!".to_vec();
        f.resize(32, 0);
        for (name, clen, ulen, data) in [
            (b"INST", 0u32, 2u32, &b"hi"[..]),
            (b"SSTR", 5, 4, &[0x28, 0xB5, 0x2F, 0xFD, 9][..]),
            (b"END\0", 0, 0, &b""[..]),
        ] {
            f.extend_from_slice(name);
            f.extend_from_slice(&clen.to_le_bytes());
            f.extend_from_slice(&ulen.to_le_bytes());
            f.extend_from_slice(&[0; 4]);
            f.extend_from_slice(data);
        }
        let mut h = ptr::null_mut();
        let mut why = ptr::null();
        assert_eq!(
            unsafe { gb_place_chunks_open(f.as_ptr(), f.len(), Some(fake_zstd), &mut h, &mut why) },
            GB_RUST_OK
        );
        let mut c = GbPlaceChunk {
            name: [0; 5],
            bytes: ptr::null(),
            len: 0,
            done: 0,
        };
        let mut got = Vec::new();
        loop {
            assert_eq!(unsafe { gb_place_chunks_next(h, &mut c, &mut why) }, GB_RUST_OK);
            if c.done != 0 {
                break;
            }
            let name = unsafe { CStr::from_ptr(c.name.as_ptr()) }.to_str().unwrap().to_string();
            got.push((name, unsafe { std::slice::from_raw_parts(c.bytes, c.len) }.to_vec()));
        }
        unsafe { gb_place_chunks_free(h) };
        assert_eq!(
            got,
            vec![
                ("INST".to_string(), b"hi".to_vec()),
                ("SSTR".to_string(), b"zzzz".to_vec())
            ]
        );

        let short = b"hello";
        assert_eq!(
            unsafe { gb_place_chunks_open(short.as_ptr(), short.len(), None, &mut h, &mut why) },
            GB_RUST_BAD_INPUT
        );
        assert!(h.is_null());
        assert_eq!(unsafe { CStr::from_ptr(why) }.to_str().unwrap(), "not a Roblox file");
    }
}
