//! update.cat: the signed catalog of a package. The digests of its members are all this needs, and
//! they are DER octet strings, so the PKCS#7 structure around them is not parsed.

use std::collections::HashSet;

pub struct Catalog {
    sha256: HashSet<[u8; 32]>,
}

impl Catalog {
    pub fn new(cat: &[u8]) -> Self {
        // OCTET STRING of 32 bytes
        let sha256 = cat.windows(34).filter(|w| w[..2] == [0x04, 0x20]).map(|w| w[2..].try_into().unwrap()).collect();
        Self { sha256 }
    }

    pub fn contains(&self, sha256: &[u8; 32]) -> bool {
        self.sha256.contains(sha256)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn finds_octet_strings_only() {
        let mut cat = vec![0x30, 0x22, 0x04, 0x20];
        cat.extend([7u8; 32]);
        cat.extend([9u8; 32]);
        let cat = Catalog::new(&cat);
        assert!(cat.contains(&[7; 32]));
        assert!(!cat.contains(&[9; 32]));
    }
}
