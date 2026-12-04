// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
// SPDX-FileCopyrightText: 2026 Harald Sitter <sitter@kde.org>

use std::collections::HashSet;
use std::path::Path;
use std::path::PathBuf;
use std::sync::Arc;
use std::sync::atomic::AtomicBool;
use std::{os::fd::OwnedFd, sync::Mutex};

use rustix::fs::AtFlags;
use rustix::fs::FileType;
use rustix::fs::statat;
use rustix::fs::{Dir, Mode, OFlags};
use rustix::io::write;
use rustix::pipe::{PipeFlags, fcntl_setpipe_size, pipe_with};
use serde::Serialize;
use tokio::io::AsyncWriteExt;
use tokio::sync::mpsc::{Receiver, Sender};
use tokio::sync::{mpsc, oneshot};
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

/// Message for transfer over the channel from the walker to the emitter.
enum Message {
    Block(Block),
    Error { errno: i32, message: String },
}

/// Command sent into the emission thread to control the emission of data. Notably to seal the pipe and start a new one.
enum Command {
    Seal {
        new_write: OwnedFd,
        ack: oneshot::Sender<()>,
    },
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
    command_tx: Option<mpsc::Sender<Command>>,
    walking_task: Option<tokio::task::JoinHandle<()>>,
}

impl Walker {
    pub fn new(path: String, options: WalkOptions) -> Walker {
        Walker {
            path,
            options: Arc::new(options),
            command_tx: None,
            walking_task: None,
        }
    }
}

#[interface(name = "org.kde.filelight.walker")]
impl Walker {
    async fn start(
        &mut self,
        #[zbus(signal_emitter)] emitter: SignalEmitter<'_>,
    ) -> fdo::Result<zvariant::OwnedFd> {
        let (stream_read, stream_write) = pipe_with(PipeFlags::CLOEXEC)
            .map_err(|_| fdo::Error::Failed("Failed to create pipe".into()))?;

        // The data channel leading from the walker threads into the pipes.
        let (tx, mut rx) = mpsc::channel(1024);

        // The walking task (sends things into the channel)
        let root = self.path.clone();
        self.walking_task = Some(tokio::spawn(async move {
            let mut pending_dirs = vec![Path::new(&root).to_path_buf()];
            while let Some(dir) = pending_dirs.pop() {
                let entries = list_dir(&dir);

                if let Ok(entries) = &entries {
                    for entry in entries {
                        if entry.is_dir {
                            pending_dirs.push(Path::new(&dir).join(&entry.name));
                        }
                    }
                }

                let path = match dir.clone().into_string() {
                    Ok(s) => s,
                    Err(_) => {
                        let _ = tx
                            .send(Message::Error {
                                errno: 0,
                                message: "Failed to convert path to string".into(),
                            })
                            .await;
                        continue;
                    }
                };

                match entries {
                    Ok(entries) => {
                        let block = Block { path, entries };
                        let _ = tx.send(Message::Block(block)).await;
                    }
                    Err(err) => {
                        let _ = tx
                            .send(Message::Error {
                                errno: err.raw_os_error(),
                                message: err.to_string(),
                            })
                            .await;
                    }
                }
            }
        }));

        let (command_tx, mut command_rx) = mpsc::channel(16);
        self.command_tx = Some(command_tx);

        // The emitting task (reads from the channel and writes into the pipe)
        let emitter = emitter.into_owned();
        let mut file = tokio::fs::File::from_std(std::fs::File::from(stream_write));
        tokio::task::spawn(async move {
            loop {
                tokio::select! {
                    command = command_rx.recv() => {
                        match command {
                            Some(Command::Seal { new_write, ack }) => {
                                file = tokio::fs::File::from_std(std::fs::File::from(new_write));
                                let _ = ack.send(());
                            }
                            None => break,
                        }
                    }
                    message = rx.recv() => {
                        match message {
                            Some(Message::Block(block)) => {
                                let mut encode_buf: Vec<u8> = Vec::new();
                                ciborium::ser::into_writer(std::slice::from_ref(&block), &mut encode_buf)
                                    .expect("CBOR encoding of blocks cannot fail");
                                file.write_all(&encode_buf)
                                    .await.expect("Failed to write to pipe");
                            }
                            Some(Message::Error { errno, message }) => {
                                let _ = Walker::error(&emitter, errno, message).await;
                            }
                            None => break,
                        }
                    }
                }
            }

            eprintln!("Emitter task finished");
        });

        Ok(stream_read.into())
    }

    #[zbus(name = "Next")]
    async fn next_pipe(&self) -> fdo::Result<zvariant::OwnedFd> {
        match &self.walking_task {
            Some(handle) => {
                if handle.is_finished() {
                    return Err(fdo::Error::Disconnected(
                        "org.kde.filelight.walker.Finished".into(),
                    ));
                }
            }
            None => return Err(fdo::Error::Failed("the walker is gone".to_owned())),
        }

        let (stream_read, stream_write) = pipe_with(PipeFlags::CLOEXEC)
            .map_err(|_| fdo::Error::Failed("Failed to create pipe".into()))?;

        let (ack_tx, ack_rx) = oneshot::channel();
        self.command_tx
            .as_ref()
            .ok_or_else(|| fdo::Error::Failed("the walker is gone".to_owned()))?
            .send(Command::Seal {
                new_write: stream_write,
                ack: ack_tx,
            })
            .await
            .map_err(|_| fdo::Error::Failed("the walker is gone".to_owned()))?;

        // The emitter acknowledges once the old pipe is sealed and the stream switched.
        // We must not return before as otherwise we'd have a race condition.
        ack_rx
            .await
            .map_err(|_| fdo::Error::Failed("the walker is gone".to_owned()))?;

        Ok(stream_read.into())
    }

    #[zbus(signal)]
    async fn error(emitter: &SignalEmitter<'_>, code: i32, message: String) -> zbus::Result<()>;

    #[zbus(signal)]
    async fn finished(emitter: &SignalEmitter<'_>) -> zbus::Result<()>;
}
