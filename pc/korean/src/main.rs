// Offline, data-only converter. Content matching approach inspired by
// Falkzera/hitman-mac-modding. Only unambiguous matches are emitted.
use rpkg_rs::resource::{
    package_builder::{PackageBuilder, PackageResourceBuilder},
    resource_package::{ChunkType, PackageVersion, ResourcePackage, ResourceReferenceFlags},
    resource_partition::PatchId,
    runtime_resource_id::RuntimeResourceID as Id,
};
use sha2::{Digest, Sha256};
use std::{
    collections::{BTreeMap, HashMap, HashSet},
    env,
    error::Error,
    fs, io,
    path::{Path, PathBuf},
};

mod identity;

type Result<T> = std::result::Result<T, Box<dyn Error>>;
type Key = (String, [u8; 32]);
type Translation = (String, Vec<u8>, Vec<u8>);
fn flags(refs: &[(Id, ResourceReferenceFlags)]) -> Vec<u8> {
    refs.iter().map(|(_, f)| f.as_byte()).collect()
}
struct MacEntry {
    chunk: u8,
    id: Id,
    refs: Vec<(Id, ResourceReferenceFlags)>,
    digest: [u8; 32],
}

fn file_sha(path: &Path) -> Result<String> {
    let mut hasher = Sha256::new();
    io::copy(&mut fs::File::open(path)?, &mut hasher)?;
    Ok(format!("{:x}", hasher.finalize()))
}

fn package_number(name: &str) -> Option<(u8, u16)> {
    let stem = name.strip_prefix("chunk")?.strip_suffix(".rpkg")?;
    let n = stem.chars().take_while(char::is_ascii_digit).count();
    let chunk = stem[..n].parse().ok()?;
    let suffix = &stem[n..];
    let patch = if suffix.is_empty() {
        0
    } else if let Some(part) = suffix.strip_prefix("part") {
        part.parse::<u16>().ok()?;
        0
    } else {
        suffix.strip_prefix("patch")?.parse().ok()?
    };
    Some((chunk, patch))
}

fn packages(dir: &Path) -> Result<Vec<(u16, u8, PathBuf)>> {
    let mut files = vec![];
    for item in fs::read_dir(dir)? {
        let item = item?;
        if !item.file_type()?.is_file() {
            continue;
        }
        if let Some((chunk, patch)) = package_number(&item.file_name().to_string_lossy()) {
            files.push((patch, chunk, item.path()));
        }
    }
    // Highest official patch takes precedence over the base file, including removals.
    files.sort_by(|a, b| b.cmp(a));
    Ok(files)
}

// The editor identifies fonts_en.swf in patch70. Other GFXF entries are unrelated UI assets.
const KO_FONT: &str = "00B8A5288E3707E1";
const KO_FONT_SHA: &str = "9653fb2274872227acff824062f364690d8e741219b4a79e3b0805f2c1f154ce";

fn patch_directory(input: &Path) -> PathBuf {
    for path in [
        "히트맨 3 한글패치/패치/기본판",
        "패치/기본판",
        "기본판",
        "Runtime",
    ] {
        let candidate = input.join(path);
        if candidate.join("chunk0patch70.rpkg").is_file() {
            return candidate;
        }
    }
    input.to_owned()
}

