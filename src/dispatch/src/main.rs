// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
// SPDX-FileCopyrightText: 2026 Harald Sitter <sitter@kde.org>

use std::{error::Error, io::Read};

use rustix::process::{Signal, set_parent_process_death_signal};
use zbus::connection::Builder;

mod dispatch;
mod walker;
use dispatch::Dispatch;

const DISPATCH_PATH: &str = "/org/kde/filelight/dispatch";

fn set_pdeathsig() {
    if let Err(error) = set_parent_process_death_signal(Some(Signal::KILL)) {
        eprintln!("Failed to set PR_SET_PDEATHSIG: {error}");
    }
}

#[tokio::main(flavor = "multi_thread")]
async fn main() -> Result<(), Box<dyn Error>> {
    set_pdeathsig();

    // The GUI writes the address of its private D-Bus server to our stdin and closes the
    // channel afterwards, so read until EOF.
    let address_string = tokio::task::spawn_blocking(|| {
        let mut buffer = String::new();
        std::io::stdin().read_to_string(&mut buffer)?;
        Ok::<String, std::io::Error>(buffer)
    })
    .await??;
    let address: zbus::Address = address_string.trim().parse()?;

    let _connection = Builder::address(address)?
        .p2p()
        .serve_at(DISPATCH_PATH, Dispatch::default())?
        .build()
        .await?;

    eprintln!("filelight-dispatch: serving Dispatch at {DISPATCH_PATH}");

    // D-Bus messages are handled by the connection's internal tasks; park forever.
    std::future::pending::<()>().await;

    Ok(())
}
