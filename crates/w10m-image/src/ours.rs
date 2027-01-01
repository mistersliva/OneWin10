//! Files that are not Microsoft's: made by this project, and put on the drive beside those of the packages.
//!
//! A profile names each one with the SHA-256 that its build has. The image takes no other file, and `verify` accepts no
//! other. They have no signature and are not in signed.tsv, so no protected process may run them.

use crate::{
    build,
    profile::{Ours, Profile},
    refs, regf, sddl, signed,
};
use anyhow::{ensure, Context, Result};
use sha2::{Digest, Sha256};
use std::{fs, path::Path};

pub fn sha256(data: &[u8]) -> String {
    Sha256::digest(data).iter().map(|b| format!("{b:02x}")).collect()
}

/// The contents of the file, if it is the build that the profile means.
pub fn read(o: &Ours) -> Result<Vec<u8>> {
    let data = fs::read(&o.source).with_context(|| format!("{}: {} makes it", o.source, o.made_by))?;
    let hash = sha256(&data);
    ensure!(hash == o.sha256, "{}: SHA-256 {hash}, the profile has {} (made by {})", o.source, o.sha256, o.made_by);
    Ok(data)
}

/// Fails if security.tsv says anything else than the profile about who may open our files.
pub fn rights(security: &str, profile: &Profile) -> Result<()> {
    let descriptor = |path: &str| security.lines().find_map(|l| l.split_once('\t').filter(|(p, _)| p.eq_ignore_ascii_case(path))).map(|(_, d)| d);
    let own = || profile.directory.iter().flat_map(|d| d.paths.iter().zip(d.rights.iter().cycle()));
    for (dir, text) in own() {
        ensure!(descriptor(dir) == Some(&text[..]), "{dir} has not the rights that the profile gives it");
    }
    for o in &profile.ours {
        let is = descriptor(&o.path);
        let mut above = std::iter::successors(o.path.rsplit_once('\\'), |(d, _)| d.rsplit_once('\\')).map(|(d, _)| d);
        if let Some(other) = &o.rights_of {
            ensure!(is.is_some() && is == descriptor(other), "{} has not the rights of {other}", o.path);
            let dir = above.next().unwrap_or("");
            ensure!(descriptor(dir).is_some(), "nothing says who may open {dir}");
            continue;
        }
        ensure!(is.is_none(), "{} has rights of its own, and the profile does not say whose", o.path);
        // The kernel asks one directory after the other for what it passes on.
        let from = above.find(|d| descriptor(d).is_some()).and_then(|d| own().find(|(p, _)| p.eq_ignore_ascii_case(d)));
        let (dir, text) = from.with_context(|| format!("{} has no rights_of, and is not below a directory of ours with rights", o.path))?;
        ensure!(sddl::parse(text)?.passes_on(), "{dir} passes nothing on to {}", o.path);
    }
    Ok(())
}

/// Fails if one of the files is not there, or another one, or if the lists beside the drive have it wrong.
pub fn verify(drive: &Path, profile: &Profile) -> Result<()> {
    let list = |name: &str| {
        let path = drive.with_file_name(name);
        fs::read_to_string(&path).with_context(|| path.display().to_string())
    };
    let (signed, security) = (list(signed::SIGNED)?, list(build::SECURITY)?);
    for o in &profile.ours {
        let data = fs::read(build::host(drive, &o.path)).with_context(|| format!("{}, which is ours", o.path))?;
        let hash = sha256(&data);
        ensure!(hash == o.sha256, "{}: SHA-256 {hash}, our build has {}", o.path, o.sha256);
        let claimed = signed.lines().any(|l| l.rsplit('\t').next().is_some_and(|p| p.eq_ignore_ascii_case(&o.path)));
        ensure!(!claimed, "{} is ours, but {} has it as Microsoft's", o.path, signed::SIGNED);
        println!("ours         {}, {} bytes, not signed", o.path, data.len());
    }
    rights(&security, profile)
}