fn supported(t: &str) -> bool {
    matches!(t, "LOCR" | "DLGE")
}
fn translations(dir: &Path) -> Result<HashMap<Id, Translation>> {
    let mut data = HashMap::new();
    let dir = patch_directory(dir);
    if dir.file_name().is_some_and(|name| name == "n판") {
        return Err("n판은 대사 번호가 붙는 편집용입니다. 패치 폴더의 기본판을 선택하세요.".into());
    }
    let mut conflicts = HashSet::new();
    let mut repeated = 0;
    let mut files = 0;
    let mut skipped = 0usize;
    let mut used = 0u64;
    for (level, chunk, file) in packages(&dir)? {
        if level != 70 {
            continue;
        }
        files += 1;
        let package = ResourcePackage::from_file(&file)?;
        for (id, info) in package.resources() {
            let ty = info.data_type();
            if conflicts.contains(id) {
                continue;
            }
            let font = ty == "GFXF"
                && chunk == 0
                && id.to_hex_string() == KO_FONT
                && info.references().is_empty();
            if !supported(&ty) && !font {
                skipped += 1;
                continue;
            }
            used += u64::from(info.size());
            if used > 1024 * 1024 * 1024 {
                return Err("패치 크기 제한 1 GiB 초과".into());
            }
            let bytes = package.read_resource(id)?;
            if font && format!("{:x}", Sha256::digest(&bytes)) != KO_FONT_SHA {
                skipped += 1;
                continue;
            }
            let item = (ty, bytes, flags(info.references()));
            if let Some(other) = data.get(id) {
                if other != &item {
                    // A conflicting ID in chunks 10 and 28 must not pick a translation by file order.
                    data.remove(id);
                    conflicts.insert(*id);
                } else {
                    repeated += 1;
                }
            } else {
                data.insert(*id, item);
            }
        }
    }
    let text = data.values().filter(|(ty, ..)| supported(ty)).count();
    println!(
        "patch70 {files}개 · 텍스트 후보 {text}개 · 동일 중복 {repeated}개 · 충돌 ID {}개 제외 · 기타 제외 {skipped}개",
        conflicts.len()
    );
    println!(
        "기본판 한글 글꼴 후보 {}",
        if data.len() > text {
            "있음"
        } else {
            "없음"
        }
    );
    if text == 0 {
        return Err("chunkNpatch70.rpkg에 LOCR 또는 DLGE 번역이 없습니다.".into());
    }
    Ok(data)
}

fn source_keys(dir: &Path, translated: &HashMap<Id, Translation>) -> Result<HashMap<Id, Key>> {
    let mut english = HashMap::new();
    let mut seen = HashSet::new();
    for (level, chunk, file) in packages(dir)? {
        if level >= 70 {
            continue;
        }
        let package = ResourcePackage::from_file(&file)?;
        for (id, info) in package.resources() {
            let Some((ty, payload, _)) = translated.get(id) else {
                continue;
            };
            if !seen.insert(*id) || info.data_type() != *ty {
                continue;
            }
            if ty == "GFXF" && (chunk != 0 || !info.references().is_empty()) {
                continue;
            }
            let bytes = package.read_resource(id)?;
            if bytes == *payload || bytes.is_empty() {
                continue;
            }
            english.insert(*id, (ty.clone(), Sha256::digest(bytes).into()));
        }
        seen.extend(
            package
                .unneeded_resource_ids()
                .into_iter()
                .filter(|id| translated.contains_key(id))
                .copied(),
        );
    }
    Ok(english)
}

fn direct_keys(data: &HashMap<Id, Translation>) -> HashMap<Id, Key> {
    let keys: HashMap<_, _> = data
        .iter()
        .filter_map(|(id, (ty, b, flags))| Some((*id, identity::key(ty, b, flags)?)))
        .collect();
    let unique: HashSet<_> = keys.values().collect();
    println!(
        "구조 확인 {}개 · 서로 다른 비교 키 {}개 · 형식 또는 근거 부족 {}개",
        keys.len(),
        unique.len(),
        data.len() - keys.len()
    );
    keys
}

fn destinations(
    dir: &Path,
    keys: &HashSet<&Key>,
    direct: bool,
) -> Result<HashMap<Key, Option<MacEntry>>> {
    let need_font = keys.iter().any(|key| key.0 == "GFXF");
    let mut mac = HashMap::new();
    let mut seen = HashSet::new();
    for (level, chunk, file) in packages(dir)? {
        if level > 1 || chunk > 99 {
            return Err(
                "Mac 패치 레벨이 2 이상이거나 청크 번호가 다릅니다. 순정 빌드를 확인하세요.".into(),
            );
        }
        println!(
            "Mac 파일 검사 · {}",
            file.file_name().unwrap_or_default().to_string_lossy()
        );
        let package = ResourcePackage::from_file(&file)?;
        for (id, info) in package.resources() {
            let ty = info.data_type();
            if !seen.insert(*id) || !(supported(&ty) || (need_font && ty == "GFXF")) {
                continue;
            }
            if info.size() > 128 * 1024 * 1024 {
                continue;
            }
            let bytes = package.read_resource(id)?;
            let digest = Sha256::digest(&bytes).into();
            let key = if direct {
                let Some(k) = identity::key(&ty, &bytes, &flags(info.references())) else {
                    continue;
                };
                k
            } else {
                (ty, digest)
            };
            if !keys.contains(&key) {
                continue;
            }
            if key.0 == "GFXF" && (chunk != 0 || !info.references().is_empty()) {
                mac.insert(key, None);
                continue;
            }
            let target = MacEntry {
                chunk,
                id: *id,
                refs: info.references().clone(),
                digest,
            };
            mac.entry(key)
                .and_modify(|x| *x = None)
                .or_insert(Some(target));
        }
        seen.extend(package.unneeded_resource_ids().into_iter().copied());
    }
    Ok(mac)
}

