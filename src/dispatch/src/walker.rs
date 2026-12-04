// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
// SPDX-FileCopyrightText: 2026 Harald Sitter <sitter@kde.org>

use std::collections::HashSet;
use std::path::Path;
use std::path::PathBuf;
use std::sync::Arc;
use std::{os::fd::OwnedFd, sync::Mutex};

use rustix::io::write;
use rustix::pipe::{PipeFlags, fcntl_setpipe_size, pipe_with};
use zbus::{fdo, interface, object_server::SignalEmitter, zvariant};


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

        write(&stream_write, b"Hello, Filelight!\n")
            .map_err(|_| fdo::Error::Failed("Failed to write to pipe".into()))?;
        *self
            .stream_write
            .lock()
            .expect("Failed to lock stream_write") = Some(stream_write);

        return Ok(stream_read.into());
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
