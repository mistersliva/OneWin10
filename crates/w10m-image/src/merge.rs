//! One registry from the keys of many manifests.

use crate::{
    manifest::{self, Opaque},
    package::Arch,
    paths::glob,
    regf,
    sddl::{self, Descriptor},
    value, wow,
};
use anyhow::{Context, Result, bail, ensure};
use sha2::{Digest, Sha256};
use std::{collections::{BTreeMap, BTreeSet, HashMap}, sync::Arc};

#[derive(Debug, Clone, Copy, PartialEq, Eq, PartialOrd, Ord, Hash)]
pub enum Hive {
    System,
    Software,
    Sam,
    Security,
    Drivers,
    /// The boot configuration, a file of the EFI partition: bcd.dll loads it by its path.
    Bcd,
    /// HKEY_USERS\.DEFAULT
    Default,
    /// HKEY_CURRENT_USER: every user's NTUSER.DAT
    User,
}

impl Hive {
    pub const ALL: [Hive; 8] =
        [Hive::System, Hive::Software, Hive::Sam, Hive::Security, Hive::Drivers, Hive::Bcd, Hive::Default, Hive::User];

    pub fn name(self) -> &'static str {
        match self {
            Hive::System => "SYSTEM",
            Hive::Software => "SOFTWARE",
            Hive::Sam => "SAM",
            Hive::Security => "SECURITY",
            Hive::Drivers => "DRIVERS",
            Hive::Bcd => "BCD",
            Hive::Default => "DEFAULT",
            Hive::User => "NTUSER.DAT",
        }
    }

    /// For keys without a descriptor of their own or a parent's.
    fn root_descriptor(self) -> &'static str {
        match self {
            // as on a desktop system
            Hive::System | Hive::Software | Hive::Drivers => {
                "O:BAG:SYD:P(A;CI;KA;;;BA)(A;CI;KA;;;SY)(A;CIIO;KA;;;CO)(A;CI;KR;;;BU)(A;CI;KR;;;AC)"
            }
            Hive::Sam | Hive::Security => "O:BAG:SYD:P(A;CI;KA;;;SY)(A;CI;RCWD;;;BA)",
            Hive::Bcd => "O:BAG:SYD:P(A;CI;KA;;;BA)(A;CI;KA;;;SY)",
            Hive::Default | Hive::User => "O:SYG:SYD:P(A;CI;KA;;;SY)(A;CI;KA;;;BA)(A;CI;KR;;;RC)(A;CI;KR;;;AC)",
        }
    }
}

/// Hive and path below its root.
pub fn locate(path: &str, arch: Arch) -> Result<(Hive, String)> {
    let (root, rest) = path.split_once('\\').unwrap_or((path, ""));
    let machine = root.eq_ignore_ascii_case("HKEY_LOCAL_MACHINE");
    let (rest, user) = match root.to_uppercase().as_str() {
        "HKEY_LOCAL_MACHINE" => (rest.to_string(), None),
        "HKEY_CLASSES_ROOT" => (format!("SOFTWARE\\Classes\\{rest}"), None),
        "HKEY_CURRENT_USER" => (rest.to_string(), Some(Hive::User)),
        "HKEY_USERS" => {
            let (user, rest) = rest.split_once('\\').unwrap_or((rest, ""));
            ensure!(user.eq_ignore_ascii_case(".DEFAULT"), "user {user}");
            (rest.to_string(), Some(Hive::Default))
        }
        r => bail!("root {r}"),
    };
    let rest = rest.trim_end_matches('\\').to_string();
    let rest = if arch == Arch::Guest && !rest.is_empty() { wow::redirect(&rest, user.is_none()) } else { rest };
    if let Some(user) = user {
        return Ok((user, rest));
    }
    let (hive, sub) = rest.split_once('\\').unwrap_or((&rest, ""));
    let hive = match hive.to_uppercase().as_str() {
        "SYSTEM" => Hive::System,
        "SOFTWARE" => Hive::Software,
        "SAM" => Hive::Sam,
        "SECURITY" => Hive::Security,
        "DRIVERS" => Hive::Drivers,
        "BCD" | "BCD00000000" => Hive::Bcd,
        h => bail!("hive {h} (machine: {machine})"),
    };
    // CurrentControlSet is a link that the kernel makes from Select\Current.
    let sub = match (hive, crate::paths::strip_dir(sub, "CurrentControlSet")) {
        (Hive::System, Some(tail)) => format!("ControlSet001{tail}"),
        _ => sub.to_string(),
    };
    Ok((hive, sub))
}

struct Value {
    name: String,
    kind: u32,
    data: Vec<u8>,
    low: bool,
    replace: bool,
    from: u16,
}

#[derive(Default)]
struct Node {
    name: String,
    class: String,
    keys: BTreeMap<Vec<u16>, Node>,
    /// In the order in which they came.
    values: Vec<Value>,
    index: HashMap<Vec<u16>, usize>,
    security: Option<(Descriptor, bool)>,
    opaque: BTreeMap<Vec<u16>, Vec<Opaque>>,
}

#[derive(Debug, Default, serde::Serialize)]
pub struct Stats {
    pub keys_read: usize,
    pub values_read: usize,
    pub same_value_again: usize,
    pub overridden_by_priority: usize,
    pub appended_lists: usize,
    pub descriptors_replaced: usize,
    pub descriptors_joined: usize,
    pub opaque: usize,
    pub opaque_joined: usize,
    pub opaque_with_defaults: usize,
    /// These values also came as plain ones.
    pub opaque_over_value: Vec<String>,
    /// Different data at equal priority: the first one stays.
    pub conflicts: Vec<String>,
}

