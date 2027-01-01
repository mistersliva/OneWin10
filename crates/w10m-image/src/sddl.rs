//! SDDL to self-relative security descriptors, and the inheritance that registry keys need.

use anyhow::{bail, ensure, Context, Result};

/// SID of the machine in the image's own ACLs ("S-1-5-21-…-<RID>"). Aliases such as LA are relative
/// to it.
const MACHINE: &str = "S-1-5-21-2702878673-795188819-444038987";

const OBJECT_INHERIT: u8 = 0x01;
const CONTAINER_INHERIT: u8 = 0x02;
const NO_PROPAGATE: u8 = 0x04;
const INHERIT_ONLY: u8 = 0x08;
const INHERITED: u8 = 0x10;

const DACL_PRESENT: u16 = 0x0004;
const SACL_PRESENT: u16 = 0x0010;
const DACL_AUTO_INHERITED: u16 = 0x0400;
const SACL_AUTO_INHERITED: u16 = 0x0800;
const DACL_PROTECTED: u16 = 0x1000;
const SACL_PROTECTED: u16 = 0x2000;
const SELF_RELATIVE: u16 = 0x8000;

const CREATOR_OWNER: [u8; 12] = [1, 1, 0, 0, 0, 0, 0, 3, 0, 0, 0, 0];
const CREATOR_GROUP: [u8; 12] = [1, 1, 0, 0, 0, 0, 0, 3, 1, 0, 0, 0];

#[derive(Debug, Clone, PartialEq, Eq, Hash)]
pub struct Ace {
    pub kind: u8,
    pub flags: u8,
    pub mask: u32,
    pub sid: Vec<u8>,
    /// Condition of a callback ACE ("XA") in its binary form, else empty.
    pub condition: Vec<u8>,
}

#[derive(Debug, Clone, Default, PartialEq, Eq, Hash)]
pub struct Acl {
    pub protected: bool,
    pub auto_inherited: bool,
    pub aces: Vec<Ace>,
}

#[derive(Debug, Clone, Default, PartialEq, Eq, Hash)]
pub struct Descriptor {
    pub owner: Option<Vec<u8>>,
    pub group: Option<Vec<u8>>,
    pub dacl: Option<Acl>,
    pub sacl: Option<Acl>,
}

pub fn sid(text: &str) -> Result<Vec<u8>> {
    let known = |s: &str| sid(s);
    if !text.starts_with("S-1-") {
        return known(match text {
            "WD" => "S-1-1-0",
            "CO" => "S-1-3-0",
            "CG" => "S-1-3-1",
            "OW" => "S-1-3-4",
            "NU" => "S-1-5-2",
            "IU" => "S-1-5-4",
            "SU" => "S-1-5-6",
            "AN" => "S-1-5-7",
            "PS" => "S-1-5-10",
            "AU" => "S-1-5-11",
            "RC" => "S-1-5-12",
            "SY" => "S-1-5-18",
            "LS" => "S-1-5-19",
            "NS" => "S-1-5-20",
            "WR" => "S-1-5-33",
            "BA" => "S-1-5-32-544",
            "BU" => "S-1-5-32-545",
            "BG" => "S-1-5-32-546",
            "PU" => "S-1-5-32-547",
            "SO" => "S-1-5-32-549",
            "BO" => "S-1-5-32-551",
            "NO" => "S-1-5-32-556",
            "MU" => "S-1-5-32-558",
            "LU" => "S-1-5-32-559",
            "CY" => "S-1-5-32-569",
            "UD" => "S-1-5-84-0-0-0-0-0",
            "AC" => "S-1-15-2-1",
            "LW" => "S-1-16-4096",
            "ME" => "S-1-16-8192",
            "HI" => "S-1-16-12288",
            "SI" => "S-1-16-16384",
            "LA" => return sid(&format!("{MACHINE}-500")),
            _ => bail!("SID {text}"),
        });
    }
    let numbers = text[4..].split('-').map(|n| n.parse::<u64>()).collect::<Result<Vec<_>, _>>();
    let numbers = numbers.with_context(|| format!("SID {text}"))?;
    let (authority, subs) = (numbers[0], &numbers[1..]);
    ensure!(subs.len() <= 15 && authority < 1 << 48, "SID {text}");
    let mut out = vec![1, subs.len() as u8];
    out.extend_from_slice(&authority.to_be_bytes()[2..]);
    for s in subs {
        out.extend_from_slice(&u32::try_from(*s).with_context(|| format!("SID {text}"))?.to_le_bytes());
    }
    Ok(out)
}

