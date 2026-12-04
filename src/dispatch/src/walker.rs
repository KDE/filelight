// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
// SPDX-FileCopyrightText: 2026 Harald Sitter <sitter@kde.org>

use std::collections::HashSet;
use std::path::Path;
use std::path::PathBuf;
use std::sync::Arc;
use std::{os::fd::OwnedFd, sync::Mutex};

use rustix::fs::AtFlags;
use rustix::fs::FileType;
use rustix::fs::statat;
use rustix::fs::{Dir, Mode, OFlags};
use rustix::io::write;
use rustix::pipe::{PipeFlags, fcntl_setpipe_size, pipe_with};
use serde::Serialize;
use zbus::{fdo, interface, object_server::SignalEmitter, zvariant};

/// `stx_blocks` is expressed in units of 512 bytes
const BLOCK_SIZE: u64 = 512;

#[derive(Debug, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct BlockEntry {
    pub name: String,
    pub is_skippable: bool,
    pub is_duplicate: bool,
    pub is_dir: bool,
    pub is_file: bool,
    pub size: u64,
}

#[derive(Debug, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct Block {
    pub path: String,
    pub entries: Vec<BlockEntry>,
}

fn list_dir(path: &Path) -> rustix::io::Result<Vec<BlockEntry>> {
    // The Dir closes the fd on drop.
    let mut dir = rustix::fs::open(
        path,
        OFlags::DIRECTORY | OFlags::RDONLY | OFlags::CLOEXEC,
        Mode::empty(),
    )
    .and_then(Dir::new)?;

    let mut blocks: Vec<BlockEntry> = Vec::new();
    while let Some(entry) = dir.read() {
        let entry = match entry {
            Ok(entry) => entry,
            Err(errno) => {
                eprintln!("Failed to read directory entry: {}", errno);
                break;
            }
        };

        let name = entry.file_name().to_bytes();
        if name == b"." || name == b".." {
            continue;
        }

        let statbuf = match dir
            .fd()
            .and_then(|dirfd| statat(dirfd, entry.file_name(), AtFlags::SYMLINK_NOFOLLOW))
        {
            Ok(statbuf) => statbuf,
            Err(errno) => {
                eprintln!("Failed to stat entry: {}", errno);
                // TODO: handle this somehow???
                break;
            }
        };

        let file_type = FileType::from_raw_mode(u32::from(statbuf.st_mode));

        let name = entry.file_name();
        let is_skippable = file_type.is_symlink()
            || file_type.is_char_device()
            || file_type.is_block_device()
            || file_type.is_fifo()
            || file_type.is_socket();
        let is_dir = file_type.is_dir();
        let is_file = file_type.is_file();
        let size = (statbuf.st_blocks as u64) * BLOCK_SIZE;

        let block_entry = BlockEntry {
            name: name.to_string_lossy().into_owned(),
            is_skippable,
            // TODO: ignoring duplication of hardlinks for now
            is_duplicate: false,
            is_dir,
            is_file,
            size,
        };

        blocks.push(block_entry);
    }

    Ok(blocks)
}

#[derive(Clone, Default)]
pub struct WalkOptions {
    pub cross_filesystem_boundaries: bool,
    pub exclude_paths: HashSet<PathBuf>,
    pub scan_remote_mounts: bool,
}

pub struct Walker {
    path: String,
    options: Arc<WalkOptions>,
    stream_write: Mutex<Option<OwnedFd>>,
}

impl Walker {
    pub fn new(path: String, options: WalkOptions) -> Walker {
        Walker {
            path,
            options: Arc::new(options),
            stream_write: Mutex::new(None),
        }
    }
}

#[interface(name = "org.kde.filelight.walker")]
impl Walker {
    async fn start(
        &self,
        #[zbus(signal_emitter)] emitter: SignalEmitter<'_>,
    ) -> fdo::Result<zvariant::OwnedFd> {
        let (stream_read, stream_write) = pipe_with(PipeFlags::CLOEXEC)
            .map_err(|_| fdo::Error::Failed("Failed to create pipe".into()))?;

        let entries = list_dir(Path::new(&self.path)).expect("Failed to list directory");

        let block = Block {
            path: self.path.clone(),
            entries,
        };

        println!("{:?}", block);

        let mut encode_buf: Vec<u8> = Vec::new();
        ciborium::ser::into_writer(std::slice::from_ref(&block), &mut encode_buf)
            .expect("CBOR encoding of blocks cannot fail");
        write(&stream_write, &encode_buf)
            .map_err(|_| fdo::Error::Failed("Failed to write to pipe".into()))?;

        drop(stream_write);
        emitter.finished().await?;

        // *self
        //     .stream_write
        //     .lock()
        //     .expect("Failed to lock stream_write") = Some(stream_write);

        Ok(stream_read.into())
    }

    #[zbus(name = "Next")]
    async fn next_pipe(&self) -> fdo::Result<zvariant::OwnedFd> {
        let (stream_read, stream_write) = pipe_with(PipeFlags::CLOEXEC)
            .map_err(|_| fdo::Error::Failed("Failed to create pipe".into()))?;

        println!("Next called!");
        drop(
            self.stream_write
                .lock()
                .expect("Failed to lock stream_write"),
        );
        *self
            .stream_write
            .lock()
            .expect("Failed to lock stream_write") = Some(stream_write);

        return Ok(stream_read.into());
    }

    #[zbus(signal)]
    async fn error(emitter: &SignalEmitter<'_>, code: i32, message: String) -> zbus::Result<()>;

    #[zbus(signal)]
    async fn finished(emitter: &SignalEmitter<'_>) -> zbus::Result<()>;
}
