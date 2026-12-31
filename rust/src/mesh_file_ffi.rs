//! The C interface to [`crate::mesh_file`] (`gb_mesh_file_*` in `include/gb_rust.h`).

use crate::ffi::{bytes, guard, GB_RUST_BAD_INPUT, GB_RUST_INTERNAL, GB_RUST_OK, GB_RUST_UNSUPPORTED};
use crate::mesh_file::{read, Corner, Mesh, Read};
use std::ptr;

/// A bone, as the C++ side sees it. `name` points into the [`GbMeshFile`] it came from.
#[repr(C)]
pub struct GbMeshBone {
    /// The name's bytes (not zero-terminated).
    pub name: *const u8,
    /// How many bytes the name has.
    pub name_len: usize,
    /// The parent bone's index, or -1.
    pub parent: i32,
    /// Position in the file's space.
    pub position: [f32; 3],
    /// Rotation, row by row as in the file.
    pub rotation: [f32; 9],
}

/// Pointers into a [`GbMeshFile`]'s arrays: valid until `gb_mesh_file_free`.
#[repr(C)]
pub struct GbMeshFileView {
    /// How many corners.
    pub corner_count: usize,
    /// The corners (`GbMeshCorner` in gb_rust.h: position, normal, uv, colour, tangent, source vertex).
    pub corners: *const Corner,
    /// How many corner numbers (3 per triangle).
    pub index_count: usize,
    /// The corner numbers.
    pub indices: *const u32,
    /// 1 when the picture's rows need flipping.
    pub flip_v: i32,
    /// 1 when the file is skinned (then `bones` and the weights are filled in).
    pub has_skin: i32,
    /// How many bones.
    pub bone_count: usize,
    /// The bones.
    pub bones: *const GbMeshBone,
    /// `corner_count + 1` numbers: corner i's weights are entries `weight_starts[i]..weight_starts[i+1]`.
    pub weight_starts: *const usize,
    /// Each weight's bone.
    pub weight_bones: *const u16,
    /// Each weight's share (a corner's add up to 1).
    pub weight_values: *const f32,
    /// Why the file can't be read (with GB_RUST_BAD_INPUT), or a note that didn't stop it
    /// loading (with GB_RUST_OK). Not zero-terminated; `message_len` is 0 when there's none.
    pub message: *const u8,
    /// How many bytes `message` has.
    pub message_len: usize,
}

impl GbMeshFileView {
    fn empty() -> Self {
        GbMeshFileView {
            corner_count: 0,
            corners: ptr::null(),
            index_count: 0,
            indices: ptr::null(),
            flip_v: 0,
            has_skin: 0,
            bone_count: 0,
            bones: ptr::null(),
            weight_starts: ptr::null(),
            weight_bones: ptr::null(),
            weight_values: ptr::null(),
            message: ptr::null(),
            message_len: 0,
        }
    }
}

/// A read `.mesh` file, owned by Rust; the C++ side frees it with `gb_mesh_file_free`.
pub struct GbMeshFile {
    mesh: Mesh,
    names: Vec<Vec<u8>>,
    bones: Vec<GbMeshBone>,
    message: Vec<u8>,
}

impl GbMeshFile {
    fn from_message(message: Vec<u8>) -> Self {
        GbMeshFile::from_mesh(Mesh::default(), message)
    }

    fn from_mesh(mut mesh: Mesh, message: Vec<u8>) -> Self {
        let mut f = GbMeshFile {
            mesh: Mesh::default(),
            names: Vec::new(),
            bones: Vec::new(),
            message,
        };
        if let Some((bones, _)) = mesh.skin.as_mut() {
            // The names move into `names` first, so their bytes stay put while `bones` points at them.
            let mut kept = Vec::with_capacity(bones.len());
            for b in bones.iter_mut() {
                f.names.push(std::mem::take(&mut b.name));
                kept.push((b.parent, b.position, b.rotation));
            }
            f.bones = f
                .names
                .iter()
                .zip(kept)
                .map(|(name, (parent, position, rotation))| GbMeshBone {
                    name: name.as_ptr(),
                    name_len: name.len(),
                    parent,
                    position,
                    rotation,
                })
                .collect();
        }
        f.mesh = mesh;
        f
    }

    fn view(&self) -> GbMeshFileView {
        let m = &self.mesh;
        let mut v = GbMeshFileView {
            corner_count: m.corners.len(),
            corners: m.corners.as_ptr(),
            index_count: m.tris.len(),
            indices: m.tris.as_ptr(),
            flip_v: m.flip_v as i32,
            message: if self.message.is_empty() {
                ptr::null()
            } else {
                self.message.as_ptr()
            },
            message_len: self.message.len(),
            ..GbMeshFileView::empty()
        };
        if let Some((_, w)) = &m.skin {
            v.has_skin = 1;
            v.bone_count = self.bones.len();
            v.bones = self.bones.as_ptr();
            v.weight_starts = w.starts.as_ptr();
            v.weight_bones = w.bones.as_ptr();
            v.weight_values = w.values.as_ptr();
        }
        v
    }
}

