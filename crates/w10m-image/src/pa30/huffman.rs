//! Canonical Huffman codes of PA30. Only the code lengths are transmitted. Unlike DEFLATE the tree
//! leans left: the numerically smallest codes are the longest ones.

use super::bits::BitReader;
use anyhow::{bail, ensure, Result};

const MAX_BITS: usize = 16;

pub struct Huffman {
    /// Per length 1..=16: the first (left-aligned within its length) code, and where its symbols start.
    first: [u32; MAX_BITS + 1],
    count: [u32; MAX_BITS + 1],
    start: [u32; MAX_BITS + 1],
    /// Symbols by length, then by number.
    symbols: Vec<u16>,
}

impl Huffman {
    pub fn new(lengths: &[u8]) -> Result<Self> {
        let mut count = [0u32; MAX_BITS + 1];
        for &l in lengths {
            ensure!(usize::from(l) <= MAX_BITS, "code length {l}");
            count[usize::from(l)] += 1;
        }
        count[0] = 0;
        let used: u32 = count.iter().sum();
        let mut free = 1i64;
        for c in &count[1..] {
            free = free * 2 - i64::from(*c);
            ensure!(free >= 0, "over-subscribed Huffman code");
        }
        ensure!(free == 0 || used == 0 || (used == 1 && count[1] == 1), "incomplete Huffman code");

        // From the longest length up: the codes of a length begin after the parents of longer ones.
        let mut first = [0u32; MAX_BITS + 1];
        let mut next = 0;
        for l in (1..=MAX_BITS).rev() {
            first[l] = next;
            next = (next + count[l]) / 2;
        }
        let mut start = [0u32; MAX_BITS + 1];
        for l in 2..=MAX_BITS {
            start[l] = start[l - 1] + count[l - 1];
        }
        let mut symbols = vec![0u16; used as usize];
        let mut slot = start;
        for (sym, &l) in lengths.iter().enumerate().filter(|(_, l)| **l > 0) {
            symbols[slot[usize::from(l)] as usize] = sym as u16;
            slot[usize::from(l)] += 1;
        }
        Ok(Self { first, count, start, symbols })
    }

    /// Lengths of a complete code that gives every symbol the same weight; the lower symbols get the
    /// shorter codes.
    pub fn default_lengths(size: usize) -> Vec<u8> {
        if size <= 2 {
            return vec![1; size];
        }
        let len = (size - 1).ilog2() + 1;
        let shorter = (1usize << len) - size;
        (0..size).map(|i| (len - u32::from(i < shorter)) as u8).collect()
    }

    pub fn read(&self, r: &mut BitReader) -> Result<u16> {
        let mut bits = r.peek(MAX_BITS as u32);
        let mut code = 0;
        for l in 1..=MAX_BITS {
            code = code << 1 | (bits & 1);
            bits >>= 1;
            if code >= self.first[l] {
                let i = code - self.first[l];
                if i < self.count[l] {
                    r.skip(l as u32)?;
                    return Ok(self.symbols[(self.start[l] + i) as usize]);
                }
            }
        }
        bail!("invalid Huffman code")
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn default_codes_are_complete() {
        for size in [2usize, 3, 16, 39, 256, 600] {
            Huffman::new(&Huffman::default_lengths(size)).unwrap();
        }
        let l = Huffman::default_lengths(600);
        assert_eq!((l[423], l[424]), (9, 10));
    }

    #[test]
    fn rejects_bad_codes() {
        assert!(Huffman::new(&[1, 2]).is_err());
        assert!(Huffman::new(&[1, 1, 1]).is_err());
        assert!(Huffman::new(&[0, 0]).is_ok());
    }

    #[test]
    fn long_codes_are_the_small_ones() {
        // lengths a=1 b=2 c=2: c and b are 00, 01, a is 1
        let h = Huffman::new(&[1, 2, 2]).unwrap();
        // padding 0, then a (1), b (0,0), c (0,1): bits 000 1 00 01 -> 0b1000_1000
        let data = [0b1000_1000u8];
        let mut r = BitReader::new(&data).unwrap();
        assert_eq!([h.read(&mut r).unwrap(), h.read(&mut r).unwrap(), h.read(&mut r).unwrap()], [0, 1, 2]);
    }
}