#[derive(Default)]
pub struct Registry {
    hives: BTreeMap<Hive, Node>,
    sources: Vec<String>,
    pub stats: Stats,
}

fn show(hive: Hive, path: &str) -> String {
    format!("{}\\{path}", hive.name())
}

fn node<'a>(hives: &'a mut BTreeMap<Hive, Node>, hive: Hive, path: &str) -> &'a mut Node {
    let root = hives.entry(hive).or_insert_with(|| Node { name: "ROOT".into(), ..Default::default() });
    path.split('\\').filter(|p| !p.is_empty()).fold(root, |n, part| {
        n.keys.entry(regf::sort_key(part)).or_insert_with(|| Node { name: part.into(), ..Default::default() })
    })
}

impl Registry {
    /// Adds one manifest's keys. `low`: descriptors of this package give way to others.
    pub fn add(&mut self, source: &str, keys: &[manifest::Key], arch: Arch, low: bool, keep: &mut dyn FnMut(&str, bool) -> bool) -> Result<()> {
        let from = self.source(source);
        for k in keys {
            self.stats.keys_read += 1;
            self.stats.values_read += k.values.len();
            let (hive, path) = locate(&k.path, arch).with_context(|| k.path.clone())?;
            if !keep(&show(hive, &path), false) {
                continue;
            }
            let sd = k.sddl.as_deref().map(sddl::parse).transpose().with_context(|| k.path.clone())?;
            let node = node(&mut self.hives, hive, &path);
            if let Some(sd) = sd {
                node.secure(sd, low, &mut self.stats);
            }
            for o in &k.opaque {
                node.opaque.entry(regf::sort_key(&o.name)).or_default().push(o.clone());
            }
            for v in &k.values {
                if !keep(&format!("{}\\{}", show(hive, &path), v.name), true) {
                    continue;
                }
                let kind = value::kind(&v.kind)?;
                let data = value::encode(kind, v.text.as_deref()).with_context(|| format!("{}: {}", k.path, v.name))?;
                let v = Value { name: v.name.clone(), kind, data, low: v.low, replace: v.replace, from };
                let name = v.name.clone();
                if let Some(first) = node.set(v, &mut self.stats) {
                    let first = &self.sources[first as usize];
                    self.stats.conflicts.push(format!("{}: {name}: {first} stays, {source} does not", show(hive, &path)));
                }
            }
        }
        Ok(())
    }

    /// Sets a value whatever the packages say.
    pub fn force(&mut self, source: &str, path: &str, name: &str, kind: u32, data: Vec<u8>) -> Result<()> {
        let from = self.source(source);
        let (hive, path) = locate(path, Arch::Arm64)?;
        let node = node(&mut self.hives, hive, &path);
        let v = Value { name: name.into(), kind, data, low: false, replace: true, from };
        match node.index.get(&regf::sort_key(name)) {
            Some(i) => node.values[*i] = v,
            None => _ = node.set(v, &mut self.stats),
        }
        Ok(())
    }

    /// Sets a key's class name, and makes the key if there is none.
    pub fn class(&mut self, path: &str, class: &str) -> Result<()> {
        let (hive, path) = locate(path, Arch::Arm64)?;
        node(&mut self.hives, hive, &path).class = class.into();
        Ok(())
    }

    /// Type and data.
    pub fn value(&self, path: &str, name: &str) -> Result<Option<(u32, &[u8])>> {
        let (hive, below) = locate(path, Arch::Arm64)?;
        let mut parts = below.split('\\').filter(|p| !p.is_empty());
        let node = self.hives.get(&hive).and_then(|root| parts.try_fold(root, |n, part| n.keys.get(&regf::sort_key(part))));
        Ok(node.and_then(|n| n.index.get(&regf::sort_key(name)).map(|i| (n.values[*i].kind, &n.values[*i].data[..]))))
    }

    /// SHA-256 of a key's names and values and of all keys below it.
    pub fn digest(&self, path: &str) -> Result<[u8; 32]> {
        fn add(n: &Node, h: &mut Sha256) {
            for part in [&n.name, &n.class] {
                h.update((part.len() as u32).to_le_bytes());
                h.update(part);
            }
            h.update((n.values.len() as u32).to_le_bytes());
            for v in n.index.iter().collect::<BTreeMap<_, _>>().into_values().map(|i| &n.values[*i]) {
                for part in [v.name.as_bytes(), &v.kind.to_le_bytes(), &v.data] {
                    h.update((part.len() as u32).to_le_bytes());
                    h.update(part);
                }
            }
            h.update((n.keys.len() as u32).to_le_bytes());
            n.keys.values().for_each(|k| add(k, h));
        }
        let (hive, below) = locate(path, Arch::Arm64)?;
        let root = self.hives.get(&hive).with_context(|| path.to_string())?;
        let mut parts = below.split('\\');
        let node = parts.try_fold(root, |n, part| n.keys.get(&regf::sort_key(part))).with_context(|| format!("no key {path}"))?;
        let mut h = Sha256::new();
        add(node, &mut h);
        Ok(h.finalize().into())
    }

