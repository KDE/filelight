// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
// SPDX-FileCopyrightText: 2026 Harald Sitter <sitter@kde.org>

//! The `org.kde.filelight.dispatch` interface served by the main process.

use zbus::interface;

#[derive(Default)]
pub struct Dispatch {}

#[interface(name = "org.kde.filelight.dispatch")]
impl Dispatch {}
