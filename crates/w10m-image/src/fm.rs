//! Feature manifests (DeviceImaging/*FM.xml): which packages belong to which feature.

use anyhow::{Context, Result};
use roxmltree::Document;
use std::{fs, path::Path};

/// One <PackageFile>.
#[derive(Debug)]
pub struct Entry {
    /// "BasePackages", "Features", "ReleasePackages"…
    pub section: String,
    pub features: Vec<String>,
    pub package: String,
    /// The package also exists per language or resolution, as NAME_Lang_x or NAME_Res_x.
    pub variants: bool,
}

pub struct Features(pub Vec<Entry>);

impl Features {
    pub fn open(dir: &Path) -> Result<Self> {
        let mut files: Vec<_> = fs::read_dir(dir)
            .with_context(|| dir.display().to_string())?
            .map(|e| Ok(e?.path()))
            .collect::<Result<_>>()?;
        files.retain(|f| f.to_string_lossy().ends_with("FM.xml"));
        files.sort();
        anyhow::ensure!(!files.is_empty(), "no *FM.xml in {}", dir.display());
        let mut out = Vec::new();
        for f in files {
            parse(&fs::read_to_string(&f)?, &mut out).with_context(|| f.display().to_string())?;
        }
        Ok(Self(out))
    }

    pub fn of<'a>(&'a self, package: &'a str) -> impl Iterator<Item = &'a Entry> {
        self.0.iter().filter(move |e| e.names(package))
    }
}

impl Entry {
    fn names(&self, package: &str) -> bool {
        let Some(head) = package.get(..self.package.len()) else { return false };
        let tail = package[self.package.len()..].to_lowercase();
        head.eq_ignore_ascii_case(&self.package)
            && (tail.is_empty() || self.variants && (tail.starts_with("_lang_") || tail.starts_with("_res_")))
    }

    pub fn label(&self) -> String {
        if self.features.is_empty() { self.section.clone() } else { self.features.join("+") }
    }
}

fn parse(xml: &str, out: &mut Vec<Entry>) -> Result<()> {
    let doc = Document::parse(xml.trim_start_matches('\u{feff}'))?;
    for section in doc.root_element().children().filter(|n| n.is_element()) {
        for p in section.descendants().filter(|n| n.tag_name().name() == "PackageFile") {
            let name = p.attribute("Name").context("PackageFile without Name")?;
            out.push(Entry {
                section: section.tag_name().name().into(),
                features: p
                    .descendants()
                    .filter(|n| n.tag_name().name() == "FeatureID")
                    .filter_map(|n| n.text().map(Into::into))
                    .collect(),
                package: name.rsplit_once('.').map_or(name, |n| n.0).into(),
                variants: p.has_attribute("Language") || p.has_attribute("Resolution"),
            });
        }
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn features_and_variants() {
        let mut out = Vec::new();
        let xml = "<FeatureManifest><BasePackages><PackageFile Name='A.B.cab' Language='*'/></BasePackages><Features>\
                   <Microsoft><PackageFile Name='C.cab'><FeatureIDs><FeatureID>X</FeatureID><FeatureID>Y</FeatureID>\
                   </FeatureIDs></PackageFile></Microsoft></Features></FeatureManifest>";
        parse(xml, &mut out).unwrap();
        let f = Features(out);
        assert_eq!(f.of("a.b_Lang_en-US").count(), 1);
        assert_eq!(f.of("A.B.C").count(), 0);
        assert_eq!(f.of("C_Lang_x").count(), 0);
        assert_eq!(f.of("c").next().unwrap().label(), "X+Y");
    }
}
