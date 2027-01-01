//! Decoder for "PA30" deltas (msdelta) of raw data, which is what WinSxS manifests use. Deltas of
//! executables transform the source first; those are not needed here and are refused.
//!
//! File: "PA30", target FILETIME, then the outer bitstream: file type set, file type, flags, target
//! size, hash algorithm, hash, the buffer for the source's transform, the patch buffer.
//! Patch buffer: rift table, block parameters (Huffman code lengths), LZX-like matches. The window of
//! the matches starts with the source, and the target follows it.

mod bits;
mod huffman;
mod rift;

use anyhow::{bail, ensure, Context, Result};
use bits::BitReader;
use huffman::Huffman;
use rift::Rift;
use sha2::Digest;

const MAIN: usize = 600;
const LENGTH: usize = 256;
const ALIGNED: usize = 16;
const ALL: usize = MAIN + LENGTH + ALIGNED;

const TYPE_RAW: u64 = 1;

#[derive(Debug, Clone)]
pub struct Header {
    pub file_time: u64,
    pub file_type_set: u64,
    pub file_type: u64,
    pub flags: u64,
    pub target_size: u64,
    pub hash_alg: u32,
    pub hash: Vec<u8>,
}

fn parse(delta: &[u8]) -> Result<(Header, &[u8], &[u8])> {
    ensure!(delta.len() > 12 && &delta[..4] == b"PA30", "not a PA30 delta");
    let file_time = u64::from_le_bytes(delta[4..12].try_into()?);
    let mut r = BitReader::new(&delta[12..])?;
    let header = Header {
        file_time,
        file_type_set: r.number64()?,
        file_type: r.number64()?,
        flags: r.number64()?,
        target_size: r.number64()?,
        hash_alg: r.number32()?,
        hash: r.buffer()?.to_vec(),
    };
    let pre = r.buffer()?;
    Ok((header, pre, r.buffer()?))
}

pub fn header(delta: &[u8]) -> Result<Header> {
    Ok(parse(delta)?.0)
}

/// What the header says about the target's hash.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum HashCheck {
    Matched,
    /// The header has no hash (algorithm 0). Only the size was checked; the caller has to get its
    /// proof elsewhere.
    Absent,
}

pub struct Applied {
    pub data: Vec<u8>,
    pub hash: HashCheck,
}

/// Compares `data` with the header's size and hash.
fn verify(h: &Header, data: &[u8]) -> Result<HashCheck> {
    ensure!(data.len() as u64 == h.target_size, "{} bytes instead of {}", data.len(), h.target_size);
    let got = match h.hash_alg {
        0 if h.hash.is_empty() => return Ok(HashCheck::Absent),
        0x8003 => md5::Md5::digest(data).to_vec(),
        0x8004 => sha1::Sha1::digest(data).to_vec(),
        0x800c => sha2::Sha256::digest(data).to_vec(),
        a => bail!("hash algorithm {a:#x}"),
    };
    ensure!(got == h.hash, "target hash differs");
    Ok(HashCheck::Matched)
}

/// Applies the delta to its source and checks the size, and the hash if there is one.
pub fn apply(source: &[u8], delta: &[u8]) -> Result<Applied> {
    let (h, pre, patch) = parse(delta).context("PA30 header")?;
    ensure!(h.file_type == TYPE_RAW, "file type {:#x} needs a transform", h.file_type);
    ensure!(pre.is_empty(), "raw delta with a transform buffer");
    ensure!(h.target_size < 1 << 30, "target of {} bytes", h.target_size);
    let data = decompress(source, patch, h.target_size as usize).context("PA30 patch")?;
    let hash = verify(&h, &data)?;
    Ok(Applied { data, hash })
}

struct Block {
    start: u64,
    lengths: Vec<u8>,
}

fn read_blocks(r: &mut BitReader) -> Result<Vec<Block>> {
    if r.bit()? {
        let lengths = [MAIN, LENGTH, ALIGNED].into_iter().flat_map(Huffman::default_lengths).collect();
        return Ok(vec![Block { start: 0, lengths }]);
    }
    let count = r.number32()? as usize;
    ensure!(count > 0 && count <= r.bits_left(), "{count} blocks");
    let mut starts = Vec::with_capacity(count);
    let mut start = 0u64;
    for _ in 0..count {
        start = start.checked_add(r.number64()?).context("block start")?;
        starts.push(start);
    }
    let mut pre = [0u8; 39];
    for l in &mut pre {
        *l = r.bits(4)? as u8;
    }
    let pre = Huffman::new(&pre)?;
    let mut blocks = Vec::with_capacity(count);
    let mut lengths = vec![0u8; ALL];
    for start in starts {
        lengths = read_lengths(r, &pre, &lengths)?;
        blocks.push(Block { start, lengths: lengths.clone() });
    }
    Ok(blocks)
}

fn read_lengths(r: &mut BitReader, pre: &Huffman, prev: &[u8]) -> Result<Vec<u8>> {
    let mut out: Vec<u8> = Vec::with_capacity(ALL);
    while out.len() < ALL {
        let i = out.len();
        let sym = pre.read(r)? as u8;
        match sym {
            0..=16 => out.push(sym),
            17..=19 => out.push(prev[i] + (sym - 16)),
            20..=22 => out.push(prev[i].checked_sub(sym - 19).context("code length below zero")?),
            _ => {
                let code = u32::from(sym - 23) & 7;
                let run = if code < 3 { code + 1 } else { 1 << (code - 1) | r.bits(code - 1)? } as usize;
                ensure!(i + run <= ALL, "run of code lengths");
                if sym < 31 {
                    let last = *out.last().context("run without a code length")?;
                    out.resize(i + run, last);
                } else {
                    out.extend_from_slice(&prev[i..i + run]);
                }
            }
        }
    }
    Ok(out)
}