fn convert(app: &Path, windows: Option<&Path>, patch: &Path, out: &Path) -> Result<usize> {
    let res = app.join("Contents/Resources");
    let exe = app.join("Contents/MacOS/Hitman WOA");
    let def = res.join("packagedefinition.txt");
    if out.exists() {
        return Err("새 출력 폴더를 지정하세요. 기존 폴더에는 쓰지 않습니다.".into());
    }
    if fs::read_to_string(res.join("steam_appid.txt"))?
        .trim_matches(|c: char| c.is_whitespace() || c == '\0' || c == '\u{feff}')
        != "1659040"
    {
        return Err("Steam macOS HITMAN 1659040 폴더를 확인하세요.".into());
    }
    let mut manifest = format!("FKH3-KO-1\t{}\t{}\n", file_sha(&exe)?, file_sha(&def)?);
    let mut localized = translations(patch)?;
    let total = localized.values().filter(|(ty, ..)| supported(ty)).count();
    let originals = if let Some(dir) = windows {
        println!("Windows 원본과 번역 자료 비교 중");
        source_keys(dir, &localized)?
    } else {
        direct_keys(&localized)
    };
    if originals.is_empty() {
        return Err("대조할 수 있는 번역이 없습니다. 패치와 게임 버전을 확인하세요.".into());
    }
    let mut unique = HashSet::new();
    let duplicates: HashSet<_> = originals.values().filter(|k| !unique.insert(*k)).collect();
    println!("Mac판 원본과 대조 중");
    let mut mac = destinations(&res, &unique, windows.is_none())?;
    let mut chunks: BTreeMap<u8, BTreeMap<String, PackageResourceBuilder>> = BTreeMap::new();
    let mut count = 0;
    let mut font = None;
    for (id, key) in &originals {
        if duplicates.contains(key) {
            continue;
        }
        let Some(Some(target)) = mac.remove(key) else {
            continue;
        };
        let (ty, bytes, _) = localized.remove(id).ok_or("번역 파일 색인 오류")?;
        if <[u8; 32]>::from(Sha256::digest(&bytes)) == target.digest {
            continue;
        }
        let mut resource = PackageResourceBuilder::from_memory(target.id, &ty, bytes, None, false)?;
        for (other, flags) in target.refs {
            resource.with_reference(other, flags);
        }
        chunks
            .entry(target.chunk)
            .or_default()
            .insert(target.id.to_hex_string(), resource);
        if ty == "GFXF" {
            font = Some(target.id);
        } else {
            count += 1;
        }
    }
    if count == 0 {
        return Err("일치하는 고유 자원이 없습니다. 두 판본의 버전을 확인하세요.".into());
    }
    if windows.is_none() {
        println!(
            "Mac 대조 완료 · 텍스트 {count}개 · 글꼴 {}",
            if font.is_some() { "있음" } else { "없음" }
        );
    }
    fs::create_dir(out)?;
    for (n, entries) in chunks {
        let kind = if n == 28 {
            ChunkType::Addon
        } else {
            ChunkType::Standard
        };
        let mut builder = PackageBuilder::new(n, kind);
        builder.with_patch_id(&PatchId::Patch(2));
        let expected = entries.len();
        for resource in entries.into_values() {
            builder.with_resource(resource);
        }
        let name = format!("chunk{n}patch2.rpkg");
        let path = out.join(&name);
        builder.build_to_file(PackageVersion::RPKGv2, &path)?;
        let check = ResourcePackage::from_file(&path)?;
        if check.resources().len() != expected {
            return Err("출력 파일 검증 실패".into());
        }
        if n == 0
            && let Some(id) = font
        {
            if format!("{:x}", Sha256::digest(check.read_resource(&id)?)) != KO_FONT_SHA {
                return Err("출력한 한글 글꼴 검증 실패".into());
            }
        }
        manifest += &format!(
            "{name}\t{}\t{}\n",
            fs::metadata(&path)?.len(),
            file_sha(&path)?
        );
    }
    // The installer rejects incomplete output if conversion was interrupted.
    fs::write(out.join("fieldkit-ko.tsv"), manifest)?;
    println!(
        "FKKO matched={count} total={total} font={}",
        font.is_some() as u8
    );
    println!(
        "변환 {count}개 / 후보 {total}개, 불일치·중복·변경 없음 {}개 제외",
        total - count
    );
    if font.is_some() {
        println!("한글 글꼴 포함 · 출력 확인. 게임 내 표시는 별도 확인하세요.");
    } else {
        println!(
            "주의 · 호환되는 글꼴을 찾지 못해 제외했습니다. 글자가 네모로 표시될 수 있습니다."
        );
    }
    Ok(count)
}

