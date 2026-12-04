// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
// SPDX-FileCopyrightText: 2026 Harald Sitter <sitter@kde.org>

use std::error::Error;

use rustix::process::{Signal, set_parent_process_death_signal};

fn set_pdeathsig() {
    if let Err(error) = set_parent_process_death_signal(Some(Signal::KILL)) {
        eprintln!("Failed to set PR_SET_PDEATHSIG: {error}");
    }
}

#[tokio::main(flavor = "multi_thread")]
async fn main() -> Result<(), Box<dyn Error>> {
    set_pdeathsig();
    println!("Hello, Filelight dispatch!");
    Ok(())
}