/// Extra bits of a match, before its length.
enum From {
    /// From the source, this far before the position the rift table names.
    Source(i64),
    /// From the source along the rift table, across its entries.
    Rift,
    Recent(usize),
    Distance(u64),
}

fn decompress(source: &[u8], patch: &[u8], size: usize) -> Result<Vec<u8>> {
    if size == 0 && patch.is_empty() {
        return Ok(Vec::new());
    }
    let mut r = BitReader::new(patch)?;
    let mut rift = Rift::read(&mut r)?;
    // The source comes first in the window: without other information, target byte 0 corresponds
    // to source byte 0.
    let base = source.len() as i64;
    if rift.0.iter().all(|e| e.0 != base) {
        rift.0.push((base, -base));
        rift.0.sort_by_key(|e| e.0);
    }
    let blocks = read_blocks(&mut r)?;

    let mut win = Vec::with_capacity(source.len() + size);
    win.extend_from_slice(source);
    let end = source.len() + size;
    let mut recent = [0u64; 3];
    let mut blocks = blocks.iter().peekable();
    let mut trees = None;

    while win.len() < end {
        while let Some(b) = blocks.next_if(|b| b.start <= win.len() as u64) {
            trees = Some((
                Huffman::new(&b.lengths[..MAIN])?,
                Huffman::new(&b.lengths[MAIN..MAIN + LENGTH])?,
                Huffman::new(&b.lengths[MAIN + LENGTH..])?,
            ));
        }
        let (main, length, aligned) = trees.as_ref().context("no block at the start")?;

        let sym = u32::from(main.read(&mut r)?);
        if sym < 256 {
            win.push(sym as u8);
            continue;
        }
        let from = match (sym - 256) >> 3 {
            0 => From::Source(i64::from(r.bits(14)?) - 0x2000),
            1 => From::Source(match i64::from(r.bits(16)?) - 0x8000 {
                v if v < 0 => v - 0x2000,
                v => v + 0x2000,
            }),
            2 => From::Source(match i64::from(r.bits(18)?) - 0x20000 {
                v if v < 0 => v - 0xa000,
                v => v + 0xa000,
            }),
            3 => From::Rift,
            s @ 4..=6 => From::Recent(s as usize - 4),
            s @ 8..=10 => From::Distance(u64::from(s - 7)),
            s => {
                let slot = match s {
                    7 => match (r.bit()?, 0) {
                        (false, _) => 43 + r.bits(2)?,
                        _ if !r.bit()? => 47 + r.bits(3)?,
                        _ => 55 + r.bits(4)?,
                    },
                    s => s,
                };
                let n = (slot - 9) >> 1;
                let top = u64::from(2 | (slot - 11) & 1) << n;
                From::Distance(if n < 4 {
                    top | u64::from(r.bits(n)?)
                } else {
                    top | u64::from(r.bits(n - 4)?) << 4 | u64::from(aligned.read(&mut r)?)
                })
            }
        };
        let len = match (sym - 256) & 7 {
            0 => match length.read(&mut r)? {
                0 => {
                    let n = r.unary(23)? + 8;
                    (1usize << n | r.bits(n)? as usize) + 8
                }
                l => usize::from(l) + 8,
            },
            l => l as usize + 1,
        };
        ensure!(len <= end - win.len(), "match of {len} bytes leaves the target");

        let pos = win.len() as i64;
        let distance = match from {
            From::Distance(d) => d,
            From::Recent(i) => recent[i],
            From::Source(delta) => (delta - rift.at(pos).0) as u64,
            From::Rift => {
                let first = (-rift.at(pos).0) as u64;
                let mut left = len as i64;
                while left > 0 {
                    let pos = win.len() as i64;
                    let (offset, until) = rift.at(pos);
                    let n = left.min(until - pos);
                    copy(&mut win, (-offset) as u64, n as usize)?;
                    left -= n;
                }
                first
            }
        };
        if !matches!(from, From::Rift) {
            copy(&mut win, distance, len)?;
        }
        if let Some(i) = recent.iter().position(|d| *d == distance) {
            recent[..=i].rotate_right(1);
        } else {
            recent = [distance, recent[0], recent[1]];
        }
    }
    Ok(win.split_off(source.len()))
}

fn copy(win: &mut Vec<u8>, distance: u64, len: usize) -> Result<()> {
    ensure!(distance > 0 && distance <= win.len() as u64, "distance {distance} at {}", win.len());
    let from = win.len() - distance as usize;
    for i in from..from + len {
        win.push(win[i]);
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn copies_may_overlap() {
        let mut w = b"ab".to_vec();
        copy(&mut w, 2, 5).unwrap();
        assert_eq!(w, b"abababa");
        assert!(copy(&mut w, 8, 1).is_err());
        assert!(copy(&mut w, 0, 1).is_err());
    }

    #[test]
    fn refuses_garbage() {
        assert!(apply(b"", b"PA30").is_err());
        assert!(apply(b"", b"PA19xxxxxxxxxxxxxxxx").is_err());
        assert!(apply(b"", &[b'P', b'A', b'3', b'0', 0, 0, 0, 0, 0, 0, 0, 0, 0x18, 0x23, 0x50]).is_err());
    }
}
