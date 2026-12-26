//! Riivolution mod packs, applied to a disc image for good: the result is a separate copy of
//! the game that any loader starts, with no SD card and nothing to run beside it.
use crate::disc::{Image, WbfsWriter};
use disc_riider::{
    builder::{PartitionAddError, WiiDiscBuilder, WiiPartitionDefinition},
    structs::{DiscHeader, SigType, Ticket, WiiPartType, TMD},
    Fst, FstNode, WiiIsoReader, WiiPartitionReadInfo,
};
use sha1::{Digest, Sha1};
use std::{
    borrow::Cow,
    collections::{BTreeMap, HashMap},
    fs,
    io::{self, Write},
    path::{Path, PathBuf},
};

type Params = Vec<(String, String)>;

#[derive(Clone, Debug)]
pub struct Choice {
    pub name: String,
    patches: Vec<(String, Params)>,
}
#[derive(Clone, Debug)]
pub struct Opt {
    pub name: String,
    pub choices: Vec<Choice>,
    /// 0 is off, 1 the first choice.
    pub selected: usize,
}
#[derive(Clone, Debug)]
enum Step {
    File { disc: String, external: String, resize: bool, create: bool, offset: u64, fileoffset: u64, length: u64 },
    Folder { disc: String, external: String, resize: bool, create: bool, recursive: bool, length: u64 },
    Memory { offset: u32, value: Vec<u8>, valuefile: String, original: Vec<u8>, ocarina: bool, search: bool, align: usize },
    Save,
}
/// One XML of a pack.
#[derive(Clone, Debug)]
pub struct Pack {
    base: PathBuf,
    dir: PathBuf, // of the XML, relative to base
    pub options: Vec<Opt>,
    patches: Vec<(String, String, Vec<Step>)>, // id, root, steps
}

fn other(e: impl std::fmt::Display) -> io::Error {
    io::Error::other(e.to_string())
}

fn number(s: Option<&str>) -> u64 {
    let s = s.unwrap_or("").trim();
    match s.strip_prefix("0x").or(s.strip_prefix("0X")) {
        Some(hex) => u64::from_str_radix(hex, 16).unwrap_or(0),
        None => s.parse().unwrap_or(0),
    }
}
fn yes(s: Option<&str>, default: bool) -> bool {
    s.map_or(default, |s| matches!(s.trim().as_bytes().first(), Some(b'1' | b't' | b'T' | b'y' | b'Y')))
}
fn hex(s: Option<&str>) -> io::Result<Vec<u8>> {
    let s = s.unwrap_or("").trim();
    let s = s.strip_prefix("0x").or(s.strip_prefix("0X")).unwrap_or(s).as_bytes();
    s.chunks(2)
        .map(|b| u8::from_str_radix(std::str::from_utf8(b).unwrap_or("?"), 16).map_err(|_| other("Bad memory patch")))
        .collect()
}

/// Mod packs are written by hand: put right what a strict reader refuses.
fn tidy(text: &str) -> String {
    let mut out = String::with_capacity(text.len());
    let mut rest = text.trim_start_matches(|c: char| c != '<');
    // Bare ampersands.
    while let Some(i) = rest.find('&') {
        out.push_str(&rest[..i]);
        let tail = &rest[i + 1..];
        let named = tail.find(';').is_some_and(|n| n > 0 && n < 8 && tail[..n].bytes().all(|c| c.is_ascii_alphanumeric() || c == b'#'));
        out.push_str(if named { "&" } else { "&amp;" });
        rest = tail;
    }
    out.push_str(rest);
    // Comments with "--" inside.
    let mut clean = String::with_capacity(out.len());
    let mut rest = out.as_str();
    while let Some(i) = rest.find("<!--") {
        clean.push_str(&rest[..i]);
        rest = rest[i + 4..].find("-->").map_or("", |n| &rest[i + 4 + n + 3..]);
    }
    clean.push_str(rest);
    // Stray bytes after the end.
    if let Some(i) = clean.rfind("</wiidisc>") {
        clean.truncate(i + 10);
    }
    clean
}

