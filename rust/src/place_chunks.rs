//! Unpacking binary place and model files (`.rbxl` / `.rbxm`): the second piece moved to
//! Rust (docs/engine/rust.md), part 1 of the place and model file reader.
//!
//! A binary file is a 32-byte header and then chunks: a 4-letter name, the packed size,
//! the unpacked size, 4 spare bytes and the data (stored as is, LZ4-packed or
//! zstd-packed). This walks the chunks one at a time and unpacks each, exactly like the
//! chunk loop at the top of `readBinary` in `src/scene/RobloxFile.cpp`; the C++ side still
//! reads what's inside them (classes, properties, parents).
//!
//! What it does better than the C++ loop, without changing any file that loads today:
//! - A packed chunk can say it unpacks to at most [`MAX_UNPACKED`] bytes. The C++ loop
//!   believed any size up to 4 GB and tried to make room for it, so one changed number in
//!   a file could use up all the memory and crash the game.
//! - LZ4 unpacking stops as soon as it goes past the size the chunk promised (the C++ loop
//!   kept going, then failed at the end, so a small chunk could fill gigabytes first).
//! - A chunk stored as is points straight into the file: no copy.
//!
//! zstd itself stays the C library the engine already uses: the C++ side passes a function
//! that unpacks with it.

/// The most one packed chunk may unpack to (512 MiB): far more than any real place.
pub const MAX_UNPACKED: usize = 512 * 1024 * 1024;

/// Unpacks `src` (a whole zstd frame) into `dst`; the number of bytes written, or `None` if
/// it can't. Given by the C++ side (zstd is a C library).
pub type Zstd<'z> = &'z mut dyn FnMut(&mut [u8], &[u8]) -> Option<usize>;

/// One step through a file.
#[derive(Debug, PartialEq)]
pub enum Step<'a> {
    /// The next chunk: its name (up to 4 letters, cut at a zero byte) and its unpacked bytes.
    Chunk(Vec<u8>, ChunkBytes<'a>),
    /// No more chunks (an `END` chunk, or the file ran out).
    Done,
    /// The file can't be read: why, in the same words as the C++ reader.
    Bad(&'static str),
}

/// A chunk's bytes: straight from the file, or unpacked into the reader's buffer.
#[derive(Debug, PartialEq)]
pub enum ChunkBytes<'a> {
    /// Stored as is: a slice of the file.
    File(&'a [u8]),
    /// Unpacked: in [`Chunks::buffer`].
    Unpacked,
}

/// Walks the chunks of a binary place or model file.
pub struct Chunks<'a> {
    data: &'a [u8],
    pos: usize,
    finished: bool,
    /// The last unpacked chunk.
    pub buffer: Vec<u8>,
}

/// The first 8 bytes of every binary place or model file.
pub const MAGIC: &[u8; 8] = b"<roblox!";

impl<'a> Chunks<'a> {
    /// Start reading `data`, or say why it isn't a binary place or model file.
    pub fn new(data: &'a [u8]) -> Result<Self, &'static str> {
        if data.len() < 32 || !data.starts_with(MAGIC) {
            return Err("not a Roblox file");
        }
        Ok(Chunks {
            data,
            pos: 32,
            finished: false,
            buffer: Vec::new(),
        })
    }

    fn u32_at(&self, at: usize) -> u32 {
        u32::from_le_bytes([self.data[at], self.data[at + 1], self.data[at + 2], self.data[at + 3]])
    }

    /// The next chunk, unpacked. After [`Step::Done`] or [`Step::Bad`] it stays done.
    pub fn next(&mut self, zstd: Zstd) -> Step<'a> {
        if self.finished || self.pos + 16 > self.data.len() {
            self.finished = true;
            return Step::Done;
        }
        let head = &self.data[self.pos..self.pos + 4];
        let name: Vec<u8> = head.iter().copied().take_while(|&b| b != 0).collect();
        let clen = self.u32_at(self.pos + 4) as usize;
        let ulen = self.u32_at(self.pos + 8) as usize;
        self.pos += 16;
        let stored = if clen == 0 { ulen } else { clen };
        if stored > self.data.len() - self.pos {
            // The C++ loop stops here without an error: the chunks so far still count.
            self.finished = true;
            return Step::Done;
        }
        let packed = &self.data[self.pos..self.pos + stored];
        self.pos += stored;
        let bytes = if clen == 0 {
            ChunkBytes::File(packed)
        } else if ulen > MAX_UNPACKED {
            self.finished = true;
            return Step::Bad("part of the file is too big to unpack");
        } else if packed.len() >= 4 && packed[..4] == [0x28, 0xB5, 0x2F, 0xFD] {
            // (A fresh zeroed buffer: the system hands those out without touching the memory,
            // so a chunk that lies about its size costs nothing until zstd writes to it.)
            self.buffer = vec![0u8; ulen];
            match zstd(&mut self.buffer, packed) {
                Some(got) if got == ulen => ChunkBytes::Unpacked,
                _ => {
                    self.finished = true;
                    return Step::Bad("couldn't unpack part of the file (zstd)");
                }
            }
        } else if lz4_unpack(packed, ulen, &mut self.buffer) {
            ChunkBytes::Unpacked
        } else {
            self.finished = true;
            return Step::Bad("couldn't unpack part of the file (lz4)");
        };
        if name == b"END" {
            self.finished = true;
            return Step::Done;
        }
        Step::Chunk(name, bytes)
    }
}