fn rights(text: &str) -> Result<u32> {
    if let Some(hex) = text.strip_prefix("0x") {
        return u32::from_str_radix(hex, 16).with_context(|| format!("access mask {text}"));
    }
    ensure!(text.len() % 2 == 0 && text.is_ascii(), "access mask {text}");
    let mut mask = 0;
    for at in (0..text.len()).step_by(2) {
        mask |= match &text[at..at + 2] {
            "GA" => 0x1000_0000,
            "GX" => 0x2000_0000,
            "GW" => 0x4000_0000,
            "GR" => 0x8000_0000,
            "SD" => 0x0001_0000,
            "RC" => 0x0002_0000,
            "WD" => 0x0004_0000,
            "WO" => 0x0008_0000,
            "CC" => 0x001,
            "DC" => 0x002,
            "LC" => 0x004,
            "SW" => 0x008,
            "RP" => 0x010,
            "WP" => 0x020,
            "DT" => 0x040,
            "LO" => 0x080,
            "CR" => 0x100,
            "FA" => 0x001f_01ff,
            "FR" => 0x0012_0089,
            "FW" => 0x0012_0116,
            "FX" => 0x0012_00a0,
            "KA" => 0x000f_003f,
            "KR" | "KX" => 0x0002_0019,
            "KW" => 0x0002_0006,
            r => bail!("access right {r}"),
        };
    }
    Ok(mask)
}

fn label_policy(text: &str) -> Result<u32> {
    (0..text.len()).step_by(2).try_fold(0, |m, at| {
        Ok(m | match text.get(at..at + 2) {
            Some("NW") => 1,
            Some("NR") => 2,
            Some("NX") => 4,
            r => bail!("mandatory label policy {r:?}"),
        })
    })
}

/// The one kind of condition in this image: `(!(NAME))` with a name such as WIN://ISMULTISESSIONSKU.
/// Form as in MS-DTYP 2.4.4.17.4: "artx", a local attribute, the operator, zeros up to a multiple of 4.
fn condition(text: &str) -> Result<Vec<u8>> {
    let name = text
        .strip_prefix("(!(")
        .and_then(|t| t.strip_suffix("))"))
        .filter(|n| n.bytes().all(|b| b.is_ascii_alphanumeric() || b":/".contains(&b)))
        .with_context(|| format!("condition {text}"))?;
    let mut out = b"artx\xf8".to_vec();
    out.extend((2 * name.len() as u32).to_le_bytes());
    out.extend(name.encode_utf16().flat_map(u16::to_le_bytes));
    out.push(0xa2);
    out.resize(out.len().next_multiple_of(4), 0);
    Ok(out)
}

fn ace(text: &str) -> Result<Ace> {
    let mut f: Vec<&str> = text.split(';').collect();
    let condition = if f[0] == "XA" { condition(f.pop().unwrap())? } else { Vec::new() };
    ensure!(f.len() == 6 && f[3].is_empty() && f[4].is_empty(), "ACE ({text})");
    ensure!(f[1].len() % 2 == 0 && f[1].is_ascii(), "ACE ({text})");
    let mut flags = 0;
    for at in (0..f[1].len()).step_by(2) {
        flags |= match &f[1][at..at + 2] {
            "OI" => OBJECT_INHERIT,
            "CI" => CONTAINER_INHERIT,
            "NP" => NO_PROPAGATE,
            "IO" => INHERIT_ONLY,
            "ID" => INHERITED,
            "SA" => 0x40,
            "FA" => 0x80,
            x => bail!("ACE flag {x}"),
        };
    }
    let kind = match f[0] {
        "A" => 0,
        "D" => 1,
        "AU" => 2,
        "XA" => 9,
        "ML" => 0x11,
        k => bail!("ACE type {k}"),
    };
    let mask = if kind == 0x11 { label_policy(f[2])? } else { rights(f[2])? };
    Ok(Ace { kind, flags, mask, sid: sid(f[5])?, condition })
}

