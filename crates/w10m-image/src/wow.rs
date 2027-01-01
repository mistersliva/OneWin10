//! Where ARM32 ("arm64.arm") components' registry keys go. The table is the one in wcp.dll
//! (10.0.15254, function at 0x18031dbb8): below HKLM\SOFTWARE everything moves to WowAA32Node except
//! the shared keys; of Classes only the listed children move.

pub const NODE: &str = "WowAA32Node";

const SHARED_CLSID: [&str; 4] = [
    "{1BD51F8C-8CFC-4708-A88D-5690DE4D5C16}",
    "{36BBB745-0999-4FD8-A538-4D4D84E4BD09}",
    "{963F9E1B-197A-4664-B7D1-BCF5443A528D}",
    "{FE10D39B-A7F1-412c-83BA-D00788532ABB}",
];

const MOVED_CLASSES: [&str; 5] = ["CLSID", "DirectShow", "Interface", "Media Type", "MediaFoundation"];

/// Below SOFTWARE.
const SHARED: [&str; 4] = ["Classes", "Clients", "Policies", "RegisteredApplications"];

/// Below SOFTWARE\Microsoft.
const SHARED_MICROSOFT: &[&str] = &[
    "Cellular",
    "COM3",
    "Cryptography\\Calais\\Current",
    "Cryptography\\Calais\\Readers",
    "Cryptography\\Services",
    "CTF\\SystemShared",
    "CTF\\TIP",
    "DeviceReg",
    "DFS",
    "Driver Signing",
    "EnterpriseCertificates",
    "EventSystem",
    "FingerKB",
    "FuzzyDS",
    "Input",
    "Messaging",
    "MSMQ",
    "MTF",
    "MTFFuzzyFactors",
    "MTFInputType",
    "MTFKeyboardMappings",
    "Non-Driver Signing",
    "Notepad\\DefaultFonts",
    "Ole",
    "Phone",
    "Pim",
    "Poom",
    "Ras",
    "Rpc",
    "SecurityManager",
    "Semgr",
    "Shell",
    "Software\\Microsoft\\Shared Tools\\Msinfo",
    "SystemCertificates",
    "TermServLicensing",
    "Transaction Server",
    "Unified Store",
    "UserData",
    "Windows NT\\CurrentVersion\\Console",
    "Windows NT\\CurrentVersion\\FontDPI",
    "Windows NT\\CurrentVersion\\FontLink",
    "Windows NT\\CurrentVersion\\FontMapper",
    "Windows NT\\CurrentVersion\\Fonts",
    "Windows NT\\CurrentVersion\\FontSubstitutes",
    "Windows NT\\CurrentVersion\\GRE_Initialize",
    "Windows NT\\CurrentVersion\\Image File Execution Options",
    "Windows NT\\CurrentVersion\\LanguagePack",
    "Windows NT\\CurrentVersion\\NetworkCards",
    "Windows NT\\CurrentVersion\\Perflib",
    "Windows NT\\CurrentVersion\\Ports",
    "Windows NT\\CurrentVersion\\Print",
    "Windows NT\\CurrentVersion\\ProfileList",
    "Windows NT\\CurrentVersion\\Time Zones",
    "Windows\\CurrentVersion\\App Paths",
    "Windows\\CurrentVersion\\Control Panel\\Cursors\\Schemes",
    "Windows\\CurrentVersion\\Control Panel\\Theme",
    "Windows\\CurrentVersion\\Control Panel\\ThemeVolatile",
    "Windows\\CurrentVersion\\Explorer\\Advanced\\Folder",
    "Windows\\CurrentVersion\\Explorer\\AutoplayHandlers",
    "Windows\\CurrentVersion\\Explorer\\DriveIcons",
    "Windows\\CurrentVersion\\Explorer\\KindMap",
    "Windows\\CurrentVersion\\Group Policy",
    "Windows\\CurrentVersion\\Policies",
    "Windows\\CurrentVersion\\PreviewHandlers",
    "Windows\\CurrentVersion\\Setup",
    "Windows\\CurrentVersion\\Telephony\\Locations",
    "XAML",
];