/// Read the `.mesh` file in `len` bytes at `data`.
///
/// - `GB_RUST_OK`: `*out_file` is the shape and `*out_view` points into it (the message,
///   if any, is a note that didn't stop it loading).
/// - `GB_RUST_BAD_INPUT`: the file can't be read; `*out_view`'s message says why (and
///   `*out_file` holds it, or is null if a pointer was null).
/// - `GB_RUST_UNSUPPORTED`: the file needs the C++ reader (Draco shapes, hexadecimal numbers).
/// - `GB_RUST_INTERNAL`: a bug; use the C++ reader.
///
/// Free `*out_file` with [`gb_mesh_file_free`] whenever it isn't null.
///
/// # Safety
/// `data` must point at `len` readable bytes (or be null with `len == 0`); `out_file` and
/// `out_view` must be null or point at writable memory of their types.
#[no_mangle]
pub unsafe extern "C" fn gb_mesh_file_read(
    data: *const u8,
    len: usize,
    out_file: *mut *mut GbMeshFile,
    out_view: *mut GbMeshFileView,
) -> i32 {
    if out_file.is_null() || out_view.is_null() {
        return GB_RUST_BAD_INPUT;
    }
    // SAFETY: both checked non-null; the caller promises they are writable.
    unsafe {
        out_file.write(ptr::null_mut());
        out_view.write(GbMeshFileView::empty());
    }
    let result = std::panic::catch_unwind(|| {
        // SAFETY: the caller promises `data`/`len` describe readable memory.
        let Some(input) = (unsafe { bytes(data, len) }) else {
            return (GB_RUST_BAD_INPUT, None);
        };
        match read(input) {
            Read::Mesh(m) => {
                let note = m.warning.clone().map(String::into_bytes).unwrap_or_default();
                (GB_RUST_OK, Some(GbMeshFile::from_mesh(m, note)))
            }
            Read::Bad(why) => (GB_RUST_BAD_INPUT, Some(GbMeshFile::from_message(why))),
            Read::Unsupported => (GB_RUST_UNSUPPORTED, None),
        }
    });
    let (code, file) = match result {
        Ok(r) => r,
        Err(_) => (GB_RUST_INTERNAL, None),
    };
    if let Some(file) = file {
        let file = Box::new(file);
        // SAFETY: as above.
        unsafe {
            out_view.write(file.view());
            out_file.write(Box::into_raw(file));
        }
    }
    code
}

/// Free what [`gb_mesh_file_read`] returned (null is fine).
///
/// # Safety
/// `file` must be null or a pointer from `gb_mesh_file_read` that hasn't been freed yet.
#[no_mangle]
pub unsafe extern "C" fn gb_mesh_file_free(file: *mut GbMeshFile) {
    if file.is_null() {
        return;
    }
    let _ = guard(|| {
        // SAFETY: the caller promises it came from `gb_mesh_file_read` and is freed once.
        drop(unsafe { Box::from_raw(file) });
        GB_RUST_OK
    });
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn round_trip() {
        let mut file = b"version 1.01\n1\n[-1,0,0][0,0,1][0,0,0][1,0,0][0,0,1][1,0,0][0,1,0][0,0,1][0.5,1,0]".to_vec();
        let mut out = ptr::null_mut();
        let mut view = GbMeshFileView::empty();
        let code = unsafe { gb_mesh_file_read(file.as_ptr(), file.len(), &mut out, &mut view) };
        assert_eq!(code, GB_RUST_OK);
        assert!(!out.is_null());
        assert_eq!(view.corner_count, 3);
        assert_eq!(view.index_count, 3);
        assert_eq!(unsafe { (*view.corners.add(2)).uv }, [0.5, 1.0]);
        unsafe { gb_mesh_file_free(out) };

        file.truncate(3);
        let code = unsafe { gb_mesh_file_read(file.as_ptr(), file.len(), &mut out, &mut view) };
        assert_eq!(code, GB_RUST_BAD_INPUT);
        let why = unsafe { std::slice::from_raw_parts(view.message, view.message_len) };
        assert_eq!(why, b"not a Roblox mesh file");
        unsafe { gb_mesh_file_free(out) };

        assert_eq!(
            unsafe { gb_mesh_file_read(ptr::null(), 5, &mut out, &mut view) },
            GB_RUST_BAD_INPUT
        );
        assert!(out.is_null());
        unsafe { gb_mesh_file_free(ptr::null_mut()) };
        let hex = b"version 1.01\n1\n[0x1,0,0]";
        assert_eq!(
            unsafe { gb_mesh_file_read(hex.as_ptr(), hex.len(), &mut out, &mut view) },
            GB_RUST_UNSUPPORTED
        );
        assert!(out.is_null());
    }
}
