//! What the phone made of a drive at its first start: the registered apps, their databases, the users' folders.
//!
//! provision/provision.sh starts a fresh drive once and lets Windows set itself up. `make` turns what then differs into
//! a directory of its own; `apply` lays that over a new build. It belongs to exactly the drive it was made on, so the
//! digest of that drive goes with it, and another drive is refused.

use crate::{journal, own, regf};
use anyhow::{bail, ensure, Context, Result};
use rayon::prelude::*;
use serde::Serialize;
use sha2::{Digest, Sha256};
use std::{collections::BTreeMap, fs, path::Path, process::Command, time::{Duration, SystemTime, UNIX_EPOCH}};

const ATTRIBUTES: &str = "attributes.tsv";
const DESCRIPTORS: &str = "descriptors.tsv";
const INPUTS: &str = "inputs.tsv";
const REMOVED: &str = "removed.tsv";
/// What a file has without being listed in attributes.tsv.
const ARCHIVE: u32 = 0x20;
const DIRECTORY: u32 = 0x10;

/// What a session leaves behind that says nothing about the phone. `*` ends a path: all that begins so.
/// Besides what `own` says.
const LEFT_OUT: [(&str, &str); 4] = [
    ("t", "the programs that watch the first start"),
    ("Data/SystemData/ETW/*", "traces"),
    ("Data/SystemData/Temp/*", "temporary files"),
    ("Windows/Temp/*", "temporary files"),
];

#[derive(Default, Debug, Serialize)]
pub struct Report {
    pub files: usize,
    pub bytes: u64,
    pub directories: usize,
    pub attributes: usize,
    pub descriptors: usize,
    pub removed: usize,
    pub left_out: BTreeMap<String, usize>,
    /// What the hives had of this one machine, and have no more.
    pub put_back: BTreeMap<String, Vec<String>>,
    pub registry: journal::Report,
}

/// One line of what provision/host/drive.c lists.
struct Entry<'a> {
    directory: bool,
    size: u64,
    changed: &'a str,
    attributes: u32,
    descriptor: &'a str,
}

fn entries(list: &str) -> Result<BTreeMap<&str, Entry<'_>>> {
    fn entry(line: &str) -> Option<(&str, Entry<'_>)> {
        let mut f = line.splitn(6, '\t');
        let directory = match f.next()? {
            "d" => true,
            "f" => false,
            _ => return None,
        };
        let (size, changed) = (f.next()?.parse().ok()?, f.next()?);
        let (attributes, descriptor) = (u32::from_str_radix(f.next()?, 16).ok()?, f.next()?);
        Some((f.next()?, Entry { directory, size, changed, attributes, descriptor }))
    }
    list.lines().map(|l| entry(l).with_context(|| format!("not a line of a list of a drive: {l}"))).collect()
}

fn walk(at: &Path, below: &str, found: &mut Vec<(String, bool)>) -> Result<()> {
    for e in fs::read_dir(at).with_context(|| at.display().to_string())? {
        let e = e?;
        let name = e.file_name().into_string().ok().context("a file name that is no text")?;
        let path = if below.is_empty() { name } else { format!("{below}/{name}") };
        let kind = e.file_type()?;
        ensure!(kind.is_dir() || kind.is_file(), "{path} is neither a file nor a directory");
        found.push((path.clone(), kind.is_dir()));
        if kind.is_dir() {
            walk(&e.path(), &path, found)?;
        }
    }
    Ok(())
}

fn hex(bytes: &[u8]) -> String {
    bytes.iter().map(|b| format!("{b:02x}")).collect()
}

/// Of everything on the drive and its attributes.
pub fn digest(out: &Path) -> Result<String> {
    let c = out.join("c");
    let mut found = Vec::new();
    walk(&c, "", &mut found)?;
    found.sort();
    let lines: Vec<String> = found.par_iter().map(|(path, directory)| {
        let of = if *directory { "directory".into() } else { hex(&Sha256::digest(fs::read(c.join(path))?)) };
        Ok(format!("{path}\t{of}\n"))
    }).collect::<Result<_>>()?;
    let mut all = Sha256::new();
    lines.iter().for_each(|l| all.update(l));
    all.update(fs::read(out.join(ATTRIBUTES))?);
    Ok(hex(&all.finalize()))
}

