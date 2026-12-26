//! Wii disc images as plain disc data: reads WBFS and ISO, writes split WBFS files.
use crate::library::Part;
use std::{
    fs::{File, OpenOptions},
    io::{self, Read, Seek, SeekFrom, Write},
    path::{Path, PathBuf},
};

const HD: u64 = 512;
const BLOCK_SHIFT: u32 = 21; // 2 MiB, what every loader expects
const BLOCK: u64 = 1 << BLOCK_SHIFT;
const DISC_SECTORS: u64 = 143_432 * 2; // room for a double-layer disc, as in every WBFS
const DISC_SIZE: u64 = DISC_SECTORS * 0x8000;
const TABLE: u64 = HD + 0x100;
/// FAT32 cannot hold more in one file.
const PART: u64 = 0xffff_8000;

pub trait Image: Read + Seek + Send {}
impl<T: Read + Seek + Send> Image for T {}

fn seek(pos: &mut u64, len: u64, to: SeekFrom) -> io::Result<u64> {
    let next = match to {
        SeekFrom::Start(n) => Some(n),
        SeekFrom::Current(n) => pos.checked_add_signed(n),
        SeekFrom::End(n) => len.checked_add_signed(n),
    };
    *pos = next.ok_or(io::ErrorKind::InvalidInput)?;
    Ok(*pos)
}

struct WbfsReader {
    parts: Vec<(File, u64, u64)>, // file, start in it, size
    shift: u32,
    table: Vec<u16>,
    pos: u64,
}

fn read_parts(parts: &mut [(File, u64, u64)], mut at: u64, buf: &mut [u8]) -> io::Result<usize> {
    for (file, start, size) in parts {
        if at < *size {
            let n = buf.len().min((*size - at) as usize);
            file.seek(SeekFrom::Start(*start + at))?;
            return file.read(&mut buf[..n]);
        }
        at -= *size;
    }
    Ok(0)
}

fn read_exact_at(parts: &mut [(File, u64, u64)], mut at: u64, mut buf: &mut [u8]) -> io::Result<()> {
    while !buf.is_empty() {
        let n = read_parts(parts, at, buf)?;
        if n == 0 {
            return Err(io::ErrorKind::UnexpectedEof.into());
        }
        at += n as u64;
        buf = &mut buf[n..];
    }
    Ok(())
}

impl Read for WbfsReader {
    fn read(&mut self, buf: &mut [u8]) -> io::Result<usize> {
        let size = 1u64 << self.shift;
        let within = self.pos % size;
        let n = buf.len().min((size - within) as usize);
        let Some(&block) = self.table.get((self.pos >> self.shift) as usize) else {
            return Ok(0);
        };
        let n = if block == 0 {
            buf[..n].fill(0);
            n
        } else {
            let at = ((block as u64) << self.shift) + within;
            let got = read_parts(&mut self.parts, at, &mut buf[..n])?;
            if got == 0 && n > 0 {
                // A file cut after the last used sector: the rest is empty disc.
                buf[..n].fill(0);
                n
            } else {
                got
            }
        };
        self.pos += n as u64;
        Ok(n)
    }
}
impl Seek for WbfsReader {
    fn seek(&mut self, to: SeekFrom) -> io::Result<u64> {
        let len = (self.table.len() as u64) << self.shift;
        seek(&mut self.pos, len, to)
    }
}

/// Opens a prepared Wii game: the parts of a WBFS file, or an ISO.
pub fn open(source: &Path, parts: &[Part]) -> io::Result<Box<dyn Image>> {
    if parts.is_empty() || source.extension().is_some_and(|e| e.eq_ignore_ascii_case("iso")) {
        return Ok(Box::new(File::open(source)?));
    }
    let mut files = parts
        .iter()
        .map(|p| Ok((File::open(&p.path)?, p.start, p.size)))
        .collect::<io::Result<Vec<_>>>()?;
    let mut head = [0; 12];
    read_exact_at(&mut files, 0, &mut head)?;
    let (hd, shift) = (head[8] as u32, head[9] as u32);
    if &head[..4] != b"WBFS" || !(9..=16).contains(&hd) || !(15..=28).contains(&shift) {
        return Err(io::Error::other("Not a WBFS file"));
    }
    let mut raw = vec![0; (DISC_SIZE.div_ceil(1 << shift) * 2) as usize];
    read_exact_at(&mut files, (1 << hd) + 0x100, &mut raw)?;
    let table = raw.chunks(2).map(|b| u16::from_be_bytes([b[0], b[1]])).collect();
    Ok(Box::new(WbfsReader { parts: files, shift, table, pos: 0 }))
}

/// Disc data in, `<ID>.wbfs`, `<ID>.wbf1`… out. Blocks never written take no room.
pub struct WbfsWriter {
    dir: PathBuf,
    id: String,
    files: Vec<File>,
    table: Vec<u16>,
    used: u16,
    pos: u64,
}

impl WbfsWriter {
    pub fn create(dir: &Path, id: &str) -> Self {
        let table = vec![0; DISC_SIZE.div_ceil(BLOCK) as usize];
        Self { dir: dir.into(), id: id.into(), files: vec![], table, used: 0, pos: 0 }
    }