/// Reads an XML of the pack unpacked in `base`. None: it is for another game.
pub fn parse(base: &Path, xml: &Path, id: &str, version: u8, disc: u8) -> io::Result<Option<Pack>> {
    let raw = fs::read(xml)?;
    let text = tidy(&String::from_utf8_lossy(&raw));
    let doc = roxmltree::Document::parse(&text).map_err(|e| other(format!("The mod's XML cannot be read: {e}")))?;
    let root = doc.root_element();
    if !root.has_tag_name("wiidisc") {
        return Err(other("Not a Riivolution pack"));
    }
    let kids = |n: roxmltree::Node<'_, '_>, name: &'static str| -> Vec<roxmltree::NodeId> {
        n.children().filter(|c| c.has_tag_name(name)).map(|c| c.id()).collect()
    };
    let node = |i| doc.get_node(i).unwrap();
    let text_of = |n: roxmltree::Node, a: &str| n.attribute(a).unwrap_or("").to_owned();
    if let Some(&f) = kids(root, "id").first() {
        let f = node(f);
        let regions = kids(f, "region");
        let fits = f.attribute("game").is_none_or(|g| id.starts_with(g))
            && f.attribute("developer").is_none_or(|d| d == &id[4..6])
            && f.attribute("disc").is_none_or(|d| number(Some(d)) == disc as u64)
            && f.attribute("version").is_none_or(|v| number(Some(v)) == version as u64)
            && (regions.is_empty() || regions.iter().any(|&r| node(r).attribute("type") == Some(&id[3..4])));
        if !fits {
            return Ok(None);
        }
    }
    let params = |n: roxmltree::Node, outer: &Params| {
        let mut p: Params = kids(n, "param").iter().map(|&c| (text_of(node(c), "name"), text_of(node(c), "value"))).collect();
        p.extend(outer.iter().cloned()); // the innermost wins
        p
    };
    let mut options = vec![];
    for o in kids(root, "options") {
        let mut named: Vec<(String, Opt)> = vec![];
        for s in kids(node(o), "section") {
            for i in kids(node(s), "option") {
                let n = node(i);
                let outer = params(n, &vec![]);
                let choices = kids(n, "choice")
                    .iter()
                    .map(|&c| {
                        let c = node(c);
                        let mid = params(c, &outer);
                        let patches = kids(c, "patch").iter().map(|&p| (text_of(node(p), "id"), params(node(p), &mid))).collect();
                        Choice { name: text_of(c, "name"), patches }
                    })
                    .collect();
                let opt = Opt { name: text_of(n, "name"), choices, selected: number(n.attribute("default")) as usize };
                named.push((text_of(n, "id"), opt));
            }
        }
        for m in kids(node(o), "macros").into_iter().chain(kids(node(o), "macro")) {
            let m = node(m);
            if let Some((_, base)) = named.iter().find(|(i, _)| Some(i.as_str()) == m.attribute("id")) {
                let mut copy = base.clone();
                copy.name = text_of(m, "name");
                for c in &mut copy.choices {
                    for p in &mut c.patches {
                        p.1 = params(m, &p.1);
                    }
                }
                named.push((String::new(), copy));
            }
        }
        options.extend(named.into_iter().map(|(_, o)| o));
    }
    options.retain(|o| !o.choices.is_empty());
    for o in &mut options {
        o.selected = o.selected.min(o.choices.len());
    }
    // Adding a mod means wanting it: when everything is off, take the first choices.
    if options.iter().all(|o| o.selected == 0) {
        options.iter_mut().for_each(|o| o.selected = 1);
    }
    let mut patches = vec![];
    for p in kids(root, "patch") {
        let p = node(p);
        let mut steps = vec![];
        for n in p.children().filter(|n| n.is_element()) {
            let a = |k: &str| n.attribute(k);
            steps.push(match n.tag_name().name() {
                "file" => Step::File {
                    disc: text_of(n, "disc"),
                    external: text_of(n, "external"),
                    resize: yes(a("resize"), true),
                    create: yes(a("create"), false),
                    offset: number(a("offset")) & !3,
                    fileoffset: number(a("fileoffset")),
                    length: number(a("length")),
                },
                "folder" => Step::Folder {
                    disc: text_of(n, "disc"),
                    external: text_of(n, "external"),
                    resize: yes(a("resize"), true),
                    create: yes(a("create"), false),
                    recursive: yes(a("recursive"), true),
                    length: number(a("length")),
                },
                "memory" => Step::Memory {
                    offset: number(a("offset")) as u32,
                    value: hex(a("value"))?,
                    valuefile: text_of(n, "valuefile"),
                    original: hex(a("original"))?,
                    ocarina: yes(a("ocarina"), false),
                    search: yes(a("search"), false),
                    align: number(a("align")).max(1) as usize,
                },
                "savegame" => Step::Save,
                _ => continue,
            });
        }
        let folder = p.attribute("root").filter(|r| !r.is_empty()).or(root.attribute("root")).unwrap_or("");
        patches.push((text_of(p, "id"), folder.to_owned(), steps));
    }
    let dir = xml.parent().and_then(|d| d.strip_prefix(base).ok()).unwrap_or(Path::new("")).into();
    Ok(Some(Pack { base: base.into(), dir, options, patches }))
}

