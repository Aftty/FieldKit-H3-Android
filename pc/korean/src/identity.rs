// Compare opaque language records. Only the English slot (index 1) may differ.
// Every remaining byte, including reference indices, must match on both sides.
use super::Key;
use sha2::{Digest, Sha256};
const LANGS: usize = 10;
const EN: usize = 1;

fn word(b: &[u8], at: usize) -> Option<usize> {
    Some(u32::from_le_bytes(b.get(at..at + 4)?.try_into().ok()?) as usize)
}
fn add(h: &mut Sha256, b: &[u8]) {
    h.update((b.len() as u64).to_le_bytes());
    h.update(b);
}
fn locr(b: &[u8], h: &mut Sha256) -> Option<()> {
    let header = 1 + 4 * LANGS;
    if word(b, 1)? != header || b[0] > 1 {
        return None;
    }
    h.update([b[0]]);
    let mut keys = Vec::new();
    let mut corroborated = false;
    for lang in 0..LANGS {
        let start = word(b, 1 + 4 * lang)?;
        let end = if lang + 1 == LANGS {
            b.len()
        } else {
            word(b, 5 + 4 * lang)?
        };
        let block = b.get(start..end)?;
        let count = word(block, 0)?;
        if count == 0 || count > block.len() / 9 || (lang != 0 && count != keys.len()) {
            return None;
        }
        let mut pos = 4;
        for i in 0..count {
            let key = word(block, pos)?;
            if lang == 0 {
                keys.push(key)
            } else if keys[i] != key {
                return None;
            }
            let len = word(block, pos + 4)?;
            if lang > EN && len > 0 {
                corroborated = true;
            }
            pos += 8 + len;
            if *block.get(pos)? != 0 {
                return None;
            }
            pos += 1;
        }
        if pos != block.len() {
            return None;
        }
        // The English key sequence was checked above. Its values and the
        // absolute offsets of following languages are the only variables.
        if lang != EN {
            add(h, block);
        }
    }
    corroborated.then_some(())
}
fn dlge(b: &[u8], h: &mut Sha256) -> Option<()> {
    let mut pos = 8;
    let mut start = 0;
    let mut evidence = false;
    let mut groups = 0;
    let mut waves = 0;
    let mut root = 0;
    while pos + 2 < b.len() {
        let tag = b[pos];
        if matches!(tag, 2..=4) {
            // The pack uses a single weight or selector per child in
            // random/switch nodes. Never walk a different record size.
            let count = word(b, pos + 9)?;
            let step = if tag == 4 { 6 } else { 10 };
            if waves == 0 || count == 0 || count > (b.len() - pos) / step || groups >= 4096 {
                return None;
            }
            pos += 13;
            for _ in 0..count {
                if tag != 4 && word(b, pos + 2)? != 1 {
                    return None;
                }
                pos += step;
            }
            root = ((tag as usize) << 12) | groups;
            groups += 1;
            continue;
        }
        if tag != 1 || waves >= 4096 {
            return None;
        }
        root = 0x1000 | waves;
        waves += 1;
        // WavFile: tag, wav name, default, then two reference indices and
        // a length-prefixed subtitle for each language.
        pos += 13;
        for lang in 0..LANGS {
            pos += 8;
            let len = word(b, pos)?;
            let end = pos + 4 + len;
            if end > b.len() {
                return None;
            }
            if lang == EN {
                add(h, b.get(start..pos)?);
                start = end;
            } else if lang > EN && len > 0 {
                evidence = true;
            }
            pos = end;
        }
    }
    if !evidence || start == 0 || pos + 2 != b.len() || b[pos..] != (root as u16).to_le_bytes() {
        return None;
    }
    add(h, &b[start..]);
    Some(())
}

