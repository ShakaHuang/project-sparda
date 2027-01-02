//! Clean-room `libdmc5jit.a` entrypoint: on-device x86-64 -> ARM64/x86-64 Cranelift JIT
//! for multi-module Win64 PE images (zero copyrighted game bytes).

pub mod arena;
pub mod cache;
pub mod cpu;
pub mod decoder;
pub mod lower;
pub mod lower_ext;
pub mod memory;
pub mod sha256;

use crate::arena::{CodeTable, WxArena};
use crate::cache::{DiskCache, FLAG_EH};
use crate::cpu::*;
use crate::decoder::MappedPe;
use core::ffi::{c_char, c_void, CStr};
use std::sync::atomic::{AtomicU64, Ordering};
use std::sync::{Mutex, OnceLock, RwLock};

struct JitEngine {
    images: RwLock<Vec<MappedPe>>,
    nt_table: CodeTable,
    arena: WxArena,
    compile_lock: Mutex<()>,
    cache: RwLock<Option<DiskCache>>,
    compiled_count: AtomicU64,
    cache_loaded_count: AtomicU64,
    /// `[lo, hi)` VAs of code rewritten by the runtime patcher this session.
    patched: RwLock<Vec<(u64, u64)>>,
}

impl JitEngine {
    fn new() -> Self {
        Self {
            images: RwLock::new(Vec::new()),
            nt_table: CodeTable::new(),
            arena: WxArena::new(),
            compile_lock: Mutex::new(()),
            cache: RwLock::new(None),
            compiled_count: AtomicU64::new(0),
            cache_loaded_count: AtomicU64::new(0),
            patched: RwLock::new(Vec::new()),
        }
    }

    #[inline(always)]
    pub(crate) fn nt_fast_lookup(&self, target: u64) -> Option<(SeNtFn64, bool)> {
        if let Some(hit) = self.nt_table.get_tagged(target) {
            return Some(hit);
        }
        self.find_or_compile(target)
    }

    fn find_or_compile(&self, target: u64) -> Option<(SeNtFn64, bool)> {
        if let Some(hit) = self.nt_table.get_tagged(target) {
            return Some(hit);
        }

        let _guard = self.compile_lock.lock().unwrap();
        if let Some(hit) = self.nt_table.get_tagged(target) {
            return Some(hit);
        }

        let imgs = self.images.read().unwrap();
        let pe = imgs.iter().find(|p| p.contains_code(target))?;
        let has_eh = pe.is_eh_entry(target);

        let decoded = match decoder::decode_function(pe, target, 0) {
            Ok(d) => d,
            Err(e) => {
                eprintln!("[jit] decode_err target=0x{target:x} err={e}");
                return None;
            }
        };

        let compiled = match lower::compile_function(&decoded, 0, true) {
            Ok(c) => c,
            Err(e) => {
                eprintln!("[jit] compile_err target=0x{target:x} err={e}");
                return None;
            }
        };

        // Persist unpatched template bytes + relocs to on-device cache before patching.
        // Functions built from patched game code stay in RAM only.
        let from_patched = touches(&decoded, &self.patched.read().unwrap());
        if from_patched {
        } else if let Ok(cache_guard) = self.cache.read() {
            if let Some(ref dc) = *cache_guard {
                let flags = if has_eh { FLAG_EH } else { 0 };
                dc.append(target, flags, &compiled);
            }
        }

        let mut patched = compiled.bytes;
        if let Err(e) = lower::patch_relocs(&mut patched, &compiled.relocs) {
            eprintln!("[jit] reloc_err target=0x{target:x} err={e}");
            return None;
        }

        // Concurrent-safe W^X emit: never toggles PROT_EXEC off any page with live code.
        let ptr = match self.arena.emit_live(&patched) {
            Ok(p) => p,
            Err(e) => {
                eprintln!("[jit] arena_err target=0x{target:x} err={e}");
                return None;
            }
        };

        let func: SeNtFn64 = unsafe { core::mem::transmute(ptr) };
        self.nt_table.insert_tagged(target, func, has_eh);
        let n = self.compiled_count.fetch_add(1, Ordering::Relaxed) + 1;
        if n <= 8 || (n & (n - 1)) == 0 {
            eprintln!(
                "[jit] compiled count={n} target=0x{target:x} insns={} bytes={} eh={}",
                decoded.instructions.len(),
                patched.len(),
                has_eh as u8
            );
        }
        Some((func, has_eh))
    }
}