/// Finds a file of the pack whatever its letter case; never leaves the pack's folder.
fn locate(base: &Path, from: &[String], path: &str) -> Option<(PathBuf, Vec<String>)> {
    let mut parts: Vec<String> = if path.starts_with('/') { vec![] } else { from.to_vec() };
    for p in path.split('/').filter(|p| !p.is_empty() && *p != ".") {
        if p == ".." {
            parts.pop()?;
        } else if p.contains('\\') || p.contains(':') || p.bytes().all(|b| b == b'.') {
            return None;
        } else {
            parts.push(p.to_owned());
        }
    }
    let mut real = base.to_owned();
    for p in &parts {
        let exact = real.join(p);
        real = if exact.symlink_metadata().is_ok() {
            exact
        } else {
            fs::read_dir(&real).ok()?.flatten().find(|e| e.file_name().to_string_lossy().to_lowercase() == p.to_lowercase())?.path()
        };
        if real.symlink_metadata().ok()?.is_symlink() {
            return None;
        }
    }
    Some((real, parts))
}

struct Op {
    file: PathBuf,
    offset: u64,
    skip: u64,
    size: u64,
    resize: bool,
}
impl Op {
    fn apply(&self, data: &mut Vec<u8>) -> io::Result<()> {
        let new = fs::read(&self.file)?;
        let new = &new[(self.skip as usize).min(new.len())..];
        let (start, end) = (self.offset as usize, (self.offset + self.size) as usize);
        if self.resize || data.len() < end {
            data.resize(end, 0);
        }
        let n = new.len().min(end - start);
        data[start..start + n].copy_from_slice(&new[..n]);
        data[start + n..end].fill(0);
        Ok(())
    }
}

/// What the chosen options change on one disc.
#[derive(Default)]
pub struct Changes {
    files: HashMap<String, Vec<Op>>, // by lower-case path; "" is main.dol
    added: Vec<String>,
    memory: Vec<(u32, Vec<u8>, Vec<u8>, bool, bool, usize)>,
    own_save: bool,
}

fn files_of(nodes: &[FstNode], prefix: &str, out: &mut Vec<String>) {
    for n in nodes {
        let path = format!("{prefix}/{}", n.get_name());
        match n {
            FstNode::Directory { files, .. } => files_of(files, &path, out),
            FstNode::File { .. } => out.push(path),
        }
    }
}

/// The disc's files, to look up the names a pack uses.
struct Names {
    paths: BTreeMap<String, String>, // lower case -> real
    first: HashMap<String, String>,  // name alone, lower case -> path, lower case
}
impl Names {
    fn new(fst: &Fst) -> Self {
        let mut all = vec![];
        files_of(fst.get_entries(), "", &mut all);
        let mut names = Names { paths: BTreeMap::new(), first: HashMap::new() };
        for p in all {
            let low = p.to_lowercase();
            names.first.entry(low.rsplit('/').next().unwrap().into()).or_insert(low.clone());
            names.paths.insert(low, p);
        }
        names
    }
}