fn starts_with(path: &[&str], prefix: &str) -> bool {
    let prefix: Vec<&str> = prefix.split('\\').collect();
    path.len() >= prefix.len() && path.iter().zip(&prefix).all(|(a, b)| a.eq_ignore_ascii_case(b))
}

/// Position at which the node goes into `path`, a path below a SOFTWARE key. None: the key is shared.
fn position(path: &[&str], machine: bool) -> Option<usize> {
    let first = path.first()?;
    if path.iter().take(2).any(|p| p.eq_ignore_ascii_case(NODE)) {
        return None;
    }
    if first.eq_ignore_ascii_case("Classes") {
        let child = path.get(1)?;
        let moved = MOVED_CLASSES.iter().any(|c| c.eq_ignore_ascii_case(child))
            && !(child.eq_ignore_ascii_case("CLSID")
                && path.get(2).is_some_and(|id| SHARED_CLSID.iter().any(|s| s.eq_ignore_ascii_case(id))));
        return moved.then_some(1);
    }
    // Per-user keys other than Classes have only one view.
    if !machine || SHARED.iter().any(|s| s.eq_ignore_ascii_case(first)) {
        return None;
    }
    let shared = first.eq_ignore_ascii_case("Microsoft")
        && SHARED_MICROSOFT.iter().any(|s| starts_with(&path[1..], s));
    (!shared).then_some(0)
}

/// `path` starts below the hive's root, e.g. SOFTWARE\Microsoft\X. `machine`: HKLM, else a user hive.
pub fn redirect(path: &str, machine: bool) -> String {
    let mut parts: Vec<&str> = path.split('\\').collect();
    if parts[0].eq_ignore_ascii_case("SOFTWARE") {
        if let Some(at) = position(&parts[1..], machine) {
            parts.insert(at + 1, NODE);
        }
    }
    parts.join("\\")
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn machine() {
        let f = |p| redirect(p, true);
        assert_eq!(f("SOFTWARE\\Microsoft\\Foo"), "SOFTWARE\\WowAA32Node\\Microsoft\\Foo");
        assert_eq!(f("software\\microsoft"), "software\\WowAA32Node\\microsoft");
        assert_eq!(f("SOFTWARE\\Microsoft\\securitymanager\\X"), "SOFTWARE\\Microsoft\\securitymanager\\X");
        assert_eq!(f("SOFTWARE\\Microsoft\\InputX"), "SOFTWARE\\WowAA32Node\\Microsoft\\InputX");
        assert_eq!(f("SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Fonts"), "SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Fonts");
        assert_eq!(
            f("SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion"),
            "SOFTWARE\\WowAA32Node\\Microsoft\\Windows NT\\CurrentVersion"
        );
        assert_eq!(f("SOFTWARE\\WowAA32Node\\Microsoft\\Foo"), "SOFTWARE\\WowAA32Node\\Microsoft\\Foo");
        assert_eq!(f("SOFTWARE"), "SOFTWARE");
        assert_eq!(f("SYSTEM\\CurrentControlSet\\Services"), "SYSTEM\\CurrentControlSet\\Services");
    }

    #[test]
    fn classes() {
        let f = |p| redirect(p, true);
        assert_eq!(f("SOFTWARE\\Classes\\.txt"), "SOFTWARE\\Classes\\.txt");
        assert_eq!(f("SOFTWARE\\Classes\\CLSID\\{1}"), "SOFTWARE\\Classes\\WowAA32Node\\CLSID\\{1}");
        assert_eq!(f("SOFTWARE\\Classes\\WowAA32Node\\CLSID\\{1}"), "SOFTWARE\\Classes\\WowAA32Node\\CLSID\\{1}");
        let shared = "SOFTWARE\\Classes\\CLSID\\{fe10d39b-a7f1-412c-83ba-d00788532abb}\\X";
        assert_eq!(f(shared), shared);
    }

    #[test]
    fn user() {
        assert_eq!(redirect("SOFTWARE\\Microsoft\\Foo", false), "SOFTWARE\\Microsoft\\Foo");
        assert_eq!(redirect("SOFTWARE\\Classes\\Interface\\X", false), "SOFTWARE\\Classes\\WowAA32Node\\Interface\\X");
    }
}
