//! The phone's accounts: SAM and SECURITY as image creation makes them.
//!
//! On a phone's image the component installer in wcp.dll creates them with offlinesam.dll and
//! offlinelsa.dll, from the <groupTrustee> elements of the manifests. guest/provision.c makes the
//! same calls to the same two DLLs, once, on PocketNT. What it wrote is kept (accounts.tsv) with the
//! hashes of all that it was made from, because the DLLs put random keys into it.

use crate::{
    manifest::Account,
    merge::Registry,
    package::Package,
    paths, regf,
    value,
};
use anyhow::{bail, ensure, Context, Result};
use sha2::{Digest, Sha256};
use std::collections::{BTreeMap, BTreeSet};

const PROGRAM: &[u8] = include_bytes!("../guest/provision.c");
/// The offline functions, and the installer whose calls provision.c repeats.
const LIBRARIES: [&str; 3] =
    ["Windows\\System32\\offlinelsa.dll", "Windows\\System32\\offlinesam.dll", "Windows\\servicing\\wcp.dll"];
/// What provision.c copies out of SYSTEM.
const KEYS: [&str; 3] = [
    "HKEY_LOCAL_MACHINE\\SYSTEM\\CurrentControlSet\\Control\\Lsa",
    "HKEY_LOCAL_MACHINE\\SYSTEM\\CurrentControlSet\\Control\\MUI\\UILanguages",
    "HKEY_LOCAL_MACHINE\\SYSTEM\\CurrentControlSet\\Control\\ProductOptions",
];

/// An account right by its name in a manifest, as in wcp.dll's table (MapToPrivilegeName).
fn right(name: &str) -> String {
    match name {
        "CreatePageFile" => "SeCreatePagefilePrivilege".into(),
        "SystemTime" => "SeSystemtimePrivilege".into(),
        "TrustedComputerBase" => "SeTcbPrivilege".into(),
        n if n.ends_with("Logon") => format!("Se{n}Right"),
        n => format!("Se{n}Privilege"),
    }
}

/// What provision.exe reads: the users by name, then the groups by name with rights and members, each
/// account once, whichever manifests have it.
pub fn list(chosen: &[&Package]) -> Result<String> {
    let mut users = BTreeSet::new();
    let mut groups: BTreeMap<&str, (BTreeSet<String>, BTreeSet<&str>)> = BTreeMap::new();
    for a in chosen.iter().flat_map(|p| &p.manifests).flat_map(|m| &m.accounts) {
        let Account { name, kind, privileges, members } = a;
        match kind.as_str() {
            "PhoneServiceAccount" => {
                ensure!(privileges.is_empty() && members.is_empty(), "user {name} with rights or members");
                users.insert(name.as_str());
            }
            "PhoneCapabilityGroup" => {
                let g = groups.entry(name).or_default();
                g.0.extend(privileges.iter().map(|p| right(p)));
                g.1.extend(members.iter().map(String::as_str));
            }
            k => bail!("account {name} of type {k}"),
        }
    }
    let mut out = String::new();
    for u in &users {
        out += &format!("user {u}\n");
    }
    for (name, (rights, members)) in &groups {
        ensure!(members.iter().all(|m| users.contains(m)), "group {name} has a member that is no user: {members:?}");
        let join = |l: Vec<&str>| l.join(",");
        out += &format!(
            "group {name}\t{}\t{}\n",
            join(rights.iter().map(String::as_str).collect()),
            join(members.iter().copied().collect())
        );
    }
    Ok(out)
}

/// The head of accounts.tsv: one line for everything that decides what the result is.
pub fn inputs(chosen: &[&Package], registry: &Registry) -> Result<String> {
    let hex = |h: [u8; 32]| h.iter().map(|b| format!("{b:02x}")).collect::<String>();
    let mut out = format!("I\taccounts.in\t{}\n", hex(Sha256::digest(list(chosen)?).into()));
    out += &format!("I\tprovision.c\t{}\n", hex(Sha256::digest(PROGRAM).into()));
    for path in LIBRARIES {
        let is = |p: &Package, target: &str| paths::resolve(target, p.arch, &p.partition).is_ok_and(|t| t.eq_ignore_ascii_case(path));
        let mut found = chosen.iter().flat_map(|p| p.files.iter().filter(|f| is(p, &f.target)));
        let file = found.next().with_context(|| format!("no package with {path}"))?;
        out += &format!("I\t{path}\t{}\n", hex(file.sha256));
    }
    for key in KEYS {
        out += &format!("I\t{key}\t{}\n", hex(registry.digest(key)?));
    }
    Ok(out)
}