/// The entries of an ACL without flags, each with its parentheses.
pub fn entries(mut text: &str) -> Result<Vec<&str>> {
    let mut out = Vec::new();
    while !text.is_empty() {
        let mut depth = 0;
        let end = text.find(|c| {
            depth += i32::from(c == '(') - i32::from(c == ')');
            depth == 0
        });
        // depth is 0 at once if the text does not start with '('
        let end = end.filter(|e| *e > 0).with_context(|| format!("ACL {text:.80}"))?;
        let (entry, rest) = text.split_at(end + 1);
        out.push(entry);
        text = rest;
    }
    Ok(out)
}

/// `PAI(A;;…)(…)`, the part after "D:" or "S:".
pub fn acl(text: &str) -> Result<Acl> {
    let at = text.find('(').unwrap_or(text.len());
    let (mut flags, rest) = text.split_at(at);
    let mut out = Acl::default();
    while !flags.is_empty() {
        flags = if let Some(f) = flags.strip_prefix("AI") {
            out.auto_inherited = true;
            f
        } else if let Some(f) = flags.strip_prefix('P') {
            out.protected = true;
            f
        } else {
            bail!("ACL flags {flags}");
        };
    }
    for e in entries(rest)? {
        out.aces.push(ace(&e[1..e.len() - 1])?);
    }
    Ok(out)
}

pub fn parse(text: &str) -> Result<Descriptor> {
    // Sections start with a letter and ':' outside parentheses; neither occurs inside a SID.
    let mut starts = Vec::new();
    let mut depth = 0;
    for (i, c) in text.char_indices() {
        match c {
            '(' => depth += 1,
            ')' => depth -= 1,
            ':' if depth == 0 && i > 0 => starts.push(i - 1),
            _ => {}
        }
    }
    ensure!(starts.first().is_none_or(|s| *s == 0) && (text.is_empty() || !starts.is_empty()), "SDDL {text:.80}");
    starts.push(text.len());
    let mut out = Descriptor::default();
    for w in starts.windows(2) {
        let (head, body) = text[w[0]..w[1]].split_at(2);
        match head {
            "O:" => out.owner = Some(sid(body)?),
            "G:" => out.group = Some(sid(body)?),
            "D:" => out.dacl = Some(acl(body)?),
            "S:" => out.sacl = Some(acl(body)?),
            _ => bail!("SDDL section {head}"),
        }
    }
    Ok(out)
}

/// How many bytes of these a self-relative descriptor takes.
pub fn length(b: &[u8]) -> Result<usize> {
    let sd = from_bytes(b)?;
    let field = |at: usize| u32::from_le_bytes(b[at..at + 4].try_into().unwrap()) as usize;
    let sid = |s: &Option<Vec<u8>>, at| s.as_ref().map_or(0, |s| field(at) + s.len());
    let acl = |a: &Option<Acl>, at| a.as_ref().map_or(0, |_| field(at) + usize::from(b[field(at) + 2]) + 256 * usize::from(b[field(at) + 3]));
    let end = [20, sid(&sd.owner, 4), sid(&sd.group, 8), acl(&sd.sacl, 12), acl(&sd.dacl, 16)].into_iter().max().unwrap();
    ensure!(end <= b.len(), "descriptor too short");
    Ok(end)
}