fn run() -> Result<()> {
    let mut paths: Vec<_> = env::args_os().skip(1).map(PathBuf::from).collect();
    if paths.first().is_some_and(|p| p == Path::new("--check")) {
        if paths.len() == 1 {
            println!("통합본 압축을 푼 폴더를 끌어 놓고 Enter를 누르세요.");
            let mut input = String::new();
            io::stdin().read_line(&mut input)?;
            let path = input.trim().trim_matches('"');
            if path.is_empty() {
                return Err("경로가 비어 있습니다.".into());
            }
            paths.push(PathBuf::from(path));
        }
        if paths.len() != 2 {
            return Err("fieldkit-ko --check <한글 패치 폴더>".into());
        }
        let pack = translations(&paths[1])?;
        direct_keys(&pack);
        println!("통합본 읽기 완료 · 게임 원본 대조와 변환은 Start.cmd에서 진행하세요.");
        return Ok(());
    }
    let legacy = paths.first().is_some_and(|p| p == Path::new("--windows"));
    if legacy {
        paths.remove(0);
    }
    if paths.is_empty() {
        println!(
            "FieldKit H3  |  한글 패치 변환기\n같은 버전의 게임과 사용 권한이 있는 번역 파일이 필요합니다."
        );
        for question in [
            "Mac판 Hitman WOA.app",
            "Windows 원본 Runtime",
            "한글 패치 통합본을 푼 폴더 또는 기본판 폴더",
        ] {
            if !legacy && question.starts_with("Windows") {
                continue;
            }
            println!("{question} 폴더를 끌어 놓고 Enter를 누르세요.");
            let mut line = String::new();
            io::stdin().read_line(&mut line)?;
            let path = line.trim().trim_matches('"');
            if path.is_empty() {
                return Err("경로가 비어 있습니다.".into());
            }
            paths.push(PathBuf::from(path));
        }
        paths.push(env::current_dir()?.join("FieldKit-KO"));
    }
    if paths.len() != 4 && (legacy || paths.len() != 3) {
        return Err(
            "fieldkit-ko <Hitman WOA.app> [Windows Runtime] <patch70 폴더> <새 출력 폴더>".into(),
        );
    }
    let runtime = |p: &Path| {
        if p.join("Runtime").is_dir() {
            p.join("Runtime")
        } else {
            p.to_owned()
        }
    };
    let out = paths.last().unwrap();
    let win = (paths.len() == 4).then(|| runtime(&paths[1]));
    convert(&paths[0], win.as_deref(), &paths[paths.len() - 2], out)?;
    println!(
        "생성 완료 · {} 폴더를 휴대폰으로 복사하세요.\n영상 자막은 변환하지 않습니다.",
        out.display()
    );
    Ok(())
}

