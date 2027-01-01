//! Puts packages, files and registry together into one drive.

use crate::{
    accounts,
    fm::Features,
    merge::{Hive, Registry, Stats},
    ours,
    package::Package,
    packed,
    paths,
    pe::{self, Machine},
    profile::{Profile, Start},
    refs, regf, value,
    signed,
};
use anyhow::{bail, ensure, Context, Result};
use rayon::prelude::*;
use serde::Serialize;
use sha2::{Digest, Sha256};
use std::{
    collections::{BTreeMap, BTreeSet, HashMap, HashSet},
    fs,
    path::{Path, PathBuf},
};

const CATROOT: &str = "Windows\\System32\\catroot\\{F750E6C3-38EE-11D1-85E5-00C04FC295EE}";
const PACKAGES: &str = "Windows\\servicing\\Packages";
const CONFIG: &str = "Windows\\System32\\config";
/// Where bcd.dll looks for the boot configuration, with the packages' spelling.
pub const BCD: &str = "EFIESP\\efi\\Microsoft\\Boot\\BCD";
/// Beside the drive: the descriptors of files and directories.
pub const SECURITY: &str = "security.tsv";
/// What a file has without being listed in attributes.tsv.
const ARCHIVE: u32 = 0x20;

#[derive(Debug, Default, Serialize)]
pub struct Report {
    pub description: String,
    pub packages: Vec<PackageLine>,
    pub not_selected: Vec<PackageLine>,
    pub dropped: Vec<DropLine>,
    pub files: usize,
    pub bytes: u64,
    pub machines: BTreeMap<String, usize>,
    pub same_file_again: Vec<String>,
    pub directories: usize,
    /// Files and directories in attributes.tsv.
    pub attributes: usize,
    pub aliases: Vec<String>,
    /// Files taken out of packages that are not selected.
    pub single_files: Vec<String>,
    /// Files of this project, not of a package.
    pub ours: Vec<String>,
    /// Users with their RIDs, and how many groups there are.
    pub accounts: Vec<(String, u32)>,
    pub groups: usize,
    pub services: Vec<ServiceLine>,
    /// Services that share another process than their packages say.
    pub svchost: Vec<GroupLine>,
    pub registry: Stats,
    pub hives: BTreeMap<String, HiveLine>,
}

#[derive(Debug, Serialize)]
pub struct PackageLine {
    pub name: String,
    pub partition: String,
    pub features: Vec<String>,
    pub files: usize,
    pub bytes: u64,
    /// The rule's reason, or why the package is not in the image.
    pub why: String,
}

#[derive(Debug, Default, Serialize)]
pub struct DropLine {
    pub reason: String,
    pub packages: Vec<String>,
    pub files: usize,
    pub bytes: u64,
    pub keys: usize,
    pub values: usize,
}

#[derive(Debug, Serialize)]
pub struct ServiceLine {
    pub reason: String,
    /// Name and the value of "Start" in the packages.
    pub changed: Vec<(String, u32)>,
    /// Entries of DependOnService that went away.
    pub dependencies: usize,
    /// Services and the types of the triggers that went away.
    pub triggers: Vec<(String, u32)>,
}

#[derive(Debug, Serialize)]
pub struct GroupLine {
    pub reason: String,
    pub from: String,
    pub into: String,
    pub services: Vec<String>,
    pub gains: BTreeSet<String>,
}

#[derive(Debug, Serialize)]
pub struct HiveLine {
    pub keys: usize,
    pub values: usize,
    pub bytes: usize,
}

struct Placed<'a> {
    path: String,
    source: &'a Path,
    size: u64,
    sha256: Option<[u8; 32]>,
    sddl: Option<&'a str>,
    attributes: u32,
    package: &'a str,
    /// The package's directory, where its catalog is.
    dir: &'a Path,
}

impl Report {
    pub fn new(profile: &Profile) -> Self {
        let dropped = profile.drop.iter().map(|d| DropLine { reason: d.reason.clone(), ..Default::default() }).collect();
        Report { description: profile.description.clone(), dropped, ..Default::default() }
    }
}