// Match the export name of the Scaleform movie itself, never a string
// mentioned by another movie, a filename or an assumed Mac resource ID.
fn english_font(b: &[u8]) -> Option<()> {
    if b.get(..4)? != b"BIN1" || b.get(16..24)? != 68u64.to_le_bytes() {
        return None;
    }
    let movie = b.get(84..84 + word(b, 80)?)?;
    if movie.get(..3)? != b"GFX" || word(movie, 4)? != movie.len() {
        return None;
    }
    let rect_bits = 5 + 4 * usize::from(*movie.get(8)? >> 3);
    let p = 8 + rect_bits.div_ceil(8) + 4;
    let tag = u16::from_le_bytes(movie.get(p..p + 2)?.try_into().ok()?);
    if tag >> 6 != 1000 || tag & 63 == 63 {
        return None;
    }
    let data = movie.get(p + 2..p + 2 + usize::from(tag & 63))?;
    let name = 9 + usize::from(*data.get(8)?);
    if data.get(name..name + 9)? != b"\x08fonts_en" {
        return None;
    }
    Some(())
}
pub fn key(ty: &str, b: &[u8], flags: &[u8]) -> Option<Key> {
    let mut h = Sha256::new();
    add(&mut h, flags);
    match ty {
        "LOCR" => locr(b, &mut h)?,
        "DLGE" => dlge(b, &mut h)?,
        "GFXF" if flags.is_empty() => english_font(b)?,
        _ => return None,
    }
    Some((ty.to_owned(), h.finalize().into()))
}

#[cfg(test)]
mod tests {
    use super::*;
    fn put(b: &mut Vec<u8>, n: u32) {
        b.extend(n.to_le_bytes());
    }

    fn local(english: &[u8], other: u8) -> Vec<u8> {
        let mut b = vec![0; 41];
        for i in 0..10 {
            let start = b.len() as u32;
            b[1 + 4 * i..5 + 4 * i].copy_from_slice(&start.to_le_bytes());
            put(&mut b, 1);
            put(&mut b, 345);
            let bytes = if i == EN {
                english
            } else {
                std::slice::from_ref(&other)
            };
            put(&mut b, bytes.len() as u32);
            b.extend(bytes);
            b.push(0);
        }
        b
    }

    fn dialogue(english: &[u8], other: u8) -> Vec<u8> {
        let mut b = vec![0; 8];
        for wav in 1..=2 {
            b.push(1);
            put(&mut b, wav);
            put(&mut b, 999);
            put(&mut b, 0);
            for i in 0..10 {
                put(&mut b, 2);
                put(&mut b, 3);
                let text = if i == EN {
                    english
                } else {
                    std::slice::from_ref(&other)
                };
                put(&mut b, text.len() as u32);
                b.extend(text);
            }
        }
        b.push(2);
        put(&mut b, 0);
        put(&mut b, 0);
        put(&mut b, 2);
        for i in 0..2 {
            b.extend([i, 16]);
            put(&mut b, 1);
            put(&mut b, 55);
        }
        b.extend([0, 32]);
        b
    }

    #[test]
    fn only_the_english_slot_can_change() {
        for (ty, make) in [
            ("LOCR", local as fn(&[u8], u8) -> Vec<u8>),
            ("DLGE", dialogue),
        ] {
            let b = make(b"original", 5);
            let k = key(ty, &b, &[9]).unwrap();
            assert_eq!(Some(k.clone()), key(ty, &make(b"ko", 5), &[9]));
            assert_ne!(Some(k.clone()), key(ty, &make(b"ko", 6), &[9]));
            assert_ne!(Some(k), key(ty, &b, &[8]));
            for end in 0..b.len() {
                assert!(key(ty, &b[..end], &[]).is_none());
            }
        }
        let mut bad = local(b"a", 5);
        let at = word(&bad, 5).unwrap() + 4;
        bad[at] ^= 1;
        assert!(key("LOCR", &bad, &[]).is_none());
        bad[1..5].copy_from_slice(&u32::MAX.to_le_bytes());
        assert!(key("LOCR", &bad, &[]).is_none());
        let mut silent = dialogue(b"a", 5);
        silent[8] = 3;
        assert!(key("DLGE", &silent, &[]).is_none());
    }

