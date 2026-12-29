/* ghex-save-delegate.c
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

#include "ghex-save-delegate.h"

enum
{
	PROP_0,
	PROP_DOCUMENT,
	N_PROPERTIES
};

static GParamSpec *properties[N_PROPERTIES];

struct _GHexSaveDelegate
{
	PopSaveDelegateFile parent_instance;

	HexDocument *doc;
};

G_DEFINE_FINAL_TYPE (GHexSaveDelegate, ghex_save_delegate, POP_TYPE_SAVE_DELEGATE_FILE)

static void
ghex_save_delegate_real_save_async (PopSaveDelegate *psd, GCancellable *cancellable, GAsyncReadyCallback callback, gpointer user_data)
{
	GHexSaveDelegate *self = GHEX_SAVE_DELEGATE(psd);
	GFile *file = pop_save_delegate_file_get_file (POP_SAVE_DELEGATE_FILE(self));
	HexDocument *doc = ghex_save_delegate_get_document (self);
	g_autoptr(DexAsyncResult) result = NULL;

	result = dex_async_result_new (self, cancellable, callback, user_data);

	if (file)
	{
		/* Sanity check */
		g_assert (file == hex_document_get_file (doc));

		/* Recall, NULL means use :file, which we've just verified to be the
		 * same as that of the delegate.
		 */
		dex_async_result_await (result, hex_document_write_to_file (doc, NULL));
	}
	else
	{
		dex_async_result_await (result, dex_future_new_reject (G_IO_ERROR, G_IO_ERROR_FAILED, "Can't save document; no file exists."));
	}
}

static gboolean
ghex_save_delegate_real_save_finish (PopSaveDelegate *psd, GAsyncResult *result, GError **error)
{
	return dex_async_result_propagate_boolean (DEX_ASYNC_RESULT(result), error);
}

static void
ghex_save_delegate_set_property (GObject *object,
		guint property_id,
		const GValue *value,
		GParamSpec *pspec)
{
	GHexSaveDelegate *self = GHEX_SAVE_DELEGATE (object);

	switch (property_id)
	{
		case PROP_DOCUMENT:
			ghex_save_delegate_set_document (self, g_value_get_object (value));
			break;

		default:
			G_OBJECT_WARN_INVALID_PROPERTY_ID (object, property_id, pspec);
			break;
	}
}

static void
ghex_save_delegate_get_property (GObject *object,
		guint property_id,
		GValue *value,
		GParamSpec *pspec)
{
	GHexSaveDelegate *self = GHEX_SAVE_DELEGATE (object);

	switch (property_id)
	{
		case PROP_DOCUMENT:
			g_value_set_object (value, ghex_save_delegate_get_document (self));
			break;

		default:
			G_OBJECT_WARN_INVALID_PROPERTY_ID (object, property_id, pspec);
			break;
	}
}

static void
ghex_save_delegate_init (GHexSaveDelegate *self)
{
}

static void
ghex_save_delegate_dispose (GObject *object)
{
	GHexSaveDelegate *self = GHEX_SAVE_DELEGATE(object);

	g_clear_object (&self->doc);

	G_OBJECT_CLASS(ghex_save_delegate_parent_class)->dispose (object);
}

static void
ghex_save_delegate_class_init (GHexSaveDelegateClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS(klass);

	object_class->dispose = ghex_save_delegate_dispose;
	object_class->set_property = ghex_save_delegate_set_property;
	object_class->get_property = ghex_save_delegate_get_property;

	POP_SAVE_DELEGATE_CLASS(klass)->save_async = ghex_save_delegate_real_save_async;
	POP_SAVE_DELEGATE_CLASS(klass)->save_finish = ghex_save_delegate_real_save_finish;

	properties[PROP_DOCUMENT] = g_param_spec_object ("document", NULL, NULL,
			HEX_TYPE_DOCUMENT,
			G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY);

	g_object_class_install_properties (object_class, N_PROPERTIES, properties);
}

void
ghex_save_delegate_set_document (GHexSaveDelegate *self, HexDocument *doc)
{
	g_return_if_fail (GHEX_IS_SAVE_DELEGATE (self));
	g_return_if_fail (HEX_IS_DOCUMENT (doc));

	if (g_set_object (&self->doc, doc))
		g_object_notify_by_pspec (G_OBJECT(self), properties[PROP_DOCUMENT]);
}

/* transfer none */
HexDocument *
ghex_save_delegate_get_document (GHexSaveDelegate *self)
{
	g_return_val_if_fail (GHEX_IS_SAVE_DELEGATE (self), NULL);

	return self->doc;
}

GHexSaveDelegate *
ghex_save_delegate_new (HexDocument *doc, GFile *file)
{
	g_return_val_if_fail (HEX_IS_DOCUMENT (doc), NULL);
	g_return_val_if_fail (G_IS_FILE (file), NULL);

	return g_object_new (GHEX_TYPE_SAVE_DELEGATE,
			"document", doc,
			"file", file,
			NULL);
}