/// One spelling for every directory and file, because the packages do not agree on one ("DATA\USERS",
/// "Data\Users") and the target's file system is case-sensitive.
#[derive(Default)]
struct Tree {
    /// Path in lower case, and the last part as it is written.
    names: HashMap<String, String>,
}

impl Tree {
    fn learn(&mut self, path: &str) {
        let mut whole = String::new();
        for part in path.split('\\') {
            whole += &part.to_lowercase();
            let known = self.names.entry(whole.clone()).or_insert_with(|| part.into());
            // The first one, but not one that is all capitals if there is a better one.
            let capitals = |s: &str| !s.contains(|c: char| c.is_lowercase());
            if capitals(known) && !capitals(part) {
                *known = part.into();
            }
            whole.push('\\');
        }
    }

    fn spell(&self, path: &str) -> String {
        let (mut whole, mut out) = (String::new(), Vec::new());
        for part in path.split('\\') {
            whole += &part.to_lowercase();
            out.push(self.names.get(&whole).map_or(part, |n| n));
            whole.push('\\');
        }
        out.join("\\")
    }
}

/// Which packages the profile takes, with the reason in either case.
pub fn choose<'a>(profile: &Profile, packages: &'a [Package], features: &Features, report: &mut Report) -> Vec<&'a Package> {
    let mut chosen = Vec::new();
    for p in packages {
        let mut labels: Vec<String> = features.of(&p.name).map(|e| e.label()).collect();
        labels.sort();
        labels.dedup();
        let line = |why: &str| PackageLine {
            name: p.name.clone(),
            partition: p.partition.clone(),
            features: labels.clone(),
            files: p.files.len(),
            bytes: p.size,
            why: why.into(),
        };
        let dropped = profile.drop.iter().position(|d| d.matches(&d.packages, &p.name));
        match (profile.selects(p, features), dropped) {
            _ if p.partition == "UpdateOS" => report.not_selected.push(line("UpdateOS is a separate system with a drive of its own")),
            (_, Some(d)) => {
                report.dropped[d].packages.push(p.name.clone());
                report.dropped[d].bytes += p.size;
                report.dropped[d].files += p.files.len();
                report.not_selected.push(line(&profile.drop[d].reason));
            }
            (None, None) => report.not_selected.push(line("no rule selects it")),
            (Some(s), None) => {
                report.packages.push(line(&profile.select[s].reason));
                chosen.push(p);
            }
        }
    }
    // The base system first: its spelling of directories, and its registry gives way to the others.
    chosen.sort_by_key(|p| (!is_base(p), p.arch, p.name.to_lowercase()));
    chosen
}

fn is_base(p: &Package) -> bool {
    p.name.to_lowercase().starts_with("microsoft.mobilecore.")
}

/// The manifests list the drive itself among their directories.
fn is_drive(target: &str) -> bool {
    let t = target.trim_end_matches('\\');
    t.is_empty() || t.eq_ignore_ascii_case("$(runtime.bootdrive)")
}

pub fn host(root: &Path, path: &str) -> PathBuf {
    path.split('\\').fold(root.to_path_buf(), |p, part| p.join(part))
}

