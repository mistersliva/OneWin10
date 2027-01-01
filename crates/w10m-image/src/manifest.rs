//! Component manifests (urn:schemas-microsoft-com:asm.v3) after DCM decompression. The parser knows
//! exactly the attributes that this image's 875 manifests use and refuses others, so that nothing is
//! lost silently.

use anyhow::{bail, ensure, Context, Result};
use roxmltree::{Document, Node};
use std::collections::HashMap;

const V2: &str = "urn:schemas-microsoft-com:asm.v2";
const V3: &str = "urn:schemas-microsoft-com:asm.v3";
const DSIG: &str = "http://www.w3.org/2000/09/xmldsig#";

#[derive(Debug, Default)]
pub struct Manifest {
    pub name: String,
    pub arch: String,
    pub files: Vec<File>,
    pub directories: Vec<Directory>,
    pub keys: Vec<Key>,
    pub accounts: Vec<Account>,
}

#[derive(Debug)]
pub struct File {
    /// Path inside the component's directory in the cab.
    pub source: String,
    /// Destination directory and file name, with macros.
    pub target: String,
    pub sha256: [u8; 32],
    pub sddl: Option<String>,
    /// FILE_ATTRIBUTE_*
    pub attributes: u32,
}

#[derive(Debug)]
pub struct Directory {
    pub target: String,
    pub sddl: Option<String>,
    pub attributes: u32,
}

#[derive(Debug)]
pub struct Key {
    /// With the root's long name, e.g. HKEY_LOCAL_MACHINE\SOFTWARE\Microsoft.
    pub path: String,
    pub sddl: Option<String>,
    pub values: Vec<Value>,
    pub opaque: Vec<Opaque>,
}

#[derive(Debug)]
pub struct Value {
    pub name: String,
    pub kind: String,
    pub text: Option<String>,
    /// priority="-1": gives way to a value without it.
    pub low: bool,
    pub replace: bool,
}

/// A security descriptor in a value, such as a service's "Security", or what a package adds to one.
#[derive(Debug, Clone, Default)]
pub struct Opaque {
    pub name: String,
    pub owner: Option<String>,
    pub dacl: String,
    /// Empty: a SACL without entries, which is not the same as none.
    pub sacl: Option<String>,
    /// Which defaults the descriptor starts from: see merge.rs.
    pub flags: u32,
    /// The value is SDDL text and not the binary form.
    pub text: bool,
}

/// An account that image creation makes.
#[derive(Debug)]
pub struct Account {
    pub name: String,
    pub kind: String,
    /// "Backup" for SeBackupPrivilege.
    pub privileges: Vec<String>,
    pub members: Vec<String>,
}

fn known(n: Node, names: &[&str]) -> Result<()> {
    for a in n.attributes() {
        ensure!(names.contains(&a.name()), "<{}> with attribute {}", n.tag_name().name(), a.name());
    }
    Ok(())
}

fn need<'a>(n: Node<'a, '_>, name: &str) -> Result<&'a str> {
    n.attribute(name).with_context(|| format!("<{}> without {name}", n.tag_name().name()))
}

/// FILE_ATTRIBUTE_* of a file or directory.
fn attributes(n: Node) -> Result<u32> {
    n.attribute("attributes").unwrap_or_default().split_whitespace().try_fold(0, |all, word| {
        Ok(all
            | match word {
                "readOnly" => 0x1,
                "hidden" => 0x2,
                "system" => 0x4,
                "archive" => 0x20,
                "notContentIndexed" => 0x2000,
                w => bail!("attribute {w}"),
            })
    })
}

fn child<'a, 'i>(n: Node<'a, 'i>, ns: &str, name: &str) -> Option<Node<'a, 'i>> {
    n.children().find(|c| c.has_tag_name((ns, name)))
}

