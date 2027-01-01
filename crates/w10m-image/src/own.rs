//! What belongs to one phone or to the person who uses it: keys, ids, licences, the answers in the first-run setup.
//!
//! None of it may be in an image, or every phone would have the same. A first start makes all of it, so a provisioned
//! image goes back to what the drive was before (`put_back`, `is_own`), and `verify` looks whether that is so.
//! The list comes from two independent first starts, compared value by value.

use crate::regf::{self, Key, Value};
use anyhow::{ensure, Result};
use std::{collections::BTreeMap, fs, path::{Path, PathBuf}};

/// lsass keeps passwords and keys here, and services.exe those of the services. All of it is made again at a first start.
pub const SECRETS: [&str; 2] = ["Windows/System32/config/SAM", "Windows/System32/config/SECURITY"];

/// Folders whose files a first start makes, or uses up.
const FOLDERS: [(&str, &str); 7] = [
    ("microsoft/windows/clipsvc", "licences"),
    ("microsoft/protect", "master keys"),
    ("microsoft/crypto", "keys"),
    ("microsoft/vault", "passwords"),
    ("microsoft/credentials", "passwords"),
    ("microsoft/ngc", "keys"),
    ("spp/store", "licences"),
];

/// Keys that the first-run setup writes to: where it stands, and what it kept while it ran.
const SETUP: [&str; 3] = [
    "Microsoft\\Shell\\OOBE",
    "Software\\Microsoft\\Shell\\OOBE",
    "Local Settings\\Software\\Microsoft\\Windows\\CurrentVersion\\AppContainer\\Storage\\OOBE",
];
/// The names in oobeeng.dll that stand for an answer of the user, and one of the speech settings. Not there, or zero.
const ANSWERS: [&str; 10] = [
    "EulaAccepted", "AcceptedPrivacyPolicy", "PrivacySettingsPageAccepted", "Done", "OobeCompleteTime", "AppInstallerCompleted",
    "PrepinCompleted", "FetchDateTimeCompleted", "AllowTelemetry", "PrivacyPolicyAcceptance",
];
const ADVERTISING: &str = "CurrentVersion\\AdvertisingInfo";

const VALUES: [(&str, &str); 4] = [
    ("Microsoft\\Cryptography", "MachineGuid"),
    // Encrypted with a key from SECURITY.
    ("ControlSet001\\Control\\Lsa\\Audit\\AuditPolicy", "AuditPolicySD"),
    ("ControlSet001\\Control\\Lsa", "LsaPid"),
    ("ControlSet001\\Control\\Session Manager\\Kernel\\RNG", "RNGAuxiliarySeed"),
];

/// The head of what CryptProtectData returns: the version and the id of the provider. Another machine cannot read it.
const PROTECTED: [u8; 20] =
    [1, 0, 0, 0, 0xD0, 0x8C, 0x9D, 0xDF, 0x01, 0x15, 0xD1, 0x11, 0x8C, 0x7A, 0x00, 0xC0, 0x4F, 0xC2, 0x97, 0xEB];

pub fn is_protected(data: &[u8]) -> bool {
    memchr::memmem::find(data, &PROTECTED).is_some()
}

/// Whether the file (path from the drive, with /) is one that only the phone itself may make.
pub fn is_own(path: &str) -> Option<&'static str> {
    let path = format!("/{}/", path.to_ascii_lowercase());
    let found = FOLDERS.iter().find(|(f, _)| path.contains(&format!("/{f}/")));
    found.map(|(_, why)| *why).or_else(|| SECRETS.iter().any(|s| path == format!("/{}/", s.to_ascii_lowercase())).then_some("accounts' keys"))
}

fn walk<'a>(k: &'a Key, path: &str, at: &mut dyn FnMut(&str, &'a Value)) {
    k.values.iter().for_each(|v| at(path, v));
    k.keys.iter().for_each(|c| walk(c, &if path.is_empty() { c.name.clone() } else { format!("{path}\\{}", c.name) }, at));
}