impl Changes {
    fn collect(packs: &[Pack], id: &str, names: &mut Names) -> io::Result<Self> {
        let mut all = Changes::default();
        for pack in packs {
            let xml_dir: Vec<String> = pack.dir.components().map(|c| c.as_os_str().to_string_lossy().into()).collect();
            for (patch, params) in pack.options.iter().filter_map(|o| o.choices.get(o.selected.checked_sub(1)?)).flat_map(|c| &c.patches) {
                let Some((_, root, steps)) = pack.patches.iter().find(|p| p.0 == *patch) else { continue };
                let fill = |s: &str| {
                    let mut s = s.replace("{$__gameid}", &id[..3]).replace("{$__region}", &id[3..4]).replace("{$__maker}", &id[4..6]);
                    for (k, v) in params {
                        s = s.replace(&format!("{{${k}}}"), v);
                    }
                    s
                };
                let root = fill(root);
                let from = if root.is_empty() {
                    xml_dir.clone()
                } else {
                    // The folder may be missing when the patch has no files.
                    locate(&pack.base, &xml_dir, &root).map_or_else(|| vec!["\0".into()], |r| r.1)
                };
                for step in steps {
                    match step {
                        Step::File { disc, external, resize, create, offset, fileoffset, length } => {
                            if let Some((file, _)) = locate(&pack.base, &from, &fill(external)) {
                                all.file(names, &fill(disc), file, *offset, *fileoffset, *length, *resize, *create)?;
                            }
                        }
                        Step::Folder { disc, external, resize, create, recursive, length } => {
                            if let Some((dir, _)) = locate(&pack.base, &from, &fill(external)) {
                                let depth = if *recursive { usize::MAX } else { 1 };
                                for e in walkdir::WalkDir::new(&dir).min_depth(1).max_depth(depth).sort_by_file_name() {
                                    let e = e.map_err(other)?;
                                    if !e.file_type().is_file() {
                                        continue;
                                    }
                                    let inner = e.path().strip_prefix(&dir).unwrap().to_string_lossy().replace('\\', "/");
                                    let disc = fill(disc);
                                    let target = if disc.is_empty() { inner } else { format!("{}/{inner}", disc.trim_end_matches('/')) };
                                    all.file(names, &target, e.path().into(), 0, 0, *length, *resize, *create)?;
                                }
                            }
                        }
                        Step::Memory { offset, value, valuefile, original, ocarina, search, align } => {
                            let value = if valuefile.is_empty() {
                                value.clone()
                            } else {
                                match locate(&pack.base, &from, &fill(valuefile)) {
                                    Some((f, _)) => fs::read(f)?,
                                    None => continue,
                                }
                            };
                            if !value.is_empty() {
                                all.memory.push((*offset | 0x8000_0000, value, original.clone(), *ocarina, *search, *align));
                            }
                        }
                        Step::Save => all.own_save = true,
                    }
                }
            }
        }
        if all.files.is_empty() && all.memory.is_empty() {
            return Err(other("This mod changes nothing in your version of the game"));
        }
        Ok(all)
    }

    #[allow(clippy::too_many_arguments)]
    fn file(&mut self, names: &mut Names, disc: &str, file: PathBuf, offset: u64, skip: u64, length: u64, resize: bool, create: bool) -> io::Result<()> {
        let meta = fs::metadata(&file)?;
        if !meta.is_file() {
            return Ok(());
        }
        let left = meta.len().saturating_sub(skip);
        let size = if length == 0 { left } else { length };
        if offset + size > 0xffff_ffff {
            return Err(other("The mod has a file too large for a Wii disc"));
        }
        let low = disc.to_lowercase();
        let key = if disc.starts_with('/') {
            let clean = low.split('/').filter(|p| !p.is_empty()).fold(String::new(), |s, p| s + "/" + p);
            if !names.paths.contains_key(&clean) {
                if !create {
                    return Ok(());
                }
                let real = disc.split('/').filter(|p| !p.is_empty()).fold(String::new(), |s, p| s + "/" + p);
                names.paths.insert(clean.clone(), real.clone());
                self.added.push(real);
            }
            clean
        } else if low == "main.dol" {
            String::new()
        } else {
            match names.first.get(&low) {
                Some(p) => p.clone(),
                None => return Ok(()),
            }
        };
        self.files.entry(key).or_default().push(Op { file, offset, skip, size, resize });
        Ok(())
    }

