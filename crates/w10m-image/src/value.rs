//! Registry value types and their text form in manifests.

use anyhow::{bail, ensure, Context, Result};

pub const NONE: u32 = 0;
pub const SZ: u32 = 1;
pub const EXPAND_SZ: u32 = 2;
pub const BINARY: u32 = 3;
pub const DWORD: u32 = 4;
pub const LINK: u32 = 6;
pub const MULTI_SZ: u32 = 7;
pub const RESOURCE_LIST: u32 = 8;
pub const RESOURCE_REQUIREMENTS_LIST: u32 = 10;
pub const QWORD: u32 = 11;

/// A name from the manifests, or eight hex digits for types without a name.
pub fn kind(name: &str) -> Result<u32> {
    Ok(match name {
        "REG_NONE" => NONE,
        "REG_SZ" => SZ,
        "REG_EXPAND_SZ" => EXPAND_SZ,
        "REG_BINARY" => BINARY,
        "REG_DWORD" => DWORD,
        "REG_MULTI_SZ" => MULTI_SZ,
        "REG_RESOURCE_LIST" => RESOURCE_LIST,
        "REG_RESOURCE_REQUIREMENTS_LIST" => RESOURCE_REQUIREMENTS_LIST,
        "REG_QWORD" => QWORD,
        n if n.len() == 8 => u32::from_str_radix(n, 16).with_context(|| format!("value type {n}"))?,
        n => bail!("value type {n}"),
    })
}

pub fn utf16z(s: &str) -> Vec<u8> {
    s.encode_utf16().chain([0]).flat_map(u16::to_le_bytes).collect()
}

fn hex(s: &str) -> Result<Vec<u8>> {
    ensure!(s.len() % 2 == 0 && s.bytes().all(|b| b.is_ascii_hexdigit()), "hex data {s:.40}");
    Ok((0..s.len()).step_by(2).map(|i| u8::from_str_radix(&s[i..i + 2], 16).unwrap()).collect())
}

/// `"a","b"` as [a, b]. Quotes cannot be escaped, and none of the manifests tries.
pub fn strings(text: &str) -> Result<Vec<String>> {
    let mut out = Vec::new();
    let mut rest = text;
    while !rest.is_empty() {
        if !out.is_empty() {
            rest = rest.strip_prefix(',').with_context(|| format!("string list {text:.80}"))?;
        }
        let (s, tail) =
            rest.strip_prefix('"').and_then(|r| r.split_once('"')).with_context(|| format!("string list {text:.80}"))?;
        out.push(s.to_string());
        rest = tail;
    }
    // An empty string would end the list for a reader.
    out.retain(|s| !s.is_empty());
    Ok(out)
}

pub fn multi_sz(list: &[String]) -> Vec<u8> {
    let mut out: Vec<u8> = list.iter().flat_map(|s| utf16z(s)).collect();
    out.extend([0, 0]);
    out
}

/// The value's bytes. Without text the value is empty: the terminator alone for strings.
pub fn encode(kind: u32, text: Option<&str>) -> Result<Vec<u8>> {
    let text = text.unwrap_or("");
    Ok(match kind {
        SZ | EXPAND_SZ => utf16z(text),
        MULTI_SZ => multi_sz(&strings(text)?),
        DWORD if !text.is_empty() => {
            let digits = text.strip_prefix("0x").with_context(|| format!("DWORD {text}"))?;
            u32::from_str_radix(digits, 16).with_context(|| format!("DWORD {text}"))?.to_le_bytes().to_vec()
        }
        QWORD if !text.is_empty() => {
            // sixteen digits are the bytes in memory order
            let data = hex(text)?;
            ensure!(data.len() == 8, "QWORD {text}");
            data
        }
        _ => hex(text)?,
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn encodes() {
        assert_eq!(encode(SZ, Some("ab")).unwrap(), b"a\0b\0\0\0");
        assert_eq!(encode(SZ, None).unwrap(), b"\0\0");
        assert_eq!(encode(DWORD, Some("0x0000000A")).unwrap(), [10, 0, 0, 0]);
        assert_eq!(encode(QWORD, Some("00D2496B00000000")).unwrap(), [0, 0xd2, 0x49, 0x6b, 0, 0, 0, 0]);
        assert_eq!(encode(BINARY, Some("00fF")).unwrap(), [0, 255]);
        assert!(encode(BINARY, None).unwrap().is_empty());
        assert!(encode(DWORD, Some("10")).is_err());
        assert!(encode(BINARY, Some("0")).is_err());
    }

    #[test]
    fn string_lists() {
        assert_eq!(encode(MULTI_SZ, Some("\"a\",\"b\"")).unwrap(), b"a\0\0\0b\0\0\0\0\0");
        assert_eq!(encode(MULTI_SZ, None).unwrap(), b"\0\0");
        assert_eq!(strings("\"a,b\"").unwrap(), ["a,b"]);
        assert_eq!(strings("\"a\",\"\"").unwrap(), ["a"]);
        assert!(strings("a").is_err() && strings("\"a\"\"b\"").is_err());
    }

    #[test]
    fn numeric_types() {
        assert_eq!(kind("FFFF0011").unwrap(), 0xffff_0011);
        assert!(kind("REG_NEW").is_err());
    }
}