/// The answers of a user in a hive, and what only the machine that made it can read.
fn found(root: &Key) -> (Vec<String>, Vec<String>) {
    let (mut answers, mut protected) = (Vec::new(), Vec::new());
    walk(root, "", &mut |path, v| {
        let ends = |name: &str| path.len() >= name.len() && path.is_char_boundary(path.len() - name.len()) && path[path.len() - name.len()..].eq_ignore_ascii_case(name);
        let yes = v.data.iter().any(|b| ![0, b'0'].contains(b)); // "", "0" and 0 say no
        let of_a_user = path.get(..9).is_some_and(|p| p.eq_ignore_ascii_case("Software\\"));
        let answer = match ends(ADVERTISING) {
            // A user who was not asked yet has -1 there.
            true if v.name.eq_ignore_ascii_case("Enabled") && of_a_user => v.data != [0xFF; 4],
            true => yes,
            false => yes && ANSWERS.iter().any(|a| v.name.eq_ignore_ascii_case(a)),
        };
        if answer {
            answers.push(format!("{path}: {}", v.name));
        }
        if is_protected(&v.data) {
            protected.push(format!("{path}: {}", v.name));
        }
    });
    (answers, protected)
}

fn child<'a>(k: &'a mut Key, name: &str) -> Option<&'a mut Key> {
    let want = regf::sort_key(name);
    k.keys.iter_mut().find(|c| regf::sort_key(&c.name) == want)
}

fn find<'a>(root: &'a mut Key, path: &str) -> Option<&'a mut Key> {
    path.split('\\').try_fold(root, child)
}

/// Makes a hive say again what `was` said, where it is about one phone. Fails if a user has answered the first-run setup
/// on that drive, or if something is encrypted that is not known here. Returns what it has changed.
pub fn put_back(now: &mut Key, was: Option<&Key>) -> Result<Vec<String>> {
    let new = |f: fn(&Key) -> Vec<String>, now: &Key| -> Vec<String> {
        let before = was.map(f).unwrap_or_default();
        f(now).into_iter().filter(|v| !before.contains(v)).collect()
    };
    let answers = new(|k| found(k).0, now);
    ensure!(answers.is_empty(), "the first start left {answers:?}, which only the user may bring about");
    let mut done = Vec::new();
    for path in SETUP {
        let before = was.and_then(|k| k.find(path));
        let (above, name) = path.rsplit_once('\\').unwrap();
        let Some(place) = find(now, above) else { continue };
        let Some(key) = child(place, name) else { continue };
        if Some(&*key) == before {
            continue;
        }
        match before {
            Some(before) => *key = before.clone(),
            None => place.keys.retain(|c| regf::sort_key(&c.name) != regf::sort_key(name)),
        }
        done.push(path.to_string());
    }
    for (path, name) in VALUES {
        let before = was.and_then(|k| k.find(path)).and_then(|k| k.value(name));
        let Some(key) = find(now, path) else { continue };
        if key.value(name) == before {
            continue;
        }
        key.values.retain(|v| regf::sort_key(&v.name) != regf::sort_key(name));
        key.values.extend(before.cloned());
        done.push(format!("{path}: {name}"));
    }
    let protected = new(|k| found(k).1, now);
    ensure!(protected.is_empty(), "{protected:?}: encrypted by the machine that made the image");
    Ok(done)
}