    /// Memory patches become part of main.dol, which is where that memory comes from.
    fn dol(&self, dol: &mut Vec<u8>) -> io::Result<()> {
        let mut loose: Vec<(u32, Vec<u8>)> = vec![];
        for (at, value, original, ocarina, search, align) in &self.memory {
            let parts = sections(dol)?;
            if *ocarina || *search {
                let pattern = if *ocarina { value } else { original };
                let step = if *ocarina { 4 } else { *align };
                if pattern.is_empty() {
                    continue;
                }
                let hit = parts.iter().find_map(|s| {
                    let data = &dol[s.file..s.file + s.size];
                    (0..data.len().saturating_sub(pattern.len() - 1)).step_by(step).find(|&i| data[i..].starts_with(pattern)).map(|i| (s, i))
                });
                let Some((s, i)) = hit else { continue };
                if *search {
                    let end = (s.file + i + value.len()).min(s.file + s.size);
                    dol[s.file + i..end].copy_from_slice(&value[..end - s.file - i]);
                } else {
                    let blr = (i..s.size.saturating_sub(3)).step_by(4).find(|&j| dol[s.file + j..][..4] == [0x4e, 0x80, 0, 0x20]);
                    if let Some(j) = blr {
                        let jump = (at.wrapping_sub(s.start + j as u32) & 0x03ff_fffc) | 0x4800_0000;
                        dol[s.file + j..][..4].copy_from_slice(&jump.to_be_bytes());
                    }
                }
                continue;
            }
            let place = |a: u32| parts.iter().find(|s| a >= s.start && a - s.start < s.size as u32).map(|s| s.file + (a - s.start) as usize);
            let same = original.iter().enumerate().all(|(i, b)| place(at + i as u32).is_some_and(|p| dol[p] == *b));
            if !same {
                continue; // made for another version: Riivolution leaves it alone too
            }
            let bss = u32::from_be_bytes(dol[0xd8..0xdc].try_into().unwrap());
            let bss_end = bss.saturating_add(u32::from_be_bytes(dol[0xdc..0xe0].try_into().unwrap()));
            for (i, b) in value.iter().enumerate() {
                let a = at + i as u32;
                if let Some(p) = place(a) {
                    dol[p] = *b;
                } else if a < bss || a >= bss_end {
                    match loose.last_mut() {
                        Some((s, v)) if *s + v.len() as u32 == a => v.push(*b),
                        _ => loose.push((a, vec![*b])),
                    }
                } // the game clears its bss when it starts
            }
        }
        // Code outside the game's own memory: a new section for each stretch.
        let mut bytes: BTreeMap<u32, u8> = BTreeMap::new();
        for (a, v) in loose {
            for (i, b) in v.into_iter().enumerate() {
                bytes.insert(a + i as u32, b);
            }
        }
        let mut blocks: Vec<(u32, Vec<u8>)> = vec![];
        for (a, b) in bytes {
            let start = a & !31;
            let joined = matches!(blocks.last(), Some((s, v)) if start <= *s + v.len() as u32 + 0x400);
            if !joined {
                blocks.push((start, vec![]));
            }
            let (s, v) = blocks.last_mut().unwrap();
            v.resize(((a - *s) as usize + 32) & !31, 0);
            v[(a - *s) as usize] = b;
        }
        for (start, data) in blocks {
            let end = start + data.len() as u32;
            let clash = sections(dol)?.iter().any(|s| start < s.start + s.size as u32 && s.start < end);
            // Below is the system's memory, above the disc's own loader.
            if start < 0x8000_1800 || end > 0x8120_0000 || clash {
                return Err(other("This mod changes the game's memory in a way that a copy cannot hold"));
            }
            let word = |i: usize| u32::from_be_bytes(dol[i..i + 4].try_into().unwrap());
            let slot = (7..18).chain(0..7).find(|i| word(0x90 + i * 4) == 0).ok_or_else(|| other("No room for this mod's code in the game"))?;
            dol.resize(dol.len().next_multiple_of(32), 0);
            let file = dol.len() as u32;
            dol[slot * 4..][..4].copy_from_slice(&file.to_be_bytes());
            dol[0x48 + slot * 4..][..4].copy_from_slice(&start.to_be_bytes());
            dol[0x90 + slot * 4..][..4].copy_from_slice(&(data.len() as u32).to_be_bytes());
            dol.extend(data);
        }
        Ok(())
    }
}