    /// Makes services start later than their packages say; `start` is a value of "Start". Returns
    /// name and old value of those that it changed, or None if no service has such a name. Those in `except` stay.
    pub fn delay(&mut self, names: &[String], drivers: bool, start: u32, except: &[&String]) -> Result<Option<Vec<(String, u32)>>> {
        let services = node(&mut self.hives, Hive::System, "ControlSet001\\Services");
        let (mut found, mut changed) = (false, Vec::new());
        for s in services.keys.values_mut().filter(|s| names.iter().any(|n| glob(n, &s.name))) {
            let number = |name: &str| {
                let v = &s.values[*s.index.get(&regf::sort_key(name))?];
                Some(u32::from_le_bytes(v.data[..].try_into().ok()?))
            };
            let (Some(kind), Some(old)) = (number("Type"), number("Start")) else { continue };
            // SERVICE_KERNEL_DRIVER, SERVICE_FILE_SYSTEM_DRIVER, SERVICE_RECOGNIZER_DRIVER
            if (kind & 0xb != 0) != drivers {
                continue;
            }
            found = true;
            if old < start && !except.iter().any(|n| glob(n, &s.name)) {
                let i = s.index[&regf::sort_key("Start")];
                s.values[i].data = start.to_le_bytes().into();
                changed.push((s.name.clone(), old));
            }
        }
        Ok(found.then_some(changed))
    }

    /// Takes names out of the lists of services that others wait for. Returns how often.
    pub fn undepend(&mut self, names: &[String]) -> usize {
        let services = node(&mut self.hives, Hive::System, "ControlSet001\\Services");
        let mut n = 0;
        for s in services.keys.values_mut() {
            let Some(i) = s.index.get(&regf::sort_key("DependOnService")) else { continue };
            let old = list(&s.values[*i].data);
            let new: Vec<_> = old.iter().filter(|d| !names.iter().any(|n| n.eq_ignore_ascii_case(d))).cloned().collect();
            if new.len() != old.len() {
                n += old.len() - new.len();
                s.values[*i].data = value::multi_sz(&new);
            }
        }
        n
    }

    /// Takes away the triggers of services whose type is not among `keep`, but not those of the services in `except`.
    /// Returns service and type of each.
    pub fn untrigger(&mut self, keep: &[u32], except: &[String]) -> Result<Vec<(String, u32)>> {
        let services = node(&mut self.hives, Hive::System, "ControlSet001\\Services");
        let mut gone = Vec::new();
        let kind = |t: &Node| t.index.get(&regf::sort_key("Type")).and_then(|i| Some(u32::from_le_bytes(t.values[*i].data[..].try_into().ok()?)));
        for name in except {
            let info = services.keys.get(&regf::sort_key(name)).and_then(|s| s.keys.get(&regf::sort_key("TriggerInfo")));
            let needed = info.is_some_and(|i| i.keys.values().any(|t| kind(t).is_some_and(|k| !keep.contains(&k))));
            ensure!(needed, "{name} has no trigger that it would lose");
        }
        for s in services.keys.values_mut().filter(|s| !except.iter().any(|e| e.eq_ignore_ascii_case(&s.name))) {
            let key = regf::sort_key("TriggerInfo");
            let Some(info) = s.keys.get_mut(&key) else { continue };
            info.keys.retain(|_, t| {
                let kind = kind(t);
                let stays = kind.is_some_and(|k| keep.contains(&k));
                if !stays {
                    gone.push((s.name.clone(), kind.unwrap_or(0)));
                }
                stays
            });
            if info.keys.is_empty() {
                s.keys.remove(&key);
            }
        }
        Ok(gone)
    }

    /// Moves services from one group of svchost.exe, that is one process, to another: "-k" in ImagePath, and the lists
    /// that svchost.exe reads. Returns the services and the privileges that somebody gets by it. svchost.exe's process has
    /// the privileges and the service SIDs of all its services; so an account, a restricted token and "all privileges"
    /// (no list) must be on both sides or on none. With the same group as `from` and `into` it takes in a service of ours,
    /// whose ImagePath names the group already.
    pub fn regroup(&mut self, names: &[String], from: &str, into: &str) -> Result<(Vec<String>, BTreeSet<String>)> {
        const LISTS: &str = "Microsoft\\Windows NT\\CurrentVersion\\Svchost";
        fn text(s: &Node, name: &str) -> Option<String> {
            let units: Vec<u16> = s.values[*s.index.get(&regf::sort_key(name))?].data.chunks_exact(2).map(|b| u16::from_le_bytes([b[0], b[1]])).collect();
            Some(String::from_utf16_lossy(&units).trim_end_matches('\0').into())
        }
        fn number(s: &Node, name: &str) -> Option<u32> {
            Some(u32::from_le_bytes(s.values[*s.index.get(&regf::sort_key(name))?].data[..].try_into().ok()?))
        }
        /// Where the group's name is in ImagePath.
        fn group(s: &Node) -> Option<(String, std::ops::Range<usize>)> {
            let path = text(s, "ImagePath")?;
            let start = path.to_ascii_lowercase().find("\\svchost.exe -k ")? + "\\svchost.exe -k ".len();
            let end = path[start..].find(' ').map_or(path.len(), |n| start + n);
            Some((path, start..end))
        }
        let services = node(&mut self.hives, Hive::System, "ControlSet001\\Services");
        let of = |s: &Node, g: &str| group(s).is_some_and(|(p, r)| p[r].eq_ignore_ascii_case(g));
        let named = |s: &Node| of(s, from) && names.iter().any(|n| glob(n, &s.name));
        let (moved, there): (Vec<&Node>, Vec<&Node>) = services.keys.values().filter(|s| of(s, into) || named(s)).partition(|s| named(s));
        ensure!(!there.is_empty() && !moved.is_empty(), "nothing to move from {from} to {into}");
        for s in &moved {
            // SERVICE_WIN32_SHARE_PROCESS
            ensure!(number(s, "Type") == Some(0x20), "{} is not made to share a process", s.name);
            for t in &there {
                let account = |s: &Node| text(s, "ObjectName").unwrap_or_default().to_lowercase();
                ensure!(account(s) == account(t), "{} has another account than {}", s.name, t.name);
                let restricted = |s: &Node| number(s, "ServiceSidType") == Some(3);
                ensure!(restricted(s) == restricted(t), "one of {} and {} has a restricted token", s.name, t.name);
            }
        }
        let rights = |of: &mut dyn Iterator<Item = &&Node>| -> Option<BTreeSet<String>> {
            of.map(|s| s.index.get(&regf::sort_key("RequiredPrivileges")).map(|i| list(&s.values[*i].data))).try_fold(BTreeSet::new(), |mut all, l| {
                all.extend(l?);
                Some(all)
            })
        };
        let left: Vec<&Node> = services.keys.values().filter(|s| of(s, from)).collect();
        let all = rights(&mut there.iter().chain(&moved)).with_context(|| format!("a service in {from} or {into} has all privileges of its account"))?;
        // As the service manager does, with those that are disabled.
        let mut gains = BTreeSet::new();
        for before in [rights(&mut there.iter()), rights(&mut left.iter())].into_iter().flatten() {
            gains.extend(all.iter().filter(|p| !before.iter().any(|b| b.eq_ignore_ascii_case(p))).cloned());
        }
        let moved: Vec<String> = moved.iter().map(|s| s.name.clone()).collect();
        for name in &moved {
            let s = services.keys.get_mut(&regf::sort_key(name)).unwrap();
            let (mut path, range) = group(s).unwrap();
            path.replace_range(range, into);
            let i = s.index[&regf::sort_key("ImagePath")];
            s.values[i].data = value::utf16z(&path);
        }
        let lists = node(&mut self.hives, Hive::Software, LISTS);
        for (group, add) in [(from, false), (into, true)] {
            let i = *lists.index.get(&regf::sort_key(group)).with_context(|| format!("svchost.exe has no list {group}"))?;
            let mut l = list(&lists.values[i].data);
            l.retain(|n| !moved.iter().any(|m| m.eq_ignore_ascii_case(n)));
            if add {
                l.extend(moved.iter().cloned());
            }
            lists.values[i].data = value::multi_sz(&l);
        }
        Ok((moved, gains))
    }

