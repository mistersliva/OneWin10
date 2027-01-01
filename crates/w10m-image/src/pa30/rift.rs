//! Rift tables: where in the source the data for a position of the target comes from.
//! `offset(position)` holds from one entry's `left` to the next one's.

use super::{bits::BitReader, huffman::Huffman};
use anyhow::{ensure, Result};

/// Signed integers with a Huffman coded magnitude slot: 0..126 positive, 126..252 the complement.
struct IntCode(Huffman);

const HALF: u32 = 126;

impl IntCode {
    fn read(r: &mut BitReader) -> Result<Self> {
        let positive = r.bits(8)?;
        let negative = r.bits(8)?;
        let mut run = r.bits(8)?;
        ensure!(positive <= HALF && negative <= HALF && run <= 2 * HALF - positive - negative, "integer code header");
        let mut lengths = [0u8; 2 * HALF as usize];
        for l in &mut lengths[..positive as usize] {
            *l = r.bits(4)? as u8 + 1;
        }
        for l in &mut lengths[HALF as usize..(HALF + negative) as usize] {
            *l = r.bits(4)? as u8 + 1;
        }
        // The lengths that are not in the stream: one value for `run` symbols, one less for the rest.
        let mut len = r.bits(4)? as u8 + 1;
        for i in (positive..HALF).chain(HALF + negative..2 * HALF) {
            if run == 0 {
                ensure!(len > 0, "integer code length");
                len -= 1;
                run = u32::MAX;
            }
            run -= 1;
            lengths[i as usize] = len;
        }
        Ok(Self(Huffman::new(&lengths)?))
    }

    fn next(&self, r: &mut BitReader) -> Result<i64> {
        let sym = u32::from(self.0.read(r)?);
        let slot = sym % HALF;
        let v = if slot < 4 {
            u64::from(slot)
        } else {
            let extra = slot / 2 - 1;
            u64::from(2 + slot % 2) << extra | r.bits64(extra)?
        } as i64;
        Ok(if sym >= HALF { !v } else { v })
    }
}

/// Entries (left, offset), sorted by left.
#[derive(Debug, PartialEq)]
pub struct Rift(pub Vec<(i64, i64)>);

impl Rift {
    pub fn read(r: &mut BitReader) -> Result<Self> {
        let mut out = Vec::new();
        if r.bit()? {
            let (lefts, offsets) = (IntCode::read(r)?, IntCode::read(r)?);
            let count = r.number64()?;
            ensure!(count <= r.bits_left() as u64, "rift table of {count} entries");
            let (mut left, mut offset) = (0i64, 0i64);
            for _ in 0..count {
                left = left.wrapping_add(lefts.next(r)?);
                offset = offset.wrapping_add(offsets.next(r)?);
                out.push((left, offset));
            }
        }
        out.sort_by_key(|e| e.0);
        Ok(Self(out))
    }

    /// The offset at `pos`, and the first position it no longer holds for. Positions before the
    /// first entry use the last one.
    pub fn at(&self, pos: i64) -> (i64, i64) {
        let i = self.0.partition_point(|e| e.0 <= pos);
        let end = self.0.get(i).map_or(i64::MAX, |e| e.0);
        let entry = if i == 0 { self.0.last() } else { self.0.get(i - 1) };
        (entry.map_or(0, |e| e.1), end)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn lookup() {
        let t = Rift(vec![(10, -10), (20, -15)]);
        assert_eq!(t.at(10), (-10, 20));
        assert_eq!(t.at(25), (-15, i64::MAX));
        assert_eq!(t.at(3), (-15, 10));
    }
}
