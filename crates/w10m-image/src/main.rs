use anyhow::{ensure, Context, Result};
use clap::{Parser, Subcommand};
use std::{collections::BTreeMap, fs, path::{Path, PathBuf}};
use w10m_image::{accounts, build, dcm, fm::Features, journal, ours, own, package, packed, profile::Profile, provisioned, refs, regf, signed, value};

/// Builds drive C: with registry hives from the packages of Windows 10 Mobile 15254 ARM64.
#[derive(Parser)]
struct Args {
    #[command(subcommand)]
    command: Command,
}

#[derive(clap::Args)]
struct Input {
    /// Directory with one extracted cab per directory
    #[arg(long, default_value = "work/cabs")]
    cabs: PathBuf,
    /// Directory with the feature manifests (*FM.xml)
    #[arg(long, default_value = "work/features")]
    features: PathBuf,
    /// Profile (TOML)
    #[arg(long, default_value = "crates/w10m-image/profiles/full.toml")]
    profile: PathBuf,
}

#[derive(Subcommand)]
enum Command {
    /// Build a drive into a new directory: OUT/c, OUT/report.json, OUT/security.tsv, OUT/security.bin, OUT/attributes.tsv,
    /// OUT/absent.tsv, OUT/signed.tsv
    Build {
        #[command(flatten)]
        input: Input,
        #[arg(long)]
        out: PathBuf,
        /// What guest/provision.sh made: the contents of SAM and SECURITY
        #[arg(long, default_value = "crates/w10m-image/accounts.tsv")]
        accounts: PathBuf,
        /// Leave SAM and SECURITY empty, for guest/provision.sh
        #[arg(long)]
        without_accounts: bool,
        /// What provision/provision.sh made: the drive as it is after Windows has set itself up. Only for the profile
        /// it was made with
        #[arg(long)]
        provisioned: Option<PathBuf>,
        /// Delete OUT first if it is an earlier build
        #[arg(long)]
        replace: bool,
    },
    /// List what a profile takes and leaves out, with sizes, without building
    Plan {
        #[command(flatten)]
        input: Input,
    },
    /// Write what guest/provision.sh needs into a directory: accounts.in for provision.exe, and
    /// inputs.tsv, which becomes the head of accounts.tsv
    Accounts {
        #[command(flatten)]
        input: Input,
        #[arg(long)]
        out: PathBuf,
    },
    /// Decompress one manifest to standard output
    Manifest {
        /// servicing/wcp.dll, which has the base manifest
        wcp: PathBuf,
        file: PathBuf,
    },
    /// Print a hive, or the part below a key
    Dump {
        hive: PathBuf,
        key: Option<String>,
        /// Levels of subkeys to print
        #[arg(long, default_value_t = u32::MAX)]
        depth: u32,
        /// One line per value: path, name, type, data in hex, separated by tabs
        #[arg(long)]
        raw: bool,
    },
    /// Write what Windows changed in the registry, config/POCKETNT.JOURNAL, into the hives of a drive, and remove the
    /// journal. For a copy of a drive that was started and whose session has ended
    Settle {
        /// The drive (…/c)
        drive: PathBuf,
    },
    /// Turn what a first start changed on a drive into a directory for build --provisioned. For provision/provision.sh
    Provisioned {
        /// The build that was started (its OUT)
        #[arg(long)]
        base: PathBuf,
        /// Lists of the drive on the device before and after, by provision/host/drive.c
        #[arg(long)]
        before: PathBuf,
        #[arg(long)]
        after: PathBuf,
        /// The files that are new or changed
        #[arg(long)]
        pulled: PathBuf,
        /// Further lines for inputs.tsv
        #[arg(long)]
        tools: PathBuf,
        #[arg(long)]
        out: PathBuf,
    },
    /// Print the digest of a build, by which build --provisioned knows it again
    Digest {
        /// The build (its OUT)
        build: PathBuf,
    },
    /// Read all hives of a built drive and check their structure and the keys a kernel needs, and that no program
    /// refers to resources of a module that was left out, and that our own files are the builds that the profile names
    Verify {
        /// The drive (OUT/c)
        drive: PathBuf,
        /// Profile that names the files of this project that have to be on it
        #[arg(long, default_value = "crates/w10m-image/profiles/full.toml")]
        profile: PathBuf,
    },
}