/// What needs the user's yes, as the image has it, whatever the profile says: apps of ours, developer mode, and files that
/// open in an app of ours. Also whether Windows has Wi-Fi, which not every release has. One line, to be read before a release.
///
/// Fails if the image itself has a value for developer mode or sideloading. With it on from the first start Windows'
/// installer takes packages of the system that it otherwise rejects for their signature. A 0 is no better: it says that the
/// user has switched it off. The service of ours switches it on, when Windows has registered its own apps.
pub fn with_consent(drive: &Path, software: &regf::Key, system: &regf::Key) -> Result<String> {
    const OURS: &str = "W10M."; // how the names of our packages begin
    let mut all = Vec::new();
    refs::files(drive, &mut all)?;
    let mut apps = Vec::new();
    for p in all.iter().filter(|p| p.file_name().is_some_and(|n| n.eq_ignore_ascii_case("AppxManifest.xml"))) {
        let text = fs::read(p).with_context(|| p.display().to_string())?;
        let text = String::from_utf8_lossy(&text).replace(['\n', '\r', '\t'], " ").replace('\'', "\"");
        let identity = text.split_once("<Identity").and_then(|(_, t)| t.split_once('>')).map_or("", |(t, _)| t);
        let named = |a: &str| identity.split_once(&format!(" {a}=\"")).and_then(|(_, t)| t.split_once('"')).map_or("", |(t, _)| t);
        ensure!(!named("Name").is_empty(), "{}: whose app is this?", p.display());
        if named("Name").starts_with(OURS) {
            apps.push(format!("{} {}", named("Name"), named("Version")));
        }
    }
    apps.sort();
    const UNLOCK: &str = "AllowDevelopmentWithoutDevLicense";
    for (key, names) in [
        ("Microsoft\\Windows\\CurrentVersion\\AppModelUnlock", [UNLOCK, "AllowAllTrustedApps"]),
        ("Policies\\Microsoft\\Windows\\Appx", [UNLOCK, "AllowAllTrustedApps"]),
        ("Microsoft\\PolicyManager\\current\\device\\ApplicationManagement", ["AllowDeveloperUnlock", "AllowAllTrustedApps"]),
    ] {
        for name in names {
            let there = software.find(key).is_some_and(|k| k.value(name).is_some());
            ensure!(!there, "the image has {key}\\{name}: developer mode is for setup.exe to switch on, after Windows' own apps");
        }
    }
    // What setup.exe notes when it has done so. It never does it again then.
    let note = system.find("ControlSet001\\Services\\W10MApps").is_some_and(|k| k.value("DeveloperMode").is_some());
    ensure!(!note, "the image has setup.exe's note that developer mode is on already");
    // Without apps of ours it leaves it off. It can only write a value that it has the name of.
    let name: Vec<u8> = UNLOCK.encode_utf16().flat_map(u16::to_le_bytes).collect();
    let setup = fs::read(build::host(drive, "Programs\\W10M\\setup.exe")).unwrap_or_default();
    let switches = !apps.is_empty() && setup.windows(name.len()).any(|w| w == name);
    let mut opens = Vec::new();
    for key in ["Microsoft\\DefaultApplications", "WowAA32Node\\Microsoft\\DefaultApplications"] {
        let start: Vec<u8> = OURS.encode_utf16().flat_map(u16::to_le_bytes).collect();
        let values = software.find(key).map_or(&[][..], |k| &k.values);
        opens.extend(values.iter().filter(|v| v.data.starts_with(&start)).map(|v| v.name.as_str()));
    }
    // The kernel makes the adapter only if both services are there and not disabled.
    let starts = |s: &&str| {
        let start = system.find(&format!("ControlSet001\\Services\\{s}")).and_then(|k| k.value("Start"));
        start.is_some_and(|v| v.data != 4u32.to_le_bytes())
    };
    let wifi: Vec<&str> = ["WlanSvc", "pntwifi"].into_iter().filter(starts).collect();
    let or = |list: String, none: &str| if list.is_empty() { none.to_string() } else { list };
    Ok(format!(
        "consent      own apps: {}; developer mode: {}; default apps of ours: {}; Wi-Fi: {}",
        or(apps.join(", "), "none"),
        if switches { "off in the image, switched on by setup.exe for our apps" } else { "off" },
        or(opens.join(" "), "none"),
        match wifi[..] {
            [] => "off".to_string(),
            [one] => format!("INCOMPLETE, only {one} can start"),
            _ => "on".to_string(),
        },
    ))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn the_line_about_consent() {
        let d = crate::journal::tests::Drive(std::env::temp_dir().join(format!("w10m-consent-{}", std::process::id())));
        let _ = fs::remove_dir_all(d.path());
        let app = d.path().join("Programs/Own/One");
        fs::create_dir_all(&app).unwrap();
        let manifest = |text: &str| fs::write(app.join("appxmanifest.xml"), text).unwrap();
        let key = |name: &str, keys: Vec<regf::Key>, values: Vec<regf::Value>| regf::Key {
            name: name.into(), class: String::new(), keys, values, link: false, security: [].into(),
        };
        let service = |name: &str, start: u8| key(name, vec![], vec![regf::Value { name: "Start".into(), kind: 4, data: vec![start, 0, 0, 0] }]);
        let system = |services: Vec<regf::Key>| key("", vec![key("ControlSet001", vec![key("Services", services, vec![])], vec![])], vec![]);
        let software = |unlock: Option<u8>, app: &str| {
            let data = app.encode_utf16().flat_map(u16::to_le_bytes).collect();
            let unlock = unlock.map(|on| regf::Value { name: "AllowDevelopmentWithoutDevLicense".into(), kind: 4, data: vec![on, 0, 0, 0] });
            let version = key("CurrentVersion", vec![key("AppModelUnlock", vec![], unlock.into_iter().collect())], vec![]);
            let defaults = key("DefaultApplications", vec![], vec![regf::Value { name: ".png".into(), kind: 1, data }]);
            key("", vec![key("Microsoft", vec![defaults, key("Windows", vec![version], vec![])], vec![])], vec![])
        };
        fs::create_dir_all(d.path().join("Programs/W10M")).unwrap();
        let setup: Vec<u8> = "MZ AllowDevelopmentWithoutDevLicense".encode_utf16().flat_map(u16::to_le_bytes).collect();
        fs::write(d.path().join("Programs/W10M/setup.exe"), &setup).unwrap();
        manifest("<Package><Identity Name=\"Microsoft.Photos\" Version=\"1.0\" /></Package>");
        let line = with_consent(d.path(), &software(None, "Microsoft.Photos_x"), &system(vec![service("WlanSvc", 4)])).unwrap();
        assert_eq!(line, "consent      own apps: none; developer mode: off; default apps of ours: none; Wi-Fi: off");
        manifest("<Package><Identity Publisher=\"CN=W10M\"\nName='W10M.Photos'\r\n\tVersion=\"1.2\"/></Package>");
        let line = with_consent(d.path(), &software(None, "W10M.Photos_x"), &system(vec![service("pntwifi", 2), service("WlanSvc", 2)])).unwrap();
        assert_eq!(line, "consent      own apps: W10M.Photos 1.2; developer mode: off in the image, switched on by setup.exe for our apps; default apps of ours: .png; Wi-Fi: on");
        let line = with_consent(d.path(), &software(None, ""), &system(vec![service("WlanSvc", 2)])).unwrap();
        assert!(line.ends_with("Wi-Fi: INCOMPLETE, only WlanSvc can start"));
        for value in [0, 1] {
            let said = with_consent(d.path(), &software(Some(value), ""), &system(vec![])).unwrap_err().to_string();
            assert!(said.contains("AppModelUnlock\\AllowDevelopmentWithoutDevLicense"), "{said}");
        }
        let noted = regf::Value { name: "DeveloperMode".into(), kind: 4, data: vec![1, 0, 0, 0] };
        let said = with_consent(d.path(), &software(None, ""), &system(vec![key("W10MApps", vec![], vec![noted])])).unwrap_err().to_string();
        assert!(said.contains("note"), "{said}");
        manifest("<Package/>");
        assert!(with_consent(d.path(), &software(None, ""), &system(vec![])).is_err());
    }

    #[test]
    fn only_our_build_is_accepted() {
        let d = crate::journal::tests::Drive(std::env::temp_dir().join(format!("w10m-ours-{}", std::process::id())));
        let _ = fs::remove_dir_all(d.path());
        let drive = d.path().join("c");
        fs::create_dir_all(drive.join("Windows")).unwrap();
        let put = |name: &str, text: &str| fs::write(d.path().join(name), text).unwrap();
        put("made.dll", "driver");
        let mut p = Profile::default();
        p.ours.push(Ours {
            path: "Windows\\a.dll".into(),
            source: d.path().join("made.dll").to_string_lossy().into_owned(),
            sha256: sha256(b"driver"),
            rights_of: Some("Windows\\b.dll".into()),
            made_by: "build.sh".into(),
            reason: String::new(),
        });
        let said = |r: Result<()>| r.unwrap_err().to_string();
        assert_eq!(read(&p.ours[0]).unwrap(), b"driver");
        put("signed.tsv", "00\t12\t0\tWindows\\b.dll\n");
        put("security.tsv", "Windows\\a.dll\tO:SY\nWindows\\b.dll\tO:SY\n");
        assert!(said(verify(&drive, &p)).contains("which is ours"));
        put("c/Windows/a.dll", "driver");
        assert!(said(verify(&drive, &p)).contains("who may open Windows"));
        put("security.tsv", "Windows\\a.dll\tO:SY\nWindows\\b.dll\tO:SY\nWindows\tO:SY\n");
        verify(&drive, &p).unwrap();
        put("signed.tsv", "00\t14\t1\twindows\\A.dll\n");
        assert!(said(verify(&drive, &p)).contains("as Microsoft's"));
        put("signed.tsv", "");
        put("security.tsv", "Windows\\b.dll\tO:SY\n");
        assert!(said(verify(&drive, &p)).contains("the rights of"));
        put("c/Windows/a.dll", "another");
        assert!(said(verify(&drive, &p)).contains("our build has"));
        put("made.dll", "another");
        assert!(said(read(&p.ours[0]).map(drop)).contains("the profile has"));
    }

    #[test]
    fn rights_that_a_directory_of_ours_passes_on() {
        const ALL: &str = "O:SYG:SYD:P(A;OICI;FA;;;SY)(A;OICI;0x1200a9;;;AC)";
        let with = |dir: &str, rights: &str, file: &str| {
            let text = format!(
                "description = ''\n[[directory]]\npaths = ['{dir}']\nrights = '{rights}'\nreason = ''\n\
                 [[ours]]\npath = '{file}'\nsource = ''\nsha256 = ''\nmade_by = ''\nreason = ''\n"
            );
            toml::from_str::<Profile>(&text).unwrap()
        };
        let p = with("Programs\\Own", ALL, "Programs\\own\\App\\Assets\\a.png");
        let tsv = format!("Programs\tO:SY\nPrograms\\Own\t{ALL}\n");
        rights(&tsv, &p).unwrap();
        let said = |tsv: &str, p: &Profile| rights(tsv, p).unwrap_err().to_string();
        assert!(said("Programs\tO:SY\n", &p).contains("the profile gives it"));
        // Another descriptor between the two, or for the file itself.
        assert!(said(&format!("{tsv}Programs\\Own\\App\tO:SY\n"), &p).contains("not below a directory of ours"));
        assert!(said(&format!("{tsv}Programs\\Own\\App\\Assets\\a.png\t{ALL}\n"), &p).contains("of its own"));
        assert!(said(&tsv, &with("Programs\\Own", ALL, "Programs\\Other\\a.exe")).contains("not below a directory of ours"));
        const ITSELF: &str = "O:SYG:SYD:P(A;;FA;;;SY)(A;OI;FA;;;SY)";
        assert!(said(&format!("Programs\\Own\t{ITSELF}\n"), &with("Programs\\Own", ITSELF, "Programs\\Own\\a.exe")).contains("passes nothing on"));
    }
}