struct Section {
    file: usize,
    start: u32,
    size: usize,
}
fn sections(dol: &[u8]) -> io::Result<Vec<Section>> {
    if dol.len() < 0x100 {
        return Err(other("Invalid main.dol"));
    }
    let word = |i: usize| u32::from_be_bytes(dol[i..i + 4].try_into().unwrap());
    let all: Vec<_> = (0..18)
        .map(|i| Section { file: word(i * 4) as usize, start: word(0x48 + i * 4), size: word(0x90 + i * 4) as usize })
        .filter(|s| s.size > 0)
        .collect();
    if all.iter().any(|s| s.file.checked_add(s.size).is_none_or(|e| e > dol.len())) {
        return Err(other("Invalid main.dol"));
    }
    Ok(all)
}

struct Patched<'a> {
    reader: &'a mut WiiIsoReader<Box<dyn Image>>,
    part: WiiPartitionReadInfo,
    source: HashMap<String, (u64, u32)>, // lower-case path -> place on the old disc
    fst: Fst,
    header: DiscHeader,
    bi2: Vec<u8>,
    dol: Vec<u8>,
    changes: Changes,
    buffer: Vec<u8>,
}
type Failure = PartitionAddError<io::Error>;
impl WiiPartitionDefinition<io::Error> for Patched<'_> {
    fn get_disc_header(&mut self) -> Result<DiscHeader, Failure> {
        Ok(self.header.clone())
    }
    fn get_bi2(&mut self) -> Result<Cow<'_, [u8]>, Failure> {
        Ok(Cow::Borrowed(&self.bi2))
    }
    fn get_apploader(&mut self) -> Result<Cow<'_, [u8]>, Failure> {
        Ok(self.part.read_apploader(self.reader)?.into())
    }
    fn get_fst(&mut self) -> Result<Fst, Failure> {
        Ok(self.fst.clone())
    }
    fn get_dol(&mut self) -> Result<Cow<'_, [u8]>, Failure> {
        Ok(Cow::Borrowed(&self.dol))
    }
    fn get_file_data(&mut self, path: &Vec<String>) -> Result<(Cow<'_, [u8]>, u32), Failure> {
        let key = path.iter().fold(String::new(), |s, p| s + "/" + &p.to_lowercase());
        self.buffer.clear();
        if let Some(&(at, len)) = self.source.get(&key) {
            self.part.get_crypto_reader(self.reader).read_into_vec(at, len as u64, &mut self.buffer)?;
        }
        for op in self.changes.files.get(&key).into_iter().flatten() {
            op.apply(&mut self.buffer)?;
        }
        Ok((Cow::Borrowed(&self.buffer), 0))
    }
}

fn places(nodes: &[FstNode], prefix: &str, out: &mut HashMap<String, (u64, u32)>) {
    for n in nodes {
        let path = format!("{prefix}/{}", n.get_name().to_lowercase());
        match n {
            FstNode::Directory { files, .. } => places(files, &path, out),
            FstNode::File { offset, length, .. } => {
                out.insert(path, (*offset, *length));
            }
        }
    }
}

/// A changed ticket or TMD gets the empty signature that every USB loader accepts.
fn fakesign(ticket: &mut Ticket) -> io::Result<()> {
    use binrw::BinWriterExt;
    ticket.sig_type = SigType::Rsa2048;
    ticket.sig = [0; 0x100];
    for i in 0..=u32::MAX {
        ticket.time_limits[7].time_limit = i; // limit 7 stays off
        let mut raw = io::Cursor::new(vec![]);
        raw.write_be(&*ticket).map_err(other)?;
        if Sha1::digest(&raw.get_ref()[0x140..0x2a4])[0] == 0 {
            return Ok(());
        }
    }
    Err(other("Could not sign the game"))
}