/// Fails if the drive has something of one phone or of one user.
pub fn verify(drive: &Path) -> Result<()> {
    let mut files = Vec::new();
    list(drive, &mut files)?;
    let (mut wrong, mut strange, mut hives, mut licences) = (Vec::new(), Vec::new(), 0, BTreeMap::new());
    for path in &files {
        let name = path.strip_prefix(drive)?.to_string_lossy().into_owned();
        let lower = name.to_ascii_lowercase();
        match is_own(&name) {
            // The apps' own licence files, as Microsoft made them. They are only compared, below.
            Some("licences") if lower.contains("/clipsvc/install/") => {
                licences.insert(lower, fs::read(path)?);
                continue;
            }
            Some("accounts' keys") | None => {}
            Some(why) => wrong.push(format!("{name}: {why}")),
        }
        let mut head = [0; 4];
        let is_hive = fs::File::open(path).and_then(|mut f| std::io::Read::read_exact(&mut f, &mut head)).is_ok() && &head == b"regf";
        if !is_hive {
            continue;
        }
        let data = fs::read(path)?;
        let Ok(root) = regf::read(&data) else {
            // Of an older kind, or broken: such a file must be one of Microsoft's. A phone writes only the kind that is read here.
            strange.push(name.clone());
            if is_protected(&data) {
                wrong.push(format!("{name}: encrypted by one machine"));
            }
            continue;
        };
        hives += 1;
        let (answers, protected) = found(&root);
        wrong.extend(answers.iter().map(|v| format!("{name}\\{v}: an answer of the user")));
        wrong.extend(protected.iter().map(|v| format!("{name}\\{v}: encrypted by one machine")));
        wrong.extend(VALUES.iter().filter(|(k, v)| root.find(k).is_some_and(|k| k.value(v).is_some())).map(|(k, v)| format!("{name}\\{k}: {v}")));
        if lower.ends_with("config/security") {
            wrong.extend(root.find("Policy\\Secrets").iter().flat_map(|k| &k.keys).map(|k| format!("{name}: the secret {}", k.name)));
        }
    }
    // Windows deletes this copy at the first start; the other one is where the packages have it.
    let originals: Vec<_> = files.iter().filter(|p| p.parent().is_some_and(|d| d.ends_with("Programs/CommonFiles/Xaps"))).collect();
    for (name, data) in licences.iter().filter(|(n, _)| n.starts_with("data/")) {
        let file = name.rsplit('/').next().unwrap();
        let original = originals.iter().find(|p| p.file_name().is_some_and(|n| n.to_string_lossy().eq_ignore_ascii_case(file)));
        if let Some(p) = original {
            if fs::read(p)? != *data {
                wrong.push(format!("{name}: not the licence that is in Programs/CommonFiles/Xaps"));
            }
        }
    }
    let ready = licences.keys().filter(|n| n.starts_with("data/")).count();
    let needed = originals.iter().any(|p| p.to_string_lossy().to_ascii_lowercase().ends_with("_license.xml"));
    if needed && ready == 0 {
        wrong.push("Data/ProgramData/Microsoft/Windows/ClipSVC/Install: no licences, a first start has used them up".into());
    }
    ensure!(wrong.is_empty(), "of one phone or of one user:\n{}", wrong.join("\n"));
    println!("one phone    nothing: {hives} hives without machine id, secrets or answers to the setup; {ready} licences not used up");
    if !strange.is_empty() {
        println!("             not looked into: {}", strange.join(", "));
    }
    Ok(())
}