pub fn parse(xml: &str) -> Result<Manifest> {
    let doc = Document::parse(xml.trim_start_matches('\u{feff}'))?;
    let root = doc.root_element();
    ensure!(root.has_tag_name((V3, "assembly")), "root element is {:?}", root.tag_name());
    let id = child(root, V3, "assemblyIdentity").context("no assemblyIdentity")?;
    let mut out = Manifest {
        name: need(id, "name")?.into(),
        arch: need(id, "processorArchitecture")?.into(),
        ..Default::default()
    };

    let mut sddl = HashMap::new();
    for n in root.descendants().filter(|n| n.has_tag_name((V3, "securityDescriptorDefinition"))) {
        sddl.insert(need(n, "name")?, need(n, "sddl")?);
    }
    // "(inherit)" is the same as having none.
    let descriptor = |n: Node| -> Result<Option<String>> {
        let Some(s) = child(n, V3, "securityDescriptor") else { return Ok(None) };
        let name = need(s, "name")?;
        let text = *sddl.get(name).with_context(|| format!("security descriptor {name} is not defined"))?;
        Ok((text != "(inherit)").then(|| text.to_string()))
    };

    for n in root.children().filter(|n| n.has_tag_name((V3, "file"))) {
        known(n, &["name", "destinationPath", "attributes", "compress"])?;
        let hash = child(n, V2, "hash").context("file without hash")?;
        let method = child(hash, DSIG, "DigestMethod").and_then(|m| m.attribute("Algorithm")).unwrap_or("");
        ensure!(method.ends_with("#sha256"), "digest method {method}");
        let digest = child(hash, DSIG, "DigestValue").and_then(|v| v.text()).context("no digest")?;
        let source = need(n, "name")?;
        let name = source.rsplit('\\').next().unwrap();
        out.files.push(File {
            source: source.into(),
            target: format!("{}\\{name}", need(n, "destinationPath")?.trim_end_matches('\\')),
            sha256: base64(digest)?.try_into().ok().context("digest length")?,
            sddl: descriptor(n)?,
            attributes: attributes(n)?,
        });
    }
    for n in root.children().filter(|n| n.has_tag_name((V3, "directories"))).flat_map(|n| n.children()) {
        if n.is_element() {
            known(n, &["destinationPath", "owner", "attributes"])?;
            out.directories.push(Directory { target: need(n, "destinationPath")?.into(), sddl: descriptor(n)?, attributes: attributes(n)? });
        }
    }
    for n in root.children().filter(|n| n.has_tag_name((V3, "registryKeys"))).flat_map(|n| n.children()) {
        if n.is_element() {
            out.keys.push(key(n, descriptor(n)?).with_context(|| format!("{:?}", n.attribute("keyName")))?);
        }
    }
    for n in root.descendants().filter(|n| n.has_tag_name((V3, "groupTrustee"))) {
        known(n, &["name", "type"])?;
        let words = |name: &str| -> Vec<String> {
            let text = child(n, V3, name).and_then(|c| c.text()).unwrap_or_default();
            text.split_whitespace().map(Into::into).collect()
        };
        out.accounts.push(Account {
            name: need(n, "name")?.into(),
            kind: need(n, "type")?.into(),
            privileges: words("privileges"),
            members: words("members"),
        });
    }
    Ok(out)
}

fn key(n: Node, sddl: Option<String>) -> Result<Key> {
    ensure!(n.has_tag_name((V3, "registryKey")), "element {:?}", n.tag_name());
    known(n, &["keyName"])?;
    let mut out = Key { path: need(n, "keyName")?.into(), sddl, values: Vec::new(), opaque: Vec::new() };
    for c in n.children().filter(|c| c.is_element()) {
        match c.tag_name().name() {
            "registryValue" => {
                known(c, &["name", "value", "valueType", "mutable", "operationHint", "priority"])?;
                ensure!(matches!(c.attribute("priority"), None | Some("-1")), "priority {:?}", c.attribute("priority"));
                let hint = c.attribute("operationHint");
                ensure!(matches!(hint, None | Some("replace")), "operationHint {hint:?}");
                out.values.push(Value {
                    name: need(c, "name")?.into(),
                    kind: need(c, "valueType")?.into(),
                    text: c.attribute("value").map(Into::into),
                    low: c.attribute("priority").is_some(),
                    replace: hint.is_some(),
                });
            }
            "opaqueObject" => {
                known(c, &["name", "owner", "dacl", "sacl", "flags", "opaqueFlags"])?;
                out.opaque.push(Opaque {
                    name: need(c, "name")?.into(),
                    owner: c.attribute("owner").map(Into::into),
                    dacl: need(c, "dacl")?.into(),
                    sacl: c.attribute("sacl").map(|s| if s == "(empty)" { "" } else { s }.into()),
                    flags: c.attribute("flags").map_or(Ok(0), str::parse)?,
                    text: match c.attribute("opaqueFlags") {
                        None => false,
                        Some("1") => true,
                        Some(f) => bail!("opaqueFlags {f}"),
                    },
                });
            }
            "securityDescriptor" => {}
            t => bail!("element {t}"),
        }
    }
    Ok(out)
}