fn left_out(path: &str) -> Option<&'static str> {
    own::is_own(path).or_else(|| LEFT_OUT.iter().find(|(p, _)| match p.strip_suffix('*') {
        Some(start) => path.len() >= start.len() && path.as_bytes()[..start.len()].eq_ignore_ascii_case(start.as_bytes()),
        None => path.eq_ignore_ascii_case(p) || path.len() > p.len() && path.as_bytes()[p.len()] == b'/' && path[..p.len()].eq_ignore_ascii_case(p),
    }).map(|(_, why)| *why))
}

/// `base`: the build that was started (OUT with c). `before`, `after`: lists of the drive on the device. `pulled`: its
/// files that are new or changed. `out`: must not exist yet.
pub fn make(base: &Path, before: &str, after: &str, pulled: &Path, tools: &str, out: &Path) -> Result<Report> {
    ensure!(!out.exists(), "{} exists already", out.display());
    let (before, after) = (entries(before)?, entries(after)?);
    let mut report = Report::default();
    let drive = out.join("drive");
    fs::create_dir_all(out)?;
    // A copy that shares its blocks with the original where the file system can do that.
    let clone = |a: &Path, b: &Path| -> Result<bool> { Ok(Command::new("cp").arg(if cfg!(target_os = "macos") { "-Rc" } else { "-R" }).args([a, b]).status()?.success()) };
    ensure!(clone(&base.join("c"), &drive)?, "no copy of {}", base.display());

    let same = |a: &Entry, b: &Entry| a.directory == b.directory && (a.directory || (a.size, a.changed) == (b.size, b.changed));
    let mut gone: Vec<&str> = before.keys().copied().filter(|p| !after.contains_key(p)).collect();
    gone.sort_by(|a, b| b.cmp(a)); // what is in a directory before the directory
    for p in &gone {
        let at = drive.join(p);
        if before[p].directory { fs::remove_dir(&at) } else { fs::remove_file(&at) }.with_context(|| at.display().to_string())?;
    }
    for (p, e) in &after {
        if before.get(p).is_some_and(|b| same(b, e)) {
            continue;
        }
        if let Some(why) = left_out(p) {
            *report.left_out.entry(why.into()).or_default() += 1;
            continue;
        }
        let at = drive.join(p);
        if e.directory {
            fs::create_dir(&at).with_context(|| at.display().to_string())?;
        } else {
            let from = pulled.join(p);
            let size = fs::metadata(&from).with_context(|| from.display().to_string())?.len();
            ensure!(size == e.size, "{p} has {size} bytes, and had {} on the device", e.size);
            fs::copy(&from, &at)?;
        }
    }
    report.registry = journal::settle(&drive)?;
    for name in own::SECRETS.iter().filter(|n| drive.join(n).exists()) {
        fs::copy(base.join("c").join(name), drive.join(name))?;
    }

    // Now the differences, with the hives as they have become.
    let mut found = Vec::new();
    walk(&drive, "", &mut found)?;
    found.sort();
    let files = out.join("files");
    let (mut attributes, mut descriptors) = (String::new(), String::new());
    for (p, directory) in &found {
        let there = base.join("c").join(p);
        let new = !there.exists();
        if *directory {
            fs::create_dir_all(files.join(p))?;
            report.directories += usize::from(new);
        } else {
            let mut data = fs::read(drive.join(p))?;
            let old = if new { Vec::new() } else { fs::read(&there)? };
            let changed = data != old;
            if changed && data.starts_with(b"regf") {
                let mut root = regf::read(&data).with_context(|| p.clone())?;
                let was = if new { None } else { Some(regf::read(&old)?) };
                let back = own::put_back(&mut root, was.as_ref()).with_context(|| p.clone())?;
                if !back.is_empty() {
                    data = regf::write(&root, &Path::new(p).file_name().unwrap().to_string_lossy())?;
                    report.put_back.insert(p.clone(), back);
                }
            } else if changed {
                ensure!(!own::is_protected(&data), "{p}: encrypted by the machine that made the image");
            }
            if changed {
                fs::write(files.join(p), &data)?;
                if let Some(e) = after.get(&p[..]) {
                    let ns: i64 = e.changed.parse().with_context(|| format!("{p}: time {}", e.changed))?;
                    set_time(&files.join(p), UNIX_EPOCH + Duration::from_nanos(ns.max(0) as u64))?;
                }
                report.files += 1;
                report.bytes += data.len() as u64;
            }
        }
        let Some(e) = after.get(&p[..]) else { bail!("{p} is not in the list of the drive") };
        let usual = if *directory { e.attributes & !DIRECTORY == 0 } else { e.attributes == 0 || e.attributes == ARCHIVE };
        if !usual {
            attributes += &format!("{}\t{:#x}\n", p.replace('/', "\\"), e.attributes);
            report.attributes += 1;
        }
        if e.descriptor != "-" {
            descriptors += &format!("{}\t{}\n", p.replace('/', "\\"), e.descriptor);
            report.descriptors += 1;
        }
    }
    // Directories only where something is, or where one is new.
    prune(&files, &base.join("c"))?;
    let removed: String = gone.iter().filter(|p| left_out(p).is_none()).map(|p| format!("{p}\n")).collect();
    report.removed = removed.lines().count();
    fs::write(out.join(REMOVED), removed)?;
    fs::write(out.join(ATTRIBUTES), attributes)?;
    fs::write(out.join(DESCRIPTORS), descriptors)?;
    fs::write(out.join("report.json"), serde_json::to_string_pretty(&report)?)?;
    fs::remove_dir_all(&drive)?;
    // Last: a directory with inputs.tsv is complete.
    fs::write(out.join(INPUTS), format!("drive\t{}\n{tools}", digest(base)?))?;
    Ok(report)
}

