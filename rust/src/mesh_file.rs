//! The reader for imported `.mesh` model files (the format behind accessories and
//! MeshParts): the first engine piece moved to Rust (docs/engine/rust.md).
//!
//! This is a line-by-line port of the byte reading in `src/scene/RobloxMesh.cpp`
//! (`parseWithCpp`): the same versions, limits, error messages and results, so the
//! comparison test (`tests/RustMeshReaderTests.cpp`) can check both give the same shape.
//! What it doesn't do:
//! - Draco-compressed shapes (version 7, `COREMESH` chunk version 2) and hexadecimal
//!   numbers in the old text files: it says [`Read::Unsupported`] and the C++ reader
//!   handles that file.
//! - Turning corners into the editor's mesh (welding, centring, sizing): the C++ side's
//!   `build()` still does that with what this returns.

use std::ops::Range;

/// One corner of a triangle, as stored in the file. Laid out exactly like the C++ reader's
/// `Corner` (and `GbMeshCorner` in gb_rust.h), so the C++ side can copy them all in one go.
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Corner {
    /// Where it is.
    pub pos: [f32; 3],
    /// Which way the surface faces there.
    pub normal: [f32; 3],
    /// Where the picture goes (rows counted from the top, as in the file).
    pub uv: [f32; 2],
    /// Its colour, 0..1 (white when the file has none).
    pub color: [f32; 4],
    /// Its tangent and handedness (`1,0,0,1` when the file has none).
    pub tangent: [f32; 4],
    /// The vertex it came from (for skin weights).
    pub source_index: u32,
}

impl Default for Corner {
    fn default() -> Self {
        Corner {
            pos: [0.0; 3],
            normal: [0.0; 3],
            uv: [0.0; 2],
            color: [1.0; 4],
            tangent: [1.0, 0.0, 0.0, 1.0],
            source_index: 0,
        }
    }
}

/// A bone of the model's skeleton.
#[derive(Clone, Debug, PartialEq)]
pub struct Bone {
    /// Its name (bytes, as in the file).
    pub name: Vec<u8>,
    /// Its parent's index, or -1 for a root.
    pub parent: i32,
    /// Its position in the file's space.
    pub position: [f32; 3],
    /// Its rotation, row by row as in the file.
    pub rotation: [f32; 9],
}

/// One bone's share of a corner.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Weight {
    /// The bone's index in [`Mesh::bones`].
    pub bone: u16,
    /// How much (a corner's weights add up to 1).
    pub w: f32,
}

/// Every corner's bones and weights, in one list: corner `i`'s are
/// `bones[starts[i]..starts[i + 1]]` (and the same in `values`).
#[derive(Clone, Debug, Default, PartialEq)]
pub struct Weights {
    /// `corners + 1` positions in `bones` / `values`.
    pub starts: Vec<usize>,
    /// Each weight's bone (an index in the skeleton).
    pub bones: Vec<u16>,
    /// Each weight's share (a corner's add up to 1).
    pub values: Vec<f32>,
}

impl Weights {
    /// Corner `i`'s weights, as (bone, share) pairs.
    pub fn of(&self, i: usize) -> impl Iterator<Item = Weight> + '_ {
        let r = self.starts[i]..self.starts[i + 1];
        self.bones[r.clone()]
            .iter()
            .zip(&self.values[r])
            .map(|(&bone, &w)| Weight { bone, w })
    }
    /// How many corners it covers.
    pub fn corners(&self) -> usize {
        self.starts.len().saturating_sub(1)
    }
    fn any(&self) -> bool {
        !self.bones.is_empty()
    }
}

/// What a file holds, ready for the C++ side's `build()`.
#[derive(Clone, Debug, Default, PartialEq)]
pub struct Mesh {
    /// Every corner.
    pub corners: Vec<Corner>,
    /// Three corner numbers per triangle (only the most detailed level of detail).
    pub tris: Vec<u32>,
    /// Whether the picture rows need flipping (every version but the old text ones).
    pub flip_v: bool,
    /// The skeleton and each corner's weights, when the file is skinned.
    pub skin: Option<(Vec<Bone>, Weights)>,
    /// A note that doesn't stop the file loading (like skin weights that had to be dropped).
    pub warning: Option<String>,
}

/// What reading a file came to.
#[derive(Clone, Debug, PartialEq)]
pub enum Read {
    /// The file's shape.
    Mesh(Mesh),
    /// The file can't be read: why, in the same words as the C++ reader (bytes, because
    /// the version text copied into one message comes straight from the file).
    Bad(Vec<u8>),
    /// A part this reader leaves to the C++ one (Draco, hexadecimal numbers).
    Unsupported,
}

