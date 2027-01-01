//! What goes into an image: a TOML file. Every rule carries its reason, and the build report lists
//! what each rule selected or dropped.

use crate::{fm::Features, package::Package, paths::glob};
use anyhow::{ensure, Context, Result};
use serde::Deserialize;
use std::{fs, path::Path};

#[derive(Debug, Default, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Profile {
    pub description: String,
    /// Another profile whose rules come first.
    pub extends: Option<String>,
    /// Files with more rules, which come last: a block that one line takes in or leaves out.
    #[serde(default)]
    pub includes: Vec<String>,
    #[serde(default)]
    pub select: Vec<Select>,
    #[serde(default)]
    pub drop: Vec<Drop>,
    #[serde(default)]
    pub alias: Vec<Alias>,
    #[serde(default)]
    pub directory: Vec<Directory>,
    #[serde(default)]
    pub file: Vec<File>,
    #[serde(default)]
    pub ours: Vec<Ours>,
    #[serde(default)]
    pub registry: Vec<Registry>,
    #[serde(default)]
    pub service: Vec<Service>,
    #[serde(default)]
    pub dependency: Vec<Dependency>,
    #[serde(default)]
    pub trigger: Vec<Trigger>,
    #[serde(default)]
    pub group: Vec<Group>,
    #[serde(default)]
    pub absent: Vec<Absent>,
    /// Where HKEY_CURRENT_USER goes.
    #[serde(default)]
    pub user_hives: Vec<String>,
    /// Whether the packages' catalogs and descriptions are installed too.
    pub servicing: Option<bool>,
}

/// Takes packages by section or feature of the feature manifests, or by name.
#[derive(Debug, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Select {
    #[serde(default)]
    pub sections: Vec<String>,
    #[serde(default)]
    pub features: Vec<String>,
    #[serde(default)]
    pub packages: Vec<String>,
    pub reason: String,
}

/// Leaves out whole packages, files (by path on C:), registry keys (HIVE\path) or single values
/// (HIVE\path\name). '*' matches anything.
#[derive(Debug, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Drop {
    #[serde(default)]
    pub packages: Vec<String>,
    #[serde(default)]
    pub files: Vec<String>,
    #[serde(default)]
    pub keys: Vec<String>,
    #[serde(default)]
    pub values: Vec<String>,
    /// Exceptions from `files` and `keys`.
    #[serde(default)]
    pub except: Vec<String>,
    pub reason: String,
}

/// A second copy of a directory.
#[derive(Debug, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Alias {
    pub from: String,
    pub to: String,
    pub reason: String,
}

#[derive(Debug, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Directory {
    pub paths: Vec<String>,
    /// Owner and access rights in SDDL, for directories that no package has. The kernel passes them on to what is below.
    pub rights: Option<String>,
    pub reason: String,
}

/// Single files of a package that is not selected.
#[derive(Debug, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct File {
    pub package: String,
    /// On C:
    pub paths: Vec<String>,
    pub reason: String,
}

/// A file that is not Microsoft's: this project makes it.
#[derive(Debug, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Ours {
    /// On C:
    pub path: String,
    /// The built file, from the root of the project.
    pub source: String,
    /// No other build is accepted.
    pub sha256: String,
    /// The file of a package that has the same owner and access rights. Without it, they are those that a `[[directory]]`
    /// with `rights` passes on.
    pub rights_of: Option<String>,
    pub made_by: String,
    pub reason: String,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Deserialize)]
#[serde(rename_all = "lowercase")]
pub enum Start {
    Demand = 3,
    Disabled = 4,
    /// As its package says, whatever the other rules do. For an included file that needs a service which is off otherwise.
    Package = 0,
}

/// Services that start later than their packages say, or never.
#[derive(Debug, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Service {
    pub names: Vec<String>,
    /// The names are those of drivers. A rule never takes both.
    #[serde(default)]
    pub drivers: bool,
    pub start: Start,
    pub reason: String,
}

/// Services for which no other service waits.
#[derive(Debug, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Dependency {
    pub names: Vec<String>,
    pub reason: String,
}

/// What makes the service manager start or stop a service (TriggerInfo): all but these types go away.
#[derive(Debug, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Trigger {
    /// SERVICE_TRIGGER_TYPE_*
    pub keep: Vec<u32>,
    /// Services that keep all of theirs.
    #[serde(default)]
    pub except: Vec<String>,
    pub reason: String,
}

