//! System fonts for SVG import: one shared database instead of a scan per import.
//!
//! The database is rescanned when a font directory changes. Like fontconfig's own cache,
//! the check reads directory modification times: adding, removing or renaming a font
//! (or a font directory) under any root the scan reads changes the fingerprint.

use resvg::usvg::fontdb::Database;
use std::collections::hash_map::DefaultHasher;
use std::collections::HashSet;
use std::hash::{Hash, Hasher};
use std::path::{Path, PathBuf};
use std::sync::{Arc, Mutex};

/// The current system font database; a font directory change since the last scan rescans.
pub(crate) fn database() -> Arc<Database> {
    static FONTS: Mutex<Option<(u64, Arc<Database>)>> = Mutex::new(None);
    let stamp = fingerprint();
    let mut cached = FONTS.lock().unwrap_or_else(|error| error.into_inner());
    if let Some((cached_stamp, fonts)) = cached.as_ref() {
        if *cached_stamp == stamp {
            return fonts.clone();
        }
    }
    let mut fonts = Database::new();
    fonts.load_system_fonts();
    let fonts = Arc::new(fonts);
    *cached = Some((stamp, fonts.clone()));
    fonts
}

fn fingerprint() -> u64 {
    // Parsing fontconfig's configuration costs more than the walk: the roots are read again
    // only when a configuration directory changes.
    static ROOTS: Mutex<Option<(u64, Vec<PathBuf>)>> = Mutex::new(None);
    let mut configuration = DefaultHasher::new();
    for directory in configuration_directories() {
        hash_directory(&directory, &mut configuration);
        // Files edited in place keep their directory's time; symlinked files report their target's.
        if let Ok(entries) = std::fs::read_dir(&directory) {
            let mut files: Vec<PathBuf> = entries.flatten().map(|entry| entry.path()).collect();
            files.sort();
            for file in files {
                hash_directory(&file, &mut configuration);
            }
        }
    }
    for file in configuration_files() {
        hash_directory(&file, &mut configuration);
    }
    let configuration = configuration.finish();
    let roots = {
        let mut cached = ROOTS.lock().unwrap_or_else(|error| error.into_inner());
        match cached.as_ref() {
            Some((stamp, roots)) if *stamp == configuration => roots.clone(),
            _ => {
                let roots = font_roots();
                *cached = Some((configuration, roots.clone()));
                roots
            }
        }
    };
    let mut hasher = DefaultHasher::new();
    configuration.hash(&mut hasher);
    let mut seen = HashSet::new();
    for root in roots {
        walk(&root, &mut seen, &mut hasher);
    }
    hasher.finish()
}

fn hash_directory(directory: &Path, hasher: &mut DefaultHasher) {
    directory.hash(hasher);
    std::fs::metadata(directory).and_then(|metadata| metadata.modified()).ok().hash(hasher);
}

// Every directory the scan would read, with its modification time; symlinks are followed
// once each, as the scan follows them.
fn walk(directory: &Path, seen: &mut HashSet<PathBuf>, hasher: &mut DefaultHasher) {
    let Ok(canonical) = std::fs::canonicalize(directory) else {
        directory.hash(hasher);
        return;
    };
    if !seen.insert(canonical.clone()) {
        return;
    }
    hash_directory(&canonical, hasher);
    let Ok(entries) = std::fs::read_dir(&canonical) else {
        return;
    };
    let mut children = Vec::new();
    for entry in entries.flatten() {
        let Ok(file_type) = entry.file_type() else {
            continue;
        };
        let is_directory = if file_type.is_symlink() {
            // A link whose target appears later (a mount) changes no directory time.
            let target = std::fs::metadata(entry.path()).map(|metadata| metadata.is_dir()).unwrap_or(false);
            entry.path().hash(hasher);
            target.hash(hasher);
            target
        } else {
            file_type.is_dir()
        };
        if is_directory {
            children.push(entry.path());
        }
    }
    // Directory listing order is unspecified; the fingerprint must not depend on it.
    children.sort();
    for child in children {
        walk(&child, seen, hasher);
    }
}

// Configuration that can add or remove font roots.
fn configuration_directories() -> Vec<PathBuf> {
    #[cfg(all(unix, not(any(target_os = "macos", target_os = "android"))))]
    {
        let mut directories = vec![PathBuf::from("/etc/fonts"), PathBuf::from("/etc/fonts/conf.d")];
        if let Some(config) = xdg_config_home() {
            directories.push(config.join("fontconfig"));
            directories.push(config.join("fontconfig/conf.d"));
        }
        directories
    }
    #[cfg(not(all(unix, not(any(target_os = "macos", target_os = "android")))))]
    {
        Vec::new()
    }
}