/// Id of the copy: same game, region and saves, but told apart by loaders. A mod with saves
/// of its own also gets another title, so it never touches the ones of the original.
fn new_id(id: &str, tag: &str, own_save: bool) -> String {
    let hash = Sha1::digest(format!("{id}/{tag}"));
    let set = b"ABCDEFGHJKLMNPQRSTUVWXYZ";
    let mut out: Vec<u8> = id.bytes().collect();
    out[4] = set[hash[0] as usize % set.len()];
    out[5] = b'0' + hash[1] % 10;
    if own_save {
        out[0] = if id.starts_with('Q') { b'Y' } else { b'Q' };
    }
    String::from_utf8(out).unwrap()
}

/// Writes a copy of the game with the packs applied into `out`. Returns its new ID.
pub fn build(image: Box<dyn Image>, packs: &[Pack], title: &str, tag: &str, out: &Path, progress: &mut dyn FnMut(u8)) -> io::Result<String> {
    let mut reader = WiiIsoReader::open(image).map_err(other)?;
    let data = reader.partitions().iter().find(|p| p.get_type() == WiiPartType::Data).cloned().ok_or_else(|| other("No game data on this disc"))?;
    let mut part = reader.open_partition(data).map_err(other)?;
    let id = String::from_utf8(reader.get_header().game_id.to_vec()).map_err(other)?;
    if !crate::incoming::valid_id(&id) {
        return Err(other("Invalid game ID"));
    }
    let mut fst = part.get_fst().clone();
    let mut names = Names::new(&fst);
    let changes = Changes::collect(packs, &id, &mut names)?;
    let mut source = HashMap::new();
    places(fst.get_entries(), "", &mut source);
    for path in &changes.added {
        // Folders that exist keep their own spelling.
        let (folder, name) = path.rsplit_once('/').unwrap();
        fst.add_node_path(folder, FstNode::create_file(name.into())).map_err(|_| other("The mod adds a file where the game has a folder"))?;
    }
    let mut dol = part.read_dol(&mut reader).map_err(other)?;
    for op in changes.files.get("").into_iter().flatten() {
        op.apply(&mut dol)?;
    }
    changes.dol(&mut dol)?;

    let new = new_id(&id, tag, changes.own_save);
    let mut header = part.get_encrypted_header().clone();
    let mut ticket = part.get_partition_header().ticket.clone();
    let mut tmd: TMD = part.read_tmd(&mut reader).map_err(other)?;
    if new[..4] != id[..4] {
        let four: [u8; 4] = new.as_bytes()[..4].try_into().unwrap();
        ticket.title_id[4..].copy_from_slice(&four);
        tmd.title_id_minor = four;
        fakesign(&mut ticket)?;
    }
    let title: String = title.chars().filter(|c| c.is_ascii() && !c.is_ascii_control()).take(60).collect();
    let mut outer = reader.get_header().clone();
    for h in [&mut header, &mut outer] {
        h.game_id.copy_from_slice(new.as_bytes());
        h.game_title = title.trim().into();
    }
    let region = *reader.get_region();
    let certs = part.read_certificates(&mut reader).map_err(other)?;
    let bi2 = part.read_bi2(&mut reader).map_err(other)?;
    let mut writer = WbfsWriter::create(out, &new);
    let mut builder = WiiDiscBuilder::create(&mut writer, outer, region);
    let mut patched = Patched { reader: &mut reader, part, source, fst, header, bi2, dol, changes, buffer: vec![] };
    builder.add_partition(WiiPartType::Data, ticket, tmd, certs, &mut patched, &mut |p| progress(p)).map_err(other)?;
    builder.finish().map_err(other)?;
    drop(builder);
    writer.flush()?;
    writer.finish()?;
    Ok(new)
}