/// Builds into `out`, which must not exist yet: `out/c` is the drive, beside it are report.json and what the
/// host file system cannot hold: security.tsv, the descriptors of files and directories, security.bin, the same as the
/// kernel reads it, and attributes.tsv, their attributes where these are not the usual ones (for w10m-pack --attributes).
/// `made` is accounts.tsv; without it SAM and SECURITY stay empty.
pub fn build(profile: &Profile, packages: &[Package], features: &Features, made: Option<&str>, out: &Path) -> Result<Report> {
    ensure!(!out.exists(), "{} exists already", out.display());
    let drive = out.join("c");
    let mut report = Report::new(profile);
    let chosen = choose(profile, packages, features, &mut report);
    ensure!(!chosen.is_empty(), "the profile selects no package");

    let mut tree = Tree::default();
    let targets = |p: &Package| -> Vec<String> {
        let files = p.files.iter().map(|f| f.target.clone());
        files.chain(p.manifests.iter().flat_map(|m| &m.directories).map(|d| d.target.clone())).collect()
    };
    for p in &chosen {
        for t in targets(p).iter().filter(|t| !is_drive(t)) {
            tree.learn(&paths::resolve(t, p.arch, &p.partition).with_context(|| p.name.clone())?);
        }
    }
    let empty = profile.directory.iter().flat_map(|d| &d.paths);
    let single = profile.file.iter().flat_map(|f| &f.paths);
    let ours = profile.ours.iter().map(|o| &o.path);
    for path in empty.chain(single).chain(ours).chain(&profile.user_hives).chain([&BCD.to_string()]).chain(profile.alias.iter().map(|a| &a.to)) {
        tree.learn(path);
    }

    let mut files: BTreeMap<String, Placed> = BTreeMap::new();
    let mut directories = BTreeMap::new();
    let mut clashes = Vec::new();
    for p in &chosen {
        for f in &p.files {
            let path = paths::resolve(&f.target, p.arch, &p.partition).with_context(|| p.name.clone())?;
            if let Some(d) = profile.drop.iter().position(|d| d.matches(&d.files, &path)) {
                report.dropped[d].files += 1;
                report.dropped[d].bytes += f.size;
                continue;
            }
            let path = tree.spell(&path);
            let new = Placed {
                path: path.clone(),
                source: &f.source,
                size: f.size,
                sha256: Some(f.sha256),
                sddl: f.sddl.as_deref(),
                attributes: f.attributes,
                package: &p.name,
                dir: &p.dir,
            };
            match files.get(&path) {
                Some(old) if old.sha256 == new.sha256 => {
                    report.same_file_again.push(format!("{path}: {} and {}", old.package, p.name));
                }
                Some(old) => clashes.push(format!("{path}: {} and {}", old.package, p.name)),
                None => _ = files.insert(path, new),
            }
        }
        for d in p.manifests.iter().flat_map(|m| &m.directories) {
            if is_drive(&d.target) {
                continue;
            }
            let path = paths::resolve(&d.target, p.arch, &p.partition).with_context(|| p.name.clone())?;
            if !profile.drop.iter().any(|r| r.matches(&r.files, &format!("{path}\\"))) {
                directories.insert(tree.spell(&path), (d.sddl.as_deref(), d.attributes));
            }
        }
    }
    ensure!(clashes.is_empty(), "different files with one name; drop one of the packages:\n{}", clashes.join("\n"));

    for rule in &profile.file {
        let p = packages.iter().find(|p| p.name.eq_ignore_ascii_case(&rule.package));
        let p = p.with_context(|| format!("no package {}", rule.package))?;
        for path in &rule.paths {
            // The rule says where the file goes, also if the package is for another partition.
            let is = |target: &str| paths::resolve(target, p.arch, "MainOS").is_ok_and(|t| t.eq_ignore_ascii_case(path));
            let f = p.files.iter().find(|f| is(&f.target)).with_context(|| format!("{} has no {path}", p.name))?;
            let path = tree.spell(path);
            ensure!(!files.contains_key(&path), "{path} is in a selected package too: {}", files[&path].package);
            report.single_files.push(format!("{path} of {}: {}", p.name, rule.reason));
            let sha256 = Some(f.sha256);
            let sddl = f.sddl.as_deref();
            files.insert(path.clone(), Placed { path, source: &f.source, size: f.size, sha256, sddl, attributes: f.attributes, package: &p.name, dir: &p.dir });
        }
    }

    if profile.servicing == Some(true) {
        for p in &chosen {
            let id = p.manifests.first().map_or("arm64", |m| m.arch.as_str());
            for (dir, file, ext) in [(CATROOT, "update.cat", "cat"), (PACKAGES, "update.mum", "mum")] {
                let path = tree.spell(&format!("{dir}\\{}~628844477771337a~{id}~~10.0.15254.0.{ext}", p.name));
                let source = Box::leak(p.dir.join(file).into_boxed_path());
                let size = fs::metadata(&source)?.len();
                files.insert(path.clone(), Placed { path, source, size, sha256: None, sddl: None, attributes: ARCHIVE, package: &p.name, dir: &p.dir });
            }
        }
    }
    let mut copies = Vec::new();
    for a in &profile.alias {
        let mut n = 0;
        for f in files.values() {
            if let Some(tail) = paths::strip_dir(&f.path, &a.from) {
                let path = tree.spell(&format!("{}{tail}", a.to));
                if !files.contains_key(&path) {
                    copies.push(Placed { path, source: f.source, sddl: f.sddl, package: f.package, ..*f });
                    n += 1;
                }
            }
        }
        report.aliases.push(format!("{} -> {}: {n} files ({})", a.from, a.to, a.reason));
        let empty: Vec<_> = directories
            .iter()
            .filter_map(|(d, s)| Some((tree.spell(&format!("{}{}", a.to, paths::strip_dir(d, &a.from)?)), *s)))
            .collect();
        for (d, properties) in empty {
            directories.entry(d).or_insert(properties);
        }
    }
    for c in copies {
        files.insert(c.path.clone(), c);
    }

    for d in directories.keys() {
        fs::create_dir_all(host(&drive, d))?;
    }
    let mut rights = Vec::new();
    for d in &profile.directory {
        for path in d.paths.iter().map(|p| tree.spell(p)) {
            fs::create_dir_all(host(&drive, &path))?;
            if let Some(own) = &d.rights {
                ensure!(!directories.contains_key(&path), "{path} has its rights from a package");
                rights.push((path, &own[..]));
            }
        }
    }
    let mut parents: Vec<PathBuf> = files.values().map(|f| host(&drive, &f.path).parent().unwrap().into()).collect();
    parents.sort();
    parents.dedup();
    for p in &parents {
        fs::create_dir_all(p)?;
    }
    report.directories = directories.len();
    let machines = files
        .par_iter()
        .map(|(path, f)| copy(f, &host(&drive, path)).with_context(|| format!("{} of {}", path, f.package)))
        .collect::<Result<Vec<_>>>()?;
    // After the packages' files, with which they have nothing in common: no manifest, no signature, no package.
    for o in &profile.ours {
        let path = tree.spell(&o.path);
        ensure!(!files.contains_key(&path), "{path} is ours, but {} has it too", files[&path].package);
        if let Some(other) = &o.rights_of {
            let like = files.get(&tree.spell(other)).and_then(|f| f.sddl);
            rights.push((path.clone(), like.with_context(|| format!("no rights of {other}"))?));
            // A directory that no package has gets the rights of the one that the other file is in.
            let (dir, _) = path.rsplit_once('\\').context("a file of ours in the root of C:")?;
            if !directories.contains_key(dir) && !rights.iter().any(|(p, _)| p == dir) {
                let like = other.rsplit_once('\\').and_then(|(d, _)| directories.get(&tree.spell(d))?.0);
                rights.push((dir.into(), like.with_context(|| format!("no rights for {dir}"))?));
            }
        }
        let (data, to) = (ours::read(o)?, host(&drive, &path));
        fs::create_dir_all(to.parent().unwrap())?;
        fs::write(to, &data)?;
        report.ours.push(format!("{path}, {} bytes, SHA-256 {}, made by {}: {}", data.len(), o.sha256, o.made_by, o.reason));
    }
    let mut signed = String::new();
    for (f, (m, rights)) in files.values().zip(machines) {
        if let (Some(hash), Some(r)) = (&f.sha256, rights) {
            signed += &signed::line(hash, r, &f.path);
        }
        let name = match m {
            Some(Machine::Arm64) => "PE ARM64".into(),
            Some(Machine::Arm) => "PE ARMNT".into(),
            Some(Machine::Other(m)) => format!("PE {m:#06x}"),
            None => "other".to_string(),
        };
        *report.machines.entry(name).or_default() += 1;
    }
    fs::write(out.join(signed::SIGNED), signed)?;
    report.files = files.len();
    report.bytes = files.values().map(|f| f.size).sum();

    let mut tsv = String::new();
    let sddl = files.values().map(|f| (&f.path, f.sddl)).chain(directories.iter().map(|(p, d)| (p, d.0)));
    for (path, sddl) in sddl.chain(rights.iter().map(|(p, s)| (p, Some(*s)))) {
        if let Some(s) = sddl {
            tsv += &format!("{path}\t{s}\n");
        }
    }
    for (path, sddl) in packed::UNSAID {
        ensure!(!tsv.lines().any(|l| l.split('\t').next().is_some_and(|p| p.eq_ignore_ascii_case(path))), "a package says who may open {path:?}");
        tsv += &format!("{path}\t{sddl}\n");
    }
    ours::rights(&tsv, profile)?;
    fs::write(out.join(packed::PACKED), packed::pack(&tsv)?)?;
    fs::write(out.join(SECURITY), tsv)?;
    let of_files = files.values().map(|f| (&f.path, f.attributes)).filter(|(_, a)| ![0, ARCHIVE].contains(a));
    let of_directories = directories.iter().map(|(p, d)| (p, d.1)).filter(|(_, a)| *a != 0);
    let lines: Vec<_> = of_files.chain(of_directories).map(|(path, a)| format!("{path}\t{a:#x}\n")).collect();
    report.attributes = lines.len();
    fs::write(out.join("attributes.tsv"), lines.concat())?;

    let mut packed = Vec::new();
    for p in packages.iter().filter(|p| p.partition != "UpdateOS") {
        packed.extend(p.files.iter().map(|f| f.target.as_str()));
    }
    fs::write(out.join(refs::ABSENT), refs::absent(profile, packed.into_iter(), files.keys().map(|p| p.as_str()))?)?;

    registry(profile, &chosen, made, &drive, &tree, &mut report)?;
    spelled_alike(&drive, &tree, files.keys().chain(directories.keys()))?;
    fs::write(out.join("report.json"), serde_json::to_vec_pretty(&report)?)?;
    Ok(report)
}

