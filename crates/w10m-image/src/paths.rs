//! From a manifest's target to a path on drive C:.

use crate::package::Arch;
use anyhow::{bail, ensure, Context, Result};

/// Where a macro points for native packages. The names are those of the CBS runtime.
fn macro_path(name: &str) -> Option<&'static str> {
    Some(match name {
        "runtime.bootdrive" | "runtime.systemdrive" => "",
        "runtime.windows" | "runtime.systemroot" => "Windows",
        "runtime.system32" => "Windows\\System32",
        "runtime.system" => "Windows\\System",
        "runtime.drivers" => "Windows\\System32\\drivers",
        "runtime.wbem" => "Windows\\System32\\wbem",
        "runtime.fonts" => "Windows\\Fonts",
        "runtime.inf" => "Windows\\INF",
        "runtime.programdata" => "ProgramData",
        "runtime.startmenu" => "ProgramData\\Microsoft\\Windows\\Start Menu",
        _ => return None,
    })
}

const SYSTEM32: &str = "Windows\\System32";
const SYSARM32: &str = "Windows\\SysArm32";

/// The path below the drive, with '\' and without one in front. System32 of ARM32 packages is
/// SysArm32, as wcp.dll has it for arm64.arm components.
pub fn resolve(target: &str, arch: Arch, partition: &str) -> Result<String> {
    let path = match target.strip_prefix("$(") {
        Some(rest) => {
            let (name, tail) = rest.split_once(')').context("unterminated macro")?;
            let root = macro_path(&name.to_lowercase()).with_context(|| format!("macro {name}"))?;
            format!("{root}{tail}")
        }
        None => target.to_string(),
    };
    ensure!(!path.contains("$("), "macro inside {target}");
    let parts: Vec<&str> = path.split('\\').filter(|p| !p.is_empty()).collect();
    ensure!(!parts.is_empty(), "{target} is the drive itself");
    ensure!(parts.iter().all(|p| *p != "." && *p != ".." && !p.contains(['/', ':'])), "path {target}");
    let mut path = parts.join("\\");
    if arch == Arch::Guest {
        if let Some(tail) = strip_dir(&path, SYSTEM32) {
            path = format!("{SYSARM32}{tail}");
        }
    }
    Ok(match partition {
        "MainOS" => path,
        "Data" => format!("Data\\{path}"),
        "EFIESP" => format!("EFIESP\\{path}"),
        p => bail!("partition {p}"),
    })
}

/// The rest of `path` after the directory `dir`, starting with '\' or empty.
pub fn strip_dir<'a>(path: &'a str, dir: &str) -> Option<&'a str> {
    let head = path.get(..dir.len())?;
    let tail = &path[dir.len()..];
    (head.eq_ignore_ascii_case(dir) && (tail.is_empty() || tail.starts_with('\\'))).then_some(tail)
}

/// `*` matches any run of characters, including '\'. Case-insensitive.
pub fn glob(pattern: &str, text: &str) -> bool {
    let (p, t) = (pattern.to_lowercase(), text.to_lowercase());
    let mut parts = p.split('*');
    let first = parts.next().unwrap();
    let Some(mut rest) = t.strip_prefix(first) else { return false };
    let mut parts: Vec<&str> = parts.collect();
    let Some(last) = parts.pop() else { return rest.is_empty() };
    for part in parts {
        match rest.find(part) {
            Some(at) => rest = &rest[at + part.len()..],
            None => return false,
        }
    }
    rest.ends_with(last)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn macros() {
        let f = |t| resolve(t, Arch::Arm64, "MainOS").unwrap();
        assert_eq!(f("$(runtime.system32)\\ntdll.dll"), "Windows\\System32\\ntdll.dll");
        assert_eq!(f("$(runtime.bootdrive)\\Programs\\a"), "Programs\\a");
        assert_eq!(f("\\windows\\\\System32\\a"), "windows\\System32\\a");
        assert!(resolve("$(runtime.new)\\a", Arch::Arm64, "MainOS").is_err());
        assert!(resolve("\\a\\..\\b", Arch::Arm64, "MainOS").is_err());
        assert!(resolve("\\a", Arch::Arm64, "UpdateOS").is_err());
    }

    #[test]
    fn guest_system32() {
        let f = |t| resolve(t, Arch::Guest, "MainOS").unwrap();
        assert_eq!(f("$(runtime.system32)\\ntdll.dll"), "Windows\\SysArm32\\ntdll.dll");
        assert_eq!(f("\\windows\\system32\\en-US\\a.mui"), "Windows\\SysArm32\\en-US\\a.mui");
        assert_eq!(f("$(runtime.drivers)\\a.sys"), "Windows\\SysArm32\\drivers\\a.sys");
        assert_eq!(f("$(runtime.systemroot)\\System32x\\a"), "Windows\\System32x\\a");
    }

    #[test]
    fn data_partition() {
        assert_eq!(resolve("\\Users\\a", Arch::Arm64, "Data").unwrap(), "Data\\Users\\a");
    }

    #[test]
    fn globs() {
        assert!(glob("Windows\\INF\\*", "windows\\inf\\a.inf"));
        assert!(glob("*_Lang_*", "Input.mtf_Lang_zh-CN"));
        assert!(glob("abc", "ABC") && !glob("abc", "abcd"));
        assert!(!glob("a*b*c", "acb") && glob("a*b*c", "axbyc"));
    }
}
