//! The little of PE files that the tool needs: machine type and resources.

use anyhow::{ensure, Context, Result};

fn u16_at(b: &[u8], at: usize) -> Result<u16> {
    Ok(u16::from_le_bytes(b.get(at..at + 2).context("PE file too short")?.try_into()?))
}

fn u32_at(b: &[u8], at: usize) -> Result<u32> {
    Ok(u32::from_le_bytes(b.get(at..at + 4).context("PE file too short")?.try_into()?))
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub enum Machine {
    Arm64,
    Arm,
    Other(u16),
}

pub fn machine(b: &[u8]) -> Option<Machine> {
    if b.get(..2)? != b"MZ" {
        return None;
    }
    let pe = u32_at(b, 0x3c).ok()? as usize;
    if b.get(pe..pe + 4)? != b"PE\0\0" {
        return None;
    }
    Some(match u16_at(b, pe + 4).ok()? {
        0xaa64 => Machine::Arm64,
        0x1c4 | 0x1c0 | 0x1c2 => Machine::Arm,
        m => Machine::Other(m),
    })
}

/// The PKCS#7 structure of the signature in the file, if it has one.
pub fn signature(b: &[u8]) -> Option<&[u8]> {
    machine(b)?;
    let opt = u32_at(b, 0x3c).ok()? as usize + 24;
    let dirs = opt + if u16_at(b, opt).ok()? == 0x20b { 112 } else { 96 };
    // The security directory has an offset in the file, not an RVA: {length, revision, type, PKCS#7}
    let (at, size) = (u32_at(b, dirs + 32).ok()? as usize, u32_at(b, dirs + 36).ok()?);
    if size == 0 {
        return None;
    }
    b.get(at + 8..at + u32_at(b, at).ok()? as usize)
}

/// The first language of a resource with numeric type and name.
pub fn resource(b: &[u8], kind: u32, name: u32) -> Result<&[u8]> {
    ensure!(machine(b).is_some(), "not a PE file");
    let pe = u32_at(b, 0x3c)? as usize;
    let sections = u16_at(b, pe + 6)? as usize;
    let opt = pe + 24;
    let table = opt + u16_at(b, pe + 20)? as usize;
    let dirs = opt + if u16_at(b, opt)? == 0x20b { 112 } else { 96 };
    let offset = |rva: u32| -> Result<usize> {
        for s in 0..sections {
            let at = table + 40 * s;
            let (vsize, va) = (u32_at(b, at + 8)?, u32_at(b, at + 12)?);
            let (rsize, raw) = (u32_at(b, at + 16)?, u32_at(b, at + 20)?);
            if rva >= va && rva - va < vsize.max(rsize) {
                return Ok((raw + rva - va) as usize);
            }
        }
        anyhow::bail!("RVA {rva:#x} is in no section")
    };
    let base = offset(u32_at(b, dirs + 16)?)?;
    let entries = |dir: usize| -> Result<Vec<(u32, u32)>> {
        let n = u16_at(b, dir + 12)? as usize + u16_at(b, dir + 14)? as usize;
        (0..n).map(|i| Ok((u32_at(b, dir + 16 + 8 * i)?, u32_at(b, dir + 20 + 8 * i)?))).collect()
    };
    let mut dir = base;
    for id in [Some(kind), Some(name), None] {
        let all = entries(dir)?;
        let e = all.iter().find(|e| id.is_none_or(|id| id == e.0)).context("no such resource")?;
        dir = base + (e.1 & 0x7fff_ffff) as usize;
    }
    let at = offset(u32_at(b, dir)?)?;
    b.get(at..at + u32_at(b, dir + 4)? as usize).context("resource leaves the file")
}