/// The reverse of `Descriptor::bytes`.
pub fn from_bytes(b: &[u8]) -> Result<Descriptor> {
    let u16_at = |at: usize| -> Result<u16> { Ok(u16::from_le_bytes(b.get(at..at + 2).context("descriptor too short")?.try_into()?)) };
    let u32_at = |at: usize| -> Result<u32> { Ok(u32::from_le_bytes(b.get(at..at + 4).context("descriptor too short")?.try_into()?)) };
    let sid_at = |at: usize| -> Result<Vec<u8>> {
        let len = 8 + 4 * *b.get(at + 1).context("descriptor too short")? as usize;
        Ok(b.get(at..at + len).context("SID leaves the descriptor")?.to_vec())
    };
    let control = u16_at(2)?;
    ensure!(b[0] == 1 && control & SELF_RELATIVE != 0, "not a self-relative security descriptor");
    let acl_at = |at: usize, protected: u16, auto: u16| -> Result<Acl> {
        let mut out = Acl {
            protected: control & protected != 0,
            auto_inherited: control & auto != 0,
            aces: Vec::new(),
        };
        let mut at = at + 8;
        for _ in 0..u16_at(at - 4)? {
            let kind = *b.get(at).context("descriptor too short")?;
            ensure!(matches!(kind, 0..=2 | 9 | 0x11), "ACE type {kind:#x}");
            let (sid, end) = (sid_at(at + 8)?, at + u16_at(at + 2)? as usize);
            let condition = b.get(at + 8 + sid.len()..end).context("ACE size")?.to_vec();
            out.aces.push(Ace { kind, flags: b[at + 1], mask: u32_at(at + 4)?, sid, condition });
            at = end;
        }
        Ok(out)
    };
    let [owner, group, sacl, dacl] = [4, 8, 12, 16].map(|f| u32_at(f).map(|v| v as usize));
    let (owner, group, sacl, dacl) = (owner?, group?, sacl?, dacl?);
    Ok(Descriptor {
        owner: if owner != 0 { Some(sid_at(owner)?) } else { None },
        group: if group != 0 { Some(sid_at(group)?) } else { None },
        dacl: if dacl != 0 { Some(acl_at(dacl, DACL_PROTECTED, DACL_AUTO_INHERITED)?) } else { None },
        sacl: if sacl != 0 { Some(acl_at(sacl, SACL_PROTECTED, SACL_AUTO_INHERITED)?) } else { None },
    })
}

/// Generic rights as registry keys map them.
fn map_key(mask: u32) -> u32 {
    let mut out = mask & 0x0fff_ffff;
    for (generic, specific) in
        [(0x8000_0000, 0x0002_0019), (0x4000_0000, 0x0002_0006), (0x2000_0000, 0x0002_0019), (0x1000_0000, 0x000f_003f)]
    {
        if mask & generic != 0 {
            out |= specific;
        }
    }
    out
}

impl Descriptor {
    /// Whether files and directories below get anything of it.
    pub fn passes_on(&self) -> bool {
        let both = OBJECT_INHERIT | CONTAINER_INHERIT;
        self.dacl.iter().flat_map(|d| &d.aces).any(|a| a.flags & both == both)
    }

    /// The descriptor of a key that is made below a key with descriptor `self`. `own` is the
    /// key's own, or None.
    pub fn child_key(&self, own: Option<&Descriptor>) -> Descriptor {
        let empty = Descriptor::default();
        let own = own.unwrap_or(&empty);
        let owner = own.owner.clone().or_else(|| self.owner.clone());
        let group = own.group.clone().or_else(|| self.group.clone());
        let merge = |own: &Option<Acl>, parent: &Option<Acl>| -> Option<Acl> {
            let mut out = own.clone().unwrap_or_default();
            out.aces = out.aces.iter().flat_map(|a| split(a, a.sid.clone(), a.flags)).collect();
            // What the package calls inherited is replaced by what is inherited here.
            if !out.protected {
                out.aces.retain(|a| a.flags & INHERITED == 0);
                for a in parent.iter().flat_map(|p| &p.aces) {
                    inherit(a, owner.as_deref(), group.as_deref(), &mut out.aces);
                }
                out.auto_inherited = true;
            }
            (own.is_some() || !out.aces.is_empty()).then_some(out)
        };
        let (dacl, sacl) = (merge(&own.dacl, &self.dacl), merge(&own.sacl, &self.sacl));
        Descriptor { owner, group, dacl, sacl }
    }