/// Puts accounts.tsv into the hives. Returns the users and the number of groups.
pub fn import(text: &str, inputs: &str, registry: &mut Registry) -> Result<(Vec<(String, u32)>, usize)> {
    let is_input = |l: &&str| l.starts_with("I\t");
    let (made, now): (Vec<_>, Vec<_>) = (text.lines().filter(is_input).collect(), inputs.lines().collect());
    if made != now {
        let changed: Vec<_> = now.iter().filter(|l| !made.contains(l)).filter_map(|l| l.split('\t').nth(1)).collect();
        bail!("the accounts were made from something else than this image has ({}): run guest/provision.sh again", changed.join(", "));
    }
    ensure!(text.trim_end().ends_with("\nend"), "accounts.tsv has no end");

    let mut path = None;
    let (mut users, mut groups) = (Vec::new(), 0);
    for (n, line) in text.lines().enumerate().filter(|(_, l)| !is_input(l) && *l != "end") {
        let context = || format!("accounts.tsv, line {}", n + 1);
        match line.split('\t').collect::<Vec<_>>()[..] {
            ["K", key, class] => {
                let key = key.strip_prefix("\\Registry\\Machine\\Provision\\").with_context(context)?;
                let key = format!("HKEY_LOCAL_MACHINE\\{key}");
                registry.class(&key, &utf16(class).with_context(context)?)?;
                path = Some(key);
            }
            ["V", name, kind, data] => {
                let key = path.as_ref().with_context(context)?;
                let kind = u32::from_str_radix(kind, 16).with_context(context)?;
                // The default value of a name's key has the account's RID for its type.
                if let Some(user) = key.strip_prefix("HKEY_LOCAL_MACHINE\\SAM\\SAM\\Domains\\Account\\Users\\Names\\") {
                    users.push((user.to_string(), kind));
                }
                groups += usize::from(key.starts_with("HKEY_LOCAL_MACHINE\\SAM\\SAM\\Domains\\Account\\Aliases\\Names\\"));
                let (name, data) = (utf16(name).with_context(context)?, bytes(data).with_context(context)?);
                // Of SYSTEM it has what it was given, too: that comes back unless something else wrote there.
                let old = registry.value(key, &name)?;
                ensure!(old.is_none_or(|v| v == (kind, &data)), "{key}: {name} is something else in this image");
                registry.force("accounts", key, &name, kind, data)?;
            }
            _ => bail!("{}: {line}", context()),
        }
    }
    ensure!(!users.is_empty() && groups > 0, "accounts.tsv has no accounts");
    users.sort_by_key(|u| u.1);
    // The NT kernel makes this link when it has loaded both hives; lsass looks for the accounts below it.
    let target: Vec<u8> = "\\Registry\\Machine\\SAM\\SAM".encode_utf16().flat_map(u16::to_le_bytes).collect();
    registry.force("accounts", "HKEY_LOCAL_MACHINE\\SECURITY\\SAM", "SymbolicLinkValue", value::LINK, target)?;
    Ok((users, groups))
}

fn bytes(hex: &str) -> Result<Vec<u8>> {
    ensure!(hex.len() % 2 == 0 && hex.is_ascii(), "hex {hex:?}");
    (0..hex.len() / 2).map(|i| Ok(u8::from_str_radix(&hex[2 * i..2 * i + 2], 16)?)).collect()
}

fn utf16(hex: &str) -> Result<String> {
    let b = bytes(hex)?;
    ensure!(b.len() % 2 == 0, "odd length");
    Ok(String::from_utf16(&b.chunks(2).map(|c| u16::from_le_bytes([c[0], c[1]])).collect::<Vec<_>>())?)
}

/// Every account and group of a finished SAM: name, RID, whether it is a user.
pub fn read(sam: &regf::Key) -> Vec<(String, u32, bool)> {
    let mut all = Vec::new();
    for (kind, user) in [("Users", true), ("Aliases", false)] {
        let names = sam.find(&format!("SAM\\Domains\\Account\\{kind}\\Names"));
        for k in names.iter().flat_map(|n| &n.keys) {
            all.extend(k.value("").map(|v| (k.name.clone(), v.kind, user)));
        }
    }
    all.sort_by_key(|a| a.1);
    all
}

