//! "DCM\x01" manifests: a PA30 delta against a manifest that is a resource of wcp.dll.

use crate::{pa30, pe};
use anyhow::{Context, Result};
use std::path::Path;

/// Type and name of the base manifest among wcp.dll's resources.
const BASE_RESOURCE: (u32, u32) = (614, 1);

pub struct Decoder {
    base: Vec<u8>,
}

impl Decoder {
    pub fn from_wcp(wcp: &Path) -> Result<Self> {
        let dll = std::fs::read(wcp).with_context(|| wcp.display().to_string())?;
        let base = pe::resource(&dll, BASE_RESOURCE.0, BASE_RESOURCE.1).context("base manifest in wcp.dll")?;
        Ok(Self { base: base.to_vec() })
    }

    pub fn base(&self) -> &[u8] {
        &self.base
    }

    /// The manifest as XML. The deltas of these manifests carry no hash: `Package::open` looks the
    /// result up in the package's signed catalog instead. A manifest that is not compressed is returned as it is.
    pub fn decode(&self, data: &[u8]) -> Result<Vec<u8>> {
        match data.strip_prefix(b"DCM\x01") {
            Some(delta) => Ok(pa30::apply(&self.base, delta)?.data),
            None => Ok(data.to_vec()),
        }
    }
}