fn main() -> Result<()> {
    rayon::ThreadPoolBuilder::new().num_threads(4).build_global()?;
    match Args::parse().command {
        Command::Build { input, out, accounts, without_accounts, provisioned, replace } => {
            if out.exists() {
                ensure!(replace, "{} exists already", out.display());
                ensure!(out.join("report.json").is_file(), "{} is not an earlier build", out.display());
            }
            // A build that fails leaves nothing that looks complete.
            let mut partial = out.clone().into_os_string();
            partial.push(".partial");
            let partial = PathBuf::from(partial);
            if partial.exists() {
                fs::remove_dir_all(&partial)?;
            }
            let profile = Profile::open(&input.profile)?;
            let packages = package::open_all(&input.cabs)?;
            let made = (!without_accounts).then(|| fs::read_to_string(&accounts).with_context(|| accounts.display().to_string()));
            let r = build::build(&profile, &packages, &Features::open(&input.features)?, made.transpose()?.as_deref(), &partial)?;
            if let Some(from) = &provisioned {
                provisioned::apply(from, &partial)?;
                println!("with the first start from {}", from.display());
            }
            // Who reads OUT meanwhile finds either drive, and the old one is deleted last.
            let old = partial.with_extension("old");
            if old.exists() {
                fs::remove_dir_all(&old)?;
            }
            if out.exists() {
                fs::rename(&out, &old)?;
            }
            fs::rename(&partial, &out)?;
            if old.exists() {
                fs::remove_dir_all(&old)?;
            }
            print_plan(&r);
            println!("\n{} files, {}, {} directories in manifests", r.files, mb(r.bytes), r.directories);
            println!("{} with other attributes than usual", r.attributes);
            println!("{:?}; {} files came twice", r.machines, r.same_file_again.len());
            r.aliases.iter().for_each(|a| println!("alias {a}"));
            for (name, h) in &r.hives {
                println!("{name:12} {:7} keys {:7} values {:>10}", h.keys, h.values, mb(h.bytes as u64));
            }
            println!("{} registry conflicts", r.registry.conflicts.len());
            r.single_files.iter().for_each(|f| println!("single file {f}"));
            r.ours.iter().for_each(|f| println!("ours {f}"));
            r.services.iter().for_each(|s| println!("{:3} services, {:3} dependencies, {:3} triggers: {}", s.changed.len(), s.dependencies, s.triggers.len(), s.reason));
            println!("{} groups, users {:?}", r.groups, r.accounts);
        }
        Command::Settle { drive } => {
            let r = journal::settle(&drive)?;
            println!("{} records, {} of them only for their session", r.records, r.of_a_session);
            r.hives.iter().for_each(|(h, n)| println!("{n:7} {h}"));
            println!("{} places that are not there:", r.without_a_place.len());
            r.without_a_place.iter().for_each(|(p, n)| println!("{n:7} {p}"));
        }
        Command::Provisioned { base, before, after, pulled, tools, out } => {
            let text = |p: &Path| fs::read_to_string(p).with_context(|| p.display().to_string());
            let r = provisioned::make(&base, &text(&before)?, &text(&after)?, &pulled, &text(&tools)?, &out)?;
            println!("{} files, {}, {} new directories, {} removed", r.files, mb(r.bytes), r.directories, r.removed);
            println!("{} with other attributes than usual, {} with a descriptor", r.attributes, r.descriptors);
            r.left_out.iter().for_each(|(why, n)| println!("{n:7} left out: {why}"));
            println!("{} registry records in {} hives", r.registry.records, r.registry.hives.len());
        }
        Command::Digest { build } => println!("{}", provisioned::digest(&build)?),
        Command::Plan { input } => {
            let profile = Profile::open(&input.profile)?;
            let packages = package::open_all(&input.cabs)?;
            let mut r = build::Report::new(&profile);
            build::choose(&profile, &packages, &Features::open(&input.features)?, &mut r);
            print_plan(&r);
        }
        Command::Accounts { input, out } => {
            let profile = Profile::open(&input.profile)?;
            let packages = package::open_all(&input.cabs)?;
            let mut r = build::Report::new(&profile);
            let chosen = build::choose(&profile, &packages, &Features::open(&input.features)?, &mut r);
            fs::create_dir_all(&out)?;
            fs::write(out.join("accounts.in"), accounts::list(&chosen)?)?;
            fs::write(out.join("inputs.tsv"), accounts::inputs(&chosen, &build::merged(&profile, &chosen, &mut r)?)?)?;
        }
        Command::Manifest { wcp, file } => {
            use std::io::Write;
            let data = fs::read(&file).with_context(|| file.display().to_string())?;
            std::io::stdout().write_all(&dcm::Decoder::from_wcp(&wcp)?.decode(&data)?)?;
        }
        Command::Dump { hive, key, depth, raw } => {
            let root = read_hive(&hive)?;
            let key = key.unwrap_or_default();
            let print = if raw { dump_raw } else { dump };
            print(root.find(&key).with_context(|| format!("no key {key}"))?, key.trim_matches('\\'), depth);
        }
        Command::Verify { drive, profile } => verify(&drive, &Profile::open(&profile)?)?,
    }
    Ok(())
}

