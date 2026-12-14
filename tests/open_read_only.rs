//! FEAT-001 task 3 — the read-only guarantee as a mechanical rule (§5.1, FR-FILE-006).
//!
//! The design says the read-only open is "the only open call in the crate".
//! This test enforces that by scanning every Rust source file under `src/`:
//! exactly one `OpenOptions` call may exist (the one in `open/read.rs`, with
//! `read(true)` and nothing else), and no write-capable or create/truncate
//! open form may appear anywhere in the crate.

use std::fs;
use std::path::{Path, PathBuf};

fn collect_rust_files(dir: &Path, out: &mut Vec<PathBuf>) {
    for entry in fs::read_dir(dir).expect("read src dir") {
        let entry = entry.expect("dir entry");
        let path = entry.path();
        if path.is_dir() {
            collect_rust_files(&path, out);
        } else if path.extension().map(|e| e == "rs").unwrap_or(false) {
            out.push(path);
        }
    }
}

#[test]
fn the_only_open_call_in_the_crate_is_read_only() {
    let src = Path::new(env!("CARGO_MANIFEST_DIR")).join("src");
    let mut files = Vec::new();
    collect_rust_files(&src, &mut files);
    assert!(!files.is_empty(), "src/ contains no Rust files?");

    // Write-capable or create/truncate forms are forbidden outright.
    const FORBIDDEN: &[&str] = &[
        ".write(true)",
        ".create(true)",
        ".truncate(true)",
        "File::open",
        "File::create",
        "fs::write",
        "fs::remove_file",
    ];

    let mut open_options_sites = Vec::new();
    for path in &files {
        let text = fs::read_to_string(path).expect("read source file");
        for (i, line) in text.lines().enumerate() {
            for bad in FORBIDDEN {
                if line.contains(bad) {
                    panic!(
                        "forbidden IO form in {}:{} -> {}",
                        path.display(),
                        i + 1,
                        bad
                    );
                }
            }
            // Count call sites, not the `use` statement that imports the type.
            if line.contains("OpenOptions::new") {
                open_options_sites.push((path.clone(), i + 1));
            }
        }
    }

    // Exactly one OpenOptions use, and it is the primitive in open/read.rs.
    assert_eq!(
        open_options_sites.len(),
        1,
        "expected exactly one OpenOptions call in src/, found {:?}",
        open_options_sites
    );
    let (site, line) = &open_options_sites[0];
    let rel = site.strip_prefix(&src).unwrap().to_string_lossy().into_owned();
    assert_eq!(rel, "open/read.rs", "OpenOptions appears in {rel}:{line}");

    let read_rs = fs::read_to_string(src.join("open/read.rs")).expect("read.rs exists");
    assert!(
        read_rs.contains("OpenOptions::new().read(true)"),
        "the open primitive must be strictly read(true)"
    );
}