    pub fn bytes(&self) -> Vec<u8> {
        let mut control = SELF_RELATIVE;
        let mut out = vec![1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0];
        let mut put = |field: usize, data: Vec<u8>| {
            let at = out.len() as u32;
            out[field..field + 4].copy_from_slice(&at.to_le_bytes());
            out.extend(data);
        };
        if let Some(a) = &self.sacl {
            control |= SACL_PRESENT;
            control |= if a.protected { SACL_PROTECTED } else { 0 };
            control |= if a.auto_inherited { SACL_AUTO_INHERITED } else { 0 };
            put(12, a.bytes());
        }
        if let Some(a) = &self.dacl {
            control |= DACL_PRESENT;
            control |= if a.protected { DACL_PROTECTED } else { 0 };
            control |= if a.auto_inherited { DACL_AUTO_INHERITED } else { 0 };
            put(16, a.bytes());
        }
        if let Some(s) = &self.owner {
            put(4, s.clone());
        }
        if let Some(s) = &self.group {
            put(8, s.clone());
        }
        out[2..4].copy_from_slice(&control.to_le_bytes());
        out
    }
}

fn inherit(ace: &Ace, owner: Option<&[u8]>, group: Option<&[u8]>, out: &mut Vec<Ace>) {
    if ace.flags & CONTAINER_INHERIT == 0 {
        return;
    }
    let deeper = if ace.flags & NO_PROPAGATE == 0 { ace.flags & (OBJECT_INHERIT | CONTAINER_INHERIT) } else { 0 };
    let creator = match &ace.sid[..] {
        s if s == CREATOR_OWNER => owner,
        s if s == CREATOR_GROUP => group,
        _ => None,
    };
    let sid = creator.map_or_else(|| ace.sid.clone(), <[u8]>::to_vec);
    out.extend(split(ace, sid, deeper | INHERITED));
}

/// The entry for the key itself. If that differs from `ace` in SID or mask, a second entry passes
/// `ace` on unchanged.
fn split(ace: &Ace, sid: Vec<u8>, flags: u8) -> Vec<Ace> {
    let mapped = if ace.kind == 0x11 { ace.mask } else { map_key(ace.mask) };
    if flags & INHERIT_ONLY != 0 || (sid == ace.sid && mapped == ace.mask) {
        return vec![Ace { flags, ..ace.clone() }];
    }
    let down = OBJECT_INHERIT | CONTAINER_INHERIT;
    let mut out = vec![Ace { flags: flags & !(down | NO_PROPAGATE), mask: mapped, sid, ..ace.clone() }];
    if flags & down != 0 {
        out.push(Ace { flags: flags | INHERIT_ONLY, ..ace.clone() });
    }
    out
}

