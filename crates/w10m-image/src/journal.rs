//! What Windows has changed in the registry, back into the hives.
//!
//! The kernel never writes to a hive: the changes are a list of operations, config/POCKETNT.JOURNAL, that it does again
//! at each start (kernel/src/registry.cpp). An image that was started once has a long one, and it belongs to the very
//! files of that drive, known by size and time. Here the same operations are done on the hives themselves, those that
//! programs loaded among them, by the kernel's rules; no value is made up.

use crate::regf::{self, Key, Value};
use anyhow::{bail, ensure, Context, Result};
use serde::Serialize;
use std::{collections::{BTreeMap, HashMap}, fs, path::{Path, PathBuf}, sync::Arc};

pub const JOURNAL: &str = "Windows/System32/config/POCKETNT.JOURNAL";
/// The hives that the kernel mounts itself.
const HIVES: [(&str, &str); 7] = [
    ("Windows/System32/config/SYSTEM", "\\REGISTRY\\MACHINE\\SYSTEM"),
    ("Windows/System32/config/SOFTWARE", "\\REGISTRY\\MACHINE\\SOFTWARE"),
    ("Windows/System32/config/SAM", "\\REGISTRY\\MACHINE\\SAM"),
    ("Windows/System32/config/SECURITY", "\\REGISTRY\\MACHINE\\SECURITY"),
    ("Windows/System32/config/DRIVERS", "\\REGISTRY\\MACHINE\\DRIVERS"),
    ("Windows/System32/config/DEFAULT", "\\REGISTRY\\USER\\.DEFAULT"),
    ("EFIESP/efi/Microsoft/Boot/BCD", "\\REGISTRY\\MACHINE\\BCD00000000"),
];

pub(crate) const CREATE_KEY: u32 = 1;
const DELETE_KEY: u32 = 2;
pub(crate) const SET_VALUE: u32 = 3;
const DELETE_VALUE: u32 = 4;
const RENAME_KEY: u32 = 5;
const COMPACTED: u32 = 6;
const LOAD_HIVE: u32 = 7;
const UNLOAD_HIVE: u32 = 8;
const SET_SECURITY: u32 = 9;
const TOGETHER: u32 = 10;
/// Counts only in the session it is from.
const VOLATILE: u32 = 0x100;
const OPTION_CREATE_LINK: u32 = 2;

struct Record<'a> {
    op: u32,
    kind: u32,
    key: String,
    name: String,
    data: &'a [u8],
}

/// Half a record at the end is of a process that was killed while it wrote.
fn records(mut rest: &[u8]) -> Vec<Record<'_>> {
    fn number(b: &[u8], at: &mut usize) -> Option<u32> {
        let n = u32::from_le_bytes(b.get(*at..*at + 4)?.try_into().unwrap());
        *at += 4;
        Some(n)
    }
    fn field<'a>(b: &'a [u8], at: &mut usize) -> Option<&'a [u8]> {
        let n = number(b, at)? as usize;
        let f = b.get(*at..at.checked_add(n)?)?;
        *at += n;
        Some(f)
    }
    fn one<'a>(b: &'a [u8], at: &mut usize) -> Option<Record<'a>> {
        let (op, kind) = (number(b, at)?, number(b, at)?);
        let text = |f: &[u8]| String::from_utf16_lossy(&f.chunks_exact(2).map(|c| u16::from_le_bytes([c[0], c[1]])).collect::<Vec<_>>());
        let (key, name, data) = (text(field(b, at)?), text(field(b, at)?), field(b, at)?);
        // The session died in the middle of what counts only together.
        (op != TOGETHER || b.len() - *at >= kind as usize).then_some(Record { op, kind, key, name, data })
    }
    let mut all = Vec::new();
    loop {
        let mut at = 0;
        let Some(r) = one(rest, &mut at) else { return all };
        all.push(r);
        rest = &rest[at..];
    }
}

struct Hive {
    file: PathBuf,
    root: Key,
    /// Which file it was, when a program loaded it.
    mark: u32,
    records: usize,
}

#[derive(Default, Debug, Serialize)]
pub struct Report {
    pub records: usize,
    pub of_a_session: usize,
    /// Hives that were written, with the number of records for each.
    pub hives: BTreeMap<String, usize>,
    /// Records about keys or files that are not there, by operation and key.
    pub without_a_place: BTreeMap<String, usize>,
}

fn upper(s: &str) -> String {
    String::from_utf16_lossy(&regf::sort_key(s))
}

fn position(keys: &[Key], name: &str) -> std::result::Result<usize, usize> {
    let want = regf::sort_key(name);
    keys.binary_search_by(|k| regf::sort_key(&k.name).cmp(&want))
}

