//! security.tsv once more, in the form in which the kernel uses it: it looks a file up each time one is opened, and
//! every process maps this file.
//!
//! All numbers are little endian, all offsets from the start of the file:
//!   8 bytes  "PNTFILES"
//!   u32      the version of this form, 1
//!   u32      how many paths
//!   32 bytes the SHA-256 of the security.tsv it was made from
//!   u64[]    the hash of each path, in ascending order
//!   u32[]    where the descriptor of each is
//!   ...      the descriptors, self-relative, each once and at a multiple of 4
//! The hash is FNV-1a (64 bits) of the path as in security.tsv, with "/" for "\" and small letters. The kernel has only
//! the hash to go by, so two paths with the same one are an error here.

use crate::{build, sddl};
use anyhow::{ensure, Context, Result};
use sha2::{Digest, Sha256};
use std::{
    collections::{BTreeMap, HashMap},
    fs,
    path::Path,
};

/// Beside the drive, where no program in it can write.
pub const PACKED: &str = "security.bin";
const MAGIC: &[u8; 8] = b"PNTFILES";
const VERSION: u32 = 1;
const HEAD: usize = 48;

/// Directories that no package has a descriptor for, and so nothing that they could pass on: on a phone they are the roots
/// of volumes, and profiles. "" is the root of C:.
///  - A profile belongs to its account, SYSTEM and the administrators: this is what the profile service gives those that it
///    makes (seen in the first start), and the user's is made here and not by it.
///  - The roots are a guess: everyone may look at them, which nothing below inherits. App containers may only do so with
///    C: itself; for Data and Data\Users, Windows adds in its first start that they may ask for the attributes.
pub const UNSAID: [(&str, &str); 5] = [
    ("", "O:SYG:SYD:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;FA;;;S-1-5-80-956008885-3418522649-1831038044-1853292631-2271478464)(A;;0x1200a9;;;WD)(A;;0x1200a9;;;AC)"),
    ("Data", "O:SYG:SYD:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;FA;;;S-1-5-80-956008885-3418522649-1831038044-1853292631-2271478464)(A;;0x1200a9;;;WD)"),
    ("Data\\Users", "O:SYG:SYD:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;;0x1200a9;;;WD)"),
    ("Data\\Users\\Default", "O:SYG:SYD:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;0x1200a9;;;WD)"),
    (
        "Data\\Users\\DefApps",
        "O:S-1-5-21-2702878673-795188819-444038987-2781G:S-1-5-21-2702878673-795188819-444038987-2781\
         D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;FA;;;S-1-5-21-2702878673-795188819-444038987-2781)",
    ),
];

fn hash(path: &str) -> u64 {
    path.bytes().fold(0xcbf2_9ce4_8422_2325, |h, b| {
        let b = if b == b'\\' { b'/' } else { b.to_ascii_lowercase() };
        (h ^ u64::from(b)).wrapping_mul(0x100_0000_01b3)
    })
}

fn rows(tsv: &str) -> impl Iterator<Item = Result<(&str, &str)>> {
    tsv.lines().map(|l| l.split_once('\t').with_context(|| format!("security.tsv: {l:.80}")))
}

pub fn pack(tsv: &str) -> Result<Vec<u8>> {
    let mut paths = BTreeMap::new();
    let mut numbers = HashMap::new();
    let mut descriptors = Vec::new();
    for row in rows(tsv) {
        let (path, text) = row?;
        ensure!(path.is_ascii(), "{path}: the kernel knows only ASCII letters without regard to case");
        let number = *numbers.entry(text).or_insert_with(|| {
            descriptors.push(text);
            descriptors.len() - 1
        });
        if let Some((other, _)) = paths.insert(hash(path), (path, number)) {
            anyhow::bail!("{path} and {other} have the same hash");
        }
    }
    let mut offsets = Vec::new();
    let mut data = Vec::new();
    for text in descriptors {
        offsets.push(u32::try_from(HEAD + 12 * paths.len() + data.len())?);
        data.extend(sddl::parse(text)?.bytes());
        data.resize(data.len().next_multiple_of(4), 0);
    }
    let mut out = MAGIC.to_vec();
    out.extend(VERSION.to_le_bytes());
    out.extend(u32::try_from(paths.len())?.to_le_bytes());
    out.extend(Sha256::digest(tsv));
    out.extend(paths.keys().flat_map(|h| h.to_le_bytes()));
    out.extend(paths.values().flat_map(|(_, n)| offsets[*n].to_le_bytes()));
    out.extend(data);
    Ok(out)
}