/// Checks that no name differs from the one that it should have only by case, which this host's file
/// system would hide.
fn spelled_alike<'a>(drive: &Path, tree: &Tree, planned: impl Iterator<Item = &'a String>) -> Result<()> {
    let (mut found, mut left) = (HashSet::new(), vec![(drive.to_path_buf(), String::new())]);
    while let Some((dir, path)) = left.pop() {
        for e in fs::read_dir(&dir)? {
            let e = e?;
            let name = e.file_name().into_string().ok().context("file name")?;
            let path = if path.is_empty() { name } else { format!("{path}\\{name}") };
            ensure!(tree.spell(&path) == path, "{path} should be {}", tree.spell(&path));
            if e.file_type()?.is_dir() {
                left.push((e.path(), path.clone()));
            }
            found.insert(path);
        }
    }
    for p in planned {
        ensure!(found.contains(p), "{p} has another name on the drive");
    }
    let lower: HashSet<String> = found.iter().map(|p| p.to_lowercase()).collect();
    ensure!(lower.len() == found.len(), "names that differ only in case");
    Ok(())
}

/// Copies one file and checks it against its manifest on the way. Also says what its signature allows.
fn copy(f: &Placed, to: &Path) -> Result<(Option<Machine>, Option<signed::Rights>)> {
    let data = fs::read(f.source)?;
    ensure!(data.len() as u64 == f.size, "{} bytes instead of {}", data.len(), f.size);
    if let Some(hash) = f.sha256 {
        ensure!(<[u8; 32]>::from(Sha256::digest(&data)) == hash, "SHA-256 differs");
    }
    // a clone where the file system can do that
    fs::copy(f.source, to)?;
    let rights = match f.sha256 {
        Some(_) => signed::rights_of(&data, || Ok(fs::read(f.dir.join("update.cat"))?))?,
        None => None,
    };
    Ok((pe::machine(&data), rights))
}