    #[test]
    fn only_the_exported_english_movie_without_references() {
        let mut b = vec![0; 127];
        b[..4].copy_from_slice(b"BIN1");
        b[16] = 68;
        b[80] = 43;
        b[84..87].copy_from_slice(b"GFX");
        b[88] = 43;
        b[92] = 0x78;
        b[105..107].copy_from_slice(&0xfa14u16.to_le_bytes());
        b[116..125].copy_from_slice(b"\x08fonts_en");
        assert!(key("GFXF", &b, &[]).is_some());
        assert!(key("GFXF", &b, &[0]).is_none());
        b[116] = 7;
        assert!(key("GFXF", &b, &[]).is_none());
        b[116] = 8;
        b[105] = 0;
        assert!(key("GFXF", &b, &[]).is_none());
    }

    #[test]
    fn direct_mode_drops_ambiguous_unchanged_and_unrelated_rows() -> super::super::Result<()> {
        use super::super::*;
        let keep = std::env::var_os("FIELDKIT_DIRECT_OUT").map(PathBuf::from);
        let dir = keep.clone().unwrap_or_else(|| {
            std::env::temp_dir().join(format!("fk-direct-{}", std::process::id()))
        });
        fs::create_dir(&dir)?;
        let app = dir.join("Hitman WOA.app");
        let mac = app.join("Contents/Resources");
        let ko = dir.join("Korean");
        let out = dir.join("FieldKit-KO");
        for p in [&mac, &ko, &app.join("Contents/MacOS")] {
            fs::create_dir_all(p)?;
        }
        fs::write(mac.join("steam_appid.txt"), b"1659040")?;
        fs::write(
            mac.join("packagedefinition.txt"),
            b"@partition name=alpha patchlevel=1\r\n",
        )?;
        fs::write(app.join("Contents/MacOS/Hitman WOA"), b"MOCK")?;
        let write = |path: PathBuf, level: usize, rows: Vec<(u32, Vec<u8>)>| -> Result<()> {
            let mut builder = PackageBuilder::new(0, ChunkType::Standard);
            if level > 0 {
                builder.with_patch_id(&PatchId::Patch(level));
            }
            for (id, data) in rows {
                let id = Id::from_hex_string(&format!("{id:016x}"))?;
                builder.with_resource(PackageResourceBuilder::from_memory(
                    id, "LOCR", data, None, false,
                )?);
            }
            builder.build_to_file(PackageVersion::RPKGv2, path)?;
            Ok(())
        };
        write(
            ko.join("chunk0patch70.rpkg"),
            70,
            vec![
                (1, local(b"first", 1)),
                (2, local(b"second", 2)),
                (3, local(b"third", 3)),
                (4, local(b"conflict", 3)),
                (5, local(b"same", 4)),
            ],
        )?;
        write(
            mac.join("chunk0part1.rpkg"),
            0,
            vec![
                (10, local(b"old", 9)),
                (11, local(b"A", 2)),
                (12, local(b"B", 2)),
                (13, local(b"C", 3)),
                (14, local(b"same", 4)),
            ],
        )?;
        assert!(convert(&app, None, &ko, &out).is_err());
        assert!(!out.exists());
        write(
            mac.join("chunk0patch1.rpkg"),
            1,
            vec![(10, local(b"new", 1))],
        )?;
        assert_eq!(convert(&app, None, &ko, &out)?, 1);
        let pack = ResourcePackage::from_file(&out.join("chunk0patch2.rpkg"))?;
        assert_eq!(pack.resources().len(), 1);
        assert_eq!(
            pack.read_resource(&Id::from_hex_string("0a")?)?,
            local(b"first", 1)
        );
        if keep.is_none() {
            fs::remove_dir_all(dir)?;
        }
        Ok(())
    }
}