fn mb(bytes: u64) -> String {
    format!("{:.1} MB", bytes as f64 / 1e6)
}

fn print_plan(r: &build::Report) {
    let sum = |l: &[build::PackageLine]| mb(l.iter().map(|p| p.bytes).sum());
    println!("{} packages taken, {}", r.packages.len(), sum(&r.packages));
    let mut by: BTreeMap<&str, (usize, u64)> = Default::default();
    for p in &r.packages {
        let e = by.entry(&p.why).or_default();
        *e = (e.0 + 1, e.1 + p.bytes);
    }
    by.iter().for_each(|(why, (n, b))| println!("  {n:4} {:>10}  {why}", mb(*b)));
    println!("{} packages left out, {}", r.not_selected.len(), sum(&r.not_selected));
    for p in &r.not_selected {
        println!("       {:>10}  {} [{}]: {}", mb(p.bytes), p.name, p.features.join(", "), p.why);
    }
    println!("rules that drop something");
    for d in &r.dropped {
        println!("  {:5} files {:>10} {:6} keys {:4} values  {}", d.files, mb(d.bytes), d.keys, d.values, d.reason);
    }
}

fn read_hive(path: &Path) -> Result<regf::Key> {
    regf::read(&fs::read(path).with_context(|| path.display().to_string())?).with_context(|| path.display().to_string())
}

fn text(v: &regf::Value) -> String {
    let units: Vec<u16> = v.data.chunks_exact(2).map(|c| u16::from_le_bytes([c[0], c[1]])).collect();
    match v.kind {
        value::SZ | value::EXPAND_SZ | value::LINK => {
            format!("{:?}", String::from_utf16_lossy(units.strip_suffix(&[0]).unwrap_or(&units)))
        }
        value::MULTI_SZ => {
            let list: Vec<_> = units.split(|c| *c == 0).filter(|s| !s.is_empty()).map(String::from_utf16_lossy).collect();
            format!("{list:?}")
        }
        value::DWORD if v.data.len() == 4 => format!("{:#x}", u32::from_le_bytes(v.data[..].try_into().unwrap())),
        value::QWORD if v.data.len() == 8 => format!("{:#x}", u64::from_le_bytes(v.data[..].try_into().unwrap())),
        _ => v.data.iter().map(|b| format!("{b:02x}")).collect(),
    }
}

fn below(path: &str, name: &str) -> String {
    if path.is_empty() { name.into() } else { format!("{path}\\{name}") }
}

fn dump_raw(k: &regf::Key, path: &str, depth: u32) {
    println!("{path}");
    for v in &k.values {
        println!("{path}\t{}\t{}\t{}", v.name, v.kind, v.data.iter().map(|b| format!("{b:02x}")).collect::<String>());
    }
    if depth > 0 {
        k.keys.iter().for_each(|c| dump_raw(c, &below(path, &c.name), depth - 1));
    }
}