/// What the kernel finds for a path: the descriptor and what follows it.
fn find<'a>(packed: &'a [u8], path: &str) -> Option<&'a [u8]> {
    let u32_at = |at: usize| Some(u32::from_le_bytes(packed.get(at..at + 4)?.try_into().ok()?) as usize);
    let count = u32_at(12)?;
    let hashes: Vec<_> = packed.get(HEAD..HEAD + 8 * count)?.chunks_exact(8).map(|b| u64::from_le_bytes(b.try_into().unwrap())).collect();
    packed.get(u32_at(HEAD + 8 * count + 4 * hashes.binary_search(&hash(path)).ok()?)?..)
}

/// Checks that both files say the same about every path, with the search that the kernel uses.
fn agree(tsv: &str, packed: &[u8]) -> Result<()> {
    let number = |at: usize| packed.get(at..at + 4).map(|b| u32::from_le_bytes(b.try_into().unwrap()));
    ensure!(packed.starts_with(MAGIC) && number(8) == Some(VERSION), "not of version {VERSION}");
    ensure!(packed.get(16..HEAD) == Some(&Sha256::digest(tsv)[..]), "made from another security.tsv");
    ensure!(number(12) == Some(u32::try_from(rows(tsv).count())?), "another number of paths");
    for row in rows(tsv) {
        let (path, text) = row?;
        let want = sddl::parse(text)?.bytes();
        ensure!(find(packed, path).is_some_and(|b| b.starts_with(&want)), "{path} has other rights");
    }
    Ok(())
}

pub fn verify(drive: &Path) -> Result<()> {
    let tsv = fs::read_to_string(drive.with_file_name(build::SECURITY)).context(build::SECURITY)?;
    let packed = fs::read(drive.with_file_name(PACKED)).context(PACKED)?;
    agree(&tsv, &packed).context(PACKED)?;
    println!("rights       of {} files and directories, the same in {PACKED} ({} bytes) and {}", tsv.lines().count(), packed.len(), build::SECURITY);
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    const TSV: &str = "Windows\tO:SYG:SYD:P(A;OICI;FA;;;SY)\nWindows\\System32\\a.dll\tD:(A;;FR;;;WD)\nPrograms\tO:SYG:SYD:P(A;OICI;FA;;;SY)\n";

    #[test]
    fn finds_what_was_packed() {
        let packed = pack(TSV).unwrap();
        agree(TSV, &packed).unwrap();
        assert!(find(&packed, "windows/SYSTEM32/A.dll").is_some());
        assert_eq!(find(&packed, "Windows\\System32"), None);
        // Equal descriptors are there once.
        assert_eq!(find(&packed, "windows").unwrap().len(), find(&packed, "programs").unwrap().len());
        agree("", &pack("").unwrap()).unwrap();
    }

    #[test]
    fn notices_a_difference() {
        let packed = pack(TSV).unwrap();
        assert!(agree(&TSV.replace("FR", "FA"), &packed).is_err());
        let mut other = packed.clone();
        *other.last_mut().unwrap() ^= 1;
        assert!(agree(TSV, &other).is_err());
        other = packed.clone();
        other[8] = 2;
        assert!(agree(TSV, &other).is_err());
        assert!(agree(TSV, &packed[..packed.len() - 40]).is_err());
        assert!(agree(TSV, &packed[..10]).is_err());
    }

    #[test]
    fn refuses_what_the_kernel_could_not_find() {
        assert!(pack("a\tO:SY\nA\tO:SY\n").is_err());
        assert!(pack("\u{e4}\tO:SY\n").is_err());
        assert!(pack("a O:SY\n").is_err());
    }
}
