//! One extracted cab: update.mum, update.cat, manifests and files.

use crate::{catalog::Catalog, dcm::Decoder, manifest::{self, Manifest}};
use anyhow::{ensure, Context, Result};
use rayon::prelude::*;
use roxmltree::Document;
use sha2::{Digest, Sha256};
use std::{collections::HashMap, fs, path::{Path, PathBuf}};

#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash, PartialOrd, Ord)]
pub enum Arch {
    Arm64,
    /// "arm64.arm": the ARM32 side of the ARM64 image.
    Guest,
}

#[derive(Debug)]
pub struct Package {
    pub name: String,
    pub arch: Arch,
    pub partition: String,
    pub dir: PathBuf,
    pub files: Vec<File>,
    pub manifests: Vec<Manifest>,
    /// Bytes of `files`.
    pub size: u64,
}

#[derive(Debug)]
pub struct File {
    /// With macros.
    pub target: String,
    pub source: PathBuf,
    pub size: u64,
    pub sha256: [u8; 32],
    pub sddl: Option<String>,
    /// FILE_ATTRIBUTE_*
    pub attributes: u32,
}

fn hex(s: &str) -> Result<[u8; 32]> {
    ensure!(s.len() == 64 && s.is_ascii(), "hash {s}");
    let mut out = [0; 32];
    for (i, b) in out.iter_mut().enumerate() {
        *b = u8::from_str_radix(&s[2 * i..2 * i + 2], 16)?;
    }
    Ok(out)
}

impl Package {
    /// Reads and checks the package's description. update.mum and every manifest must be in the
    /// catalog, and both must agree on the files. The files themselves are checked when copied.
    pub fn open(dir: &Path, decoder: &Decoder) -> Result<Self> {
        let mum = fs::read(dir.join("update.mum"))?;
        let catalog = Catalog::new(&fs::read(dir.join("update.cat"))?);
        ensure!(catalog.contains(&Sha256::digest(&mum).into()), "update.mum is not in update.cat");
        let mum = String::from_utf8(mum)?;
        let doc = Document::parse(mum.trim_start_matches('\u{feff}'))?;
        let root = doc.root_element();
        let find = |name: &str| root.children().find(|n| n.tag_name().name() == name);
        let id = find("assemblyIdentity").context("no assemblyIdentity")?;
        let package = find("package").context("no package")?;
        let arch = match id.attribute("processorArchitecture") {
            Some("arm64") => Arch::Arm64,
            Some("arm64.arm") => Arch::Guest,
            a => anyhow::bail!("architecture {a:?}"),
        };

        let (mut manifests, mut listed) = (Vec::new(), HashMap::new());
        for f in root.descendants().filter(|n| n.tag_name().name() == "file") {
            let cab = f.attribute("cabpath").context("file without cabpath")?;
            if cab.eq_ignore_ascii_case("update.mum") || cab.eq_ignore_ascii_case("update.cat") {
                continue;
            }
            let source = dir.join(cab.replace('\\', "/"));
            if cab.ends_with(".manifest") {
                let xml = decoder.decode(&fs::read(&source)?).with_context(|| cab.to_string())?;
                ensure!(catalog.contains(&Sha256::digest(&xml).into()), "{cab} is not in update.cat");
                let manifest = manifest::parse(std::str::from_utf8(&xml)?).with_context(|| cab.to_string())?;
                manifests.push((cab.trim_end_matches(".manifest"), manifest));
            } else {
                let hash = hex(f.attribute("hash").context("file without hash")?)?;
                let size = f.attribute("size").context("file without size")?.parse()?;
                let target = f.attribute("name").context("file without name")?;
                ensure!(listed.insert(cab.to_lowercase(), (target, source, size, hash)).is_none(), "{cab} twice");
            }
        }
        let mut files = Vec::new();
        for (dir, f) in manifests.iter().flat_map(|(dir, m)| m.files.iter().map(move |f| (dir, f))) {
            let (target, source, size, sha256) = listed
                .remove(&format!("{dir}\\{}", f.source).to_lowercase())
                .with_context(|| format!("{} is not in update.mum", f.source))?;
            ensure!(target.eq_ignore_ascii_case(&f.target), "{} in the manifest, {target} in update.mum", f.target);
            ensure!(sha256 == f.sha256, "{}: hashes of manifest and update.mum differ", f.target);
            files.push(File { target: f.target.clone(), source, size, sha256, sddl: f.sddl.clone(), attributes: f.attributes });
        }
        ensure!(listed.is_empty(), "files in update.mum but in no manifest: {:?}", listed.keys());
        Ok(Self {
            name: id.attribute("name").context("no name")?.into(),
            arch,
            partition: package.attribute("targetPartition").context("no targetPartition")?.into(),
            dir: dir.into(),
            size: files.iter().map(|f| f.size).sum(),
            files,
            manifests: manifests.into_iter().map(|m| m.1).collect(),
        })
    }
}

/// All packages below `cabs`, sorted by name. The base manifest comes from the wcp.dll among them.
pub fn open_all(cabs: &Path) -> Result<Vec<Package>> {
    let decoder = Decoder::from_wcp(&find_wcp(cabs)?)?;
    let mut dirs: Vec<PathBuf> = fs::read_dir(cabs)
        .with_context(|| cabs.display().to_string())?
        .map(|e| Ok(e?.path()))
        .collect::<Result<_>>()?;
    dirs.retain(|d| d.join("update.mum").is_file());
    dirs.sort();
    dirs.par_iter()
        .map(|d| Package::open(d, &decoder).with_context(|| d.display().to_string()))
        .collect()
}

fn find_wcp(cabs: &Path) -> Result<PathBuf> {
    let main = cabs.join("microsoft.mobilecore.prod.mainos");
    for e in fs::read_dir(&main).with_context(|| main.display().to_string())? {
        let dll = e?.path().join("Windows/servicing/wcp.dll");
        if dll.is_file() {
            return Ok(dll);
        }
    }
    anyhow::bail!("no Windows/servicing/wcp.dll in {}", main.display())
}
