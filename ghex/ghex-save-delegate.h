/* ghex-save-delegate.h
 *
 * Copyright © 2026 Logan Rathbone
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License along
 * with this program; if not, write to the Free Software Foundation, Inc.,
 * 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include "hex-document.h"
#include "libpoprocks.h"

#define GHEX_TYPE_SAVE_DELEGATE (ghex_save_delegate_get_type ())
G_DECLARE_FINAL_TYPE (GHexSaveDelegate, ghex_save_delegate, GHEX, SAVE_DELEGATE, PopSaveDelegateFile)

GHexSaveDelegate * ghex_save_delegate_new (HexDocument *doc, GFile *file);
HexDocument * ghex_save_delegate_get_document (GHexSaveDelegate *self);
void ghex_save_delegate_set_document (GHexSaveDelegate *self, HexDocument *doc);