// Configuration files outside those directories.
fn configuration_files() -> Vec<PathBuf> {
    #[cfg(all(unix, not(any(target_os = "macos", target_os = "android"))))]
    {
        let mut files = Vec::new();
        if let Some(file) = std::env::var_os("FONTCONFIG_FILE") {
            files.push(PathBuf::from(file));
        }
        if let Some(home) = std::env::var_os("HOME") {
            files.push(Path::new(&home).join(".fonts.conf"));
        }
        files
    }
    #[cfg(not(all(unix, not(any(target_os = "macos", target_os = "android")))))]
    {
        Vec::new()
    }
}

#[cfg(all(unix, not(any(target_os = "macos", target_os = "android"))))]
fn xdg_config_home() -> Option<PathBuf> {
    std::env::var_os("XDG_CONFIG_HOME")
        .map(PathBuf::from)
        .or_else(|| std::env::var_os("HOME").map(|home| Path::new(&home).join(".config")))
}

// The roots fontdb's `Database::load_system_fonts` scans on this platform (fontdb 0.23).
fn font_roots() -> Vec<PathBuf> {
    #[cfg(target_os = "windows")]
    {
        let mut roots = vec![match std::env::var_os("SYSTEMROOT") {
            Some(root) => Path::new(&root).join("Fonts"),
            None => PathBuf::from("C:\\Windows\\Fonts\\"),
        }];
        if let Some(home) = std::env::var_os("USERPROFILE") {
            let home = Path::new(&home);
            roots.push(home.join("AppData\\Local\\Microsoft\\Windows\\Fonts"));
            roots.push(home.join("AppData\\Roaming\\Microsoft\\Windows\\Fonts"));
        }
        roots
    }
    #[cfg(target_os = "macos")]
    {
        let mut roots = vec![PathBuf::from("/Library/Fonts"), PathBuf::from("/System/Library/Fonts")];
        // Downloadable fonts; the parent's time also covers newly downloaded asset folders.
        roots.push(PathBuf::from("/System/Library/AssetsV2"));
        roots.push(PathBuf::from("/Network/Library/Fonts"));
        if let Some(home) = std::env::var_os("HOME") {
            roots.push(Path::new(&home).join("Library/Fonts"));
        }
        roots
    }
    #[cfg(all(unix, not(any(target_os = "macos", target_os = "android"))))]
    {
        let configured = fontconfig_roots();
        if !configured.is_empty() {
            return configured;
        }
        let mut roots = vec![PathBuf::from("/usr/share/fonts/"), PathBuf::from("/usr/local/share/fonts/")];
        if let Some(home) = std::env::var_os("HOME") {
            let home = Path::new(&home);
            roots.push(home.join(".fonts"));
            roots.push(home.join(".local/share/fonts"));
        }
        roots
    }
    #[cfg(not(any(target_os = "windows", target_os = "macos", unix)))]
    {
        Vec::new()
    }
}

// The font directories fontconfig configures, read the way fontdb reads them.
#[cfg(all(unix, not(any(target_os = "macos", target_os = "android"))))]
fn fontconfig_roots() -> Vec<PathBuf> {
    let mut fontconfig = fontconfig_parser::FontConfig::default();
    let home = std::env::var("HOME");
    if let Ok(config_file) = std::env::var("FONTCONFIG_FILE") {
        let _ = fontconfig.merge_config(Path::new(&config_file));
    } else {
        let read_global = match xdg_config_home() {
            Some(config) => fontconfig.merge_config(&config.join("fontconfig/fonts.conf")).is_err(),
            None => true,
        };
        if read_global {
            let _ = fontconfig.merge_config(Path::new("/etc/fonts/local.conf"));
        }
        let _ = fontconfig.merge_config(Path::new("/etc/fonts/fonts.conf"));
    }
    let mut roots = Vec::new();
    for directory in fontconfig.dirs {
        if let Ok(relative) = directory.path.strip_prefix("~") {
            match home {
                Ok(ref home) => roots.push(Path::new(home).join(relative)),
                Err(_) => continue,
            }
        } else {
            roots.push(directory.path);
        }
    }
    roots
}
