//! Which programs are Microsoft's, unchanged, and what their signatures allow: the kernel lets only these run in a
//! protected process, as ntoskrnl.exe does after asking CI.dll.
//!
//! That a file is unchanged is known when this runs: its SHA-256 is in the manifest of its package, and update.cat,
//! which Microsoft signed, has the hash of that. What it may do is in the certificate that signed it, as key usages;
//! a file without a signature of its own is signed by the package's catalog. The signatures themselves are not
//! verified: who builds the image vouches for the packages.

use crate::pe;
use anyhow::{ensure, Context, Result};
use sha2::{Digest, Sha256};
use std::{collections::BTreeMap, fs, path::Path};

/// Beside the drive, where no program in it can write: SHA-256, signing level, kinds of protected process, path.
pub const SIGNED: &str = "signed.tsv";

const WINDOWS: u8 = 12;
const WINDOWS_TCB: u8 = 14;
/// Protected processes that the file may be the program of, as a bit set.
const LIGHT: u8 = 1;
const FULL: u8 = 2;

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct Rights {
    pub level: u8,
    pub kinds: u8,
}

/// What the key usages in the certificates of a PKCS#7 structure allow. The structure is not parsed: the object
/// identifiers 1.3.6.1.4.1.311.10.3.N are searched in it, in DER.
pub fn rights(pkcs7: &[u8]) -> Option<Rights> {
    const USAGE: [u8; 11] = [0x06, 0x0a, 0x2b, 0x06, 0x01, 0x04, 0x01, 0x82, 0x37, 0x0a, 0x03];
    let has = |n: u8| pkcs7.windows(12).any(|w| w[..11] == USAGE && w[11] == n);
    if !has(6) {
        return None; // not a component of Windows
    }
    let kinds = if has(22) { LIGHT } else { 0 } | if has(24) { FULL } else { 0 };
    Some(Rights { level: if has(23) { WINDOWS_TCB } else { WINDOWS }, kinds })
}

/// For a file that agrees with its manifest; `catalog` reads the update.cat of its package.
pub fn rights_of(file: &[u8], catalog: impl FnOnce() -> Result<Vec<u8>>) -> Result<Option<Rights>> {
    if pe::machine(file).is_none() {
        return Ok(None);
    }
    Ok(match pe::signature(file) {
        Some(own) => rights(own),
        None => rights(&catalog()?),
    })
}

pub fn line(sha256: &[u8; 32], r: Rights, path: &str) -> String {
    let hash: String = sha256.iter().map(|b| format!("{b:02x}")).collect();
    format!("{hash}\t{}\t{}\t{path}\n", r.level, r.kinds)
}

/// Checks that the list is about the files of the drive, and that the programs are in it that a phone runs protected.
pub fn verify(drive: &Path) -> Result<()> {
    let list = drive.with_file_name(SIGNED);
    let list = fs::read_to_string(&list).with_context(|| list.display().to_string())?;
    let mut of = BTreeMap::new();
    for l in list.lines() {
        let f: Vec<_> = l.split('\t').collect();
        ensure!(f.len() == 4, "{SIGNED}: {l}");
        let data = fs::read(crate::build::host(drive, f[3])).with_context(|| f[3].to_string())?;
        let hash: String = Sha256::digest(&data).iter().map(|b| format!("{b:02x}")).collect();
        ensure!(hash == f[0], "{} is not the file in {SIGNED}", f[3]);
        of.insert(f[3].to_lowercase(), (f[1].parse::<u8>()?, f[2].parse::<u8>()?));
    }
    for (name, level) in [("wininit.exe", WINDOWS_TCB), ("services.exe", WINDOWS_TCB), ("svchost.exe", WINDOWS)] {
        let r = of.get(&format!("windows\\system32\\{name}")).with_context(|| format!("{name} is not in {SIGNED}"))?;
        ensure!(r.0 >= level && r.1 & LIGHT != 0, "{name} may not be a protected process: {r:?}");
    }
    let light = of.values().filter(|r| r.1 & LIGHT != 0).count();
    println!("signed       {} components of Windows, {light} of them may be the program of a protected process", of.len());
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    fn usages(list: &[u8]) -> Vec<u8> {
        let one = |n: &u8| [&[0x06, 0x0a, 0x2b, 0x06, 0x01, 0x04, 0x01, 0x82, 0x37, 0x0a, 0x03][..], &[*n]].concat();
        list.iter().flat_map(one).collect()
    }

    #[test]
    fn levels() {
        assert_eq!(rights(&usages(&[13, 22, 23, 6])), Some(Rights { level: 14, kinds: 1 }));
        assert_eq!(rights(&usages(&[6, 24])), Some(Rights { level: 12, kinds: 2 }));
        assert_eq!(rights(&usages(&[6])), Some(Rights { level: 12, kinds: 0 }));
        // An app's certificate, or a protected process that is no component of Windows
        assert_eq!(rights(&usages(&[13, 22, 23])), None);
        assert_eq!(rights(b""), None);
    }

    #[test]
    fn only_programs() {
        assert_eq!(rights_of(b"text", || Ok(usages(&[6]))).unwrap(), None);
    }
}