    fn source(&mut self, name: &str) -> u16 {
        if self.sources.last().is_none_or(|s| s != name) {
            self.sources.push(name.into());
        }
        (self.sources.len() - 1) as u16
    }

    /// The finished hives.
    pub fn finish(mut self) -> Result<(BTreeMap<Hive, regf::Key>, Stats)> {
        let mut out = BTreeMap::new();
        let mut shared = HashMap::new();
        for hive in Hive::ALL {
            let mut root = self.hives.remove(&hive).unwrap_or_else(|| Node { name: "ROOT".into(), ..Default::default() });
            root.finish_opaque(hive.name(), &mut self.stats)?;
            let default = sddl::parse(hive.root_descriptor())?;
            out.insert(hive, root.into_key(&default, &mut shared));
        }
        Ok((out, self.stats))
    }
}

/// What the descriptors start from of which packages have only additional entries. The three low bytes of their flags
/// are numbers in these tables, bit 31 makes the DACL a protected one and bit 30 the SACL. The tables and the rule are
/// those of ResourceAccessControl in UpdateAPI.dll, which writes these values when an image is made.
const DACLS: [&str; 7] = [
    "",
    "(A;CIOI;GA;;;CO)(A;CIOI;GA;;;SY)(A;CIOI;GA;;;BA)",
    "(A;;GA;;;SY)(A;;GA;;;BA)",
    "(A;CIOI;0x111FFFFF;;;CO)(A;CIOI;0x111FFFFF;;;SY)(A;CIOI;0x111FFFFF;;;BA)",
    "(A;;0x111FFFFF;;;SY)(A;;0x111FFFFF;;;BA)",
    "(A;;0x111FFFFF;;;CO)(A;;0x111FFFFF;;;SY)(A;;0x111FFFFF;;;BA)",
    "(A;;GRCR;;;IU)(A;;GRCR;;;SU)(A;;0x111FFFFF;;;SY)(A;;0x111FFFFF;;;BA)",
];
const OWNERS: [&str; 5] = [
    "",
    "O:S-1-5-80-956008885-3418522649-1831038044-1853292631-2271478464G:S-1-5-80-956008885-3418522649-1831038044-1853292631-2271478464",
    "O:SYG:SY",
    "O:BAG:BA",
    "O:BAG:SY",
];
const LABELS: [&str; 7] =
    ["", "(ML;CIOI;NXNW;;;LW)", "(ML;;NXNW;;;LW)", "(ML;CIOI;NX;;;LW)", "(ML;;NX;;;LW)", "(ML;CIOI;NW;;;LW)", "(ML;;NW;;;LW)"];