fn dump(k: &regf::Key, path: &str, depth: u32) {
    println!("[{path}]{}", if k.class.is_empty() { String::new() } else { format!(" class {:?}", k.class) });
    for v in &k.values {
        let name = if v.name.is_empty() { "@" } else { &v.name };
        println!("  {name} ({}) = {}", kind_name(v.kind), text(v));
    }
    if depth > 0 {
        k.keys.iter().for_each(|c| dump(c, &below(path, &c.name), depth - 1));
    }
}

fn kind_name(kind: u32) -> String {
    let names = ["NONE", "SZ", "EXPAND_SZ", "BINARY", "DWORD", "DWORD_BE", "LINK", "MULTI_SZ"];
    names.get(kind as usize).map_or_else(|| if kind == value::QWORD { "QWORD".into() } else { format!("{kind:#x}") }, |s| s.to_string())
}

fn verify(drive: &Path, profile: &Profile) -> Result<()> {
    let config = build::host(drive, "Windows\\System32\\config");
    let mut hives = BTreeMap::new();
    for name in ["SYSTEM", "SOFTWARE", "SAM", "SECURITY", "DRIVERS", "DEFAULT"] {
        let root = read_hive(&config.join(name))?;
        let (keys, values) = root.count();
        println!("{name:12} {keys:7} keys {values:7} values");
        hives.insert(name, root);
    }
    let system = &hives["SYSTEM"];
    ensure!(system.find("CurrentControlSet").is_none(), "SYSTEM has a CurrentControlSet, which the kernel has to make");
    let current = system.find("Select").and_then(|k| k.value("Current")).context("no Select\\Current")?;
    ensure!(current.data == 1u32.to_le_bytes(), "Select\\Current is {}", text(current));
    let need = [
        ("SYSTEM", "ControlSet001\\Control\\Session Manager\\SubSystems", "Windows"),
        ("SYSTEM", "ControlSet001\\Control\\Session Manager\\KnownDLLs", "kernel32"),
        ("SYSTEM", "ControlSet001\\Control\\ComputerName\\ComputerName", "ComputerName"),
        ("SYSTEM", "ControlSet001\\Control\\Nls\\CodePage", "ACP"),
        ("SYSTEM", "ControlSet001\\Services\\RpcSs", "ImagePath"),
        ("SOFTWARE", "Microsoft\\Windows NT\\CurrentVersion", "CurrentBuildNumber"),
        ("SOFTWARE", "Microsoft\\Windows NT\\CurrentVersion\\ProfileList", "ProfilesDirectory"),
        ("SOFTWARE", "Microsoft\\Windows NT\\CurrentVersion\\Winlogon", "Shell"),
    ];
    for (hive, key, name) in need {
        match hives[hive].find(key).and_then(|k| k.value(name)) {
            Some(v) => println!("{hive}\\{key}: {name} = {}", text(v)),
            None => println!("{hive}\\{key}: {name} is MISSING"),
        }
    }
    let boot = read_hive(&build::host(drive, build::BCD))?;
    ensure!(boot.find("Description").and_then(|k| k.value("KeyName")).is_some(), "the boot configuration has no Description\\KeyName");
    println!("BCD          {:7} keys", boot.count().0);
    verify_compositor(&build::host(drive, "Windows\\System32\\win32kbase.sys"))?;
    verify_triggers(system)?;
    verify_accounts(drive, &hives)?;
    signed::verify(drive)?;
    packed::verify(drive)?;
    ours::verify(drive, profile)?;
    refs::verify(drive)?;
    own::verify(drive)?;
    println!("{}", ours::with_consent(drive, &hives["SOFTWARE"], &hives["SYSTEM"])?);
    Ok(())
}

/// The first-run setup asks for AntiTheftSvc by its RPC interface, waits for it, and nothing else starts it: without
/// this trigger the screen stays black.
fn verify_triggers(system: &regf::Key) -> Result<()> {
    const RPC_INTERFACE: [u8; 4] = 6u32.to_le_bytes(); // SERVICE_TRIGGER_TYPE_NETWORK_ENDPOINT
    let services = system.find("ControlSet001\\Services").context("no Services")?;
    let started_by = |s: &regf::Key| -> usize {
        let triggers = s.find("TriggerInfo").map_or(&[][..], |t| &t.keys);
        triggers.iter().filter(|t| t.value("Type").is_some_and(|v| v.data == RPC_INTERFACE)).count()
    };
    let needed = services.find("AntiTheftSvc").context("no service AntiTheftSvc")?;
    ensure!(started_by(needed) > 0, "AntiTheftSvc has no trigger for its RPC interface: the first-run setup would wait for ever");
    let n = services.keys.iter().filter(|s| started_by(s) > 0).count();
    println!("triggers     {n} services start when a program asks for their RPC interface, AntiTheftSvc among them");
    Ok(())
}