/// The RIDs of a domain's SIDs in some text (UTF-8 or UTF-16) or binary data.
pub struct Finder {
    patterns: [Vec<u8>; 3],
}

impl Finder {
    /// `domain` is "S-1-5-21-A-B-C".
    pub fn new(domain: &str) -> Result<Self> {
        let parts = domain.strip_prefix("S-1-5-21-").context("domain")?.split('-');
        let mut sid = vec![1, 5, 0, 0, 0, 0, 0, 5, 21, 0, 0, 0];
        for p in parts {
            sid.extend(p.parse::<u32>()?.to_le_bytes());
        }
        ensure!(sid.len() == 24, "domain {domain}");
        let text = format!("{domain}-").into_bytes();
        let wide = text.iter().flat_map(|b| [*b, 0]).collect();
        Ok(Self { patterns: [sid, text, wide] })
    }

    pub fn find(&self, data: &[u8], mut found: impl FnMut(u32)) {
        for (i, pattern) in self.patterns.iter().enumerate() {
            let mut at = 0;
            while let Some(n) = data[at..].windows(pattern.len()).position(|w| w == pattern) {
                at += n + pattern.len();
                let rest = &data[at..];
                let step = [0, 1, 2][i];
                let rid = match rest.first_chunk() {
                    Some(b) if step == 0 => Some(u32::from_le_bytes(*b)),
                    _ if step == 0 => None,
                    _ => {
                        let digits: String = rest.iter().step_by(step).map(|b| char::from(*b)).take_while(char::is_ascii_digit).collect();
                        digits.parse().ok()
                    }
                };
                rid.into_iter().for_each(&mut found);
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::merge::Hive;

    #[test]
    fn rights() {
        for (name, full) in [
            ("AssignPrimaryToken", "SeAssignPrimaryTokenPrivilege"),
            ("CreatePageFile", "SeCreatePagefilePrivilege"),
            ("SystemTime", "SeSystemtimePrivilege"),
            ("TrustedComputerBase", "SeTcbPrivilege"),
            ("DenyRemoteInteractiveLogon", "SeDenyRemoteInteractiveLogonRight"),
        ] {
            assert_eq!(right(name), full);
        }
    }

    const RESULT: &str = "I\ta\t01\n\
        K\t\\Registry\\Machine\\Provision\\SAM\\SAM\\Domains\\Account\\Aliases\\Names\\G\t\nV\t\t00000406\t\n\
        K\t\\Registry\\Machine\\Provision\\SAM\\SAM\\Domains\\Account\\Users\\Names\\DefApps\t\nV\t\t00000add\t\n\
        K\t\\Registry\\Machine\\Provision\\SYSTEM\\ControlSet001\\Control\\Lsa\\JD\t38003100\nend\n";

    #[test]
    fn result_becomes_hives() {
        let mut r = Registry::default();
        assert_eq!(import(RESULT, "I\ta\t01\n", &mut r).unwrap(), (vec![("DefApps".into(), 2781)], 1));
        let (hives, _) = r.finish().unwrap();
        assert_eq!(read(&hives[&Hive::Sam]), [("G".into(), 1030, false), ("DefApps".into(), 2781, true)]);
        assert_eq!(hives[&Hive::System].find("ControlSet001\\Control\\Lsa\\JD").unwrap().class, "81");
        assert!(hives[&Hive::Security].find("SAM").unwrap().link);
    }

    #[test]
    fn rids() {
        let f = Finder::new("S-1-5-21-1-2-3").unwrap();
        let mut data = b"D:(A;;GA;;;S-1-5-21-1-2-3-1030)(A;;GA;;;S-1-5-21-1-2-4-7)".to_vec();
        data.extend("S-1-5-21-1-2-3-2781".encode_utf16().flat_map(u16::to_le_bytes));
        data.extend([1, 5, 0, 0, 0, 0, 0, 5, 21, 0, 0, 0, 1, 0, 0, 0, 2, 0, 0, 0, 3, 0, 0, 0, 5, 4, 0, 0]);
        let mut all = vec![];
        f.find(&data, |r| all.push(r));
        assert_eq!(all, [1029, 1030, 2781]);
    }

    #[test]
    fn stale_or_cut_results_are_refused() {
        let mut r = Registry::default();
        assert!(import(RESULT, "I\ta\t02\n", &mut r).unwrap_err().to_string().contains("(a)"));
        assert!(import(RESULT.trim_end_matches("end\n"), "I\ta\t01\n", &mut r).is_err());
    }
}