fn walk<'a>(mut k: &'a mut Key, path: &str) -> Option<&'a mut Key> {
    for part in path.split('\\').filter(|p| !p.is_empty()) {
        let i = position(&k.keys, part).ok()?;
        k = &mut k.keys[i];
    }
    Some(k)
}

/// The path of a file on the drive as the host has it: Windows does not mind the case of names, nor do we.
fn on_drive(c: &Path, file: &str) -> Option<PathBuf> {
    let low = file.to_lowercase();
    let rest = low.strip_prefix("\\??\\").unwrap_or(&low);
    let rest = rest.strip_prefix("\\systemroot\\").map(|p| format!("c:\\windows\\{p}")).unwrap_or(rest.into());
    let mut at = c.to_path_buf();
    for part in rest.strip_prefix("c:\\")?.split('\\').filter(|p| !p.is_empty()) {
        at = fs::read_dir(&at).ok()?.flatten().find(|e| e.file_name().to_string_lossy().to_lowercase() == part)?.path();
    }
    Some(at)
}

/// `c` is a copy of a drive whose session has ended.
pub fn settle(c: &Path) -> Result<Report> {
    let path = c.join(JOURNAL);
    let bytes = fs::read(&path).with_context(|| path.display().to_string())?;
    let all = records(&bytes);
    let mut report = Report { records: all.len(), ..Default::default() };
    let mut hives: Vec<Hive> = Vec::new();
    let mut mounts: HashMap<String, usize> = HashMap::new();
    let open = |file: PathBuf, mark: u32| -> Result<Hive> {
        let root = regf::read(&fs::read(&file)?).with_context(|| file.display().to_string())?;
        Ok(Hive { file, root, mark, records: 0 })
    };
    for (file, at) in HIVES {
        let file = c.join(file);
        if file.is_file() {
            mounts.insert(at.into(), hives.len());
            hives.push(open(file, 0)?);
        }
    }
    for r in &all {
        if r.op & VOLATILE != 0 {
            report.of_a_session += 1;
            continue;
        }
        let at = upper(&r.key);
        let mut lost = |what: &str, whom: &str| *report.without_a_place.entry(format!("{what} {whom}")).or_default() += 1;
        match r.op {
            COMPACTED | TOGETHER => continue,
            LOAD_HIVE => {
                let Some(file) = on_drive(c, &r.name).filter(|f| f.is_file()) else {
                    lost("load", &r.name);
                    mounts.remove(&at);
                    continue;
                };
                let i = match hives.iter().position(|h| h.file == file) {
                    // Another file of the same name since: what was said about the one before counts no more.
                    Some(i) if hives[i].mark != r.kind => {
                        hives[i] = open(file, r.kind)?;
                        i
                    }
                    Some(i) => i,
                    None => {
                        hives.push(open(file, r.kind)?);
                        hives.len() - 1
                    }
                };
                mounts.insert(at, i);
                continue;
            }
            UNLOAD_HIVE => {
                mounts.remove(&at);
                continue;
            }
            _ => {}
        }
        // The hive it is in, and the path below its root. upcase() keeps the number of characters, not that of bytes.
        let Some((above, i)) = std::iter::successors(Some(&at[..]), |k| k.rfind('\\').map(|n| &k[..n])).find_map(|k| Some((k.chars().count(), *mounts.get(k)?))) else {
            lost("no hive for", &r.key);
            continue;
        };
        let below: String = r.key.chars().skip(above).collect();
        let below = below.trim_start_matches('\\');
        let (parent, last) = below.rsplit_once('\\').unwrap_or(("", below));
        let root = &mut hives[i].root;
        let want = upper(&r.name);
        let done = match r.op {
            CREATE_KEY if below.is_empty() => Some(()),
            CREATE_KEY => walk(root, parent).map(|p| {
                if let Err(place) = position(&p.keys, last) {
                    let security: Arc<[u8]> = if r.data.is_empty() { p.security.clone() } else { r.data.into() };
                    p.keys.insert(place, Key { name: last.into(), class: r.name.clone(), keys: vec![], values: vec![], link: r.kind & OPTION_CREATE_LINK != 0, security });
                }
            }),
            DELETE_KEY => walk(root, parent).and_then(|p| position(&p.keys, last).ok().map(|n| drop(p.keys.remove(n)))),
            SET_VALUE => walk(root, below).map(|k| match k.values.iter_mut().find(|v| upper(&v.name) == want) {
                Some(v) => (v.kind, v.data) = (r.kind, r.data.into()),
                None => k.values.push(Value { name: r.name.clone(), kind: r.kind, data: r.data.into() }),
            }),
            DELETE_VALUE => walk(root, below).map(|k| k.values.retain(|v| upper(&v.name) != want)),
            RENAME_KEY => walk(root, parent).and_then(|p| {
                let mut k = p.keys.remove(position(&p.keys, last).ok()?);
                k.name = r.name.clone();
                let place = position(&p.keys, &k.name).unwrap_or_else(|e| e);
                p.keys.insert(place, k);
                Some(())
            }),
            SET_SECURITY => walk(root, below).map(|k| k.security = r.data.into()),
            other => bail!("operation {other} in the journal is not known here"),
        };
        match done {
            Some(()) => hives[i].records += 1,
            None => lost(match r.op { CREATE_KEY => "create", DELETE_KEY => "delete", SET_VALUE => "set in", DELETE_VALUE => "delete value in", RENAME_KEY => "rename", _ => "security of" }, &r.key),
        }
    }
    for h in hives.iter().filter(|h| h.records > 0) {
        let name = h.file.file_name().unwrap().to_string_lossy();
        let new = regf::write(&h.root, &name)?;
        ensure!(regf::read(&new)? == h.root, "{}: what was written reads differently", h.file.display());
        fs::write(&h.file, new)?;
        report.hives.insert(h.file.strip_prefix(c)?.to_string_lossy().into(), h.records);
    }
    fs::remove_file(&path)?;
    Ok(report)
}