fn base64(s: &str) -> Result<Vec<u8>> {
    let mut out = Vec::new();
    let (mut acc, mut bits) = (0u32, 0);
    for c in s.trim().trim_end_matches('=').bytes() {
        let v = match c {
            b'A'..=b'Z' => c - b'A',
            b'a'..=b'z' => c - b'a' + 26,
            b'0'..=b'9' => c - b'0' + 52,
            b'+' => 62,
            b'/' => 63,
            _ => bail!("base64 character {c:#x}"),
        };
        acc = acc << 6 | u32::from(v);
        bits += 6;
        if bits >= 8 {
            bits -= 8;
            out.push((acc >> bits) as u8);
        }
    }
    Ok(out)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn base64_lengths() {
        assert_eq!(base64("TWFu").unwrap(), b"Man");
        assert_eq!(base64("TWE=").unwrap(), b"Ma");
        assert_eq!(base64("TQ==").unwrap(), b"M");
        assert!(base64("T*").is_err());
    }

    fn doc(body: &str) -> String {
        format!(
            "<assembly xmlns='{V3}'><assemblyIdentity name='a' processorArchitecture='arm64'/>{body}\
             <trustInfo><security><accessControl><securityDescriptorDefinitions>\
             <securityDescriptorDefinition name='SD0' sddl='(inherit)'/>\
             <securityDescriptorDefinition name='SD1' sddl='O:SYG:SYD:(A;;KA;;;SY)'/>\
             </securityDescriptorDefinitions></accessControl></security></trustInfo></assembly>"
        )
    }

    #[test]
    fn keys_and_descriptors() {
        let m = parse(&doc(
            "<registryKeys><registryKey keyName='HKEY_LOCAL_MACHINE\\SOFTWARE\\A'>\
             <registryValue name='v' valueType='REG_SZ' value='x' priority='-1'/><securityDescriptor name='SD0'/>\
             </registryKey><registryKey keyName='HKEY_LOCAL_MACHINE\\SOFTWARE\\B'><securityDescriptor name='SD1'/>\
             </registryKey></registryKeys>",
        ))
        .unwrap();
        assert_eq!(m.keys.len(), 2);
        assert!(m.keys[0].values[0].low && m.keys[0].sddl.is_none());
        assert_eq!(m.keys[1].sddl.as_deref(), Some("O:SYG:SYD:(A;;KA;;;SY)"));
    }

    #[test]
    fn file_target_is_directory_and_last_part() {
        let m = parse(&doc(
            "<file name='windows\\a.dat' destinationPath='$(runtime.systemroot)\\'><hash xmlns='urn:schemas-microsoft-com:asm.v2'>\
             <DigestMethod xmlns='http://www.w3.org/2000/09/xmldsig#' Algorithm='x#sha256'/>\
             <DigestValue xmlns='http://www.w3.org/2000/09/xmldsig#'>AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA=</DigestValue>\
             </hash></file>",
        ))
        .unwrap();
        assert_eq!((m.files[0].source.as_str(), m.files[0].target.as_str()), ("windows\\a.dat", "$(runtime.systemroot)\\a.dat"));
    }

    #[test]
    fn attributes_of_directories() {
        let m = |words: &str| parse(&doc(&format!("<directories><directory destinationPath='a' attributes='{words}'/></directories>")));
        assert_eq!(m("hidden notContentIndexed system").unwrap().directories[0].attributes, 0x2006);
        assert_eq!(m("").unwrap().directories[0].attributes, 0);
        assert!(m("hidden new").is_err());
    }

    #[test]
    fn unknown_attribute_is_refused() {
        let body = "<registryKeys><registryKey keyName='HKEY_LOCAL_MACHINE\\SOFTWARE\\A' new='1'/></registryKeys>";
        assert!(parse(&doc(body)).is_err());
    }
}