fn main() {
    if let Err(e) = run() {
        eprintln!("처리 실패 · {e}");
        std::process::exit(1);
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn make(dir: &Path, name: &str, level: usize, rows: &[(u8, &str, &str)]) -> Result<()> {
        let mut builder = PackageBuilder::new(0, ChunkType::Standard);
        if level > 0 {
            builder.with_patch_id(&PatchId::Patch(level));
        }
        for &(number, ty, data) in rows {
            let id = Id::from_hex_string(&format!("{number:016x}"))?;
            builder.with_resource(PackageResourceBuilder::from_memory(
                id,
                ty,
                data.as_bytes().to_vec(),
                None,
                false,
            )?);
        }
        builder.build_to_file(PackageVersion::RPKGv2, dir.join(name))?;
        Ok(())
    }

    #[test]
    fn integrated_pack_skips_only_conflicting_ids() -> Result<()> {
        let root = env::temp_dir().join(format!("fk-integrated-{}", std::process::id()));
        let folder = root.join("히트맨 3 한글패치/패치/기본판");
        fs::create_dir_all(&folder)?;
        make(
            &folder,
            "chunk28patch70.rpkg",
            70,
            &[(1, "DLGE", "first"), (2, "LOCR", "same")],
        )?;
        make(
            &folder,
            "chunk10patch70.rpkg",
            70,
            &[(1, "DLGE", "second"), (2, "LOCR", "same")],
        )?;
        make(
            &folder,
            "chunk0patch70.rpkg",
            70,
            &[
                (1, "DLGE", "first"),
                (3, "LOCR", "keep"),
                (4, "GFXF", "other"),
            ],
        )?;
        let data = translations(&root)?;
        assert_eq!(data.len(), 2);
        assert!(!data.contains_key(&Id::from_hex_string("01")?));
        assert_eq!(data[&Id::from_hex_string("02")?].1, b"same");
        assert_eq!(data[&Id::from_hex_string("03")?].1, b"keep");
        assert!(translations(&folder.with_file_name("n판")).is_err());
        fs::remove_dir_all(root)?;
        Ok(())
    }
    #[test]
    fn remap_only_unique_latest_resource() -> Result<()> {
        let keep = env::var_os("FIELDKIT_TEST_OUT").map(PathBuf::from);
        let dir = keep
            .clone()
            .unwrap_or_else(|| env::temp_dir().join(format!("fk-test-{}", std::process::id())));
        fs::create_dir(&dir)?;
        let app = dir.join("Hitman WOA.app");
        let res = app.join("Contents/Resources");
        let win = dir.join("Runtime");
        let ko = dir.join("Korean");
        let out = dir.join("FieldKit-KO");
        for d in [&res, &win, &ko, &app.join("Contents/MacOS")] {
            fs::create_dir_all(d)?;
        }
        fs::write(res.join("steam_appid.txt"), b"1659040\r\n")?;
        fs::write(
            res.join("packagedefinition.txt"),
            b"@partition name=alpha patchlevel=1\r\n@partition name=beta patchlevel=0\r\n",
        )?;
        fs::write(app.join("Contents/MacOS/Hitman WOA"), b"TEST ONLY")?;
        make(
            &win,
            "chunk0.rpkg",
            0,
            &[
                (1, "LOCR", "OLD"),
                (2, "DLGE", "ambiguous"),
                (3, "LOCR", "no match"),
            ],
        )?;
        make(&win, "chunk0patch9.rpkg", 9, &[(1, "LOCR", "older")])?;
        make(&win, "chunk0patch10.rpkg", 10, &[(1, "LOCR", "New")])?;
        make(
            &ko,
            "chunk0patch70.rpkg",
            70,
            &[
                (1, "LOCR", "한국어"),
                (2, "DLGE", "중복"),
                (3, "LOCR", "누락"),
                (4, "RTLV", "제외"),
            ],
        )?;
        make(
            &res,
            "chunk0part1.rpkg",
            0,
            &[
                (10, "LOCR", "OLD"),
                (11, "DLGE", "ambiguous"),
                (12, "DLGE", "ambiguous"),
            ],
        )?;
        assert!(convert(&app, Some(&win), &ko, &out).is_err());
        assert!(!out.exists());
        make(&res, "chunk0patch1.rpkg", 1, &[(10, "LOCR", "New")])?;
        assert_eq!(convert(&app, Some(&win), &ko, &out)?, 1);
        let installed = ResourcePackage::from_file(&out.join("chunk0patch2.rpkg"))?;
        assert_eq!(
            installed.read_resource(&Id::from_hex_string("000000000000000a")?)?,
            "한국어".as_bytes()
        );
        assert!(convert(&app, Some(&win), &ko, &out).is_err());
        if keep.is_none() {
            fs::remove_dir_all(&dir)?;
        }
        Ok(())
    }
}