impl Acl {
    fn bytes(&self) -> Vec<u8> {
        let mut out = vec![2, 0, 0, 0, self.aces.len() as u8, (self.aces.len() >> 8) as u8, 0, 0];
        for a in &self.aces {
            out.extend([a.kind, a.flags]);
            out.extend(((8 + a.sid.len() + a.condition.len()) as u16).to_le_bytes());
            out.extend(a.mask.to_le_bytes());
            out.extend(&a.sid);
            out.extend(&a.condition);
        }
        let len = out.len() as u16;
        out[2..4].copy_from_slice(&len.to_le_bytes());
        out
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn sids() {
        assert_eq!(sid("SY").unwrap(), [1, 1, 0, 0, 0, 0, 0, 5, 18, 0, 0, 0]);
        assert_eq!(sid("BA").unwrap(), [1, 2, 0, 0, 0, 0, 0, 5, 32, 0, 0, 0, 0x20, 2, 0, 0]);
        assert_eq!(sid("CO").unwrap(), CREATOR_OWNER);
        assert_eq!(sid("CG").unwrap(), CREATOR_GROUP);
        assert!(sid("ZZ").is_err() && sid("S-1-x").is_err());
    }

    #[test]
    fn binary_form() {
        let b = parse("O:SYG:SYD:P(A;CI;KA;;;SY)").unwrap().bytes();
        assert_eq!(b[..4], [1, 0, 0x04, 0x90]);
        let dacl = u32::from_le_bytes(b[16..20].try_into().unwrap()) as usize;
        assert_eq!(b[dacl..dacl + 8], [2, 0, 28, 0, 1, 0, 0, 0]);
        assert_eq!(b[dacl + 8..dacl + 16], [0, 2, 20, 0, 0x3f, 0, 0x0f, 0]);
        assert_eq!(b.len(), 20 + 28 + 12 + 12);
        let d = parse("O:LAD:AI(A;OICI;GA;;;CO)(D;;KR;;;WD)S:P(ML;;NW;;;HI)").unwrap();
        assert_eq!(from_bytes(&d.bytes()).unwrap(), d);
        assert!(from_bytes(&d.bytes()[..30]).is_err() && from_bytes(&[]).is_err());
    }

    #[test]
    fn conditions() {
        let d = parse("D:(XA;CI;KA;;;IU;(!(WIN://A)))(A;;KA;;;SY)").unwrap();
        let aces = &d.dacl.as_ref().unwrap().aces;
        assert_eq!((aces.len(), aces[0].kind), (2, 9));
        assert_eq!(aces[0].condition, b"artx\xf8\x0e\0\0\0W\0I\0N\0:\0/\0/\0A\0\xa2");
        assert_eq!(from_bytes(&d.bytes()).unwrap(), d);
        assert!(parse("D:(XA;;KA;;;SY;(@User.x == 1))").is_err());
    }

    #[test]
    fn generic_rights_of_an_own_entry() {
        let d = Descriptor::default().child_key(Some(&parse("O:SYG:SYD:P(A;CI;GR;;;WD)").unwrap()));
        assert_eq!(d, parse("O:SYG:SYD:P(A;;KR;;;WD)(A;CIIO;GR;;;WD)").unwrap());
    }

    #[test]
    fn sections() {
        let d = parse("O:S-1-5-80-1G:BAD:AI(A;;CCDC;;;WD)S:(ML;CI;NWNX;;;LW)").unwrap();
        assert_eq!(d.dacl.as_ref().unwrap().aces[0].mask, 3);
        assert_eq!((d.sacl.as_ref().unwrap().aces[0].kind, d.sacl.as_ref().unwrap().aces[0].mask), (0x11, 5));
        assert_eq!(parse("").unwrap(), Descriptor::default());
        assert!(parse("X:SY").is_err() && parse("junk").is_err() && parse("D:(A;;KA;;;SY").is_err());
    }

    #[test]
    fn inheritance() {
        let parent = parse("O:SYG:SYD:(A;CI;KR;;;BU)(A;CIIO;GA;;;CO)(A;;KA;;;BA)").unwrap();
        let child = parent.child_key(None);
        assert_eq!(child, parse("O:SYG:SYD:AI(A;CIID;KR;;;BU)(A;ID;KA;;;SY)(A;CIIOID;GA;;;CO)").unwrap());
        // it goes on unchanged one level further
        assert_eq!(child.child_key(None), child);
        let own = parse("O:BAD:P(A;;KA;;;BA)").unwrap();
        let child = parent.child_key(Some(&own));
        assert_eq!(child, parse("O:BAG:SYD:P(A;;KA;;;BA)").unwrap());
    }
}
