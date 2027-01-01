//! References to resources of other modules, `res://NAME!RESOURCE`. A module that a rule leaves out is missed
//! only when the shell loads such a resource, so an image is checked for them.

use crate::{pe, profile::Profile};
use anyhow::{ensure, Context, Result};
use rayon::prelude::*;
use std::{
    collections::{BTreeMap, BTreeSet, HashSet},
    fs,
    path::{Path, PathBuf},
};

/// Beside the drive: the modules that packages have and the image does not, and why that is right, if a rule
/// of the profile says so.
pub const ABSENT: &str = "absent.tsv";

const EXTENSIONS: [&str; 3] = [".dll", ".exe", ".mui"];

fn file_name(path: &str) -> String {
    path.rsplit('\\').next().unwrap_or(path).to_lowercase()
}

/// The text of absent.tsv. `packed` are the paths in all packages, `placed` those in the image.
pub fn absent<'a>(profile: &Profile, packed: impl Iterator<Item = &'a str>, placed: impl Iterator<Item = &'a str>) -> Result<String> {
    let placed: HashSet<String> = placed.map(file_name).collect();
    let names: BTreeSet<String> = packed.map(file_name).filter(|n| EXTENSIONS.iter().any(|e| n.ends_with(e)) && !placed.contains(n)).collect();
    let mut accepted = BTreeMap::new();
    for rule in &profile.absent {
        for m in &rule.modules {
            ensure!(names.contains(&m.to_lowercase()), "{m} is in the image, or in no package: it needs no rule");
            accepted.insert(m.to_lowercase(), rule.reason.as_str());
        }
    }
    Ok(names.iter().map(|n| format!("{n}\t{}\n", accepted.get(n).unwrap_or(&""))).collect())
}

/// The modules that `res://` references in a file name, in ASCII or UTF-16, in lower case.
pub fn referenced(file: &[u8]) -> BTreeSet<String> {
    let mut found = BTreeSet::new();
    for step in [1, 2] {
        let prefix: Vec<u8> = b"res://".iter().flat_map(|c| [*c, 0].into_iter().take(step)).collect();
        let mut at = 0;
        while let Some(n) = file[at..].windows(prefix.len()).position(|w| w.eq_ignore_ascii_case(&prefix)) {
            at += n + prefix.len();
            let mut name = String::new();
            let end = file[at..].chunks_exact(step).find_map(|c| {
                let ok = c[step - 1] == 0 || step == 1;
                match c[0] {
                    b if ok && (b.is_ascii_alphanumeric() || b"._-".contains(&b)) => name.push(b.to_ascii_lowercase() as char),
                    b => return Some(ok && b"!/".contains(&b)),
                }
                None
            });
            if end == Some(true) && !name.is_empty() {
                found.insert(name);
            }
        }
    }
    found
}

pub fn files(dir: &Path, out: &mut Vec<PathBuf>) -> Result<()> {
    for e in fs::read_dir(dir)? {
        let e = e?;
        if e.file_type()?.is_dir() {
            files(&e.path(), out)?;
        } else {
            out.push(e.path());
        }
    }
    Ok(())
}

/// Fails if a program in the image refers to a module that was left out of it without a rule that says so.
pub fn verify(drive: &Path) -> Result<()> {
    let list = drive.with_file_name(ABSENT);
    let list = fs::read_to_string(&list).with_context(|| list.display().to_string())?;
    let absent: BTreeMap<&str, &str> = list.lines().filter_map(|l| l.split_once('\t')).collect();
    let mut all = Vec::new();
    files(drive, &mut all)?;
    let present: HashSet<String> = all.iter().filter_map(|p| Some(p.file_name()?.to_str()?.to_lowercase())).collect();
    let by_file = all
        .par_iter()
        .map(|p| {
            let data = fs::read(p)?;
            Ok((p, if pe::machine(&data).is_some() { referenced(&data) } else { Default::default() }))
        })
        .collect::<Result<Vec<_>>>()?;
    let mut users: BTreeMap<&str, Vec<String>> = BTreeMap::new();
    for (path, names) in &by_file {
        for n in names {
            users.entry(n).or_default().push(path.strip_prefix(drive)?.display().to_string());
        }
    }
    let (mut left_out, mut accepted, mut unknown) = (Vec::new(), Vec::new(), Vec::new());
    for (name, by) in &users {
        // LoadLibrary adds .dll to a name without an extension; the name can also be that of the program itself.
        let whole = [name.to_string(), format!("{name}.dll"), format!("{name}.exe")];
        if whole.iter().any(|n| present.contains(n)) {
            continue;
        }
        match whole.iter().find_map(|n| absent.get_key_value(n.as_str())) {
            Some((n, &"")) => left_out.push(format!("{n}, which {} names", by.join(", "))),
            Some((n, _)) => accepted.push(*n),
            None => unknown.push(*name),
        }
    }
    ensure!(left_out.is_empty(), "the packages have these modules, a program needs their resources, and the image lacks them:\n{}", left_out.join("\n"));
    println!(
        "res://       {} modules named; left out on purpose: {}; in no package: {}",
        users.len(),
        if accepted.is_empty() { "none".into() } else { accepted.join(", ") },
        if unknown.is_empty() { "none".into() } else { unknown.join(", ") }
    );
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn names() {
        let mut b = b"xxres://HwrPanel!WritingPanel.uix\0res://%s!x\0res://a.dll/1\0res://".to_vec();
        b.push(0);
        for c in "Res://Shell_Chrome!a".encode_utf16().chain("res://open".encode_utf16()) {
            b.extend(c.to_le_bytes());
        }
        assert_eq!(referenced(&b).into_iter().collect::<Vec<_>>(), ["a.dll", "hwrpanel", "shell_chrome"]);
    }

    #[test]
    fn left_out() {
        let mut p: Profile = toml::from_str("description = ''\n[[absent]]\nmodules = ['B.dll']\nreason = 'why'").unwrap();
        let packed = ["Windows\\a.dll", "Windows\\B.DLL", "x\\c.dll", "x\\d.txt"];
        assert_eq!(absent(&p, packed.into_iter(), ["x\\A.dll"].into_iter()).unwrap(), "b.dll\twhy\nc.dll\t\n");
        p.absent[0].modules = vec!["a.dll".into()];
        assert!(absent(&p, packed.into_iter(), ["x\\A.dll"].into_iter()).is_err());
    }
}