fn list(at: &Path, to: &mut Vec<PathBuf>) -> Result<()> {
    for e in fs::read_dir(at)? {
        let e = e?;
        let kind = e.file_type()?;
        if kind.is_dir() { list(&e.path(), to)? } else if kind.is_file() { to.push(e.path()) }
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::journal::tests::key;

    fn with(name: &str, values: &[(&str, &[u8])], keys: Vec<Key>) -> Key {
        Key { values: values.iter().map(|(n, d)| Value { name: n.to_string(), kind: 3, data: d.to_vec() }).collect(), ..key(name, keys) }
    }

    fn software(oobe: &[(&str, &[u8])], guid: &[(&str, &[u8])]) -> Key {
        key("SOFTWARE", vec![key("Microsoft", vec![with("Cryptography", guid, vec![]), key("Shell", vec![with("OOBE", oobe, vec![])])])])
    }

    #[test]
    fn a_drive_forgets_the_phone_that_started_it() {
        let was = software(&[("Timeout", &[9])], &[]);
        let mut now = software(&[("Timeout", &[9]), ("NextSection", &[0; 4]), ("BMRState", &[9])], &[("MachineGuid", b"a")]);
        assert_eq!(put_back(&mut now, Some(&was)).unwrap(), ["Microsoft\\Shell\\OOBE", "Microsoft\\Cryptography: MachineGuid"]);
        assert_eq!(now, was);
        assert!(put_back(&mut now, Some(&was)).unwrap().is_empty());
    }

    #[test]
    fn an_answer_or_an_unknown_secret_is_refused() {
        let was = software(&[], &[]);
        let no = put_back(&mut software(&[("EulaAccepted", &[0; 4])], &[]), Some(&was));
        assert!(no.is_ok());
        let yes = put_back(&mut software(&[("eulaaccepted", &[1, 0, 0, 0])], &[]), Some(&was)).unwrap_err().to_string();
        assert!(yes.contains("eulaaccepted"), "{yes}");
        let blob = [&[7][..], &PROTECTED, b"rest"].concat();
        let mut now = software(&[], &[("Other", &blob)]);
        assert!(put_back(&mut now, Some(&was)).unwrap_err().to_string().contains("Other"));
        assert!(put_back(&mut now.clone(), Some(&now)).is_ok());
    }

    #[test]
    fn who_was_not_asked_has_not_answered() {
        let user = |enabled: &[u8], id: &[u8]| {
            let info = with("AdvertisingInfo", &[("Enabled", enabled), ("Id", id)], vec![]);
            found(&key("ROOT", vec![key("Software", vec![key("CurrentVersion", vec![info])])])).0.len()
        };
        assert_eq!([user(&[0xFF; 4], &[0, 0]), user(&[0; 4], &[0, 0]), user(&[1, 0, 0, 0], b"a\0")], [0, 1, 2]);
    }

    #[test]
    fn a_used_drive_is_refused() {
        let d = crate::journal::tests::Drive(std::env::temp_dir().join(format!("w10m-own-{}", std::process::id())));
        let _ = fs::remove_dir_all(d.path());
        let put = |name: &str, data: &[u8]| {
            let at = d.path().join(name);
            fs::create_dir_all(at.parent().unwrap()).unwrap();
            fs::write(at, data).unwrap();
        };
        let waiting = "Data/ProgramData/Microsoft/Windows/ClipSVC/Install/Apps/a_License.xml";
        let hive = |guid: &[(&str, &[u8])]| regf::write(&software(&[], guid), "SOFTWARE").unwrap();
        put("Programs/CommonFiles/Xaps/a_License.xml", b"licence");
        put(waiting, b"licence");
        put("Windows/System32/config/SOFTWARE", &hive(&[]));
        verify(d.path()).unwrap();
        put(waiting, b"another");
        put("Windows/System32/config/SOFTWARE", &hive(&[("MachineGuid", b"a")]));
        put("Windows/System32/Microsoft/Protect/S-1-5-18/User/Preferred", b"x");
        let said = verify(d.path()).unwrap_err().to_string();
        assert_eq!(said.lines().count(), 4, "{said}");
        fs::remove_file(d.path().join(waiting)).unwrap();
        assert!(verify(d.path()).unwrap_err().to_string().contains("used them up"));
    }

    #[test]
    fn own_files_by_their_folder() {
        assert_eq!(is_own("Data/ProgramData/Microsoft/Windows/ClipSVC/Install/Apps/x_License.xml"), Some("licences"));
        assert_eq!(is_own("Windows/System32/Microsoft/Protect/S-1-5-18/User/Preferred"), Some("master keys"));
        assert_eq!(is_own("Windows/System32/config/SECURITY"), Some("accounts' keys"));
        assert_eq!(is_own("Windows/System32/config/SOFTWARE"), None);
        assert_eq!(is_own("Data/ProgramData/Microsoft/Windows/AppRepository/StateRepository-Machine.srd"), None);
    }
}