    fn raw(&mut self, mut at: u64, len: usize) -> io::Result<(&mut File, usize)> {
        let index = (at / PART) as usize;
        at %= PART;
        while self.files.len() <= index {
            let n = self.files.len();
            let ext = if n == 0 { "wbfs".into() } else { format!("wbf{n}") };
            let path = self.dir.join(format!("{}.{ext}", self.id));
            let file = OpenOptions::new().read(true).write(true).create_new(true).open(path)?;
            self.files.push(file);
        }
        let file = &mut self.files[index];
        file.seek(SeekFrom::Start(at))?;
        Ok((file, len.min((PART - at) as usize)))
    }

    fn write_raw(&mut self, mut at: u64, mut buf: &[u8]) -> io::Result<()> {
        while !buf.is_empty() {
            let (file, n) = self.raw(at, buf.len())?;
            file.write_all(&buf[..n])?;
            at += n as u64;
            buf = &buf[n..];
        }
        Ok(())
    }

    /// Writes the WBFS headers. `disc` is the start of the disc itself.
    pub fn finish(mut self) -> io::Result<u64> {
        let mut disc = vec![0; 0x100];
        self.seek(SeekFrom::Start(0))?;
        self.read_exact(&mut disc)?;
        let size = (self.used as u64 + 1) * BLOCK;
        // Loaders want whole blocks, the last part included.
        let last = ((size - 1) / PART) as usize;
        for i in 0..=last {
            self.raw(i as u64 * PART, 0)?;
            let len = if i == last { size - last as u64 * PART } else { PART };
            self.files[i].set_len(len)?;
        }
        let mut head = vec![0; TABLE as usize + self.table.len() * 2];
        head[..4].copy_from_slice(b"WBFS");
        head[4..8].copy_from_slice(&((size / HD) as u32).to_be_bytes());
        head[8] = 9;
        head[9] = BLOCK_SHIFT as u8;
        head[10] = 1;
        head[12] = 1; // disc slot 0 is taken
        head[HD as usize..TABLE as usize].copy_from_slice(&disc);
        for (i, block) in self.table.clone().into_iter().enumerate() {
            head[TABLE as usize + i * 2..][..2].copy_from_slice(&block.to_be_bytes());
        }
        self.write_raw(0, &head)?;
        for file in &self.files {
            file.sync_all()?;
        }
        Ok(size)
    }
}

impl Read for WbfsWriter {
    fn read(&mut self, buf: &mut [u8]) -> io::Result<usize> {
        let within = self.pos % BLOCK;
        let n = buf.len().min((BLOCK - within) as usize);
        let Some(&block) = self.table.get((self.pos / BLOCK) as usize) else {
            return Ok(0);
        };
        buf[..n].fill(0);
        if block != 0 {
            let mut done = 0;
            while done < n {
                let at = block as u64 * BLOCK + within + done as u64;
                let (file, len) = self.raw(at, n - done)?;
                match file.read(&mut buf[done..done + len])? {
                    0 => break, // not written yet
                    got => done += got,
                }
            }
        }
        self.pos += n as u64;
        Ok(n)
    }
}
impl Write for WbfsWriter {
    fn write(&mut self, buf: &[u8]) -> io::Result<usize> {
        let within = self.pos % BLOCK;
        let n = buf.len().min((BLOCK - within) as usize);
        let index = (self.pos / BLOCK) as usize;
        let Some(&block) = self.table.get(index) else {
            return Err(io::Error::other("The game does not fit on a Wii disc"));
        };
        let block = if block != 0 {
            block
        } else {
            self.used += 1;
            self.table[index] = self.used;
            self.used
        };
        self.write_raw(block as u64 * BLOCK + within, &buf[..n])?;
        self.pos += n as u64;
        Ok(n)
    }
    fn flush(&mut self) -> io::Result<()> {
        Ok(())
    }
}
impl Seek for WbfsWriter {
    fn seek(&mut self, to: SeekFrom) -> io::Result<u64> {
        seek(&mut self.pos, DISC_SIZE, to)
    }
}

#[test]
fn wbfs_round_trip() {
    let dir = tempfile::tempdir().unwrap();
    let mut out = WbfsWriter::create(dir.path(), "TEST01");
    let mut head = vec![0; 0x100];
    head[..6].copy_from_slice(b"TEST01");
    head[24..28].copy_from_slice(&[0x5d, 0x1c, 0x9e, 0xa3]);
    out.write_all(&head).unwrap();
    out.seek(SeekFrom::Start(5 * BLOCK - 3)).unwrap();
    out.write_all(b"across blocks").unwrap();
    assert_eq!(out.finish().unwrap(), 4 * BLOCK);
    let game = crate::library::inspect(&dir.path().join("TEST01.wbfs")).unwrap();
    assert_eq!((game.id.as_str(), game.state, game.size), ("TEST01", "ready", 4 * BLOCK));
    let mut image = open(&game.source, &game.parts).unwrap();
    image.seek(SeekFrom::Start(5 * BLOCK - 4)).unwrap();
    let mut got = [9; 15];
    image.read_exact(&mut got).unwrap();
    assert_eq!(&got, b"\0across blocks\0");
}
