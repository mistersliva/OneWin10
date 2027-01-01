//! The PA30 bitstream: bits LSB first, a 3-bit count of padding bits up front, integers as a
//! unary nibble count followed by the nibbles.

use anyhow::{bail, ensure, Result};

pub struct BitReader<'a> {
    data: &'a [u8],
    /// Next bit to read, counted from the start of `data`.
    at: usize,
    /// Number of bits that carry data.
    end: usize,
}

impl<'a> BitReader<'a> {
    pub fn new(data: &'a [u8]) -> Result<Self> {
        ensure!(!data.is_empty(), "empty bitstream");
        let mut r = Self { data, at: 0, end: data.len() * 8 };
        let pad = r.bits(3)? as usize;
        ensure!(r.end - pad >= r.at, "padding longer than the bitstream");
        r.end -= pad;
        Ok(r)
    }

    pub fn bits_left(&self) -> usize {
        self.end - self.at
    }

    /// Up to 32 bits without consuming them; bits after the end read as zero.
    pub fn peek(&self, n: u32) -> u32 {
        debug_assert!(n <= 32);
        let byte = self.at / 8;
        let mut v = 0u64;
        for (i, b) in self.data[byte.min(self.data.len())..].iter().take(5).enumerate() {
            v |= u64::from(*b) << (8 * i);
        }
        ((v >> (self.at % 8)) & ((1u64 << n) - 1)) as u32
    }

    pub fn skip(&mut self, n: u32) -> Result<()> {
        ensure!(self.bits_left() >= n as usize, "bitstream ended early");
        self.at += n as usize;
        Ok(())
    }

    pub fn bits(&mut self, n: u32) -> Result<u32> {
        let v = self.peek(n);
        self.skip(n)?;
        Ok(v)
    }

    pub fn bits64(&mut self, n: u32) -> Result<u64> {
        let low = u64::from(self.bits(n.min(32))?);
        Ok(low | u64::from(self.bits(n.saturating_sub(32))?) << 32)
    }

    pub fn bit(&mut self) -> Result<bool> {
        Ok(self.bits(1)? == 1)
    }

    /// Zero bits up to a one bit, which is consumed too.
    pub fn unary(&mut self, max: u32) -> Result<u32> {
        for n in 0..=max {
            if self.bit()? {
                return Ok(n);
            }
        }
        bail!("unary count over {max}")
    }

    pub fn number64(&mut self) -> Result<u64> {
        let nibbles = self.unary(15)? + 1;
        self.bits64(4 * nibbles)
    }

    pub fn number32(&mut self) -> Result<u32> {
        let nibbles = self.unary(7)? + 1;
        self.bits(4 * nibbles)
    }

    /// Size, padding to a byte boundary, bytes.
    pub fn buffer(&mut self) -> Result<&'a [u8]> {
        let len = self.number64()? as usize;
        let start = self.at.div_ceil(8);
        ensure!(len <= self.data.len() && start + len <= self.data.len(), "buffer of {len} bytes leaves the stream");
        self.at = (start + len) * 8;
        ensure!(self.at <= self.end.next_multiple_of(8), "buffer leaves the stream");
        self.at = self.at.min(self.end);
        Ok(&self.data[start..start + len])
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn numbers_and_padding() {
        // padding 1, then 14 (one nibble), then 17 (two nibbles)
        let mut r = BitReader::new(&[0xe9, 0x46, 0x00]).unwrap();
        assert_eq!(r.number64().unwrap(), 14);
        assert_eq!(r.number64().unwrap(), 17);
        assert_eq!(r.bits_left(), 24 - 1 - 3 - 5 - 10);
        assert!(r.bits(32).is_err());
    }

    #[test]
    fn buffer_is_byte_aligned() {
        // padding 0, size 2 (1 nibble): bits 000 1 0100 -> 0b0010_1000, then two bytes
        let mut r = BitReader::new(&[0b0010_1000, 0xaa, 0xbb]).unwrap();
        assert_eq!(r.buffer().unwrap(), &[0xaa, 0xbb]);
        assert_eq!(r.bits_left(), 0);
    }
}
