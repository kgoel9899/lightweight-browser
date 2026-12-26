//! Chrome extension packages (.crx): checks who signed one, and unpacks it.
use std::path::{Component, Path};

use windows::Win32::Foundation::{HLOCAL, LocalFree};
use windows::Win32::Security::Cryptography::*;

use crate::util::{sha256, write_all};

const B64: &[u8; 64] = b"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

pub fn base64(d: &[u8]) -> String {
    let mut r = String::with_capacity(d.len().div_ceil(3) * 4);
    for c in d.chunks(3) {
        let v = (c[0] as u32) << 16 | (*c.get(1).unwrap_or(&0) as u32) << 8 | *c.get(2).unwrap_or(&0) as u32;
        for i in 0..4 {
            r.push(if i <= c.len() { B64[(v >> (18 - 6 * i) & 63) as usize] as char } else { '=' });
        }
    }
    r
}

/// An extension's id is a hash of its public key, written with the letters a to p.
fn id_text(h: &[u8]) -> String {
    h.iter().take(16).flat_map(|b| [b >> 4, b & 15]).map(|n| (b'a' + n) as char).collect()
}
pub fn id_from_key(der: &[u8]) -> String {
    id_text(&sha256(der))
}

/// The length-delimited fields of a protocol buffer message. Stops at the end or at bad data.
struct Fields<'a>(&'a [u8]);
impl<'a> Fields<'a> {
    fn varint(&mut self) -> Option<u64> {
        let mut v = 0;
        for sh in (0..64).step_by(7) {
            let (&b, rest) = self.0.split_first()?;
            self.0 = rest;
            v |= ((b & 127) as u64) << sh;
            if b & 128 == 0 {
                return Some(v);
            }
        }
        None
    }
    fn skip(&mut self, n: usize) -> Option<&'a [u8]> {
        let (a, b) = self.0.split_at_checked(n)?;
        self.0 = b;
        Some(a)
    }
}
impl<'a> Iterator for Fields<'a> {
    type Item = (u64, &'a [u8]);
    fn next(&mut self) -> Option<Self::Item> {
        loop {
            let tag = self.varint()?;
            match tag & 7 {
                0 => drop(self.varint()?),
                1 => drop(self.skip(8)?),
                5 => drop(self.skip(4)?),
                2 => {
                    let n = usize::try_from(self.varint()?).ok()?;
                    return Some((tag >> 3, self.skip(n)?));
                }
                _ => return None,
            }
        }
    }
}

fn verify_rsa_sha256(der: &[u8], sig: &[u8], hash: &[u8]) -> bool {
    unsafe {
        let mut info: *mut CERT_PUBLIC_KEY_INFO = std::ptr::null_mut();
        let mut n = 0;
        if CryptDecodeObjectEx(X509_ASN_ENCODING, X509_PUBLIC_KEY_INFO, der, CRYPT_DECODE_ALLOC_FLAG, None, Some(&mut info as *mut _ as *mut _), &mut n).is_err() {
            return false;
        }
        let mut key = BCRYPT_KEY_HANDLE::default();
        let ok = CryptImportPublicKeyInfoEx2(X509_ASN_ENCODING, info, CRYPT_IMPORT_PUBLIC_KEY_FLAGS(0), None, &mut key).is_ok();
        LocalFree(Some(HLOCAL(info as *mut _)));
        if !ok {
            return false;
        }
        let pad = BCRYPT_PKCS1_PADDING_INFO { pszAlgId: BCRYPT_SHA256_ALGORITHM };
        let ok = BCryptVerifySignature(key, Some(&pad as *const _ as *const _), hash, sig, BCRYPT_PAD_PKCS1).is_ok();
        let _ = BCryptDestroyKey(key);
        ok
    }
}

pub struct Package {
    #[cfg_attr(not(test), allow(dead_code))]
    pub id: String,
    pub key: String, // base64, as a manifest holds it
    pub zip: Vec<u8>,
}

/// Checks that this is a CRX3 package whose every signature is valid, and that one of them comes from the
/// extension's own key. `want` is the extension asked for, or empty.
pub fn verify(crx: &[u8], want: &str) -> Result<Package, String> {
    let u32_at = |i: usize| u32::from_le_bytes(crx[i..i + 4].try_into().unwrap());
    if crx.len() < 16 || &crx[..4] != b"Cr24" {
        return Err("This isn't an extension package.".into());
    }
    if u32_at(4) != 3 {
        return Err("This package uses an old format that Chrome no longer accepts either.".into());
    }
    let Some((header, zip)) = crx[12..].split_at_checked(u32_at(8) as usize) else { return Err("The package is damaged.".into()) };
    let (mut proofs, mut signed): (Vec<(&[u8], &[u8])>, &[u8]) = (vec![], &[]);
    for (field, data) in Fields(header) {
        match field {
            2 => {
                let (mut key, mut sig): (&[u8], &[u8]) = (&[], &[]);
                for (g, v) in Fields(data) {
                    match g {
                        1 => key = v,
                        2 => sig = v,
                        _ => {}
                    }
                }
                proofs.push((key, sig));
            }
            10000 => signed = data,
            _ => {}
        }
    }
    let Some((_, raw)) = Fields(signed).filter(|f| f.0 == 1).last().filter(|f| f.1.len() == 16) else {
        return Err("The package doesn't say which extension it is.".into());
    };
    let id = id_text(raw);
    if !want.is_empty() && want != id {
        return Err("The package is for a different extension.".into());
    }
    let mut bytes = b"CRX3 SignedData\0".to_vec();
    bytes.extend((signed.len() as u32).to_le_bytes());
    bytes.extend(signed);
    bytes.extend(zip);
    let hash = sha256(&bytes);
    let mut key = None;
    for (k, sig) in proofs {
        if !verify_rsa_sha256(k, sig, &hash) {
            return Err("The package's signature doesn't match its contents.".into());
        }
        if id_from_key(k) == id {
            key = Some(base64(k));
        }
    }
    let key = key.ok_or("The package isn't signed by this extension's owner.")?;
    Ok(Package { id, key, zip: zip.to_vec() })
}

fn crc32(d: &[u8]) -> u32 {
    let mut table = [0u32; 256];
    for (i, t) in table.iter_mut().enumerate() {
        *t = (0..8).fold(i as u32, |c, _| if c & 1 != 0 { 0xEDB8_8320 ^ (c >> 1) } else { c >> 1 });
    }
    !d.iter().fold(!0u32, |c, &b| table[((c ^ b as u32) & 255) as usize] ^ (c >> 8))
}

/// Unpacks a zip into `dir`. Refuses names that would land outside it.
pub fn unzip(z: &[u8], dir: &Path) -> Result<(), String> {
    const DAMAGED: &str = "The package is damaged.";
    let u16_at = |i: usize| z.get(i..i + 2).map(|b| u16::from_le_bytes(b.try_into().unwrap()) as usize).ok_or(DAMAGED);
    let u32_at = |i: usize| z.get(i..i + 4).map(|b| u32::from_le_bytes(b.try_into().unwrap()) as usize).ok_or(DAMAGED);
    let end = (z.len().saturating_sub(66000)..=z.len().saturating_sub(22)).rev().find(|&i| u32_at(i) == Ok(0x06054b50)).ok_or(DAMAGED)?;
    let (count, mut at) = (u16_at(end + 10)?, u32_at(end + 16)?);
    std::fs::create_dir_all(dir).map_err(|_| "Couldn't create the extension's folder.")?;
    let mut total = 0usize;
    for _ in 0..count {
        if u32_at(at)? != 0x02014b50 {
            return Err(DAMAGED.into());
        }
        let (method, crc, packed, size) = (u16_at(at + 10)?, u32_at(at + 16)?, u32_at(at + 20)?, u32_at(at + 24)?);
        let (nl, xl, cl, local) = (u16_at(at + 28)?, u16_at(at + 30)?, u16_at(at + 32)?, u32_at(at + 42)?);
        let name = String::from_utf8_lossy(z.get(at + 46..at + 46 + nl).ok_or(DAMAGED)?).replace('\\', "/");
        at += 46 + nl + xl + cl;
        if u32_at(local)? != 0x04034b50 {
            return Err(DAMAGED.into());
        }
        let body = local + 30 + u16_at(local + 26)? + u16_at(local + 28)?;
        let data = z.get(body..body + packed).ok_or(DAMAGED)?;
        total += size;
        if total > 1 << 30 {
            return Err("The extension is too big.".into());
        }
        let folder = name.ends_with('/');
        let rel = name.trim_end_matches('/');
        if rel.is_empty() {
            continue;
        }
        // No absolute paths, drive letters or "..".
        if rel.contains(':') || rel.split('/').any(|p| matches!(p, "" | "." | "..")) || !Path::new(rel).components().all(|c| matches!(c, Component::Normal(_))) {
            return Err("The package has an unsafe file name in it.".into());
        }
        if rel.split('/').next() == Some("_metadata") {
            continue; // the store's own records; the engine refuses folders that have it
        }
        let path = dir.join(rel);
        if folder {
            let _ = std::fs::create_dir_all(&path);
            continue;
        }
        std::fs::create_dir_all(path.parent().unwrap_or(dir)).map_err(|_| "Couldn't create the extension's folder.")?;
        let out = match method {
            0 if packed == size => data.to_vec(),
            8 => miniz_oxide::inflate::decompress_to_vec_with_limit(data, size).map_err(|_| DAMAGED)?,
            _ => return Err(DAMAGED.into()),
        };
        if out.len() != size || crc32(&out) as usize != crc {
            return Err(DAMAGED.into());
        }
        if !write_all(&path, &out) {
            return Err("Couldn't write the extension's files.".into());
        }
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    fn zip(files: &[(&str, &[u8])]) -> Vec<u8> {
        let (mut z, mut dir) = (Vec::new(), Vec::new());
        for (n, d) in files {
            let at = z.len() as u32;
            let mut common = Vec::new();
            common.extend([20, 0, 0, 0, 0, 0, 0, 0, 0, 0]);
            common.extend(crc32(d).to_le_bytes());
            common.extend((d.len() as u32).to_le_bytes());
            common.extend((d.len() as u32).to_le_bytes());
            common.extend((n.len() as u16).to_le_bytes());
            common.extend([0, 0]);
            z.extend(b"PK\x03\x04");
            z.extend(&common);
            z.extend(n.as_bytes());
            z.extend(*d);
            dir.extend(b"PK\x01\x02\x14\x00");
            dir.extend(&common);
            dir.extend([0; 10]);
            dir.extend(at.to_le_bytes());
            dir.extend(n.as_bytes());
        }
        let at = z.len() as u32;
        z.extend(&dir);
        z.extend(b"PK\x05\x06\0\0\0\0");
        z.extend((files.len() as u16).to_le_bytes());
        z.extend((files.len() as u16).to_le_bytes());
        z.extend((dir.len() as u32).to_le_bytes());
        z.extend(at.to_le_bytes());
        z.extend([0, 0]);
        z
    }

    #[test]
    fn base64_matches_the_standard() {
        assert_eq!(base64(b"f"), "Zg==");
        assert_eq!(base64(b"fo"), "Zm8=");
        assert_eq!(base64(b"foobar"), "Zm9vYmFy");
    }
    #[test]
    fn unpacks_and_refuses_unsafe_names() {
        let d = std::env::temp_dir().join(format!("feather-zip-{}", std::process::id()));
        unzip(&zip(&[("manifest.json", b"{}"), ("a/b.txt", b"hello"), ("_metadata/x", b"no")]), &d).unwrap();
        assert_eq!(std::fs::read(d.join("a/b.txt")).unwrap(), b"hello");
        assert!(!d.join("_metadata").exists());
        for bad in ["../x", "a/../../x", "/x", "c:/x", "a//b"] {
            assert!(unzip(&zip(&[(bad, b"x")]), &d).is_err(), "{bad}");
        }
        let mut broken = zip(&[("a.txt", b"hello")]);
        broken[35] ^= 1;
        assert!(unzip(&broken, &d).is_err());
        let _ = std::fs::remove_dir_all(d);
    }
    #[test]
    fn rejects_what_is_not_a_package() {
        assert!(verify(b"PK\x03\x04 not a crx at all", "").is_err());
        assert!(verify(b"Cr24\x02\0\0\0\0\0\0\0\0\0\0\0", "").is_err());
        assert!(verify(b"Cr24\x03\0\0\0\xff\xff\xff\x7f\0\0\0\0", "").is_err());
    }
}