const MAX_VERTS: u32 = 5_000_000;
const MAX_FACES: u32 = 10_000_000;

/// Little-endian reading with bounds checks, like the C++ `Bytes`: reading past the end
/// gives 0 and marks it `bad`.
struct Bytes<'a> {
    /// The whole file; `n` is where this reader must stop.
    p: &'a [u8],
    n: usize,
    pos: usize,
    bad: bool,
}

impl<'a> Bytes<'a> {
    fn new(p: &'a [u8], n: usize, pos: usize) -> Self {
        Bytes {
            p,
            n: n.min(p.len()),
            pos,
            bad: false,
        }
    }
    fn has(&mut self, k: usize) -> bool {
        if self.pos > self.n || k > self.n - self.pos {
            self.bad = true;
            return false;
        }
        true
    }
    fn u8(&mut self) -> u8 {
        if !self.has(1) {
            return 0;
        }
        self.pos += 1;
        self.p[self.pos - 1]
    }
    fn u16(&mut self) -> u16 {
        if !self.has(2) {
            return 0;
        }
        self.pos += 2;
        u16::from_le_bytes([self.p[self.pos - 2], self.p[self.pos - 1]])
    }
    fn u32(&mut self) -> u32 {
        if !self.has(4) {
            return 0;
        }
        self.pos += 4;
        u32_at(self.p, self.pos - 4)
    }
    /// A float at `at` (the caller checked it's in range).
    fn f32(&self, at: usize) -> f32 {
        f32::from_bits(u32_at(self.p, at))
    }
}

fn u32_at(p: &[u8], at: usize) -> u32 {
    u32::from_le_bytes([p[at], p[at + 1], p[at + 2], p[at + 3]])
}

/// `count` corners of `stride` bytes each: position, normal, uv, then (if there's room)
/// tangent and colour.
fn read_verts(r: &mut Bytes, count: u32, stride: usize, out: &mut Vec<Corner>) -> bool {
    if stride < 32 || count > MAX_VERTS || !r.has(count as usize * stride) {
        return false;
    }
    let len = count as usize * stride;
    out.clear();
    out.reserve(count as usize);
    let f = |b: &[u8], at: usize| f32::from_le_bytes([b[at], b[at + 1], b[at + 2], b[at + 3]]);
    for (i, v) in r.p[r.pos..r.pos + len].chunks_exact(stride).enumerate() {
        let mut c = Corner {
            source_index: i as u32,
            pos: [f(v, 0), f(v, 4), f(v, 8)],
            normal: [f(v, 12), f(v, 16), f(v, 20)],
            uv: [f(v, 24), f(v, 28)],
            ..Corner::default()
        };
        if stride >= 36 {
            c.tangent = tangent([v[32] as i8, v[33] as i8, v[34] as i8, v[35] as i8]);
        }
        if stride >= 40 {
            c.color = [
                v[36] as f32 / 255.0,
                v[37] as f32 / 255.0,
                v[38] as f32 / 255.0,
                v[39] as f32 / 255.0,
            ];
        }
        out.push(c);
    }
    r.pos += len;
    true
}

/// A packed tangent (-127..127 per axis, sign of the last byte = handedness), the way the C++ reader turns it into floats.
fn tangent(t: [i8; 4]) -> [f32; 4] {
    let mut d = [
        (t[0] as f32 / 127.0).clamp(-1.0, 1.0),
        (t[1] as f32 / 127.0).clamp(-1.0, 1.0),
        (t[2] as f32 / 127.0).clamp(-1.0, 1.0),
    ];
    let dot = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
    if dot.sqrt() > 1e-6 {
        let inv = 1.0 / dot.sqrt();
        d = [d[0] * inv, d[1] * inv, d[2] * inv];
    } else {
        d = [1.0, 0.0, 0.0]; // old meshes sometimes have zeroed tangent bytes
    }
    [d[0], d[1], d[2], if t[3] < 0 { -1.0 } else { 1.0 }]
}

fn read_faces(r: &mut Bytes, count: u32, stride: usize, out: &mut Vec<u32>) -> bool {
    if stride < 12 || count > MAX_FACES || !r.has(count as usize * stride) {
        return false;
    }
    let len = count as usize * stride;
    out.clear();
    out.reserve(count as usize * 3);
    for f in r.p[r.pos..r.pos + len].chunks_exact(stride) {
        out.extend_from_slice(&[u32_at(f, 0), u32_at(f, 4), u32_at(f, 8)]);
    }
    r.pos += len;
    true
}