/// True when any decoded instruction overlaps one of the `[lo, hi)` ranges.
fn touches(f: &decoder::DecodedFunction, ranges: &[(u64, u64)]) -> bool {
    ranges.iter().any(|&(lo, hi)| {
        f.instructions
            .range(lo.saturating_sub(15)..hi)
            .any(|(&pc, ins)| pc + ins.len() as u64 > lo)
    })
}

/// SHA-256 prefix of the first executable section (the cache key).
fn code_sha16(image: &[u8]) -> String {
    let rd = |o: usize| u32::from_le_bytes([image[o], image[o + 1], image[o + 2], image[o + 3]]) as usize;
    let mut hash_slice = image;
    if image.len() >= 0x40 {
        let pe_off = rd(0x3c);
        if pe_off + 24 <= image.len() {
            let nsecs = u16::from_le_bytes([image[pe_off + 6], image[pe_off + 7]]) as usize;
            let opt_sz = u16::from_le_bytes([image[pe_off + 20], image[pe_off + 21]]) as usize;
            let sec_base = pe_off + 24 + opt_sz;
            for i in 0..nsecs {
                let so = sec_base + i * 40;
                if so + 40 > image.len() {
                    break;
                }
                if (rd(so + 36) & 0x2000_0000) != 0 {
                    let va = rd(so + 12);
                    let end = va.saturating_add(rd(so + 8)).min(image.len());
                    if end > va {
                        hash_slice = &image[va..end];
                        break;
                    }
                }
            }
        }
    }
    sha256::sha256_hex_prefix(hash_slice, 8)
}

static ENGINE: OnceLock<JitEngine> = OnceLock::new();

fn engine() -> &'static JitEngine {
    ENGINE.get_or_init(JitEngine::new)
}

#[inline(always)]
pub(crate) fn nt_fast_lookup_global(entry: u64) -> Option<(SeNtFn64, bool)> {
    engine().nt_fast_lookup(entry)
}

// ============================================================================
// Clean-room C ABI (`runtime/src/w64_jit.h`)
// ============================================================================

#[no_mangle]
pub unsafe extern "C" fn w64_jit_lookup_host_pc(host_pc: usize, off_out: *mut usize) -> u64 {
    if let Some(eng) = ENGINE.get() {
        let (va, off) = eng.nt_table.lookup_host_pc(host_pc);
        if !off_out.is_null() {
            *off_out = off;
        }
        return va;
    }
    0
}

#[no_mangle]
pub unsafe extern "C" fn w64_jit_set_eh_hook(eh_call_fn: *mut c_void) {
    memory::EH_CALL_HOOK.store(eh_call_fn, Ordering::Release);
}
#[no_mangle]
pub unsafe extern "C" fn w64_jit_set_get_tid_target(target: u64) {
    for t in &memory::GET_TID_TARGETS {
        if t.load(Ordering::Relaxed) == target { return; }
        if t.compare_exchange(0, target, Ordering::AcqRel, Ordering::Relaxed).is_ok() { return; }
    }
}