/// LZ4 block format (what these files used for years) into `out`, which must come out
/// exactly `size` bytes long. Same rules as the C++ `lz4Decompress`, but it stops as soon
/// as the output would pass `size` (a chunk can't unpack to more than it says anyway).
pub fn lz4_unpack(src: &[u8], size: usize, out: &mut Vec<u8>) -> bool {
    out.clear();
    out.reserve(size);
    let n = src.len();
    let mut i = 0usize;
    while i < n {
        let token = src[i];
        i += 1;
        let mut lit = (token >> 4) as usize;
        if lit == 15 {
            loop {
                if i >= n {
                    return false;
                }
                let b = src[i];
                i += 1;
                lit += b as usize;
                if b != 255 {
                    break;
                }
            }
        }
        if lit > n - i || out.len() + lit > size {
            return false;
        }
        out.extend_from_slice(&src[i..i + lit]);
        i += lit;
        if i >= n {
            break; // the last sequence has no match
        }
        if i + 2 > n {
            return false;
        }
        let offset = src[i] as usize | (src[i + 1] as usize) << 8;
        i += 2;
        if offset == 0 || offset > out.len() {
            return false;
        }
        let mut len = (token & 15) as usize;
        if len == 15 {
            loop {
                if i >= n {
                    return false;
                }
                let b = src[i];
                i += 1;
                len += b as usize;
                if b != 255 {
                    break;
                }
            }
        }
        len += 4;
        if out.len() + len > size {
            return false;
        }
        let start = out.len() - offset;
        if offset >= len {
            out.extend_from_within(start..start + len);
        } else {
            for k in 0..len {
                let b = out[start + k]; // overlapping copy: one byte at a time
                out.push(b);
            }
        }
    }
    out.len() == size
}

#[cfg(test)]
mod tests {
    use super::*;