/// Keep only the first (most detailed) level of detail: faces `lods[0]..lods[1]`.
fn first_lod(tris: &mut Vec<u32>, lods: &[u32]) {
    if lods.len() < 2 {
        return;
    }
    let a = lods[0] as u64 * 3;
    let b = lods[1] as u64 * 3;
    if a < b && b <= tris.len() as u64 {
        let keep: Range<usize> = a as usize..b as usize;
        *tris = tris[keep].to_vec();
    }
}

/// A bone record (60 bytes): name offset, parent, LOD parent, culling, rotation, position.
fn read_bone(r: &mut Bytes, count: usize) -> (u32, Bone) {
    let name_offset = r.u32();
    let parent = r.u16();
    r.u16();
    r.pos += 4; // culling distance
    let mut rotation = [0.0f32; 9];
    for (k, v) in rotation.iter_mut().enumerate() {
        *v = r.f32(r.pos + k * 4);
    }
    r.pos += 36;
    let position = [r.f32(r.pos), r.f32(r.pos + 4), r.f32(r.pos + 8)];
    r.pos += 12;
    let parent = if parent == 0xffff || parent as usize >= count {
        -1
    } else {
        parent as i32
    };
    (
        name_offset,
        Bone {
            name: Vec::new(),
            parent,
            position,
            rotation,
        },
    )
}

/// Each bone's name: the text at its offset in the name table, up to a zero byte
/// ("Bone<n>" when the offset is outside the table or the name is empty).
fn name_bones(bones: &mut [Bone], offsets: &[u32], table: &[u8]) {
    for (i, (bone, &off)) in bones.iter_mut().zip(offsets).enumerate() {
        let off = off as usize;
        bone.name = if off < table.len() {
            let rest = &table[off..];
            let end = rest.iter().position(|&b| b == 0).unwrap_or(rest.len());
            rest[..end].to_vec()
        } else {
            Vec::new()
        };
        if bone.name.is_empty() {
            bone.name = format!("Bone{i}").into_bytes();
        }
    }
}

/// Each vertex's four subset slots and four weights (8 bytes; the caller checked they're there).
fn read_skin_bytes(r: &mut Bytes, slots: &mut [[u8; 4]], weights: &mut [[u8; 4]]) {
    for (slot, weight) in slots.iter_mut().zip(weights.iter_mut()) {
        slot.copy_from_slice(&r.p[r.pos..r.pos + 4]);
        weight.copy_from_slice(&r.p[r.pos + 4..r.pos + 8]);
        r.pos += 8;
    }
}

/// A group of corners and the (up to 26) bones its weights point at.
struct Subset {
    verts_begin: u32,
    verts_length: u32,
    bone_index_count: u32,
    bone_indices: [u16; 26],
}

fn read_subset(r: &mut Bytes) -> Subset {
    r.u32(); // faces begin
    r.u32(); // faces length
    let verts_begin = r.u32();
    let verts_length = r.u32();
    let bone_index_count = r.u32().min(26);
    let mut bone_indices = [0u16; 26];
    for b in bone_indices.iter_mut() {
        *b = r.u16();
    }
    Subset {
        verts_begin,
        verts_length,
        bone_index_count,
        bone_indices,
    }
}