/// The packages' registry with the profile's changes, but without accounts.
pub fn merged(profile: &Profile, chosen: &[&Package], report: &mut Report) -> Result<Registry> {
    let mut r = Registry::default();
    for p in chosen {
        for m in &p.manifests {
            let mut keep = |path: &str, value: bool| {
                let list = |d: &'_ crate::profile::Drop| if value { d.matches(&d.values, path) } else { d.matches(&d.keys, path) };
                let Some(d) = profile.drop.iter().position(list) else { return true };
                *(if value { &mut report.dropped[d].values } else { &mut report.dropped[d].keys }) += 1;
                false
            };
            r.add(&m.name, &m.keys, p.arch, is_base(p), &mut keep).with_context(|| m.name.clone())?;
        }
    }
    for v in &profile.registry {
        let kind = value::kind(&v.kind)?;
        r.force("profile", &v.key, &v.name, kind, value::encode(kind, v.value.as_deref())?)?;
    }
    let as_packaged: Vec<&String> = profile.service.iter().filter(|s| matches!(s.start, Start::Package)).flat_map(|s| &s.names).collect();
    for s in &profile.service {
        let changed = r.delay(&s.names, s.drivers, s.start as u32, &as_packaged)?.with_context(|| format!("no service {:?}", s.names))?;
        report.services.push(ServiceLine { reason: s.reason.clone(), changed, dependencies: 0, triggers: vec![] });
    }
    for d in &profile.dependency {
        let dependencies = r.undepend(&d.names);
        report.services.push(ServiceLine { reason: d.reason.clone(), changed: vec![], dependencies, triggers: vec![] });
    }
    for t in &profile.trigger {
        report.services.push(ServiceLine { reason: t.reason.clone(), changed: vec![], dependencies: 0, triggers: r.untrigger(&t.keep, &t.except)? });
    }
    for g in &profile.group {
        let (services, gains) = r.regroup(&g.services, &g.from, &g.into)?;
        ensure!(gains.iter().eq(g.gains.iter().collect::<BTreeSet<_>>()), "{} into {} gives these privileges, and the profile says others: {gains:?}", g.from, g.into);
        report.svchost.push(GroupLine { reason: g.reason.clone(), from: g.from.clone(), into: g.into.clone(), services, gains });
    }
    Ok(r)
}