#[no_mangle]
pub unsafe extern "C" fn w64_jit_init(
    image_base: u64,
    image_bytes: *const u8,
    image_size: usize,
    cache_dir: *const c_char,
) -> i32 {
    if image_bytes.is_null() || image_size == 0 {
        return -1;
    }
    let eng = engine();
    let pe = MappedPe::from_memory(image_base, image_bytes, image_size);
    // Must be called before any runtime patch: the key names the unmodified game code.
    let pe_sha16 = code_sha16(core::slice::from_raw_parts(image_bytes, image_size));

    eng.nt_table.clear();
    eng.patched.write().unwrap().clear();
    let cache_dir_str = if !cache_dir.is_null() {
        CStr::from_ptr(cache_dir).to_str().unwrap_or("")
    } else {
        ""
    };
    let (dc, loaded) = DiskCache::open_and_load(
        cache_dir_str,
        &pe_sha16,
        image_size as u64,
        &eng.arena,
        &eng.nt_table,
    );
    eng.cache_loaded_count.store(loaded as u64, Ordering::Relaxed);
    *eng.cache.write().unwrap() = dc;

    eprintln!(
        "[jit] init base=0x{:x} size=0x{:x} code=0x{:x}..0x{:x} pdata={} eh={} cached={} sha16={}",
        pe.base,
        pe.size,
        pe.code_lo,
        pe.code_hi,
        pe.pdata.len(),
        pe.eh_funcs.len(),
        loaded,
        pe_sha16
    );
    let mut imgs = eng.images.write().unwrap();
    imgs.clear();
    imgs.push(pe);
    0
}

/// Writes 16 hex digits + NUL: the cache key of the image as it is right now.
#[no_mangle]
pub unsafe extern "C" fn w64_jit_code_sha16(image_bytes: *const u8, image_size: usize, out: *mut u8) {
    let sha = code_sha16(core::slice::from_raw_parts(image_bytes, image_size));
    core::ptr::copy_nonoverlapping(sha.as_ptr(), out, 16);
    *out.add(16) = 0;
}

/// `ranges` holds `count` `[lo, hi)` VA pairs of patched code in the main image. Evicts every
/// loaded function that decodes through them, so it is rebuilt from the patched bytes.
#[no_mangle]
pub unsafe extern "C" fn w64_jit_invalidate_patched(ranges: *const u64, count: usize) -> u64 {
    let eng = engine();
    let list: Vec<(u64, u64)> = (0..count).map(|i| (*ranges.add(2 * i), *ranges.add(2 * i + 1))).collect();
    let imgs = eng.images.read().unwrap();
    let Some(pe) = imgs.first() else { return 0 };
    let mut evicted = 0;
    for va in eng.nt_table.targets() {
        if !pe.contains_code(va) {
            continue;
        }
        let (lo, hi) = pe.pdata_range_for(va).unwrap_or((va, va.saturating_add(65536)));
        if !list.iter().any(|&(s, e)| s < hi && e > lo) {
            continue;
        }
        if decoder::decode_function(pe, va, 0).map(|d| touches(&d, &list)).unwrap_or(true) {
            eng.nt_table.remove(va);
            evicted += 1;
        }
    }
    *eng.patched.write().unwrap() = list;
    evicted
}

#[no_mangle]
pub unsafe extern "C" fn w64_jit_add_image(
    image_base: u64,
    image_bytes: *const u8,
    image_size: usize,
) -> i32 {
    if image_bytes.is_null() || image_size == 0 {
        return -1;
    }
    let eng = engine();
    let pe = MappedPe::from_memory(image_base, image_bytes, image_size);
    eprintln!(
        "[jit] add_image base=0x{:x} size=0x{:x} code=0x{:x}..0x{:x} pdata={} eh={}",
        pe.base,
        pe.size,
        pe.code_lo,
        pe.code_hi,
        pe.pdata.len(),
        pe.eh_funcs.len()
    );
    eng.images.write().unwrap().push(pe);
    0
}

#[no_mangle]
pub unsafe extern "C" fn w64_jit_call(c: *mut SeCpu, mut target: u64) -> i32 {
    if c.is_null() {
        return SE_TARGET;
    }
    let eng = engine();
    loop {
        let Some((func, has_eh)) = eng.nt_fast_lookup(target) else {
            if let Some(disp) = (*c).dispatch {
                return disp(c, target);
            }
            (*c).rip = target;
            (*c).error = SE_TARGET;
            return SE_TARGET;
        };
        let rc = memory::invoke_jit(c, target, func, has_eh);
        if rc == SE_TAIL_PENDING && (*c).error == SE_OK {
            target = (*c).rip;
            continue;
        }
        return rc;
    }
}