/// The descriptor that packages describe together, as text.
fn compose(all: &[Opaque]) -> Result<String> {
    let flags = all.iter().fold(0, |f, o| f | o.flags);
    ensure!(flags & 0x3F00_0000 == 0, "flags {flags:#x}");
    let default = |table: &[&'static str], shift: u32| -> Result<&'static str> {
        let mut numbers: Vec<_> = all.iter().map(|o| (o.flags >> shift & 0xFF) as usize).filter(|n| *n != 0).collect();
        numbers.dedup();
        ensure!(numbers.len() < 2, "two defaults: {numbers:?}");
        numbers.first().map_or(Ok(""), |n| table.get(*n).copied().with_context(|| format!("default {n}")))
    };
    let mut entries: Vec<String> = Vec::new();
    let (first, more): (Vec<_>, Vec<_>) = all.iter().partition(|o| o.owner.is_some());
    let own = first.iter().any(|o| o.dacl.starts_with('P')) || flags & 1 << 31 != 0;
    for o in first.iter().chain(&more) {
        for e in sddl::entries(o.dacl.trim_start_matches('P'))? {
            if !entries.iter().any(|x| x == e) {
                entries.push(e.into());
            }
        }
    }
    let owner = match first.first() {
        Some(o) => o.owner.as_deref().unwrap(),
        None => default(&OWNERS, 8)?,
    };
    let mut text = format!("{owner}D:{}{}{}", if own { "P" } else { "" }, entries.concat(), default(&DACLS, 0)?);
    let label = default(&LABELS, 16)?;
    if !label.is_empty() || all.iter().any(|o| o.sacl.is_some()) {
        text += if flags & 1 << 30 != 0 { "S:P" } else { "S:" };
        all.iter().filter_map(|o| o.sacl.as_deref()).for_each(|s| text += s);
        text += label;
    }
    Ok(text)
}

impl Node {
    /// Some(source): that source's value stays although this one has the same rank.
    fn set(&mut self, v: Value, stats: &mut Stats) -> Option<u16> {
        let key = regf::sort_key(&v.name);
        let Some(i) = self.index.get(&key) else {
            self.index.insert(key, self.values.len());
            self.values.push(v);
            return None;
        };
        let old = &mut self.values[*i];
        if old.kind == v.kind && old.data == v.data {
            old.low &= v.low;
            old.replace |= v.replace;
            stats.same_value_again += 1;
        } else if old.low != v.low {
            if old.low {
                *old = v;
            }
            stats.overridden_by_priority += 1;
        } else if old.replace != v.replace {
            if v.replace {
                *old = v;
            }
            stats.overridden_by_priority += 1;
        } else if old.kind == value::MULTI_SZ && v.kind == value::MULTI_SZ && !v.replace {
            old.data = join(&old.data, &v.data);
            stats.appended_lists += 1;
        } else {
            return Some(old.from);
        }
        None
    }

    fn secure(&mut self, sd: Descriptor, low: bool, stats: &mut Stats) {
        match &mut self.security {
            Some((old, _)) if *old == sd => {}
            Some((old, old_low)) if *old_low == low => {
                // Packages of equal rank: everybody whom one of them lets in.
                old.owner = old.owner.take().or(sd.owner);
                old.group = old.group.take().or(sd.group);
                for (old, new) in [(&mut old.dacl, sd.dacl), (&mut old.sacl, sd.sacl)] {
                    let Some(new) = new else { continue };
                    let old = old.get_or_insert_with(Default::default);
                    old.protected |= new.protected;
                    for a in new.aces {
                        if !old.aces.contains(&a) {
                            old.aces.push(a);
                        }
                    }
                }
                stats.descriptors_joined += 1;
            }
            Some((_, old_low)) if !*old_low => stats.descriptors_replaced += 1,
            s => {
                stats.descriptors_replaced += usize::from(s.is_some());
                *s = Some((sd, low));
            }
        }
    }

    fn finish_opaque(&mut self, path: &str, stats: &mut Stats) -> Result<()> {
        for (key, all) in std::mem::take(&mut self.opaque) {
            let name = &all[0].name;
            let where_ = || format!("{path}: {name}");
            stats.opaque += 1;
            stats.opaque_with_defaults += usize::from(all.iter().any(|o| o.flags & 0xFF_FFFF != 0));
            stats.opaque_joined += all.len() - 1;
            let text = compose(&all).with_context(where_)?;
            let mut data = sddl::parse(&text).with_context(where_)?.bytes();
            let mut kind = value::BINARY;
            if all.iter().any(|o| o.text) {
                kind = value::SZ;
                data = text.encode_utf16().chain([0]).flat_map(u16::to_le_bytes).collect();
            }
            match self.index.get(&key) {
                Some(&i) => {
                    let v = &mut self.values[i];
                    if !v.data.is_empty() {
                        stats.opaque_over_value.push(where_());
                        // Behind the descriptor of a WNF state is its data.
                        if path.to_lowercase().ends_with("\\control\\notifications") {
                            data.extend(&v.data[sddl::length(&v.data).with_context(where_)?..]);
                        }
                    }
                    (v.kind, v.data) = (kind, data);
                }
                None => self.values.push(Value { name: name.clone(), kind, data, low: false, replace: false, from: 0 }),
            }
        }
        for k in self.keys.values_mut() {
            k.finish_opaque(&format!("{path}\\{}", k.name), stats)?;
        }
        Ok(())
    }

    fn into_key(self, parent: &Descriptor, shared: &mut HashMap<Descriptor, Arc<[u8]>>) -> regf::Key {
        let sd = if self.name == "ROOT" && self.security.is_none() {
            parent.clone()
        } else {
            parent.child_key(self.security.as_ref().map(|s| &s.0))
        };
        let security = shared.entry(sd.clone()).or_insert_with(|| sd.bytes().into()).clone();
        regf::Key {
            name: self.name,
            class: self.class,
            link: self.values.iter().any(|v| v.kind == value::LINK && v.name == "SymbolicLinkValue"),
            values: self.values.into_iter().map(|v| regf::Value { name: v.name, kind: v.kind, data: v.data }).collect(),
            keys: self.keys.into_values().map(|k| k.into_key(&sd, shared)).collect(),
            security,
        }
    }
}

fn list(multi_sz: &[u8]) -> Vec<String> {
    let units: Vec<u16> = multi_sz.chunks_exact(2).map(|c| u16::from_le_bytes([c[0], c[1]])).collect();
    units.split(|c| *c == 0).filter(|s| !s.is_empty()).map(String::from_utf16_lossy).collect()
}

fn join(a: &[u8], b: &[u8]) -> Vec<u8> {
    let mut all = list(a);
    for s in list(b) {
        if !all.contains(&s) {
            all.push(s);
        }
    }
    value::multi_sz(&all)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn val(name: &str, kind: &str, text: &str, low: bool) -> manifest::Value {
        manifest::Value { name: name.into(), kind: kind.into(), text: Some(text.into()), low, replace: false }
    }

    fn key(path: &str, values: Vec<manifest::Value>) -> manifest::Key {
        manifest::Key { path: path.into(), sddl: None, values, opaque: vec![] }
    }

    fn all(_: &str, _: bool) -> bool {
        true
    }

    #[test]
    fn services() {
        let mut r = Registry::default();
        let mut add = |name: &str, kind: &str, start: &str, needs: &str| {
            let v = vec![val("Type", "REG_DWORD", kind, false), val("Start", "REG_DWORD", start, false), val("DependOnService", "REG_MULTI_SZ", needs, false)];
            let k = key(&format!("HKEY_LOCAL_MACHINE\\SYSTEM\\CurrentControlSet\\Services\\{name}"), v);
            r.add("p", &[k], Arch::Arm64, false, &mut all).unwrap();
        };
        add("Afd", "0x00000001", "0x00000001", "");
        add("Dhcp", "0x00000020", "0x00000002", "\"AFD\",\"nsi\"");
        add("Off", "0x00000010", "0x00000004", "\"Dhcp\"");
        let list = |names: &[&str]| names.iter().map(|n| n.to_string()).collect::<Vec<_>>();
        assert_eq!(r.delay(&list(&["*"]), true, 3, &[]).unwrap(), Some(vec![("Afd".into(), 1)]));
        assert_eq!(r.delay(&list(&["dhcp", "off"]), false, 3, &[&"DHCP".into()]).unwrap(), Some(vec![]));
        assert_eq!(r.delay(&list(&["dhcp", "off"]), false, 3, &[]).unwrap(), Some(vec![("Dhcp".into(), 2)]));
        assert_eq!(r.delay(&list(&["Dhcp"]), true, 4, &[]).unwrap(), None);
        assert_eq!(r.undepend(&list(&["afd", "tcpip"])), 1);
        let (hives, _) = r.finish().unwrap();
        let get = |path: &str, name: &str| hives[&Hive::System].find(path).unwrap().value(name).unwrap().data.clone();
        assert_eq!(get("ControlSet001\\Services\\Dhcp", "Start"), [3, 0, 0, 0]);
        assert_eq!(get("ControlSet001\\Services\\Dhcp", "DependOnService"), value::multi_sz(&["nsi".into()]));
        assert_eq!(get("ControlSet001\\Services\\Off", "Start"), [4, 0, 0, 0]);
    }

    #[test]
    fn triggers() {
        let mut r = Registry::default();
        let trigger = |s: &str, n: u32, kind: &str| {
            key(&format!("HKEY_LOCAL_MACHINE\\SYSTEM\\CurrentControlSet\\Services\\{s}\\TriggerInfo\\{n}"), vec![val("Type", "REG_DWORD", kind, false)])
        };
        r.add("a", &[trigger("both", 0, "0x7"), trigger("both", 1, "0x6"), trigger("one", 0, "0x2"), trigger("Own", 0, "0x7")], Arch::Arm64, false, &mut all).unwrap();
        // One that is not there, or keeps its triggers anyway, needs no exception.
        assert!(r.untrigger(&[6], &["none".into()]).is_err() && r.untrigger(&[6, 7], &["own".into()]).is_err());
        assert_eq!(r.untrigger(&[6], &["own".into()]).unwrap(), [("both".to_string(), 7), ("one".to_string(), 2)]);
        let there = |path: &str| r.value(&format!("HKEY_LOCAL_MACHINE\\SYSTEM\\CurrentControlSet\\Services\\{path}"), "Type").unwrap().is_some();
        assert!(there("both\\TriggerInfo\\1") && !there("both\\TriggerInfo\\0") && there("Own\\TriggerInfo\\0"));
        let services = &r.hives[&Hive::System].keys[&regf::sort_key("ControlSet001")].keys[&regf::sort_key("Services")];
        assert!(services.keys[&regf::sort_key("one")].keys.is_empty());
    }

    #[test]
    fn groups_of_services() {
        const LISTS: &str = "HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Svchost";
        let mut r = Registry::default();
        let mut add = |name: &str, group: &str, account: &str, kind: &str, sid: &str, rights: Option<&str>| {
            let mut v = vec![
                val("ImagePath", "REG_EXPAND_SZ", &format!("%SystemRoot%\\System32\\svchost.exe -k {group}"), false),
                val("ObjectName", "REG_SZ", account, false),
                val("Type", "REG_DWORD", kind, false),
                val("ServiceSidType", "REG_DWORD", sid, false),
            ];
            v.extend(rights.map(|r| val("RequiredPrivileges", "REG_MULTI_SZ", r, false)));
            r.add("p", &[key(&format!("HKEY_LOCAL_MACHINE\\SYSTEM\\CurrentControlSet\\Services\\{name}"), v)], Arch::Arm64, false, &mut all).unwrap();
        };
        add("Old", "big", "LocalSystem", "0x20", "0x1", Some("\"SeTcbPrivilege\",\"SeAuditPrivilege\""));
        add("New", "Small", "localSystem", "0x20", "0x0", Some("\"SeTcbPrivilege\",\"SeDebugPrivilege\""));
        add("Stays", "small", "LocalSystem", "0x20", "0x1", Some("\"SeAuditPrivilege\""));
        add("Own", "small", "LocalSystem", "0x10", "0x1", Some("\"SeTcbPrivilege\""));
        add("Low", "low", "NT AUTHORITY\\LocalService", "0x20", "0x1", Some("\"SeAuditPrivilege\""));
        add("Tight", "tight", "LocalSystem", "0x20", "0x3", Some("\"SeAuditPrivilege\""));
        add("Whole", "whole", "LocalSystem", "0x20", "0x1", None);
        let lists = ["\"Old\"", "\"new\",\"Stays\",\"Own\"", "\"Low\"", "\"Tight\"", "\"Whole\""];
        let v = ["big", "small", "low", "tight", "whole"].iter().zip(lists).map(|(n, l)| val(n, "REG_MULTI_SZ", l, false)).collect();
        r.add("p", &[key(LISTS, v)], Arch::Arm64, false, &mut all).unwrap();
        for (names, from) in [("Own", "small"), ("*", "low"), ("*", "tight"), ("*", "whole"), ("Old", "small"), ("*", "none")] {
            assert!(r.regroup(&[names.into()], from, "big").is_err(), "{names} of {from}");
        }
        let set = |l: &[&str]| l.iter().map(|s| s.to_string()).collect::<BTreeSet<_>>();
        // Old gets Debug; New had Audit already, by Stays.
        assert_eq!(r.regroup(&["new".into()], "small", "big").unwrap(), (vec!["New".into()], set(&["SeDebugPrivilege"])));
        let path = |s: &str| r.value(&format!("HKEY_LOCAL_MACHINE\\SYSTEM\\CurrentControlSet\\Services\\{s}"), "ImagePath").unwrap().unwrap().1.to_vec();
        assert_eq!(path("New"), value::utf16z("%SystemRoot%\\System32\\svchost.exe -k big"));
        assert_eq!(path("Stays"), value::utf16z("%SystemRoot%\\System32\\svchost.exe -k small"));
        let list = |g: &str| list(r.value(LISTS, g).unwrap().unwrap().1);
        assert_eq!((list("big"), list("small")), (vec!["Old".to_string(), "New".into()], vec!["Stays".to_string(), "Own".into()]));

        // A service that no package has, and that is in no list yet.
        let of_ours = |name: &str, kind: &str, data: &[u8], r: &mut Registry| {
            r.force("profile", "HKEY_LOCAL_MACHINE\\SYSTEM\\CurrentControlSet\\Services\\Ours", name, value::kind(kind).unwrap(), data.to_vec()).unwrap();
        };
        for (name, text) in [("ImagePath", "%SystemRoot%\\System32\\svchost.exe -k big"), ("ObjectName", "LocalSystem")] {
            of_ours(name, "REG_SZ", &value::utf16z(text), &mut r);
        }
        for (name, n) in [("Type", 0x20u32), ("ServiceSidType", 1)] {
            of_ours(name, "REG_DWORD", &n.to_le_bytes(), &mut r);
        }
        let join = |r: &mut Registry| r.regroup(&["Ours".into()], "big", "big");
        assert!(join(&mut r).unwrap_err().to_string().contains("all privileges"));
        of_ours("RequiredPrivileges", "REG_MULTI_SZ", &value::multi_sz(&["SeShutdownPrivilege".to_string()]), &mut r);
        assert_eq!(join(&mut r).unwrap(), (vec!["Ours".into()], set(&["SeShutdownPrivilege"])));
        assert_eq!(self::list(r.value(LISTS, "big").unwrap().unwrap().1), ["Old", "New", "Ours"]);
    }

    #[test]
    fn digest_sees_every_change() {
        let p = "HKEY_LOCAL_MACHINE\\SOFTWARE\\K";
        let make = |name: &str, text: &str| {
            let mut r = Registry::default();
            r.add("a", &[key(p, vec![]), key(&format!("{p}\\Below"), vec![val(name, "REG_SZ", text, false)])], Arch::Arm64, false, &mut all).unwrap();
            r.digest(p).unwrap()
        };
        assert_eq!(make("n", "1"), make("n", "1"));
        assert!(make("n", "1") != make("n", "2") && make("n", "1") != make("m", "1"));
        assert!(Registry::default().digest(p).is_err());
    }

    #[test]
    fn locations() {
        let f = |p, a| locate(p, a).unwrap();
        assert_eq!(f("HKEY_LOCAL_MACHINE\\SYSTEM\\CurrentControlSet\\Control", Arch::Guest), (Hive::System, "ControlSet001\\Control".into()));
        assert_eq!(f("HKEY_LOCAL_MACHINE\\SYSTEM\\Select", Arch::Arm64), (Hive::System, "Select".into()));
        assert_eq!(f("HKEY_LOCAL_MACHINE\\Software\\A", Arch::Guest), (Hive::Software, "WowAA32Node\\A".into()));
        assert_eq!(f("HKEY_USERS\\.DEFAULT\\Software\\A", Arch::Guest), (Hive::Default, "Software\\A".into()));
        assert_eq!(f("HKEY_CURRENT_USER\\Software\\A", Arch::Arm64), (Hive::User, "Software\\A".into()));
        assert_eq!(f("HKEY_LOCAL_MACHINE\\BCD\\Objects", Arch::Arm64), (Hive::Bcd, "Objects".into()));
        assert!(locate("HKEY_LOCAL_MACHINE\\NEW", Arch::Arm64).is_err());
        assert!(locate("HKEY_USERS\\S-1-5-18\\A", Arch::Arm64).is_err());
    }

    #[test]
    fn priorities_and_lists() {
        let mut r = Registry::default();
        let p = "HKEY_LOCAL_MACHINE\\SOFTWARE\\K";
        r.add("a", &[key(p, vec![val("n", "REG_SZ", "low", true), val("l", "REG_MULTI_SZ", "\"1\"", false)])], Arch::Arm64, true, &mut all).unwrap();
        r.add("b", &[key(p, vec![val("N", "REG_SZ", "high", false), val("l", "REG_MULTI_SZ", "\"2\",\"1\"", false)])], Arch::Arm64, false, &mut all).unwrap();
        r.add("c", &[key(p, vec![val("n", "REG_SZ", "low2", true), val("n", "REG_SZ", "other", false)])], Arch::Arm64, false, &mut all).unwrap();
        let (hives, stats) = r.finish().unwrap();
        let k = hives[&Hive::Software].find("k").unwrap();
        assert_eq!(k.value("n").unwrap().data, value::utf16z("high"));
        assert_eq!(k.value("l").unwrap().data, value::multi_sz(&["1".into(), "2".into()]));
        assert_eq!((stats.overridden_by_priority, stats.appended_lists), (2, 1));
        assert_eq!(stats.conflicts, ["SOFTWARE\\K: n: b stays, c does not"]);
    }

    #[test]
    fn opaque_objects() {
        let object = |owner: Option<&str>, dacl: &str| Opaque { name: "Security".into(), owner: owner.map(Into::into), dacl: dacl.into(), ..Default::default() };
        let mut k = key("HKEY_LOCAL_MACHINE\\SYSTEM\\CurrentControlSet\\Services\\S\\Security", vec![val("Security", "REG_BINARY", "", true)]);
        k.opaque = vec![object(None, "(A;;RP;;;WD)")];
        let mut base = key(&k.path, vec![]);
        base.opaque = vec![object(Some("O:SYG:SY"), "(A;;CC;;;SY)")];
        let mut r = Registry::default();
        r.add("a", &[k], Arch::Guest, false, &mut all).unwrap();
        r.add("b", &[base], Arch::Arm64, false, &mut all).unwrap();
        let (hives, _) = r.finish().unwrap();
        let v = hives[&Hive::System].find("ControlSet001\\Services\\S\\Security").unwrap().value("security").unwrap();
        assert_eq!(sddl::from_bytes(&v.data).unwrap(), sddl::parse("O:SYG:SYD:(A;;CC;;;SY)(A;;RP;;;WD)").unwrap());
    }

    #[test]
    fn opaque_objects_with_defaults() {
        let object = |dacl: &str, flags| Opaque { name: "X".into(), dacl: dacl.into(), flags, ..Default::default() };
        let com = [object("(A;;CCDCSW;;;IU)", 0x40204), object("(A;;CCDCSW;;;LS)", 0x40204)];
        let want = "O:SYG:SYD:(A;;CCDCSW;;;IU)(A;;CCDCSW;;;LS)(A;;0x111FFFFF;;;SY)(A;;0x111FFFFF;;;BA)S:(ML;;NX;;;LW)";
        assert_eq!(compose(&com).unwrap(), want);
        assert_eq!(compose(&[object("(A;;GA;;;SY)", 1 << 31)]).unwrap(), "D:P(A;;GA;;;SY)");
        assert!(compose(&[object("(A;;GA;;;SY)", 0x204), object("(A;;GA;;;SY)", 0x206)]).is_err());
        let empty = Opaque { owner: Some("O:SYG:SY".into()), sacl: Some("".into()), ..object("(A;;GA;;;SY)", 0) };
        let sd = sddl::parse(&compose(&[empty]).unwrap()).unwrap();
        assert_eq!(sddl::from_bytes(&sd.bytes()).unwrap().sacl, Some(Default::default()));
        DACLS.iter().chain(&LABELS).for_each(|t| drop(sddl::acl(t).unwrap()));
        OWNERS.iter().for_each(|t| drop(sddl::parse(t).unwrap()));

        let path = "HKEY_LOCAL_MACHINE\\SYSTEM\\CurrentControlSet\\Control\\Notifications";
        let old = sddl::parse("O:SYG:SYD:(A;;GA;;;WD)").unwrap().bytes();
        let hex: String = old.iter().chain(&[7, 8, 9]).map(|b| format!("{b:02x}")).collect();
        let mut k = key(path, vec![val("X", "REG_BINARY", &hex, false)]);
        k.opaque = vec![object("(A;;CC;;;IU)", 0x204)];
        let mut power = key("HKEY_LOCAL_MACHINE\\SYSTEM\\CurrentControlSet\\Control\\Power", vec![]);
        power.opaque = vec![Opaque { text: true, ..object("(A;;KR;;;IU)", 0x204) }];
        let mut r = Registry::default();
        r.add("a", &[k, power], Arch::Arm64, false, &mut all).unwrap();
        let (hives, _) = r.finish().unwrap();
        let control = hives[&Hive::System].find("ControlSet001\\Control").unwrap();
        let data = &control.find("Notifications").unwrap().value("X").unwrap().data;
        assert_eq!(data[data.len() - 3..], [7, 8, 9]);
        assert_eq!(sddl::length(data).unwrap(), data.len() - 3);
        let text = control.find("Power").unwrap().value("X").unwrap();
        assert_eq!((text.kind, &text.data[..8]), (value::SZ, &b"O\0:\0S\0Y\0"[..]));
    }

    #[test]
    fn descriptors_are_inherited() {
        let mut k = key("HKEY_LOCAL_MACHINE\\SOFTWARE\\K", vec![]);
        k.sddl = Some("O:SYG:SYD:P(A;CI;KA;;;SY)".into());
        let mut r = Registry::default();
        r.add("a", &[key("HKEY_LOCAL_MACHINE\\SOFTWARE\\K\\L", vec![]), k], Arch::Arm64, false, &mut all).unwrap();
        let (hives, _) = r.finish().unwrap();
        let sd = &hives[&Hive::Software].find("K\\L").unwrap().security;
        assert_eq!(sddl::from_bytes(sd).unwrap(), sddl::parse("O:SYG:SYD:AI(A;CIID;KA;;;SY)").unwrap());
    }
}