#[cfg(test)]
pub(crate) mod tests {
    use super::*;
    use std::sync::atomic::{AtomicUsize, Ordering::Relaxed};

    pub(crate) struct Drive(pub(crate) PathBuf);
    impl Drive {
        pub(crate) fn path(&self) -> &Path {
            &self.0
        }
    }
    impl Drop for Drive {
        fn drop(&mut self) {
            let _ = fs::remove_dir_all(&self.0);
        }
    }

    pub(crate) const SOFTWARE: &str = "Windows/System32/config/SOFTWARE";
    pub(crate) const AT: &str = "\\REGISTRY\\MACHINE\\SOFTWARE";

    pub(crate) fn record(op: u32, kind: u32, key: &str, name: &str, data: &[u8]) -> Vec<u8> {
        let wide = |s: &str| s.encode_utf16().flat_map(u16::to_le_bytes).collect::<Vec<u8>>();
        let mut b = [op.to_le_bytes(), kind.to_le_bytes()].concat();
        for f in [wide(key), wide(name), data.to_vec()] {
            b.extend((f.len() as u32).to_le_bytes());
            b.extend(f);
        }
        b
    }

    pub(crate) fn key(name: &str, keys: Vec<Key>) -> Key {
        Key { name: name.into(), class: String::new(), keys, values: vec![], link: false, security: Arc::from(&b"\x01\0\0\x80of the parent...."[..]) }
    }

    /// A drive with a small SOFTWARE and a hive that a program loads, after these records.
    fn drive(journal: &[Vec<u8>]) -> (Drive, Result<Report>) {
        static COUNT: AtomicUsize = AtomicUsize::new(0);
        let d = Drive(std::env::temp_dir().join(format!("w10m-journal-{}-{}", std::process::id(), COUNT.fetch_add(1, Relaxed))));
        for (file, keys) in [(SOFTWARE, vec![key("Here", vec![key("Below", vec![])]), key("Old", vec![])]), ("Data/Own.dat", vec![])] {
            let file = d.path().join(file);
            fs::create_dir_all(file.parent().unwrap()).unwrap();
            fs::write(file, regf::write(&key("ROOT", keys), "X").unwrap()).unwrap();
        }
        fs::write(d.path().join(JOURNAL), journal.concat()).unwrap();
        let r = settle(d.path());
        (d, r)
    }

    fn hive(d: &Drive, file: &str) -> Key {
        regf::read(&fs::read(d.path().join(file)).unwrap()).unwrap()
    }