/// Each corner's bones and weights, from its four (subset slot, weight) bytes, added up
/// per bone and made to add up to 1. Same order and sums as the C++ reader: subsets in
/// file order, then the four slots; a bone's weights add up in that order; a corner's
/// bones keep the order they first turned up in.
fn skin_weights(
    count: usize,
    subsets: &[Subset],
    slots: &[[u8; 4]],
    weights: &[[u8; 4]],
    bone_count: usize,
) -> Weights {
    // Every (corner, bone, weight) that counts, in the C++ reader's order...
    let mut found: Vec<(u32, u16, f32)> = Vec::new();
    for s in subsets {
        let end = (s.verts_begin as u64 + s.verts_length as u64).min(count as u64) as usize;
        for v in s.verts_begin as usize..end {
            for j in 0..4 {
                let slot = slots[v][j];
                let w = weights[v][j] as f32 / 255.0;
                if w <= 0.0 || u32::from(slot) >= s.bone_index_count {
                    continue;
                }
                let bone = s.bone_indices[slot as usize];
                if bone as usize >= bone_count {
                    continue;
                }
                found.push((v as u32, bone, w));
            }
        }
    }
    // ...grouped by corner (keeping that order), without a list per corner.
    let mut starts = vec![0usize; count + 1];
    for &(v, _, _) in &found {
        starts[v as usize + 1] += 1;
    }
    for i in 0..count {
        starts[i + 1] += starts[i];
    }
    let mut fill = starts.clone();
    let mut grouped = vec![(0u16, 0.0f32); found.len()];
    for &(v, bone, w) in &found {
        grouped[fill[v as usize]] = (bone, w);
        fill[v as usize] += 1;
    }
    drop(found);
    // Then each corner's weights for the same bone added up, and scaled to add up to 1.
    let mut out = Weights {
        starts: Vec::with_capacity(count + 1),
        bones: Vec::new(),
        values: Vec::new(),
    };
    out.starts.push(0);
    for v in 0..count {
        let first = out.bones.len();
        for &(bone, w) in &grouped[starts[v]..starts[v + 1]] {
            match out.bones[first..].iter().position(|&b| b == bone) {
                Some(k) => out.values[first + k] += w,
                None => {
                    out.bones.push(bone);
                    out.values.push(w);
                }
            }
        }
        let sum: f32 = out.values[first..].iter().fold(0.0, |a, &x| a + x);
        if sum > 1e-6 {
            for x in out.values[first..].iter_mut() {
                *x /= sum;
            }
        }
        out.starts.push(out.bones.len());
    }
    out
}

fn bad<T: Into<Vec<u8>>>(why: T) -> Read {
    Read::Bad(why.into())
}

