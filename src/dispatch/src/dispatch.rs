// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
// SPDX-FileCopyrightText: 2026 Harald Sitter <sitter@kde.org>

use zbus::zvariant::OwnedObjectPath;
use zbus::{Connection, fdo, interface};

use crate::walker::Walker;

const WALKER_PATH_PREFIX: &str = "/org/kde/filelight/walker";

#[derive(Default)]
pub struct Dispatch {
    walker_counter: u64,
}

#[interface(name = "org.kde.filelight.dispatch")]
impl Dispatch {
    async fn walk(
        &mut self,
        _path: String,
        _cross_filesystem_boundaries: bool,
        _exclude_paths: Vec<String>,
        _scan_remote_mounts: bool,
        #[zbus(connection)] connection: &Connection,
    ) -> fdo::Result<OwnedObjectPath> {
        let id = {
            self.walker_counter += 1;
            self.walker_counter
        };
        let walker_path = format!("{WALKER_PATH_PREFIX}/{id}");

        let registered = connection
            .object_server()
            .at(walker_path.clone(), Walker::default())
            .await
            .map_err(|e| fdo::Error::Failed(format!("failed to register walker: {e}")))?;
        if !registered {
            return Err(fdo::Error::Failed(format!(
                "walker path {walker_path} already exists"
            )));
        }
        let path = OwnedObjectPath::try_from(walker_path)
            .map_err(|e| fdo::Error::Failed(format!("invalid walker path: {e}")))?;
        Ok(path)
    }
}