/// The kernel maps this driver for DirectComposition and calls into it by address, so it has to be this very build.
fn verify_compositor(path: &Path) -> Result<()> {
    const STAMP: u32 = 0xE71B_774D;
    let file = fs::read(path).with_context(|| format!("{}: the kernel needs it for DirectComposition", path.display()))?;
    let word = |at: usize| file.get(at..at + 4).map(|b| u32::from_le_bytes(b.try_into().unwrap()));
    let pe = word(0x3C).filter(|&at| word(at as usize) == Some(0x4550)).with_context(|| format!("{}: no PE file", path.display()))?;
    let stamp = word(pe as usize + 8).unwrap_or(0);
    ensure!(stamp == STAMP, "{}: time stamp {stamp:#x}, the kernel knows {STAMP:#x}", path.display());
    println!("win32kbase   {:7} bytes, time stamp {stamp:#x}", file.len());
    Ok(())
}

/// Makes the text that says where something was found.
type Place<'a> = &'a dyn Fn() -> String;

/// Every account that a descriptor or a value names has to be in SAM under that RID.
fn verify_accounts(drive: &Path, hives: &BTreeMap<&str, regf::Key>) -> Result<()> {
    let all = accounts::read(&hives["SAM"]);
    if all.is_empty() {
        println!("SAM has no accounts");
        return Ok(());
    }
    let names: BTreeMap<u32, &str> = all.iter().map(|(name, rid, _)| (*rid, name.as_str())).collect();
    ensure!(names.len() == all.len(), "two accounts with one RID");
    let control = hives["SYSTEM"].find("ControlSet001\\Control\\Lsa").context("no Control\\Lsa")?;
    for part in ["JD", "Skew1", "GBG", "Data"] {
        let class = control.find(part).map_or("", |k| &k.class);
        ensure!(class.len() == 8 && u32::from_str_radix(class, 16).is_ok(), "boot key: {part} is {class:?}");
    }
    let domain = control.find("OfflineLSA\\DBOptions").and_then(|k| k.value("LocalAccountDomainSid")).context("no domain")?;
    let finder = accounts::Finder::new(text(domain).trim_matches('"'))?;

    let mut used = BTreeMap::<u32, (usize, String)>::new();
    let mut look = |data: &[u8], path: Place| {
        finder.find(data, |rid| used.entry(rid).or_insert_with(|| (0, path())).0 += 1);
    };
    fn walk(k: &regf::Key, path: &str, look: &mut dyn FnMut(&[u8], Place)) {
        look(&k.security, &|| path.into());
        for v in &k.values {
            look(&v.data, &|| format!("{path}: {}", v.name));
        }
        k.keys.iter().for_each(|c| walk(c, &below(path, &c.name), look));
    }
    for (name, root) in hives.iter().filter(|(n, _)| !["SAM", "SECURITY"].contains(n)) {
        walk(root, name, &mut look);
    }
    let files = drive.with_file_name(build::SECURITY);
    for line in fs::read_to_string(&files).with_context(|| files.display().to_string())?.lines() {
        look(line.as_bytes(), &|| line.split('\t').next().unwrap().into());
    }
    let users: Vec<_> = all.iter().filter(|a| a.2).map(|a| format!("{} {}", a.0, a.1)).collect();
    println!("accounts     {} groups, users {}", all.len() - users.len(), users.join(", "));
    println!("ACLs, values {} accounts named, {} times", used.len(), used.values().map(|u| u.0).sum::<usize>());
    let unknown = used.iter().filter(|(rid, _)| !names.contains_key(rid));
    let unknown: Vec<_> = unknown.map(|(rid, (n, path))| format!("{rid}: {n} times, first in {path}")).collect();
    ensure!(unknown.is_empty(), "RIDs that are no account:\n{}", unknown.join("\n"));
    Ok(())
}