fn registry(profile: &Profile, chosen: &[&Package], made: Option<&str>, drive: &Path, tree: &Tree, report: &mut Report) -> Result<()> {
    let mut r = merged(profile, chosen, report)?;
    if let Some(text) = made {
        (report.accounts, report.groups) = accounts::import(text, &accounts::inputs(chosen, &r)?, &mut r)?;
    }
    let (hives, stats) = r.finish()?;
    report.registry = stats;
    if !report.registry.conflicts.is_empty() {
        eprintln!("registry conflicts:\n{}", report.registry.conflicts.join("\n"));
    }
    for (hive, root) in &hives {
        let paths = match hive {
            Hive::User => profile.user_hives.clone(),
            Hive::Bcd if root.keys.is_empty() => continue,
            Hive::Bcd => vec![BCD.into()],
            h => vec![format!("{CONFIG}\\{}", h.name())],
        };
        let bytes = regf::write(root, &format!("\\SystemRoot\\System32\\Config\\{}", hive.name()))?;
        if regf::read(&bytes).with_context(|| hive.name())? != *root {
            bail!("{} reads back differently", hive.name());
        }
        let (keys, values) = root.count();
        report.hives.insert(hive.name().into(), HiveLine { keys, values, bytes: bytes.len() });
        for p in paths {
            let to = host(drive, &tree.spell(&p));
            fs::create_dir_all(to.parent().unwrap())?;
            fs::write(to, &bytes)?;
        }
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn spelling() {
        let mut t = Tree::default();
        for p in ["DATA\\USERS\\X", "windows\\System32", "Data\\Users\\x", "Windows\\SYSTEM32\\a"] {
            t.learn(p);
        }
        assert_eq!(t.spell("data\\users\\X\\New"), "Data\\Users\\x\\New");
        assert_eq!(t.spell("WINDOWS\\system32\\A"), "windows\\System32\\a");
    }
}