/// Direct continuation entry (skips EH push since caller's landing pad is already active).
#[no_mangle]
pub unsafe extern "C" fn w64_jit_call_raw(c: *mut SeCpu, mut target: u64) -> i32 {
    if c.is_null() {
        return SE_TARGET;
    }
    let eng = engine();
    let Some((func, _)) = eng.nt_fast_lookup(target) else {
        (*c).rip = target;
        (*c).error = SE_TARGET;
        return SE_TARGET;
    };
    let mut rc = func(c);
    while rc == SE_TAIL_PENDING && (*c).error == SE_OK {
        target = (*c).rip;
        let Some((f2, eh2)) = eng.nt_fast_lookup(target) else {
            if let Some(disp) = (*c).dispatch {
                return disp(c, target);
            }
            (*c).rip = target;
            (*c).error = SE_TARGET;
            return SE_TARGET;
        };
        rc = memory::invoke_jit(c, target, f2, eh2);
    }
    rc
}

#[no_mangle]
pub extern "C" fn w64_jit_stats(compiled_out: *mut u64, cached_out: *mut u64) {
    let eng = engine();
    if !compiled_out.is_null() {
        unsafe { *compiled_out = eng.compiled_count.load(Ordering::Relaxed); }
    }
    if !cached_out.is_null() {
        unsafe { *cached_out = eng.cache_loaded_count.load(Ordering::Relaxed); }
    }
}

#[cfg(test)]
mod patch_tests {
    use super::*;

    const BASE: u64 = 0x1_4000_0000;

    /// mov eax,1; ret at 0x1000 and 0x2000 (no PE headers: leaf functions).
    fn image() -> Vec<u8> {
        let mut v = vec![0u8; 0x4000];
        for at in [0x1000, 0x2000] {
            v[at..at + 6].copy_from_slice(&[0xB8, 1, 0, 0, 0, 0xC3]);
        }
        v
    }

    #[test]
    fn patched_functions_never_reach_disk_and_are_rebuilt() {
        let dir = std::env::temp_dir().join(format!("dmc5_patch_test_{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&dir);
        let cdir = std::ffi::CString::new(dir.to_str().unwrap()).unwrap();
        let clean_sha = code_sha16(&image());
        let (f1, f2) = (BASE + 0x1000, BASE + 0x2000);
        let overlays = || {
            std::fs::read_dir(&dir).unwrap().map(|e| e.unwrap().path()).collect::<Vec<_>>()
        };
        let session = |patch: Option<u8>| {
            let mut img = image();
            unsafe { w64_jit_init(BASE, img.as_ptr(), img.len(), cdir.as_ptr()) };
            let loaded = engine().cache_loaded_count.load(Ordering::Relaxed);
            let mut evicted = 0;
            if let Some(b) = patch {
                unsafe { core::ptr::write_volatile(img.as_mut_ptr().add(0x2001), b) };
                let r = [BASE + 0x2001, BASE + 0x2002];
                evicted = unsafe { w64_jit_invalidate_patched(r.as_ptr(), 1) };
            }
            let before = engine().compiled_count.load(Ordering::Relaxed);
            assert!(engine().find_or_compile(f1).is_some());
            assert!(engine().find_or_compile(f2).is_some());
            let built = engine().compiled_count.load(Ordering::Relaxed) - before;
            engine().images.write().unwrap().clear();
            (loaded, evicted, built)
        };

        // Patched session: only f1 is persisted.
        assert_eq!(session(Some(2)), (0, 0, 2));
        let len_one = std::fs::metadata(&overlays()[0]).unwrap().len();
        // Other setting: f1 reused, f2 rebuilt, still not persisted.
        assert_eq!(session(Some(3)), (1, 0, 1));
        assert_eq!(std::fs::metadata(&overlays()[0]).unwrap().len(), len_one);
        // Unpatched: f2 is persisted; a later patched session evicts that clean copy.
        assert_eq!(session(None), (1, 0, 1));
        assert_eq!(session(None), (2, 0, 0));
        assert_eq!(session(Some(4)), (2, 1, 1));
        // One overlay file, named after the clean code.
        assert_eq!(overlays().len(), 1);
        assert!(overlays()[0].to_str().unwrap().ends_with(&format!("-{clean_sha}.bin")));
        let _ = std::fs::remove_dir_all(&dir);
    }
}