    #[test]
    fn operations() {
        let (d, r) = drive(&[
            record(CREATE_KEY, 0, &format!("{AT}\\here\\New"), "class", b""),
            record(CREATE_KEY, OPTION_CREATE_LINK, &format!("{AT}\\Link"), "", b"\x01\0\0\x80its own........."),
            record(SET_VALUE, 4, &format!("{AT}\\Here\\new"), "v", b"\x01\0\0\0"),
            record(SET_VALUE, 1, &format!("{AT}\\Here\\new"), "V", b"a\0\0\0"),
            record(SET_VALUE, 4, &format!("{AT}\\Here"), "gone", b"\0\0\0\0"),
            record(DELETE_VALUE, 0, &format!("{AT}\\Here"), "GONE", b""),
            record(DELETE_KEY, 0, &format!("{AT}\\Here\\Below"), "", b""),
            record(RENAME_KEY, 0, &format!("{AT}\\Old"), "Aged", b""),
            record(SET_SECURITY, 0, AT, "", b"\x01\0\0\x80of the root....."),
        ]);
        assert_eq!(r.unwrap().hives, BTreeMap::from([(SOFTWARE.into(), 9)]));
        let root = hive(&d, SOFTWARE);
        assert_eq!(root.keys.iter().map(|k| &k.name[..]).collect::<Vec<_>>(), ["Aged", "Here", "Link"]);
        assert!(root.security.ends_with(b"of the root....."));
        assert!(root.keys[2].link && root.keys[2].security.ends_with(b"its own........."));
        let here = &root.keys[1];
        assert!(here.values.is_empty() && here.keys.len() == 1);
        let new = &here.keys[0];
        assert_eq!((&new.name[..], &new.class[..], new.security == here.security), ("New", "class", true));
        assert_eq!(new.values, [Value { name: "v".into(), kind: 1, data: b"a\0\0\0".to_vec() }]);
        assert!(!d.path().join(JOURNAL).exists());
    }

    #[test]
    fn what_ends_with_the_session_is_left_out() {
        let mut half = record(SET_VALUE, 4, &format!("{AT}\\Here"), "half", b"\0\0\0\0");
        half.pop();
        let (d, r) = drive(&[record(CREATE_KEY | VOLATILE, 0, &format!("{AT}\\Gone"), "", b""), record(SET_VALUE, 4, &format!("{AT}\\Here"), "stays", b"\0\0\0\0"), half]);
        let r = r.unwrap();
        assert_eq!((r.records, r.of_a_session), (2, 1));
        let root = hive(&d, SOFTWARE);
        assert_eq!(root.keys.len(), 2);
        assert_eq!(root.keys[0].values.iter().map(|v| &v.name[..]).collect::<Vec<_>>(), ["stays"]);
    }

    /// What belongs together counts only when all of it was written.
    #[test]
    fn half_a_transaction_does_not_count() {
        let parts = [record(CREATE_KEY, 0, &format!("{AT}\\One"), "", b""), record(CREATE_KEY, 0, &format!("{AT}\\Two"), "", b"")].concat();
        let head = record(TOGETHER, parts.len() as u32, "", "", b"");
        let (d, r) = drive(&[head.clone(), parts[..parts.len() - 1].to_vec()]);
        assert_eq!(r.unwrap().records, 0);
        assert_eq!(hive(&d, SOFTWARE).keys.len(), 2);
        let (d, r) = drive(&[head, parts]);
        r.unwrap();
        assert_eq!(hive(&d, SOFTWARE).keys.len(), 4);
    }

    #[test]
    fn hives_of_programs() {
        let own = "\\REGISTRY\\A\\{1}";
        let (d, r) = drive(&[
            record(LOAD_HIVE, 7, own, "\\??\\C:\\data\\own.DAT", b""),
            record(CREATE_KEY, 0, &format!("{own}\\App"), "", b""),
            record(UNLOAD_HIVE, 0, own, "", b""),
            record(CREATE_KEY, 0, &format!("{own}\\Late"), "", b""),
            record(LOAD_HIVE, 7, "\\REGISTRY\\A\\{2}", "\\??\\C:\\Data\\Missing.dat", b""),
            record(LOAD_HIVE, 7, "\\REGISTRY\\A\\{3}", "\\??\\C:\\Data\\Own.dat", b""),
            record(CREATE_KEY, 0, "\\REGISTRY\\A\\{3}\\Again", "", b""),
        ]);
        let r = r.unwrap();
        assert_eq!(r.hives, BTreeMap::from([("Data/Own.dat".into(), 2)]));
        assert_eq!(r.without_a_place.len(), 2);
        assert_eq!(hive(&d, "Data/Own.dat").keys.iter().map(|k| &k.name[..]).collect::<Vec<_>>(), ["Again", "App"]);
    }

    /// The program put another file there before it loaded it again.
    #[test]
    fn another_file_of_the_same_name() {
        let own = "\\REGISTRY\\A\\{1}";
        let load = |mark| record(LOAD_HIVE, mark, own, "\\??\\C:\\Data\\Own.dat", b"");
        let (d, r) = drive(&[load(7), record(CREATE_KEY, 0, &format!("{own}\\Before"), "", b""), load(8), record(CREATE_KEY, 0, &format!("{own}\\After"), "", b"")]);
        r.unwrap();
        assert_eq!(hive(&d, "Data/Own.dat").keys.iter().map(|k| &k.name[..]).collect::<Vec<_>>(), ["After"]);
    }

    #[test]
    fn unknown_operations_are_refused() {
        assert!(drive(&[record(77, 0, AT, "", b"")]).1.is_err());
    }
}