/// Read a `.mesh` file.
pub fn read(bytes: &[u8]) -> Read {
    if !bytes.starts_with(b"version ") {
        return bad("not a Roblox mesh file");
    }
    let Some(eol) = bytes.iter().position(|&b| b == b'\n') else {
        return bad("the mesh file is cut short");
    };
    let mut ver = &bytes[8..8 + (eol - 8).min(8)];
    while let [rest @ .., last] = ver {
        if is_space(*last) {
            ver = rest;
        } else {
            break;
        }
    }
    if ver == b"1.00" || ver == b"1.01" {
        return read_text(bytes, eol + 1, ver == b"1.00");
    }

    let mut r = Bytes::new(bytes, bytes.len(), eol + 1);
    let mut verts: Vec<Corner> = Vec::new();
    let mut tris: Vec<u32> = Vec::new();
    let mut lods: Vec<u32> = Vec::new();
    let mut warning: Option<String> = None;
    let major = atoi(ver);
    if major == 2 || major == 3 {
        let start = r.pos;
        let header_size = r.u16();
        let vert_size = r.u8();
        let face_size = r.u8();
        let (mut lod_size, mut lod_count) = (0u16, 0u16);
        if major == 3 {
            lod_size = r.u16();
            lod_count = r.u16();
        }
        let nv = r.u32();
        let nf = r.u32();
        r.pos = start + header_size as usize;
        if !read_verts(&mut r, nv, vert_size as usize, &mut verts)
            || !read_faces(&mut r, nf, face_size as usize, &mut tris)
        {
            return bad("the mesh file is cut short");
        }
        let mut i = 0;
        while i < lod_count && lod_size >= 4 && r.has(lod_size as usize) {
            lods.push(u32_at(r.p, r.pos));
            r.pos += lod_size as usize;
            i += 1;
        }
    } else if major == 4 || major == 5 {
        let start = r.pos;
        let header_size = r.u16();
        r.u16();
        let nv = r.u32();
        let nf = r.u32();
        let lod_count = r.u16();
        let bone_count = r.u16();
        let bone_names_size = r.u32();
        let subset_count = r.u16();
        r.u8();
        r.u8();
        let mut facs_size = 0u32;
        if major == 5 {
            r.u32(); // FACS format
            facs_size = r.u32();
        }
        if r.bad
            || header_size < if major == 4 { 24 } else { 32 }
            || header_size as usize > bytes.len() - start
            || nv > MAX_VERTS
            || nf > MAX_FACES
            || bone_count > 4096
            || bone_names_size > 16 * 1024 * 1024
            || facs_size > 64 * 1024 * 1024
        {
            return bad("the FileMesh v4/v5 header contains invalid sizes");
        }
        r.pos = start + header_size as usize;
        if !read_verts(&mut r, nv, 40, &mut verts) {
            return bad("the mesh file is cut short");
        }
        let nv = nv as usize;
        let mut slots = vec![[0u8; 4]; nv];
        let mut weights = vec![[0u8; 4]; nv];
        if bone_count > 0 {
            if !r.has(nv * 8) {
                return bad("the mesh skin-weight table is truncated");
            }
            read_skin_bytes(&mut r, &mut slots, &mut weights);
        }
        if !read_faces(&mut r, nf, 12, &mut tris) {
            return bad("the mesh file is cut short");
        }
        for _ in 0..lod_count {
            if !r.has(4) {
                return bad("the mesh LOD table is truncated");
            }
            lods.push(r.u32());
        }
        let mut offsets = Vec::with_capacity(bone_count as usize);
        let mut bones = Vec::with_capacity(bone_count as usize);
        for _ in 0..bone_count {
            if !r.has(60) {
                return bad("the mesh bone table is truncated");
            }
            let (off, b) = read_bone(&mut r, bone_count as usize);
            offsets.push(off);
            bones.push(b);
        }
        if !r.has(bone_names_size as usize) {
            return bad("the mesh bone-name table is truncated");
        }
        let table = &r.p[r.pos..r.pos + bone_names_size as usize];
        r.pos += bone_names_size as usize;
        name_bones(&mut bones, &offsets, table);
        let mut subsets = Vec::with_capacity(subset_count as usize);
        for _ in 0..subset_count {
            if !r.has(72) {
                return bad("the mesh subset table is truncated");
            }
            subsets.push(read_subset(&mut r));
        }
        let skin = if bone_count > 0 && subset_count > 0 {
            skin_weights(nv, &subsets, &slots, &weights, bone_count as usize)
        } else {
            Weights::default()
        };
        if major == 5 && facs_size > 0 {
            // (Face animation data: skipped, it's the last thing the reader needs.)
            if !r.has(facs_size as usize) {
                return bad("the mesh FACS payload is truncated");
            }
        }
        if bone_count > 0 && !bones.is_empty() && skin.any() {
            first_lod(&mut tris, &lods);
            return Read::Mesh(Mesh {
                corners: verts,
                tris,
                flip_v: true,
                skin: Some((bones, skin)),
                warning: None,
            });
        }
    } else if major == 6 || major == 7 {
        let mut core = false;
        let mut have_skinning = false;
        let (mut core_vertex_count, mut skin_vertex_count) = (0u32, 0u32);
        let mut source_weights = Weights::default();
        let mut chunk_bones: Vec<Bone> = Vec::new();
        while r.has(16) {
            let kind = &r.p[r.pos..r.pos + 8];
            r.pos += 8;
            let chunk_ver = r.u32();
            let size = r.u32() as usize;
            if !r.has(size) {
                return bad("a mesh chunk is truncated");
            }
            let mut c = Bytes::new(r.p, r.pos + size, r.pos);
            if kind == b"COREMESH" {
                if chunk_ver == 1 {
                    core_vertex_count = c.u32();
                    if !read_verts(&mut c, core_vertex_count, 40, &mut verts) {
                        return bad("the COREMESH vertex array is truncated");
                    }
                    let nf = c.u32();
                    if !read_faces(&mut c, nf, 12, &mut tris) {
                        return bad("the COREMESH face array is truncated");
                    }
                    core = true;
                } else if chunk_ver == 2 {
                    return Read::Unsupported; // Draco: the C++ reader does these
                } else {
                    return bad(format!("COREMESH chunk version {chunk_ver} isn't supported yet"));
                }
            } else if kind.starts_with(b"LODS") {
                c.u16();
                c.u8();
                let n = c.u32();
                if n > 1_000_000 {
                    return bad("the mesh LOD table is too large");
                }
                for _ in 0..n {
                    if !c.has(4) {
                        return bad("the mesh LOD table is truncated");
                    }
                    lods.push(c.u32());
                }
            } else if kind == b"SKINNING" && chunk_ver == 1 {
                skin_vertex_count = c.u32();
                let n = skin_vertex_count as usize;
                if skin_vertex_count > MAX_VERTS || !c.has(n * 8) {
                    return bad("the SKINNING vertex table is invalid or truncated");
                }
                let mut slots = vec![[0u8; 4]; n];
                let mut weights = vec![[0u8; 4]; n];
                read_skin_bytes(&mut c, &mut slots, &mut weights);
                let bone_count = c.u32();
                if bone_count > 4096 {
                    return bad("the SKINNING bone count exceeds the safe limit");
                }
                let mut offsets = Vec::with_capacity(bone_count as usize);
                chunk_bones = Vec::with_capacity(bone_count as usize);
                for _ in 0..bone_count {
                    if !c.has(60) {
                        return bad("the SKINNING bone table is truncated");
                    }
                    let (off, b) = read_bone(&mut c, bone_count as usize);
                    offsets.push(off);
                    chunk_bones.push(b);
                }
                let table_size = c.u32();
                if table_size > 16 * 1024 * 1024 || !c.has(table_size as usize) {
                    return bad("the SKINNING bone-name table is invalid or truncated");
                }
                let table = &c.p[c.pos..c.pos + table_size as usize];
                c.pos += table_size as usize;
                name_bones(&mut chunk_bones, &offsets, table);
                let subset_count = c.u32();
                if subset_count > 65535 {
                    return bad("the SKINNING subset count exceeds the safe limit");
                }
                let mut subsets = Vec::with_capacity(subset_count as usize);
                for _ in 0..subset_count {
                    if !c.has(72) {
                        return bad("the SKINNING subset table is truncated");
                    }
                    subsets.push(read_subset(&mut c));
                }
                source_weights = skin_weights(n, &subsets, &slots, &weights, chunk_bones.len());
                have_skinning = !chunk_bones.is_empty() && source_weights.any();
            }
            r.pos += size;
        }
        if !core {
            return bad("the mesh file has no shape in it");
        }
        if have_skinning && skin_vertex_count == core_vertex_count && source_weights.corners() > 0 {
            // Each corner gets the weights of the vertex it came from.
            let mut expanded = Weights {
                starts: Vec::with_capacity(verts.len() + 1),
                ..Weights::default()
            };
            expanded.starts.push(0);
            for c in &verts {
                let i = c.source_index as usize;
                if i < source_weights.corners() {
                    for w in source_weights.of(i) {
                        expanded.bones.push(w.bone);
                        expanded.values.push(w.w);
                    }
                }
                expanded.starts.push(expanded.bones.len());
            }
            if expanded.any() {
                first_lod(&mut tris, &lods);
                return Read::Mesh(Mesh {
                    corners: verts,
                    tris,
                    flip_v: true,
                    skin: Some((chunk_bones, expanded)),
                    warning: None,
                });
            }
        } else if have_skinning && skin_vertex_count != core_vertex_count {
            warning = Some("the SKINNING vertex count does not match COREMESH; imported as static geometry".into());
        }
    } else {
        let mut why = b"mesh version ".to_vec();
        why.extend_from_slice(ver);
        why.extend_from_slice(b" isn't supported yet");
        return bad(why);
    }
    first_lod(&mut tris, &lods);
    Read::Mesh(Mesh {
        corners: verts,
        tris,
        flip_v: true,
        skin: None,
        warning,
    })
}

