//! Thin wrapper over the `zip` crate: read every entry in archive order, and write
//! a new archive with `mimetype` first and stored uncompressed (as EPUB requires).

use std::io::{Cursor, Read, Write};

use zip::write::SimpleFileOptions;
use zip::{CompressionMethod, ZipArchive, ZipWriter};

#[derive(Debug, Clone)]
pub struct ZipEntry {
    pub name: String,
    pub data: Vec<u8>,
    pub stored: bool,
}

pub fn read_zip(bytes: &[u8]) -> Result<Vec<ZipEntry>, String> {
    let mut archive = ZipArchive::new(Cursor::new(bytes)).map_err(|e| format!("Not a ZIP archive: {e}. Is this an .epub file?"))?;
    let mut out = Vec::with_capacity(archive.len());
    for i in 0..archive.len() {
        let mut file = archive.by_index(i).map_err(|e| format!("Corrupt ZIP entry #{i}: {e}"))?;
        let name = file.name().to_string();
        if name.ends_with('/') {
            continue; // directory entry
        }
        let stored = file.compression() == CompressionMethod::Stored;
        let mut data = Vec::with_capacity(file.size() as usize);
        file.read_to_end(&mut data).map_err(|e| format!("Cannot read ZIP entry {name}: {e}"))?;
        out.push(ZipEntry { name, data, stored });
    }
    Ok(out)
}

pub fn write_zip(entries: &[ZipEntry]) -> Result<Vec<u8>, String> {
    let cursor = Cursor::new(Vec::new());
    let mut writer = ZipWriter::new(cursor);
    let stored = SimpleFileOptions::default().compression_method(CompressionMethod::Stored);
    let deflated = SimpleFileOptions::default().compression_method(CompressionMethod::Deflated);

    let mut first = true;
    let ordered = entries.iter().filter(|e| e.name == "mimetype").chain(entries.iter().filter(|e| e.name != "mimetype"));
    for e in ordered {
        let is_mimetype = e.name == "mimetype";
        let opts = if is_mimetype { stored } else { deflated };
        writer.start_file(e.name.as_str(), opts).map_err(|err| format!("ZIP write error for {}: {err}", e.name))?;
        writer.write_all(&e.data).map_err(|err| format!("ZIP write error for {}: {err}", e.name))?;
        first = false;
    }
    let _ = first;
    let cursor = writer.finish().map_err(|e| format!("ZIP finalise error: {e}"))?;
    Ok(cursor.into_inner())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn roundtrip_keeps_mimetype_first_and_stored() {
        let entries = vec![
            ZipEntry { name: "OEBPS/a.txt".into(), data: b"hello".to_vec(), stored: false },
            ZipEntry { name: "mimetype".into(), data: b"application/epub+zip".to_vec(), stored: true },
            ZipEntry { name: "OEBPS/b.txt".into(), data: vec![b'x'; 5000], stored: false },
        ];
        let bytes = write_zip(&entries).unwrap();
        // local header of the first entry must be "mimetype", method 0
        assert_eq!(&bytes[30..38], b"mimetype");
        assert_eq!(u16::from_le_bytes([bytes[8], bytes[9]]), 0);
        let back = read_zip(&bytes).unwrap();
        assert_eq!(back[0].name, "mimetype");
        assert_eq!(back.len(), 3);
        assert_eq!(back.iter().find(|e| e.name == "OEBPS/b.txt").unwrap().data.len(), 5000);
    }

    #[test]
    fn rejects_non_zip() {
        assert!(read_zip(b"not a zip at all").is_err());
    }
}
