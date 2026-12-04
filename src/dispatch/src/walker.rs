// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
// SPDX-FileCopyrightText: 2026 Harald Sitter <sitter@kde.org>

use zbus::interface;

#[derive(Default)]
pub struct Walker {}

#[interface(name = "org.kde.filelight.walker")]
impl Walker {}