/// Services that move from one group of svchost.exe, that is one process, to another.
#[derive(Debug, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Group {
    pub from: String,
    pub into: String,
    /// '*' matches anything.
    pub services: Vec<String>,
    /// The privileges that the process gets which one of the two did not have. The build fails if there are others.
    pub gains: Vec<String>,
    pub reason: String,
}

/// Modules that are not in the image although a program in it names a resource of theirs ("verify" looks).
#[derive(Debug, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Absent {
    pub modules: Vec<String>,
    pub reason: String,
}

/// A value that no package has.
#[derive(Debug, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Registry {
    pub key: String,
    pub name: String,
    /// As in the manifests.
    pub kind: String,
    pub value: Option<String>,
    pub reason: String,
}

impl Profile {
    pub fn open(path: &Path) -> Result<Self> {
        let text = fs::read_to_string(path).with_context(|| path.display().to_string())?;
        let mut p: Profile = toml::from_str(&text).with_context(|| path.display().to_string())?;
        let other = |name: &str| {
            let other = path.with_file_name(name);
            ensure!(other != path, "{} names itself", path.display());
            Profile::open(&other)
        };
        for name in std::mem::take(&mut p.includes) {
            p.append(other(&name)?);
        }
        if let Some(name) = p.extends.take() {
            let mut base = other(&name)?;
            base.description = std::mem::take(&mut p.description);
            base.append(p);
            p = base;
        }
        Ok(p)
    }

    /// The rules of another profile after these; what it says itself about `servicing` holds.
    fn append(&mut self, other: Profile) {
        let Profile { description: _, extends: _, includes: _, select, drop, alias, directory, file, ours, registry, service, dependency, trigger, group, absent, user_hives, servicing } = other;
        self.select.extend(select);
        self.drop.extend(drop);
        self.alias.extend(alias);
        self.directory.extend(directory);
        self.file.extend(file);
        self.ours.extend(ours);
        self.registry.extend(registry);
        self.service.extend(service);
        self.dependency.extend(dependency);
        self.trigger.extend(trigger);
        self.group.extend(group);
        self.absent.extend(absent);
        self.user_hives.extend(user_hives);
        self.servicing = servicing.or(self.servicing);
    }

    /// Index of the rule that takes the package, or None.
    pub fn selects(&self, package: &Package, features: &Features) -> Option<usize> {
        let any = |list: &[String], text: &str| list.iter().any(|p| glob(p, text));
        self.select.iter().position(|s| {
            any(&s.packages, &package.name)
                || features.of(&package.name).any(|e| {
                    s.sections.contains(&e.section) || e.features.iter().any(|f| s.features.contains(f))
                })
        })
    }
}

impl Drop {
    pub fn matches(&self, list: &[String], path: &str) -> bool {
        list.iter().any(|p| glob(p, path)) && !self.except.iter().any(|p| glob(p, path))
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn rules_of_the_base_come_first_and_included_ones_last() {
        let dir = std::env::temp_dir().join(format!("w10m-profile-{}", std::process::id()));
        fs::create_dir_all(&dir).unwrap();
        let write = |name: &str, text: &str| fs::write(dir.join(name), text).unwrap();
        let block = |name: &str| format!("[[absent]]\nmodules = ['{name}']\nreason = 'test'\n");
        write("big.toml", &format!("description = 'big'\nincludes = ['apps.toml']\nservicing = true\n{}", block("big")));
        write("apps.toml", &format!("description = 'apps'\n{}", block("apps")));
        write("small.toml", &format!("description = 'small'\nextends = 'big.toml'\nservicing = false\n{}", block("small")));
        write("self.toml", "description = 'self'\nincludes = ['self.toml']\n");
        let modules = |p: &Profile| p.absent.iter().map(|a| a.modules[0].clone()).collect::<Vec<_>>();
        let big = Profile::open(&dir.join("big.toml")).unwrap();
        assert_eq!((big.description.as_str(), big.servicing, modules(&big)), ("big", Some(true), vec!["big".into(), "apps".into()]));
        let small = Profile::open(&dir.join("small.toml")).unwrap();
        assert_eq!((small.description.as_str(), small.servicing), ("small", Some(false)));
        assert_eq!(modules(&small), ["big", "apps", "small"]);
        assert!(Profile::open(&dir.join("self.toml")).is_err());
        fs::remove_dir_all(&dir).unwrap();
    }
}