fn set_time(path: &Path, time: SystemTime) -> Result<()> {
    Ok(fs::File::options().write(true).open(path)?.set_modified(time)?)
}

/// Takes the directories out again that the base has too and that are empty here.
fn prune(at: &Path, base: &Path) -> Result<bool> {
    let mut empty = true;
    for e in fs::read_dir(at)? {
        let e = e?;
        let keep = !e.file_type()?.is_dir() || !prune(&e.path(), &base.join(e.file_name()))?;
        empty &= !keep;
    }
    let superfluous = empty && base.is_dir();
    if superfluous {
        fs::remove_dir(at)?;
    }
    Ok(superfluous)
}

/// Lays it over a build that has just been made.
pub fn apply(from: &Path, out: &Path) -> Result<()> {
    let inputs = fs::read_to_string(from.join(INPUTS)).with_context(|| format!("{} is not complete", from.display()))?;
    let made = inputs.lines().find_map(|l| l.strip_prefix("drive\t")).context("inputs.tsv without the drive")?;
    ensure!(made == digest(out)?, "the first start was made on another drive than this one: run provision/provision.sh again");
    let c = out.join("c");
    for p in fs::read_to_string(from.join(REMOVED))?.lines() {
        let at = c.join(p);
        if at.is_dir() { fs::remove_dir(&at) } else { fs::remove_file(&at) }.with_context(|| at.display().to_string())?;
    }
    let mut found = Vec::new();
    walk(&from.join("files"), "", &mut found)?;
    found.sort();
    for (p, directory) in &found {
        let at = c.join(p);
        if *directory {
            fs::create_dir_all(&at)?;
        } else {
            let source = from.join("files").join(p);
            fs::copy(&source, &at).with_context(|| at.display().to_string())?;
            set_time(&at, fs::metadata(&source)?.modified()?)?;
        }
    }
    for name in [ATTRIBUTES, DESCRIPTORS] {
        fs::copy(from.join(name), out.join(name))?;
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::journal::{tests::{key, record, Drive, AT, SOFTWARE}, CREATE_KEY, SET_VALUE};

    /// A build, and what the device had before and after a start that wrote `journal`.
    fn first_start(name: &str, journal: &[u8]) -> Result<(Drive, Result<Report>)> {
        let d = Drive(std::env::temp_dir().join(format!("w10m-provisioned-{name}-{}", std::process::id())));
        let _ = fs::remove_dir_all(d.path());
        let (c, pulled) = (d.path().join("base/c"), d.path().join("pulled"));
        fs::create_dir_all(c.join("Windows/System32/config"))?;
        fs::create_dir_all(pulled.join("Windows/System32/config"))?;
        fs::create_dir_all(pulled.join("Data/new"))?;
        fs::create_dir_all(pulled.join("t"))?;
        fs::write(c.join(SOFTWARE), regf::write(&key("SOFTWARE", vec![key("Microsoft", vec![])]), "SOFTWARE")?)?;
        fs::write(c.join("changes.txt"), "before")?;
        fs::write(c.join("goes.txt"), "goes")?;
        fs::write(d.path().join("base").join(ATTRIBUTES), "changes.txt\t0x2\n")?;
        fs::write(pulled.join("Windows/System32/config/POCKETNT.JOURNAL"), journal)?;
        fs::write(pulled.join("changes.txt"), "after it")?;
        fs::write(pulled.join("Data/new/a"), "new")?;
        fs::write(pulled.join("t/watch.exe"), "watch")?;
        let common = format!(
            "d\t0\t1\t0\t-\tWindows\nd\t0\t1\t0\t-\tWindows/System32\nd\t0\t1\t0\t-\tWindows/System32/config\nf\t{}\t1\t0\t-\t{SOFTWARE}\n",
            fs::metadata(c.join(SOFTWARE))?.len()
        );
        let before = format!("{common}f\t6\t1000000000\t2\t-\tchanges.txt\nf\t4\t1\t0\t-\tgoes.txt\n");
        let after = format!(
            "{common}f\t8\t2000000000\t2\t-\tchanges.txt\nd\t0\t1\t0\t-\tData\nd\t0\t1\t10\t0100\tData/new\nf\t3\t3000000000\t20\t0102\tData/new/a\n\
             f\t{}\t1\t0\t-\tWindows/System32/config/POCKETNT.JOURNAL\nd\t0\t1\t0\t-\tt\nf\t5\t1\t0\t-\tt/watch.exe\n",
            journal.len()
        );
        let r = make(&d.path().join("base"), &before, &after, &pulled, "kernel\tx\n", &d.path().join("out"));
        Ok((d, r))
    }

    fn text(s: &str) -> Vec<u8> {
        s.encode_utf16().chain([0]).flat_map(u16::to_le_bytes).collect()
    }

    #[test]
    fn the_licence_files_stay_as_they_were() {
        assert_eq!(left_out("Data/ProgramData/Microsoft/Windows/ClipSVC/Install/Apps/x_License.xml"), Some("licences"));
        assert_eq!(left_out("Data/ProgramData/Microsoft/Windows/ClipSVC/tokens.dat"), Some("licences"));
        assert_eq!(left_out("Data/ProgramData/Microsoft/Windows/AppRepository/StateRepository-Machine.srd"), None);
    }

    #[test]
    fn a_first_start_comes_back_on_the_same_drive() -> Result<()> {
        let (d, r) = first_start("same", &record(CREATE_KEY, 0, &format!("{AT}\\Microsoft\\Apps"), "", &[]))?;
        let r = r?;
        assert_eq!((r.files, r.directories, r.attributes, r.descriptors, r.removed), (3, 2, 1, 2, 1));
        let base = d.path().join("base");
        apply(&d.path().join("out"), &base)?;
        let c = base.join("c");
        assert_eq!(fs::read_to_string(c.join("changes.txt"))?, "after it");
        assert_eq!(fs::metadata(c.join("changes.txt"))?.modified()?, UNIX_EPOCH + Duration::from_secs(2));
        assert_eq!(fs::read_to_string(c.join("Data/new/a"))?, "new");
        assert!(!c.join("goes.txt").exists() && !c.join("t").exists() && !c.join("Windows/System32/config/POCKETNT.JOURNAL").exists());
        assert!(regf::read(&fs::read(c.join(SOFTWARE))?)?.find("Microsoft\\Apps").is_some());
        assert_eq!(fs::read_to_string(base.join(DESCRIPTORS))?, "Data\\new\t0100\nData\\new\\a\t0102\n");
        // The drive is another one now.
        assert!(apply(&d.path().join("out"), &base).is_err());
        Ok(())
    }

    #[test]
    fn nobody_accepts_the_terms_in_an_image() -> Result<()> {
        let oobe = format!("{AT}\\Microsoft\\Shell\\Oobe");
        let journal = [record(CREATE_KEY, 0, &format!("{AT}\\Microsoft\\Shell"), "", &[]), record(CREATE_KEY, 0, &oobe, "", &[]), record(SET_VALUE, 1, &oobe, "EulaAccepted", &text("1"))].concat();
        let (d, r) = first_start("terms", &journal)?;
        let said = format!("{:#}", r.unwrap_err());
        assert!(said.contains("EulaAccepted"), "{said}");
        assert!(!d.path().join("out").join(INPUTS).exists());
        Ok(())
    }
}
