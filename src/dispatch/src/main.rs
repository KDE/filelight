// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
// SPDX-FileCopyrightText: 2026 Harald Sitter <sitter@kde.org>

use rustix::process::{Signal, set_parent_process_death_signal};

fn set_pdeathsig() {
    if let Err(error) = set_parent_process_death_signal(Some(Signal::KILL)) {
        eprintln!("Failed to set PR_SET_PDEATHSIG: {error}");
    }
}

fn main() {
    set_pdeathsig();
    println!("Hello, Filelight dispatch!");
}