    fn header() -> Vec<u8> {
        let mut f = MAGIC.to_vec();
        f.resize(32, 0);
        f
    }
    fn chunk(f: &mut Vec<u8>, name: &[u8; 4], clen: u32, ulen: u32, data: &[u8]) {
        f.extend_from_slice(name);
        f.extend_from_slice(&clen.to_le_bytes());
        f.extend_from_slice(&ulen.to_le_bytes());
        f.extend_from_slice(&[0; 4]);
        f.extend_from_slice(data);
    }
    fn no_zstd() -> impl FnMut(&mut [u8], &[u8]) -> Option<usize> {
        |_: &mut [u8], _: &[u8]| None
    }
    type Named = Vec<(Vec<u8>, Vec<u8>)>;
    fn all(data: &[u8], zstd: Zstd) -> Result<Named, &'static str> {
        let mut c = Chunks::new(data)?;
        let mut out = Vec::new();
        loop {
            match c.next(zstd) {
                Step::Chunk(name, ChunkBytes::File(b)) => out.push((name, b.to_vec())),
                Step::Chunk(name, ChunkBytes::Unpacked) => out.push((name, c.buffer.clone())),
                Step::Done => return Ok(out),
                Step::Bad(why) => return Err(why),
            }
        }
    }

    #[test]
    fn stored_and_lz4_chunks() {
        let mut f = header();
        chunk(&mut f, b"INST", 0, 3, b"abc");
        // LZ4: 2 literals "xy", then a match of 6 at offset 2 -> "xyxyxyxy"
        chunk(&mut f, b"PROP", 4, 8, &[0x22, b'x', b'y', 0x02, 0x00][..4]);
        let mut z = no_zstd();
        assert_eq!(all(&f, &mut z), Err("couldn't unpack part of the file (lz4)"));

        let mut f = header();
        chunk(&mut f, b"INST", 0, 3, b"abc");
        chunk(&mut f, b"PROP", 5, 8, &[0x22, b'x', b'y', 0x02, 0x00]);
        chunk(&mut f, b"END\0", 0, 0, b"");
        chunk(&mut f, b"PRNT", 0, 1, b"z"); // after END: never read
        assert_eq!(
            all(&f, &mut z),
            Ok(vec![
                (b"INST".to_vec(), b"abc".to_vec()),
                (b"PROP".to_vec(), b"xyxyxyxy".to_vec())
            ])
        );
    }

    #[test]
    fn zstd_goes_to_the_callback() {
        let mut f = header();
        chunk(&mut f, b"SSTR", 6, 3, &[0x28, 0xB5, 0x2F, 0xFD, 1, 2]);
        let mut z = |dst: &mut [u8], src: &[u8]| {
            assert_eq!(src, &[0x28, 0xB5, 0x2F, 0xFD, 1, 2]);
            dst.copy_from_slice(b"hey");
            Some(3)
        };
        assert_eq!(all(&f, &mut z), Ok(vec![(b"SSTR".to_vec(), b"hey".to_vec())]));
        let mut short = |_: &mut [u8], _: &[u8]| Some(2);
        assert_eq!(all(&f, &mut short), Err("couldn't unpack part of the file (zstd)"));
    }

    #[test]
    fn huge_sizes_are_refused_without_allocating() {
        let mut f = header();
        chunk(&mut f, b"PROP", 1, u32::MAX, &[0x10]);
        let mut z = no_zstd();
        assert_eq!(all(&f, &mut z), Err("part of the file is too big to unpack"));
        // An LZ4 chunk that would grow past what it promised stops early.
        let mut out = Vec::new();
        assert!(!lz4_unpack(
            &[0x1F, b'a', 0x01, 0x00, 255, 255, 255, 255, 0],
            100,
            &mut out
        ));
        assert!(out.len() <= 100);
    }

    #[test]
    fn short_files() {
        assert!(Chunks::new(b"<roblox!").is_err());
        assert!(Chunks::new(&[0u8; 40]).is_err());
        let mut f = header();
        chunk(&mut f, b"INST", 0, 50, b"only a bit");
        let mut z = no_zstd();
        assert_eq!(all(&f, &mut z), Ok(vec![])); // cut short: stops, like the C++ loop
    }

    #[test]
    fn never_panics_on_garbage() {
        let mut seed = 0x0123_4567_89ab_cdefu64;
        let mut next = || {
            seed ^= seed << 13;
            seed ^= seed >> 7;
            seed ^= seed << 17;
            seed
        };
        let mut base = header();
        chunk(&mut base, b"INST", 0, 3, b"abc");
        chunk(&mut base, b"PROP", 5, 8, &[0x22, b'x', b'y', 0x02, 0x00]);
        chunk(&mut base, b"SSTR", 6, 3, &[0x28, 0xB5, 0x2F, 0xFD, 1, 2]);
        let mut z = |dst: &mut [u8], _: &[u8]| Some(dst.len());
        for _ in 0..20_000 {
            let mut f = base.clone();
            for _ in 0..(next() % 5 + 1) {
                let k = (next() as usize) % f.len();
                match next() % 3 {
                    0 => f[k] = next() as u8,
                    1 => f.truncate(k.max(1)),
                    _ => f.insert(k, next() as u8),
                }
            }
            let _ = all(&f, &mut z);
        }
        for len in 0..200 {
            let src: Vec<u8> = (0..len).map(|_| next() as u8).collect();
            let mut out = Vec::new();
            let _ = lz4_unpack(&src, (next() % 4096) as usize, &mut out);
        }
    }
}