/// "version 1.00" / "1.01": text. Nine numbers per corner in `[x,y,z]` groups (position,
/// normal, uv). The 1.00 files are twice too big.
fn read_text(text: &[u8], start: usize, halve: bool) -> Read {
    let mut nums: Vec<f32> = Vec::with_capacity(text.len() / 6);
    let mut i = find(text, b'[', start);
    while let Some(at) = i {
        let mut s = at + 1;
        for _ in 0..3 {
            match strtof(text, s) {
                Number::None => break,
                Number::Unsupported => return Read::Unsupported,
                Number::Value(f, end) => {
                    nums.push(f);
                    s = end;
                    while s < text.len() && (text[s] == b',' || text[s] == b' ') {
                        s += 1;
                    }
                }
            }
        }
        i = find(text, b'[', at + 1);
    }
    let corners = nums.len() / 9;
    let scale = if halve { 0.5 } else { 1.0 };
    let verts: Vec<Corner> = nums
        .chunks_exact(9)
        .map(|f| Corner {
            pos: [f[0] * scale, f[1] * scale, f[2] * scale],
            normal: [f[3], f[4], f[5]],
            uv: [f[6], f[7]],
            ..Corner::default()
        })
        .collect();
    let tris: Vec<u32> = (0..(corners / 3 * 3) as u32).collect();
    Read::Mesh(Mesh {
        corners: verts,
        tris,
        flip_v: false,
        skin: None,
        warning: None,
    })
}

fn find(text: &[u8], what: u8, from: usize) -> Option<usize> {
    text.get(from..)?.iter().position(|&b| b == what).map(|k| k + from)
}

/// C's `isspace` in the "C" locale.
fn is_space(b: u8) -> bool {
    matches!(b, b' ' | b'\t' | b'\n' | 0x0b | 0x0c | b'\r')
}