/// Every file of the game partition with its contents' checksum, and main.dol under "".
#[cfg(test)]
pub fn listing(image: Box<dyn Image>) -> io::Result<(String, BTreeMap<String, (u32, u32)>, Vec<u8>)> {
    let mut reader = WiiIsoReader::open(image).map_err(other)?;
    let data = reader.partitions().iter().find(|p| p.get_type() == WiiPartType::Data).cloned().unwrap();
    let mut part = reader.open_partition(data).map_err(other)?;
    let mut all = HashMap::new();
    places(&part.get_fst().get_entries().clone(), "", &mut all);
    let (mut out, mut buf) = (BTreeMap::new(), vec![]);
    for (path, (at, len)) in all {
        buf.clear();
        part.get_crypto_reader(&mut reader).read_into_vec(at, len as u64, &mut buf).map_err(other)?;
        out.insert(path, (len, crc32fast::hash(&buf)));
    }
    let dol = part.read_dol(&mut reader).map_err(other)?;
    Ok((part.get_encrypted_header().game_title.clone(), out, dol))
}

/// MOD_GAME=<wbfs> MOD_PACK=<folder> MOD_OUT=<folder> cargo test --release real_game -- --ignored --nocapture
#[test]
#[ignore = "needs a game"]
fn real_game() {
    let var = |n: &str| PathBuf::from(std::env::var(n).unwrap());
    let game = crate::library::inspect(&var("MOD_GAME")).unwrap();
    let open = |g: &crate::library::Game| crate::disc::open(&g.source, &g.parts).unwrap();
    let t = std::time::Instant::now();
    let (title, before, dol) = listing(open(&game)).unwrap();
    println!("{} {title}: {} files, dol {} bytes, read in {:?}", game.id, before.len(), dol.len(), t.elapsed());
    for (p, (n, _)) in before.iter().take(12) {
        println!("  {p} {n}");
    }
    let Ok(pack) = std::env::var("MOD_PACK") else { return };
    let base = PathBuf::from(pack);
    let packs: Vec<Pack> = fs::read_dir(base.join("riivolution")).unwrap().flatten().filter(|e| e.path().extension().is_some_and(|x| x == "xml"))
        .filter_map(|e| parse(&base, &e.path(), &game.id, 0, 0).unwrap()).collect();
    let t = std::time::Instant::now();
    let id = build(open(&game), &packs, "Test mod", "test", &var("MOD_OUT"), &mut |_| {}).unwrap();
    println!("built {id} in {:?}", t.elapsed());
    let made = crate::library::inspect(&var("MOD_OUT").join(format!("{id}.wbfs"))).unwrap();
    let (title, after, new_dol) = listing(open(&made)).unwrap();
    println!("{title}: {} files, dol {} -> {}", after.len(), dol.len(), new_dol.len());
    for (p, v) in &after {
        match before.get(p) {
            None => println!("  added   {p} {v:?}"),
            Some(o) if o != v => println!("  changed {p} {o:?} -> {v:?}"),
            _ => (),
        }
    }
    assert!(before.keys().all(|p| after.contains_key(p)));
}
#[cfg(test)]
impl Pack {
    /// For the survey of real packs: memory patches and missing files worth a look.
    pub fn outside(&self) -> Option<String> {
        let mut notes = vec![];
        for (_, root, steps) in &self.patches {
            let dir: Vec<String> = self.dir.components().map(|c| c.as_os_str().to_string_lossy().into()).collect();
            let from = if root.is_empty() { dir } else { locate(&self.base, &dir, root).map_or(vec!["\0".into()], |r| r.1) };
            for s in steps {
                match s {
                    Step::Memory { offset, original, search: false, .. } if original.is_empty() => {
                        let a = offset | 0x8000_0000;
                        if !(0x8000_4000..0x8080_0000).contains(&a) { notes.push(format!("{a:08x}")) }
                    }
                    Step::File { external, .. } | Step::Folder { external, .. } if !external.contains("{$") && locate(&self.base, &from, external).is_none() => notes.push(format!("missing {external}")),
                    _ => (),
                }
            }
        }
        notes.truncate(4);
        (!notes.is_empty()).then(|| notes.join(" "))
    }
}