/// C's `atoi`: leading spaces, a sign, then digits.
fn atoi(s: &[u8]) -> i64 {
    let mut i = 0;
    while i < s.len() && is_space(s[i]) {
        i += 1;
    }
    let mut neg = false;
    if i < s.len() && (s[i] == b'+' || s[i] == b'-') {
        neg = s[i] == b'-';
        i += 1;
    }
    let mut v: i64 = 0;
    while i < s.len() && s[i].is_ascii_digit() {
        v = (v * 10 + i64::from(s[i] - b'0')).min(i64::from(u32::MAX));
        i += 1;
    }
    if neg {
        -v
    } else {
        v
    }
}

enum Number {
    /// No number here (C's `strtof` would read nothing).
    None,
    /// A number C reads but this port doesn't (hexadecimal): let the C++ reader do the file.
    Unsupported,
    /// The value and where it ended.
    Value(f32, usize),
}

/// C's `strtof` (in the "C" locale) starting at `at`: the longest number it would read.
fn strtof(t: &[u8], at: usize) -> Number {
    let mut i = at;
    while i < t.len() && is_space(t[i]) {
        i += 1;
    }
    let num_start = i;
    let mut neg = false;
    if i < t.len() && (t[i] == b'+' || t[i] == b'-') {
        neg = t[i] == b'-';
        i += 1;
    }
    let lower = |k: usize| t.get(k).map(|b| b.to_ascii_lowercase());
    // Hexadecimal ("0x1p3"): rare, so the C++ reader handles those files.
    if lower(i) == Some(b'0') && lower(i + 1) == Some(b'x') {
        let k = i + 2;
        let hex_digit = |k: usize| t.get(k).is_some_and(|b| b.is_ascii_hexdigit());
        if hex_digit(k) || (t.get(k) == Some(&b'.') && hex_digit(k + 1)) {
            return Number::Unsupported;
        }
        // "0x" with nothing after it reads as just the 0.
        let v = if neg { -0.0 } else { 0.0 };
        return Number::Value(v, i + 1);
    }
    let word = |k: usize, w: &[u8]| (0..w.len()).all(|n| lower(k + n) == Some(w[n]));
    if word(i, b"inf") {
        let end = if word(i, b"infinity") { i + 8 } else { i + 3 };
        return Number::Value(if neg { f32::NEG_INFINITY } else { f32::INFINITY }, end);
    }
    if word(i, b"nan") {
        let mut end = i + 3;
        if t.get(end) == Some(&b'(') {
            let mut k = end + 1;
            while k < t.len() && (t[k].is_ascii_alphanumeric() || t[k] == b'_') {
                k += 1;
            }
            if t.get(k) == Some(&b')') {
                end = k + 1;
            }
        }
        let v = if neg { -f32::NAN } else { f32::NAN };
        return Number::Value(v, end);
    }
    let digits_start = i;
    while i < t.len() && t[i].is_ascii_digit() {
        i += 1;
    }
    let mut any = i > digits_start;
    if i < t.len() && t[i] == b'.' {
        let k = i + 1;
        let mut j = k;
        while j < t.len() && t[j].is_ascii_digit() {
            j += 1;
        }
        if any || j > k {
            any = true;
            i = j;
        }
    }
    if !any {
        return Number::None;
    }
    if i < t.len() && (t[i] == b'e' || t[i] == b'E') {
        let mut k = i + 1;
        if k < t.len() && (t[k] == b'+' || t[k] == b'-') {
            k += 1;
        }
        let ds = k;
        while k < t.len() && t[k].is_ascii_digit() {
            k += 1;
        }
        if k > ds {
            i = k;
        }
    }
    let text = std::str::from_utf8(&t[num_start..i]).unwrap_or("");
    match text.parse::<f32>() {
        Ok(v) => Number::Value(v, i),
        // Can't happen (the scan above only accepts what Rust reads too); be safe anyway.
        Err(_) => Number::Unsupported,
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn u16le(out: &mut Vec<u8>, v: u16) {
        out.extend_from_slice(&v.to_le_bytes());
    }
    fn u32le(out: &mut Vec<u8>, v: u32) {
        out.extend_from_slice(&v.to_le_bytes());
    }
    fn f32le(out: &mut Vec<u8>, v: f32) {
        out.extend_from_slice(&v.to_le_bytes());
    }
    const TRI: [[f32; 8]; 3] = [
        [-1., 0., 0., 0., 0., 1., 0., 0.],
        [1., 0., 0., 0., 0., 1., 1., 0.],
        [0., 1., 0., 0., 0., 1., 0.5, 1.],
    ];

    fn v2() -> Vec<u8> {
        let mut out = b"version 2.00\n".to_vec();
        u16le(&mut out, 12);
        out.push(36);
        out.push(12);
        u32le(&mut out, 3);
        u32le(&mut out, 1);
        for v in TRI {
            for x in v {
                f32le(&mut out, x);
            }
            out.extend_from_slice(&[127, 0, 0, 127]);
        }
        for i in 0..3 {
            u32le(&mut out, i);
        }
        out
    }

    fn mesh(r: Read) -> Mesh {
        match r {
            Read::Mesh(m) => m,
            other => panic!("expected a mesh, got {other:?}"),
        }
    }

    #[test]
    fn reads_version_2() {
        let m = mesh(read(&v2()));
        assert_eq!(m.corners.len(), 3);
        assert_eq!(m.tris, vec![0, 1, 2]);
        assert!(m.flip_v);
        assert_eq!(m.corners[2].uv, [0.5, 1.0]);
        assert_eq!(m.corners[0].tangent, [1.0, 0.0, 0.0, 1.0]);
    }

    #[test]
    fn reads_text_versions() {
        let text = b"version 1.00\n1\n[-1,0,0][0,0,1][0,0,0][1,0,0][0,0,1][1,0,0][0,1,0][0,0,1][0.5,1,0]";
        let m = mesh(read(text));
        assert_eq!(m.corners.len(), 3);
        assert_eq!(m.corners[0].pos, [-0.5, 0.0, 0.0]);
        assert!(!m.flip_v);
        let m = mesh(read(
            &text
                .iter()
                .map(|&b| if b == b'0' { b'0' } else { b })
                .collect::<Vec<_>>(),
        ));
        assert_eq!(m.tris.len(), 3);
        let mut t11 = text.to_vec();
        t11[11] = b'1';
        assert_eq!(mesh(read(&t11)).corners[0].pos, [-1.0, 0.0, 0.0]);
    }

    #[test]
    fn hex_numbers_go_to_cpp() {
        assert_eq!(read(b"version 1.01\n1\n[0x1p0,0,0]"), Read::Unsupported);
    }

    #[test]
    fn refuses_bad_files() {
        assert_eq!(read(b"hello"), bad("not a Roblox mesh file"));
        assert_eq!(read(b"version 2.00"), bad("the mesh file is cut short"));
        assert_eq!(read(b"version 9.00\n"), bad("mesh version 9.00 isn't supported yet"));
        let file = v2();
        for cut in 13..file.len() {
            assert_eq!(read(&file[..cut]), bad("the mesh file is cut short"), "cut at {cut}");
        }
    }

    #[test]
    fn strtof_matches_c() {
        let v = |s: &str| match strtof(s.as_bytes(), 0) {
            Number::Value(f, end) => Some((f, end)),
            _ => None,
        };
        assert_eq!(v("  1.5,"), Some((1.5, 5)));
        assert_eq!(v("-.25]"), Some((-0.25, 4)));
        assert_eq!(v("3."), Some((3.0, 2)));
        assert_eq!(v("1e3x"), Some((1000.0, 3)));
        assert_eq!(v("1e+x"), Some((1.0, 1)));
        assert_eq!(v("INFINITY"), Some((f32::INFINITY, 8)));
        assert_eq!(v("-infx"), Some((f32::NEG_INFINITY, 4)));
        assert_eq!(v("0x"), Some((0.0, 1)));
        assert!(v("nan(abc)").is_some_and(|(f, e)| f.is_nan() && e == 8));
        assert!(v(".").is_none());
        assert!(v("-").is_none());
        assert!(v("]").is_none());
    }

    /// Random and broken files: always an answer, never a panic.
    #[test]
    fn never_panics_on_garbage() {
        let mut seed = 0x1234_5678_9abc_def0u64;
        let mut next = || {
            seed ^= seed << 13;
            seed ^= seed >> 7;
            seed ^= seed << 17;
            seed
        };
        let base = v2();
        for _ in 0..20_000 {
            let mut f = base.clone();
            for _ in 0..(next() % 6 + 1) {
                let k = (next() as usize) % f.len();
                match next() % 3 {
                    0 => f[k] = next() as u8,
                    1 => f.truncate(k.max(1)),
                    _ => f.insert(k, next() as u8),
                }
            }
            let _ = read(&f);
        }
        for len in 0..64 {
            let f: Vec<u8> = (0..len).map(|_| next() as u8).collect();
            let _ = read(&f);
            let mut g = b"version 6.00\n".to_vec();
            g.extend_from_slice(&f);
            let _ = read(&g);
        }
    }
}
