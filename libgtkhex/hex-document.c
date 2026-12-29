// vim: colorcolumn=80 ts=4 sw=4
/* -*- Mode: C; tab-width: 4; indent-tabs-mode: t; c-basic-offset: 4 -*- */
/* hex-document.c - implementation of a hex document

   Copyright (C) 1998 - 2004 Free Software Foundation

   Copyright © 2005-2020 Various individual contributors, including
   but not limited to: Jonathon Jongsma, Kalev Lember, who continued
   to maintain the source code under the licensing terms described
   herein and below.

   Copyright © 2021-2026 Logan Rathbone <poprocks@gmail.com>

   GHex is free software; you can redistribute it and/or
   modify it under the terms of the GNU General Public License as
   published by the Free Software Foundation; either version 2 of the
   License, or (at your option) any later version.

   GHex is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
   General Public License for more details.

   You should have received a copy of the GNU General Public License
   along with GHex; see the file COPYING.
   If not, write to the Free Software Foundation, Inc.,
   51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.

   Author: Jaka Mocnik <jaka@gnu.org>
 */

#include "hex-document.h"

#include "hex-buffer-malloc-private.h"
#include "hex-file-monitor-private.h"
#include "hex-document-private.h"
#include "hex-search-info-private.h"

#include "libgtkhex-enums.h"

#include <stdio.h>
#include <string.h>
#include <stdint.h>

#include <glib/gi18n.h>

#include "config.h"

static void hex_document_real_changed   (HexDocument *doc, GListModel *change_list, gboolean undoable);
static void hex_document_real_redo      (HexDocument *doc);
static void hex_document_real_undo      (HexDocument *doc);
static void free_stack                  (GList *stack);
static void undo_stack_push             (HexDocument *doc, GListModel *change_list);
static void undo_stack_descend          (HexDocument *doc);
static void undo_stack_ascend           (HexDocument *doc);
static void undo_stack_free             (HexDocument *doc);

#define MAX_UNDO_DEPTH 1024
#define REGEX_SEARCH_LEN 1024
#define SEARCH_CHUNK_SIZE 1024

/* SIGNALS */

enum {
	DOCUMENT_CHANGED,
	UNDO,
	REDO,
	FILE_NAME_CHANGED,
	FILE_SAVE_STARTED,
	FILE_SAVED,
	FILE_READ_STARTED,
	FILE_READ_ERROR,
	FILE_LOADED,
	LAST_SIGNAL
};

static guint hex_signals[LAST_SIGNAL];

/* PROPERTIES */

enum
{
	PROP_0,
	PROP_GFILE,
	PROP_BUFFER,
	PROP_CAN_UNDO,
	PROP_CAN_REDO,
	PROP_CHANGED,
	N_PROPERTIES
};

static GParamSpec *properties[N_PROPERTIES];

/* <HexChangeData> */

/**
 * HexChangeData:
 *
 * An object containing metadata about a change made to a
 * [class@Hex.Document].
 *
 * The data is modified internally as the `HexDocument` changes, but when
 * accessed it is read-only.
 *
 * Although it is not implemented as such, it is utilized in a way similar
 * to a tagged union.
 *
 * The [property@Hex.ChangeData:change-type] property will indicate the
 * type of change. From there, details of that change may be probed from
 * other properties within the object. See
 * [id@hex_change_data_get_change_type] for more information on which
 * properties are associated with each change type.
 *
 * For example:
 *
 * ```c
 * gint64 start_offset, end_offset;
 *
 * switch (hex_change_data_get_change_type (change_data)) {
 *     case HEX_CHANGE_STRING:
 *         start_offset = hex_change_data_get_start_offset (change_data);
 *         end_offset = hex_change_data_get_end_offset (change_data);
 *         // ... do something with the start and end offset
 *         break;
 *
 *     case HEX_CHANGE_EXTERNAL_FILE_CHANGE:
 *         // show a toast... start_offset and end_offset are not
 *         // applicable with this type of change.
 *         break;
 *
 *     default:
 *         // we don't handle any other changes...
 *         break;
 * }
 * ```
 */

enum
{
	CD_PROP_0,
	CD_PROP_CHANGE_TYPE,
	CD_PROP_START_OFFSET,
	CD_PROP_END_OFFSET,
	CD_PROP_REP_LEN,
	CD_PROP_LOWER_NIBBLE,
	CD_PROP_INSERT,
	CD_PROP_STRING,
	CD_PROP_BYTE,
	CD_PROP_EXTERNAL_FILE_CHANGE,
	CD_N_PROPERTIES
};

static GParamSpec *cd_properties[CD_N_PROPERTIES];

G_DEFINE_FINAL_TYPE (HexChangeData, hex_change_data, G_TYPE_OBJECT)

static void
hex_change_data_set_property (GObject *object,
		guint property_id,
		const GValue *value,
		GParamSpec *pspec)
{
	HexChangeData *self = HEX_CHANGE_DATA(object);

	switch (property_id)
	{
		case CD_PROP_CHANGE_TYPE:
			self->type = g_value_get_enum (value);
			break;

		case CD_PROP_START_OFFSET:
			self->start = g_value_get_int64 (value);
			break;

		case CD_PROP_END_OFFSET:
			self->end = g_value_get_int64 (value);
			break;

		case CD_PROP_REP_LEN:
			self->rep_len = g_value_get_ulong (value);
			break;

		case CD_PROP_LOWER_NIBBLE:
			self->lower_nibble = g_value_get_boolean (value);
			break;

		case CD_PROP_INSERT:
			self->insert = g_value_get_boolean (value);
			break;

		case CD_PROP_STRING:
			g_clear_pointer (&self->v_string, g_bytes_unref);
			self->v_string = g_value_dup_boxed (value);
			break;

		case CD_PROP_BYTE:
			self->v_byte = g_value_get_uchar (value);
			break;

		case CD_PROP_EXTERNAL_FILE_CHANGE:
			self->external_file_change = g_value_get_boolean (value);
			break;

		default:
			G_OBJECT_WARN_INVALID_PROPERTY_ID (object, property_id, pspec);
			break;
	}
}

static void
hex_change_data_get_property (GObject *object,
		guint property_id,
		GValue *value,
		GParamSpec *pspec)
{
	HexChangeData *self = HEX_CHANGE_DATA(object);

	switch (property_id)
	{
		case CD_PROP_CHANGE_TYPE:
			g_value_set_enum (value, hex_change_data_get_change_type (self));
			break;

		case CD_PROP_START_OFFSET:
			g_value_set_int64 (value, hex_change_data_get_start_offset (self));
			break;

		case CD_PROP_END_OFFSET:
			g_value_set_int64 (value, hex_change_data_get_end_offset (self));
			break;

		case CD_PROP_REP_LEN:
			g_value_set_ulong (value, hex_change_data_get_rep_len (self));
			break;

		case CD_PROP_LOWER_NIBBLE:
			g_value_set_boolean (value, hex_change_data_get_lower_nibble (self));
			break;

		case CD_PROP_INSERT:
			g_value_set_boolean (value, hex_change_data_get_insert (self));
			break;

		case CD_PROP_STRING:
			g_value_set_boxed (value, hex_change_data_get_string (self));
			break;

		case CD_PROP_BYTE:
			g_value_set_uchar (value, hex_change_data_get_byte (self));
			break;

		case CD_PROP_EXTERNAL_FILE_CHANGE:
			g_value_set_boolean (value, hex_change_data_get_external_file_change (self));
			break;

		default:
			G_OBJECT_WARN_INVALID_PROPERTY_ID (object, property_id, pspec);
			break;
	}
}

static void
hex_change_data_init (HexChangeData *data)
{
}

static void
hex_change_data_finalize (GObject *object)
{
	HexChangeData *data = HEX_CHANGE_DATA(object);

	g_clear_pointer (&data->v_string, g_bytes_unref);
}

static void
hex_change_data_class_init (HexChangeDataClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS(klass);
	GParamFlags default_flags = G_PARAM_STATIC_STRINGS | G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY;

	object_class->finalize = hex_change_data_finalize;
	object_class->set_property = hex_change_data_set_property;
	object_class->get_property = hex_change_data_get_property;

	/**
	 * HexChangeData:change-type:
	 *
	 * The change type.
	 */
	cd_properties[CD_PROP_CHANGE_TYPE] = g_param_spec_enum ("change-type", NULL, NULL,
			HEX_TYPE_CHANGE_TYPE,
			HEX_CHANGE_STRING,
			default_flags);

	cd_properties[CD_PROP_START_OFFSET] = g_param_spec_int64 ("start-offset", NULL, NULL,
			0, INT64_MAX, 0,
			default_flags);

	cd_properties[CD_PROP_END_OFFSET] = g_param_spec_int64 ("end-offset", NULL, NULL,
			0, INT64_MAX, 0,
			default_flags);

	cd_properties[CD_PROP_REP_LEN] = g_param_spec_ulong ("rep-len", NULL, NULL,
			0, ULONG_MAX, 0,
			default_flags);

	cd_properties[CD_PROP_LOWER_NIBBLE] = g_param_spec_boolean ("lower-nibble", NULL, NULL,
			FALSE,
			default_flags);

	cd_properties[CD_PROP_INSERT] = g_param_spec_boolean ("insert", NULL, NULL,
			FALSE,
			default_flags);

	cd_properties[CD_PROP_STRING] = g_param_spec_boxed ("string", NULL, NULL,
			G_TYPE_BYTES,
			default_flags);

	cd_properties[CD_PROP_BYTE] = g_param_spec_uchar ("byte", NULL, NULL,
			0, UCHAR_MAX, 0,
			default_flags);

	cd_properties[CD_PROP_EXTERNAL_FILE_CHANGE] = g_param_spec_boolean ("external-file-change", NULL, NULL,
			FALSE,
			default_flags);

	g_object_class_install_properties (object_class, CD_N_PROPERTIES, cd_properties);
}

gint64
hex_change_data_get_start_offset (HexChangeData *data)
{
	g_return_val_if_fail (HEX_IS_CHANGE_DATA (data), 0);

	return data->start;
}

gint64
hex_change_data_get_end_offset (HexChangeData *data)
{
	g_return_val_if_fail (HEX_IS_CHANGE_DATA (data), 0);

	return data->end;
}

size_t
hex_change_data_get_rep_len (HexChangeData *data)
{
	g_return_val_if_fail (HEX_IS_CHANGE_DATA (data), 0);

	return data->rep_len;
}

gboolean
hex_change_data_get_lower_nibble (HexChangeData *data)
{
	g_return_val_if_fail (HEX_IS_CHANGE_DATA (data), FALSE);

	return data->lower_nibble;
}

gboolean
hex_change_data_get_insert (HexChangeData *data)
{
	g_return_val_if_fail (HEX_IS_CHANGE_DATA (data), FALSE);

	return data->insert;
}

/**
 * hex_change_data_get_change_type:
 *
 * Gets the change type as `HexChangeType`.
 *
 * The following is a breakdown of what properties should be inspected in
 * relation to the change type:
 *
 * * **`HEX_CHANGE_STRING`**: `:start-offset`, `:end-offset`, `:rep-len`, `:string`
 * * **`HEX_CHANGE_BYTE`**: `:start-offset`, `:end-offset` (will be equal to start-offset), `:insert`, `:byte`.
 * * **`HEX_CHANGE_EXTERNAL_FILE_CHANGE`**: `:external-file-change`
 */
HexChangeType
hex_change_data_get_change_type (HexChangeData *data)
{
	g_return_val_if_fail (HEX_IS_CHANGE_DATA (data), HEX_CHANGE_STRING);

	return data->type;
}

/* transfer none */
GBytes *
hex_change_data_get_string (HexChangeData *data)
{
	g_return_val_if_fail (HEX_IS_CHANGE_DATA (data), NULL);

	return data->v_string;
}

guint8
hex_change_data_get_byte (HexChangeData *data)
{
	g_return_val_if_fail (HEX_IS_CHANGE_DATA (data), 0);

	return data->v_byte;
}

gboolean
hex_change_data_get_external_file_change (HexChangeData *data)
{
	g_return_val_if_fail (HEX_IS_CHANGE_DATA (data), FALSE);

	return data->external_file_change;
}

/* </HexChangeData> */

/* GOBJECT DEFINITION */

/**
 * HexDocument:
 *
 * `HexDocument` is an object which allows raw data to be loaded,
 * saved and manipulated.
 *
 * # Buffers
 *
 * A `HexDocument` is backed by a [type@Hex.Buffer]. When a `HexDocument` is
 * created and utilized, it is generally not necessary to set or manipulate the
 * buffer itself unless you need to access specific functionality that only the
 * `HexBuffer` interface allows.
 *
 * This is because as you use the typical `HexDocument` methods, `HexDocument`
 * will try to select an appropriate buffer and manipulate it implicitly.
 *
 * The automatic selection of a buffer type can be overridden by using the
 * `HEX_BUFFER` environment variable to specify which backend should be tried
 * first as the default. This is only recommended for testing and debugging
 * purposes.
 *
 * The [property@Hex.Document:buffer] is also a standard object property and
 * can be manually be set or retrieved in the usual way.
 */
struct _HexDocument
{
	GObject object;

	GFile *file;
	gboolean changed;

	HexBuffer *buffer;
	gboolean file_buffer_set;

	HexFileMonitor *monitor;

	GList *undo_stack; /* stack base */
	GList *undo_top;   /* top of the stack (for redo) */
	int undo_depth;  /* number of els on stack */

	GMutex mutex;
};

G_DEFINE_FINAL_TYPE (HexDocument, hex_document, G_TYPE_OBJECT)


/* PROPERTIES - GETTERS AND SETTERS */

static void
hex_document_set_property (GObject *object,
		guint property_id,
		const GValue *value,
		GParamSpec *pspec)
{
	HexDocument *doc = HEX_DOCUMENT(object);

	switch (property_id)
	{
		case PROP_GFILE:
			hex_document_set_file (doc, g_value_get_object (value));
			break;

		case PROP_BUFFER:
			hex_document_set_buffer (doc, g_value_get_object (value));
			break;

		default:
			/* We don't have any other property... */
			G_OBJECT_WARN_INVALID_PROPERTY_ID (object, property_id, pspec);
			break;
	}
}

static void
hex_document_get_property (GObject *object,
		guint property_id,
		GValue *value,
		GParamSpec *pspec)
{
	HexDocument *doc = HEX_DOCUMENT(object);

	switch (property_id)
	{
		case PROP_GFILE:
			g_value_set_object (value, hex_document_get_file (doc));
			break;

		case PROP_BUFFER:
			g_value_set_object (value, hex_document_get_buffer (doc));
			break;

		case PROP_CAN_UNDO:
			g_value_set_boolean (value, hex_document_get_can_undo (doc));
			break;

		case PROP_CAN_REDO:
			g_value_set_boolean (value, hex_document_get_can_redo (doc));
			break;

		case PROP_CHANGED:
			g_value_set_boolean (value, hex_document_get_changed (doc));
			break;

		default:
			/* We don't have any other property... */
			G_OBJECT_WARN_INVALID_PROPERTY_ID (object, property_id, pspec);
			break;
	}
}

/* ---- */

static void
free_stack (GList *stack)
{
	if (!stack)
		return;

	g_list_free_full (stack, g_object_unref);
}

/* change_list: transfer none (takes a ref) */
static void
undo_stack_push (HexDocument *doc, GListModel *change_list)
{
	g_assert (HEX_IS_DOCUMENT (doc));
	g_assert (G_IS_LIST_MODEL (change_list));

	if (doc->undo_stack != doc->undo_top)
	{
		GList *stack_rest = doc->undo_stack;

		doc->undo_stack = doc->undo_top;
		if(doc->undo_top) {
			doc->undo_top->prev->next = NULL;
			doc->undo_top->prev = NULL;
		}
		free_stack(stack_rest);
	}

	doc->undo_depth++;

	if(doc->undo_depth > MAX_UNDO_DEPTH) {
		GList *last;

		last = g_list_last(doc->undo_stack);
		doc->undo_stack = g_list_remove_link(doc->undo_stack, last);
		doc->undo_depth--;
		free_stack(last);
	}

	doc->undo_stack = g_list_prepend (doc->undo_stack, g_object_ref (change_list));
	doc->undo_top = doc->undo_stack;

	g_object_notify_by_pspec (G_OBJECT(doc), properties[PROP_CAN_UNDO]);
	g_object_notify_by_pspec (G_OBJECT(doc), properties[PROP_CAN_REDO]);
}

static void
undo_stack_descend (HexDocument *doc)
{
	if (doc->undo_top == NULL)
		return;

	doc->undo_top = doc->undo_top->next;
	doc->undo_depth--;

	g_object_notify_by_pspec (G_OBJECT(doc), properties[PROP_CAN_UNDO]);
	g_object_notify_by_pspec (G_OBJECT(doc), properties[PROP_CAN_REDO]);
}

static void
undo_stack_ascend (HexDocument *doc)
{
	if (doc->undo_stack == NULL || doc->undo_top == doc->undo_stack)
		return;

	if (doc->undo_top == NULL)
		doc->undo_top = g_list_last (doc->undo_stack);
	else
		doc->undo_top = doc->undo_top->prev;

	doc->undo_depth++;

	g_object_notify_by_pspec (G_OBJECT(doc), properties[PROP_CAN_UNDO]);
	g_object_notify_by_pspec (G_OBJECT(doc), properties[PROP_CAN_REDO]);
}

static void
undo_stack_free (HexDocument *doc)
{
	if (doc->undo_stack == NULL)
		return;

	g_clear_pointer (&doc->undo_stack, free_stack);
	doc->undo_top = NULL;
	doc->undo_depth = 0;

	g_object_notify_by_pspec (G_OBJECT(doc), properties[PROP_CAN_UNDO]);
	g_object_notify_by_pspec (G_OBJECT(doc), properties[PROP_CAN_REDO]);
}

static void
monitor_file_changed_cb (HexDocument *doc,
                              GParamSpec *pspec,
                              HexFileMonitor *monitor)
{
	if (hex_file_monitor_get_changed(monitor))
	{
		g_autoptr(HexChangeData) change_data = NULL;

		_hex_document_set_changed (doc, TRUE);

		change_data = g_object_new (HEX_TYPE_CHANGE_DATA,
				"external-file-change", TRUE,
				NULL);

		hex_document_changed (doc, change_data, FALSE);
	}
}

static void
hex_document_dispose (GObject *obj)
{
	HexDocument *doc = HEX_DOCUMENT(obj);
	
	g_clear_object (&doc->file);
	g_clear_object (&doc->buffer);
	g_clear_object (&doc->monitor);
	g_mutex_clear (&doc->mutex);

	G_OBJECT_CLASS(hex_document_parent_class)->dispose (obj);
}

static void
hex_document_finalize (GObject *obj)
{
	HexDocument *doc = HEX_DOCUMENT (obj);
	
	undo_stack_free (doc);

	G_OBJECT_CLASS(hex_document_parent_class)->finalize (obj);
}

static void
hex_document_real_changed (HexDocument *doc, GListModel *change_list, gboolean undoable)
{
	g_assert (HEX_IS_DOCUMENT (doc));
	g_assert (G_IS_LIST_MODEL (change_list) && g_list_model_get_item_type (change_list) == HEX_TYPE_CHANGE_DATA);

	if (undoable)
		undo_stack_push (doc, change_list);
}

static void
hex_document_class_init (HexDocumentClass *klass)
{
	GObjectClass *gobject_class = G_OBJECT_CLASS(klass);
	GParamFlags default_flags = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS |
		G_PARAM_EXPLICIT_NOTIFY;
	
	gobject_class->finalize = hex_document_finalize;
	gobject_class->dispose = hex_document_dispose;
	gobject_class->set_property = hex_document_set_property;
	gobject_class->get_property = hex_document_get_property;

	/* PROPERTIES */

	/**
	 * HexDocument:file:
	 *
	 * The active file of the document.
	 */
	properties[PROP_GFILE] = g_param_spec_object ("file", NULL, NULL,
			G_TYPE_FILE,
			default_flags);

	/**
	 * HexDocument:buffer:
	 *
	 * The active buffer of the document.
	 */
	properties[PROP_BUFFER] = g_param_spec_object ("buffer", NULL, NULL,
			HEX_TYPE_BUFFER,
			default_flags);

	/**
	 * HexDocument:can-undo:
	 *
	 * Whether an undo operation is permitted.
	 */
	properties[PROP_CAN_UNDO] = g_param_spec_boolean ("can-undo", NULL, NULL,
			FALSE,
			G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_READABLE);

	/**
	 * HexDocument:can-redo:
	 *
	 * Whether a redo operation is permitted.
	 */
	properties[PROP_CAN_REDO] = g_param_spec_boolean ("can-redo", NULL, NULL,
			FALSE,
			G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_READABLE);

	/**
	 * HexDocument:changed: (getter get_changed)
	 *
	 * Whether the document has changed.
	 */
	properties[PROP_CHANGED] = g_param_spec_boolean ("changed", NULL, NULL,
			FALSE,
			G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_READABLE);

	g_object_class_install_properties (gobject_class, N_PROPERTIES, properties);

	/* SIGNALS */
	
	/**
	 * HexDocument::document-changed:
	 * @self: the document that received the signal
	 * @list_model: a list model of the changes, of type [type@Hex.ChangeData]
	 * @undoable: whether the operation should be undoable
	 *
	 * Emitted when the document is changed.
	 */
	hex_signals[DOCUMENT_CHANGED] =
		g_signal_new_class_handler ("document-changed",
				G_OBJECT_CLASS_TYPE (gobject_class),
				G_SIGNAL_RUN_FIRST,
				G_CALLBACK(hex_document_real_changed),
				NULL, NULL, NULL,
				G_TYPE_NONE,
				2,
				G_TYPE_LIST_MODEL, G_TYPE_BOOLEAN);

	/**
	 * HexDocument::undo:
	 *
	 * Emitted when an undo operation is performed.
	 */
	hex_signals[UNDO] = 
		g_signal_new_class_handler ("undo",
				G_OBJECT_CLASS_TYPE (gobject_class),
				G_SIGNAL_RUN_FIRST,
				G_CALLBACK(hex_document_real_undo),
				NULL, NULL, NULL,
				G_TYPE_NONE,
				0);

	/**
	 * HexDocument::redo:
	 *
	 * Emitted when a redo operation is performed.
	 */
	hex_signals[REDO] = 
		g_signal_new_class_handler ("redo",
				G_OBJECT_CLASS_TYPE (gobject_class),
				G_SIGNAL_RUN_FIRST,
				G_CALLBACK(hex_document_real_redo),
				NULL, NULL, NULL,
				G_TYPE_NONE,
				0);

	/**
	 * HexDocument::file-name-changed:
	 *
	 * Emitted when the filename of the document changes.
	 */
	hex_signals[FILE_NAME_CHANGED] = 
		g_signal_new_class_handler ("file-name-changed",
				G_OBJECT_CLASS_TYPE (gobject_class),
				G_SIGNAL_RUN_FIRST,
				NULL,
				NULL, NULL, NULL,
				G_TYPE_NONE,
				0);

	/**
	 * HexDocument::file-save-started:
	 *
	 * Emitted when a file-save operation commences.
	 */
	hex_signals[FILE_SAVE_STARTED] =
		g_signal_new_class_handler ("file-save-started",
				G_OBJECT_CLASS_TYPE (gobject_class),
				G_SIGNAL_RUN_FIRST,
				NULL,
				NULL, NULL, NULL,
				G_TYPE_NONE,
				0);

	/**
	 * HexDocument::file-saved:
	 *
	 * Emitted when a file-save operation is completed.
	 */
	hex_signals[FILE_SAVED] =
		g_signal_new_class_handler ("file-saved",
				G_OBJECT_CLASS_TYPE (gobject_class),
				G_SIGNAL_RUN_FIRST,
				NULL,
				NULL, NULL, NULL,
				G_TYPE_NONE,
				0);

	/**
	 * HexDocument::file-read-started:
	 *
	 * Emitted when a file-read operation commences.
	 */
	hex_signals[FILE_READ_STARTED] =
		g_signal_new_class_handler ("file-read-started",
				G_OBJECT_CLASS_TYPE (gobject_class),
				G_SIGNAL_RUN_FIRST,
				NULL,
				NULL, NULL, NULL,
				G_TYPE_NONE,
				0);

	/**
	 * HexDocument::file-read-error:
	 * @self: the document that received the signal
	 * @error: the error indicating why the file read failed
	 *
	 * Emitted when a file-read operation fails.
	 */
	hex_signals[FILE_READ_ERROR] =
		g_signal_new_class_handler ("file-read-error",
				G_OBJECT_CLASS_TYPE (gobject_class),
				G_SIGNAL_RUN_FIRST,
				NULL,
				NULL, NULL, NULL,
				G_TYPE_NONE,
				1,
				G_TYPE_ERROR);

	/**
	 * HexDocument::file-loaded:
	 *
	 * Emitted when a file is finished loading.
	 */
	hex_signals[FILE_LOADED] =
		g_signal_new_class_handler ("file-loaded",
				G_OBJECT_CLASS_TYPE (gobject_class),
				G_SIGNAL_RUN_FIRST,
				NULL,
				NULL, NULL, NULL,
				G_TYPE_NONE,
				0);
}

static void
hex_document_init (HexDocument *doc)
{
	/* Initialize the malloc buffer for now. If a file is set, the preferred
	 * buffer will be initialized at that time.
	 */
	doc->buffer = hex_buffer_malloc_new (NULL);

	g_mutex_init (&doc->mutex);
}

/*-------- public API starts here --------*/

/**
 * hex_document_new:
 *
 * Creates a new empty `HexDocument`.
 *
 * Returns: a new `HexDocument` object.
 */
HexDocument *
hex_document_new (void)
{
	return g_object_new (HEX_TYPE_DOCUMENT, NULL);
}

/**
 * hex_document_set_file:
 * @file: a valid file on the system
 *
 * Sets the file of a `HexDocument`.
 *
 * Unlike traditional setters, this operation can fail by returning `FALSE` in
 * the event that the file is not a type that can be properly read by
 * `HexDocument` and as such no valid buffer can be selected to read it.
 *
 * Returns: `TRUE` if the operation was successful; `FALSE` otherwise.
 */
gboolean
hex_document_set_file (HexDocument *doc, GFile *file)
{
	g_return_val_if_fail (HEX_IS_DOCUMENT (doc), FALSE);
	g_return_val_if_fail (G_IS_FILE (file), FALSE);

	if (!doc->file_buffer_set)
	{
		HexBuffer *try_buf = NULL;
		const char *default_buf;

		default_buf = g_getenv ("HEX_BUFFER");

		/* Set the mmap buffer if possible */

		if (!default_buf)
			default_buf = "mmap";

		g_debug ("%s: Trying to set requested buffer: %s", __func__, default_buf);

		try_buf = hex_buffer_util_new (default_buf, NULL);
		if (! try_buf)
		{
			if G_LIKELY (default_buf != NULL)
			{
				g_warning ("%s: Failed to initialize the requested buffer: %s. Falling back to `malloc`.",
						__func__, default_buf);
				try_buf = hex_buffer_util_new (NULL, NULL);
			}
			else
				g_error ("Failed to initialize the standard `malloc` buffer.");
		}

		hex_document_set_buffer (doc, try_buf);
		doc->file_buffer_set = TRUE;
	}

	/* Only the malloc backend can open 0-length files */
	if (hex_buffer_util_get_file_size (file) == 0)
	{
		HexBuffer *buf;

		g_debug ("%s: Zero-length file detected. Attempting to set `malloc` buffer.", __func__);
		buf = hex_buffer_util_new ("malloc", file);
		hex_document_set_buffer (doc, buf);
	}

	if (! hex_buffer_set_file (doc->buffer, file)) {
		g_debug ("%s: Invalid file", __func__);
		return FALSE;
	}

	g_clear_object (&doc->file);
	doc->file = g_object_ref (file);

	g_signal_emit (doc, hex_signals[FILE_NAME_CHANGED], 0);
	g_object_notify_by_pspec (G_OBJECT(doc), properties[PROP_BUFFER]);

	g_clear_object (&doc->monitor);
	doc->monitor = hex_file_monitor_new (file);
	g_signal_connect_object(doc->monitor,
	                        "notify::changed",
	                        G_CALLBACK (monitor_file_changed_cb),
	                        doc,
	                        G_CONNECT_SWAPPED);

	g_object_notify_by_pspec (G_OBJECT(doc), properties[PROP_GFILE]);

	return TRUE;
}

/**
 * hex_document_new_from_file:
 * @file: a `GFile` pointing to a valid file on the system
 *
 * A convenience method to create a new `HexDocument` from file.
 *
 * Returns: a `HexDocument` pre-loaded with a file ready for a
 *   [id@hex_document_read] operation, or `NULL` if the operation failed.
 */
HexDocument *
hex_document_new_from_file (GFile *file)
{
	HexDocument *doc;

	g_return_val_if_fail (G_IS_FILE (file), NULL);
	
	doc = hex_document_new ();

	if (! hex_document_set_file (doc, file))
	{
		g_clear_object (&doc);
	}

	return doc;
}

/**
 * hex_document_set_nibble:
 * @val: a character to set the nibble as
 * @offset: offset in bytes within the payload
 * @lower_nibble: `TRUE` if targetting the lower nibble (2nd hex digit);
 *   `FALSE` if targetting the upper nibble (1st hex digit)
 * @insert: `TRUE` if the operation should be insert mode, `FALSE` if in
 *   overwrite mode
 * @undoable: whether the operation should be undoable
 *
 * Set a particular nibble of a `HexDocument`.
 */
void
hex_document_set_nibble (HexDocument *doc, gint64 offset, guint8 val, gboolean lower_nibble, gboolean insert, gboolean undoable)
{
	g_autoptr(HexChangeData) change_data = NULL;
	guint8 nibble_byte;
	g_autoptr(GBytes) bytes = NULL;

	g_return_if_fail (HEX_IS_DOCUMENT (doc));

	_hex_document_set_changed (doc, TRUE);

	change_data = g_object_new (HEX_TYPE_CHANGE_DATA, NULL);

	change_data->start = offset;
	change_data->end = offset;
	change_data->type = HEX_CHANGE_BYTE;
	change_data->lower_nibble = lower_nibble;
	change_data->insert = insert;

	change_data->v_byte = hex_buffer_get_byte (doc->buffer, offset);

	/* If in insert mode and on lower nibble, let the user enter the 2nd
	 * nibble on the selected byte, and don't insert a new byte until the
	 * next keystroke. nb: This has the side effect of only letting you
	 * insert a new byte if you're on the upper nibble...
	 */
	if (!lower_nibble && insert)
		change_data->rep_len = 0;
	else
		change_data->rep_len = 1;

	/* some 80s C magic right here, folks */
	nibble_byte = (change_data->v_byte & (lower_nibble ? 0xF0 : 0x0F)) |
			(lower_nibble ? val : (val << 4));

	bytes = g_bytes_new (&nibble_byte, 1);

	if (hex_buffer_set_data (doc->buffer, offset, bytes, change_data->rep_len))
	{
		hex_document_changed (doc, change_data, undoable);
	}
}

/**
 * hex_document_set_byte:
 * @offset: offset in bytes within the payload
 * @val: a character to set the byte as
 * @insert: `TRUE` if the operation should be insert mode, `FALSE` if in
 *   overwrite mode
 * @undoable: whether the operation should be undoable
 *
 * Set a particular byte of a `HexDocument` at position `offset` within
 * the payload.
 */
void
hex_document_set_byte (HexDocument *doc, gint64 offset, guint8 val, gboolean insert, gboolean undoable)
{
	g_autoptr(HexChangeData) change_data = NULL;
	g_autoptr(GBytes) bytes = NULL;

	g_return_if_fail (HEX_IS_DOCUMENT (doc));

	_hex_document_set_changed (doc, TRUE);

	change_data = g_object_new (HEX_TYPE_CHANGE_DATA, NULL);

	change_data->start = offset;
	change_data->end = offset;
	change_data->rep_len = (insert ? 0 : 1);
	change_data->v_string = NULL;
	change_data->type = HEX_CHANGE_BYTE;
	change_data->lower_nibble = FALSE;
	change_data->insert = insert;

	change_data->v_byte = hex_buffer_get_byte (doc->buffer, offset);

	bytes = g_bytes_new (&val, 1);

	if (hex_buffer_set_data (doc->buffer, offset, bytes, change_data->rep_len))
	{
		hex_document_changed (doc, change_data, undoable);
	}
}

/**
 * hex_document_set_data:
 * @offset: offset in bytes within the payload
 * @data: the data being provided, or `NULL`
 * @rep_len: amount of bytes to replace/overwrite (if any)
 * @undoable: whether the operation should be undoable
 *
 * Set data within a document.
 *
 * This method is a higher level wrapper for [id@hex_buffer_set_data], which
 * will update the state of the document and emit the applicable signals. See
 * the description of that method for more details.
 */
void
hex_document_set_data (HexDocument *doc, gint64 offset, GBytes *data, size_t rep_len, gboolean undoable)
{
	g_autoptr(HexChangeData) change_data = NULL;
	size_t len;

	g_return_if_fail (HEX_IS_DOCUMENT (doc));

	len = data ? g_bytes_get_size (data) : 0;

	_hex_document_set_changed (doc, TRUE);

	change_data = g_object_new (HEX_TYPE_CHANGE_DATA, NULL);

	change_data->start = offset;
	change_data->end = change_data->start + len - 1;
	change_data->rep_len = rep_len;
	change_data->type = HEX_CHANGE_STRING;
	change_data->lower_nibble = FALSE;

	change_data->v_string = hex_buffer_get_data (doc->buffer, offset, rep_len);

	if (hex_buffer_set_data (doc->buffer, offset, data, rep_len))
	{
		hex_document_changed (doc, change_data, undoable);
	}
}

/**
 * hex_document_set_data_multi_start:
 *
 * Commences an multi-part operation to set data within a `HexDocument`.
 *
 * This allows data-setting operations to be grouped so that, for instance, a
 * single undo or redo operation can handle all of these operations at once.
 *
 * An owned [type@Gio.ListModel] will be returned, which will typically be
 * passed to [id@hex_document_set_data_multi_add] as data is added to the
 * multi-part operation, and to [id@hex_document_set_data_multi_end] to
 * complete the multi-part operation.
 *
 * If the multi-part operation needs to be aborted mid-construction, the owned
 * `GListModel` can be destroyed.
 *
 * Returns: (transfer full): An owned `GListModel`.
 */
GListModel *
hex_document_set_data_multi_start (HexDocument *doc)
{
	g_autoptr(GListStore) store = NULL;

	g_return_val_if_fail (HEX_IS_DOCUMENT (doc), NULL);

	store = g_list_store_new (HEX_TYPE_CHANGE_DATA);

	return G_LIST_MODEL (g_steal_pointer (&store));
}

/**
 * hex_document_set_data_multi_add:
 * @change_list: (transfer none): a list model created by
 *   [id@hex_document_set_data_multi_start]
 * @offset: offset in bytes within the payload
 * @data: the data being provided, or `NULL`
 * @rep_len: amount of bytes to replace/overwrite (if any)
 * 
 * Add to a multi-part operation to set data within a `HexDocument`.
 *
 * The @change_list passed to this function must be a list model returned by
 * [id@hex_document_set_data_multi_start].
 *
 * Once all of the data has been added to the @change_list that is required,
 * you will then conclude the operation and relinquish ownership of the
 * @change_list via [id@hex_document_set_data_multi_end].
 *
 * Returns: `TRUE` if the operation was successful; `FALSE` in the unlikely
 *   event of an error.
 */
gboolean
hex_document_set_data_multi_add (HexDocument *doc, GListModel *change_list, gint64 offset, GBytes *data, size_t rep_len)
{
	GListStore *store = (GListStore *) change_list;
	g_autoptr(HexChangeData) change_data = NULL;
	size_t len;

	g_return_val_if_fail (HEX_IS_DOCUMENT (doc), FALSE);
	g_return_val_if_fail (G_IS_LIST_STORE (store), FALSE);

	len = data ? g_bytes_get_size (data) : 0;

	change_data = g_object_new (HEX_TYPE_CHANGE_DATA, NULL);

	change_data->start = offset;
	change_data->end = change_data->start + len - 1;
	change_data->rep_len = rep_len;
	change_data->type = HEX_CHANGE_STRING;
	change_data->lower_nibble = FALSE;

	change_data->v_string = hex_buffer_get_data (doc->buffer, offset, rep_len);

	if (hex_buffer_set_data (doc->buffer, offset, data, rep_len))
	{
		g_list_store_append (store, change_data);

		return TRUE;
	}

	return FALSE;
}

/**
 * hex_document_set_data_multi_end:
 * @change_list: (transfer full): a list model created by
 *   [id@hex_document_set_data_multi_start]
 * @undoable: whether the operation should be undoable
 * 
 * Ends a multi-part operation to set data within a `HexDocument`.
 *
 * As this will result in the `::document-changed` signal being emitted as well
 * as the `:changed` property being updated, so it is not recommended to call
 * this method outside of the main thread.
 */
void
hex_document_set_data_multi_end (HexDocument *doc, GListModel *change_list, gboolean undoable)
{
	/* We regain ownership here */
	g_autoptr(GListStore) store = (GListStore *) change_list;

	g_return_if_fail (HEX_IS_DOCUMENT (doc));
	g_return_if_fail (G_IS_LIST_STORE (store));

	if (! g_list_model_get_n_items (change_list))
	{
		g_debug ("%s: empty change list passed. Ignoring and returning.", __func__);
		return;
	}

	hex_document_changed_multi (doc, change_list, undoable);
	_hex_document_set_changed (doc, TRUE);
}

/**
 * hex_document_delete_data:
 * @offset: offset in bytes within the payload
 * @len: length in bytes of the data to be deleted
 * @undoable: whether the operation should be undoable
 *
 * Delete data at `offset` of `length` within the buffer.
 */
void
hex_document_delete_data (HexDocument *doc, gint64 offset, size_t len, gboolean undoable)
{
	g_return_if_fail (HEX_IS_DOCUMENT (doc));

	hex_document_set_data (doc, offset, NULL, len, undoable);
}

static DexFuture *
document_read_thread (gpointer user_data)
{
	HexDocument *doc = user_data;
	gboolean ret;

	g_assert (HEX_IS_DOCUMENT (doc));

	ret = hex_buffer_read (doc->buffer);
	if (!ret)
		return dex_future_new_reject (G_IO_ERROR, G_IO_ERROR_FAILED, "File read failed");

	return dex_future_new_true ();
}

static DexFuture *
document_read_fiber (gpointer user_data)
{
	HexDocument *doc = user_data;
	g_autoptr(DexFuture) future = NULL;
	gboolean ret;
	g_autoptr(GError) error = NULL;

	g_assert (HEX_IS_DOCUMENT (doc));

	g_signal_emit (doc, hex_signals[FILE_READ_STARTED], 0);

	future = dex_thread_spawn ("[document-read]", document_read_thread, g_object_ref (doc), g_object_unref);

	if (! dex_await_boolean (g_steal_pointer (&future), &error))
	{
		g_signal_emit (doc, hex_signals[FILE_READ_ERROR], 0, error);

		return dex_future_new_for_error (g_steal_pointer (&error));
	}

	/* Initialize data for new doc */

	undo_stack_free(doc);

	_hex_document_set_changed (doc, FALSE);

	if (doc->monitor)
		hex_file_monitor_reset (doc->monitor);

	g_signal_emit (G_OBJECT(doc), hex_signals[FILE_LOADED], 0);

	return dex_future_new_true ();
}

/**
 * hex_document_read:
 *
 * Reads the file set via the [property@Hex.Document:file] property into the
 * buffer connected to the `HexDocument`.
 *
 * It is a programmer error to call this function before the `:file` property
 * is successfully set.
 *
 * This method is mostly a wrapper around [id@hex_buffer_read] but will allow
 * additional steps and appropriate signals to be emitted applicable to the
 * document object above and beyond the buffer, when the operation completes.
 *
 * Returns: (transfer full): a future which resolves to true on success, or an
 *   error upon failure.
 */
DexFuture *
hex_document_read (HexDocument *doc)
{
	g_autoptr(DexFuture) future = NULL;

	dex_return_error_if_fail (HEX_IS_DOCUMENT (doc));

	future = dex_scheduler_spawn (NULL, 0, document_read_fiber, g_object_ref (doc), g_object_unref);

	return g_steal_pointer (&future);
}

typedef struct
{
	HexDocument *doc;
	GFile *file;
} DocumentWriteData;

static void
document_write_data_destroy (DocumentWriteData *data)
{
	g_assert (data != NULL);

	g_clear_object (&data->doc);
	g_clear_object (&data->file);
	g_free (data);
}

G_DEFINE_AUTOPTR_CLEANUP_FUNC (DocumentWriteData, document_write_data_destroy)

static DexFuture *
document_write_thread (gpointer user_data)
{
	DocumentWriteData *data = user_data;
	gboolean ret;

	g_assert (data != NULL);

	ret = hex_buffer_write_to_file (data->doc->buffer, data->file);
	if (!ret)
		return dex_future_new_reject (G_IO_ERROR, G_IO_ERROR_FAILED, "File read failed");

	return dex_future_new_true ();
}

static DexFuture *
document_write_fiber (gpointer user_data)
{
	DocumentWriteData *data = user_data;
	g_autoptr(DexFuture) future = NULL;
	g_autoptr(GError) error = NULL;

	g_assert (data != NULL);

	g_signal_emit (data->doc, hex_signals[FILE_SAVE_STARTED], 0);

	future = dex_thread_spawn ("[document-write]", document_write_thread, data, NULL);

	if (! dex_await_boolean (g_steal_pointer (&future), &error))
		return dex_future_new_for_error (g_steal_pointer (&error));

	_hex_document_set_changed (data->doc, FALSE);

	/* If going from untitled to a saved-as document, we might not have a
	 * file monitor yet.
	 */
	if (data->doc->monitor)
		hex_file_monitor_reset (data->doc->monitor);

	g_signal_emit (G_OBJECT(data->doc), hex_signals[FILE_SAVED], 0);

	return dex_future_new_true ();
}

/**
 * hex_document_write_to_file:
 * @file: (nullable): a file to write to, or `NULL`
 *
 * Write the buffer to a `GFile`. This can be used for a Save or Save As
 * operation.
 *
 * @file can be set to `NULL` to use the [property@Hex.Document:file] property
 * of the `HexDocument`. It is a programmer error to pass `NULL` as this
 * parameter if the `:file` property has not been set.
 *
 * Returns: (transfer full): a future which resolve to true if the write was
 *   successful, and to an error otherwise.
 */
DexFuture *
hex_document_write_to_file (HexDocument *doc, GFile *file)
{
	g_autoptr(DexFuture) future = NULL;
	g_autoptr(DocumentWriteData) data = NULL;

	dex_return_error_if_fail (HEX_IS_DOCUMENT (doc));

	if (!file)
		file = doc->file;

	dex_return_error_if_fail (G_IS_FILE (file));

	data = g_new0 (DocumentWriteData, 1);
	data->doc = g_object_ref (doc);
	data->file = g_object_ref (file);

	future = dex_scheduler_spawn (NULL, 0, document_write_fiber, g_steal_pointer (&data), (GDestroyNotify) document_write_data_destroy);

	return g_steal_pointer (&future);
}

/**
 * hex_document_changed:
 * @change_data: the change data
 * @undoable: whether the operation is undoable
 *
 * Convenience method to emit the [signal@Hex.Document::document-changed]
 * signal. This method is mostly only useful for widgets utilizing
 * `HexDocument`.
 */
void
hex_document_changed (HexDocument *doc, HexChangeData *change_data, gboolean undoable)
{
	g_autoptr(GListStore) change_list = NULL;

	g_return_if_fail (HEX_IS_DOCUMENT (doc));
	g_return_if_fail (HEX_IS_CHANGE_DATA (change_data));

	change_list = g_list_store_new (HEX_TYPE_CHANGE_DATA);
	g_list_store_append (change_list, change_data);

	hex_document_changed_multi (doc, G_LIST_MODEL(change_list), undoable);
}

/**
 * hex_document_changed_multi:
 * @change_list: a `GListModel` of [type@Hex.ChangeData]
 * @undoable: whether the operation is undoable
 *
 * Convenience method to emit the [signal@Hex.Document::document-changed]
 * signal to broadcast a grouping of changes.
 *
 * It is highly unlikely that you will need to call this method.  This method
 * is mostly only useful for custom widget implementations utilizing
 * `HexDocument`.
 *
 * To make a group of actual substantive changes within a document and to
 * broadcast those changes automatically, see
 * [id@hex_document_set_data_multi_start] and its counterparts.
 */
void
hex_document_changed_multi (HexDocument *doc, GListModel *change_list, gboolean undoable)
{
	g_return_if_fail (HEX_IS_DOCUMENT (doc));
	g_return_if_fail (G_IS_LIST_MODEL (change_list) && g_list_model_get_item_type (change_list) == HEX_TYPE_CHANGE_DATA);

	g_signal_emit (doc, hex_signals[DOCUMENT_CHANGED], 0, change_list, undoable);
}

/**
 * hex_document_export_html:
 * @html_path: path to the directory in which the HTML file will be saved
 * @base_name: the base name of the filename to be saved, without the .html
 *   extension.
 * @start: starting offset byte of the payload in the range to save
 * @end: ending offset byte of the payload in the range to save
 * @cpl: columns per line
 * @lpp: lines per page
 * @cpw: characters per word (for grouping of nibbles)
 *
 * Export the `HexDocument` to HTML.
 *
 * Returns: `TRUE` if the operation was successful; `FALSE` otherwise.
 */
gboolean
hex_document_export_html (HexDocument *doc,
		const char *html_path,
		const char *base_name,
		gint64 start,
		gint64 end,
		guint cpl,
		guint lpp,
		guint cpw)
{
	FILE *file;
	guint page, line, pos, lines, pages, c;
	gchar *page_name, b;
	gchar *progress_str;
	gint64 payload;
	char *basename;

	g_return_val_if_fail (HEX_IS_DOCUMENT (doc), FALSE);
	g_return_val_if_fail (html_path != NULL, FALSE);
	g_return_val_if_fail (base_name != NULL, FALSE);

	payload = hex_buffer_get_payload_size (hex_document_get_buffer (doc));

	basename = g_file_get_basename (doc->file);
	if (! basename)
		basename = g_strdup (_("Untitled"));

	lines = (end - start)/cpl;
	if((end - start)%cpl != 0)
		lines++;
	pages = lines/lpp;
	if(lines%lpp != 0)
		pages++;

	/* top page */
	page_name = g_strdup_printf("%s/%s.html", html_path, base_name);
	file = fopen(page_name, "w");
	g_free(page_name);
	if(!file)
		return FALSE;
	fprintf(file, "<HTML>\n<HEAD>\n");
	fprintf(file, "<META HTTP-EQUIV=\"Content-Type\" "
			"CONTENT=\"text/html; charset=UTF-8\">\n");
	fprintf(file, "<META NAME=\"hexdata\" CONTENT=\"GHex export to HTML\">\n");
	fprintf(file, "</HEAD>\n<BODY>\n");

	fprintf(file, "<CENTER>");
	fprintf(file, "<TABLE BORDER=\"0\" CELLSPACING=\"0\" CELLPADDING=\"0\">\n");
	fprintf(file, "<TR>\n<TD COLSPAN=\"3\"><B>%s</B></TD>\n</TR>\n",
			basename);
	fprintf(file, "<TR>\n<TD COLSPAN=\"3\">&nbsp;</TD>\n</TR>\n");
	for(page = 0; page < pages; page++) {
		fprintf(file, "<TR>\n<TD>\n<A HREF=\"%s%08d.html\"><PRE>", base_name, page);
		fprintf(file, _("Page"));
		fprintf(file, " %d</PRE></A>\n</TD>\n<TD>&nbsp;</TD>\n<TD VALIGN=\"CENTER\"><PRE>%08x -", page+1, page*cpl*lpp);
		fprintf(file, " %08lx</PRE></TD>\n</TR>\n", MIN((page+1)*cpl*lpp-1, payload-1));
	}
	fprintf(file, "</TABLE>\n</CENTER>\n");
	fprintf(file, "<HR WIDTH=\"100%%\">");
	fprintf(file, _("Hex dump generated by"));
	fprintf(file, " <B>"LIBGTKHEX_RELEASE_STRING"</B>\n");
	fprintf(file, "</BODY>\n</HTML>\n");
	fclose(file);

	pos = start;
	g_object_ref(G_OBJECT(doc));
	for(page = 0; page < pages; page++)
	{
		/* write page header */
		page_name = g_strdup_printf("%s/%s%08d.html",
									html_path, base_name, page);
		file = fopen(page_name, "w");
		g_free(page_name);
		if(!file)
			break;
		/* write header */
		fprintf(file, "<HTML>\n<HEAD>\n");
		fprintf(file, "<META HTTP-EQUIV=\"Content-Type\" CONTENT=\"text/html; charset=iso-8859-1\">\n");
		fprintf(file, "<META NAME=\"hexdata\" CONTENT=\"GHex export to HTML\">\n");
		fprintf(file, "</HEAD>\n<BODY>\n");
		/* write top table |previous|filename: page/pages|next| */
		fprintf(file, "<TABLE BORDER=\"0\" CELLSPACING=\"0\" WIDTH=\"100%%\">\n");
		fprintf(file, "<TR>\n<TD WIDTH=\"33%%\">\n");
		if(page > 0) {
			fprintf(file, "<A HREF=\"%s%08d.html\">", base_name, page-1);
			fprintf(file, _("Previous page"));
			fprintf(file, "</A>");
		}
		else
			fprintf(file, "&nbsp;");
		fprintf(file, "\n</TD>\n");
		fprintf(file, "<TD WIDTH=\"33%%\" ALIGN=\"CENTER\">\n");
		fprintf(file, "<A HREF=\"%s.html\">", base_name);
		fprintf(file, "%s:", basename);
		fprintf(file, "</A>");
		fprintf(file, " %d/%d", page+1, pages);
		fprintf(file, "\n</TD>\n");
		fprintf(file, "<TD WIDTH=\"33%%\" ALIGN=\"RIGHT\">\n");
		if(page < pages - 1) {
			fprintf(file, "<A HREF=\"%s%08d.html\">", base_name, page+1);
			fprintf(file, _("Next page"));
			fprintf(file, "</A>");
		}
		else
			fprintf(file, "&nbsp;");
		fprintf(file, "\n</TD>\n");
		fprintf(file, "</TR>\n</TABLE>\n");
		
		/* now the actual data */
		fprintf(file, "<CENTER>\n");
		fprintf(file, "<TABLE BORDER=\"1\" CELLSPACING=\"2\" CELLPADDING=\"2\">\n");
		fprintf(file, "<TR>\n<TD>\n");
		fprintf(file, "<TABLE BORDER=\"0\" CELLSPACING=\"0\" CELLPADDING=\"0\">\n");
		for(line = 0; line < lpp && pos + line*cpl < payload; line++) {
		/* offset of line*/
			fprintf(file, "<TR>\n<TD>\n");
			fprintf(file, "<PRE>%08x</PRE>\n", pos + line*cpl);
			fprintf(file, "</TD>\n</TR>\n");
		}
		fprintf(file, "</TABLE>\n");
		fprintf(file, "</TD>\n<TD>\n");
		fprintf(file, "<TABLE BORDER=\"0\" CELLSPACING=\"0\" CELLPADDING=\"0\">\n");
		c = 0;
		for(line = 0; line < lpp; line++) {
			/* hex data */
			fprintf(file, "<TR>\n<TD>\n<PRE>");
			while(pos + c < end) {
				fprintf(file, "%02x", hex_buffer_get_byte (doc->buffer, pos + c));
				c++;
				if(c%cpl == 0)
					break;
				if(c%cpw == 0)
					fprintf(file, " ");
			}
			fprintf(file, "</PRE>\n</TD>\n</TR>\n");
		}
		fprintf(file, "</TABLE>\n");
		fprintf(file, "</TD>\n<TD>\n");
		fprintf(file, "<TABLE BORDER=\"0\" CELLSPACING=\"0\" CELLPADDING=\"0\">\n");
		c = 0;
		for(line = 0; line < lpp; line++) {
			/* ascii data */
			fprintf(file, "<TR>\n<TD>\n<PRE>");
			while(pos + c < end) {
				b = hex_buffer_get_byte (doc->buffer, pos + c);
				if(b >= 0x20)
					fprintf(file, "%c", b);
				else
					fprintf(file, ".");
				c++;
				if(c%cpl == 0)
					break;
			}
			fprintf(file, "</PRE></TD>\n</TR>\n");
			if(pos >= end)
				line = lpp;
		}
		pos += c;
		fprintf(file, "</TD>\n</TR>\n");
		fprintf(file, "</TABLE>\n");
		fprintf(file, "</TABLE>\n</CENTER>\n");
		fprintf(file, "<HR WIDTH=\"100%%\">");
		fprintf(file, _("Hex dump generated by"));
		fprintf(file, " <B>" LIBGTKHEX_RELEASE_STRING "</B>\n");
		fprintf(file, "</BODY>\n</HTML>\n");
		fclose(file);
	}
	g_free (basename);
	g_object_unref(G_OBJECT(doc));

	return TRUE;
}

/**
 * hex_document_compare_data:
 * @search_info: the search information
 *
 * Compare data in the `HexDocument` with the parameters of @search_info.
 * This method will not mutate @search_info in the process of performing the
 * comparison.
 *
 * Returns: the length in bytes of the located search result, or 0 if no match
 *   was found.
 */
size_t
hex_document_compare_data (HexDocument *doc, HexSearchInfo *search_info)
{
	g_autoptr(GError) local_error = NULL;
	size_t retval = 0;
	const guint8 *what_data = NULL;
	size_t what_len = 0;
	g_autoptr(GBytes) query = NULL;
	const char *cp = NULL;

	g_return_val_if_fail (HEX_IS_DOCUMENT (doc), 0);
	g_return_val_if_fail (HEX_IS_SEARCH_INFO (search_info), 0);

	what_data = g_bytes_get_data (search_info->what, &what_len);

	if (search_info->flags & HEX_SEARCH_REGEX)
	{
		GRegex *regex = NULL;
		GMatchInfo *match_info = NULL;
		char *regex_search_str = NULL;
		GRegexCompileFlags regex_compile_flags = 0;

		/* GRegex doesn't let you specify the length of the search string, so
		 * it needs to be NULL-terminated.
		 */
		regex_search_str = g_malloc (what_len + 1);
		memcpy (regex_search_str, what_data, what_len);
		regex_search_str[what_len] = 0;

		/* match string doesn't have to be UTF-8 */
		regex_compile_flags = G_REGEX_RAW;

		if (search_info->flags & HEX_SEARCH_IGNORE_CASE)
			regex_compile_flags |= G_REGEX_CASELESS;

		regex = g_regex_new (regex_search_str,
				regex_compile_flags,
				G_REGEX_MATCH_ANCHORED,
				&local_error);

		g_free (regex_search_str);

		/* sanity check */
		if (!regex || local_error)
		{
			g_critical ("%s: error: %s", __func__, local_error->message);
			return INT_MAX;
		}

		query = hex_buffer_get_data (doc->buffer, search_info->pos, REGEX_SEARCH_LEN);
		cp = g_bytes_get_data (query, NULL);

		if (g_regex_match_full (regex, cp,
					REGEX_SEARCH_LEN,	/* length of string being searched */
					0,					/* start pos */
					0,					/* addl match_options */
					&match_info,
					&local_error))
		{
			g_autofree char *word = g_match_info_fetch (match_info, 0);

			if (word)
				retval = strlen (word);
		}
		else
		{
			if (local_error)
				g_critical ("%s: error: %s", __func__, local_error->message);

			retval = 0;
		}

		g_clear_pointer (&match_info, g_match_info_unref);
		g_clear_pointer (&regex, g_regex_unref);
	}
	else	/* non regex */
	{
		int cmp_ret;

		query = hex_buffer_get_data (doc->buffer, search_info->pos, what_len);
		cp = g_bytes_get_data (query, NULL);

		if (search_info->flags & HEX_SEARCH_IGNORE_CASE)
		{
			cmp_ret = g_ascii_strncasecmp (cp, (const char *) what_data, what_len);
		}
		else
		{
			cmp_ret = memcmp (cp, what_data, what_len);
		}

		if (cmp_ret == 0)
			retval = what_len;
	}

	return retval;
}

typedef struct
{
	HexDocument *doc;
	HexSearchInfo *search_info;
	GBytes *replace_with;
	GListModel *change_list;
	gboolean insert_mode;
} FindReplaceData;

static void
find_replace_data_clear (FindReplaceData *data)
{
	g_clear_object (&data->doc);
	g_clear_object (&data->search_info);
	g_clear_object (&data->change_list);
	g_clear_pointer (&data->replace_with, g_bytes_unref);
}

static FindReplaceData *
find_replace_data_ref (FindReplaceData *data)
{
	return g_atomic_rc_box_acquire (data);
}

static void
find_replace_data_unref (gpointer user_data)
{
	FindReplaceData *data = user_data;

	g_atomic_rc_box_release_full (data, (GDestroyNotify) find_replace_data_clear);
}

G_DEFINE_AUTOPTR_CLEANUP_FUNC (FindReplaceData, find_replace_data_unref)

static DexFuture *
fwd_seek_fiber (gpointer user_data)
{
	FindReplaceData *data = user_data;
	int count;
	gint64 payload;

	g_assert (data != NULL);

	payload = hex_buffer_get_payload_size (hex_document_get_buffer (data->doc));

	dex_return_error_if_fail (data->search_info->pos < payload);

	for (int i = 0;
			i < SEARCH_CHUNK_SIZE && data->search_info->pos < payload;
			++i, ++data->search_info->pos)
	{
		size_t found_len = hex_document_compare_data (data->doc, data->search_info);

		if (found_len > 0)
			return dex_future_new_for_int64 (found_len);
	}

	if (data->search_info->pos >= payload) {
		/* Result not found */
		return dex_future_new_for_int64 (0);
	}

	/* Still searching */
	return dex_future_new_for_int64 (-1);
}

static DexFuture *
bkw_seek_fiber (gpointer user_data)
{
	FindReplaceData *data = user_data;
	int count;
	gint64 payload;

	g_assert (data != NULL);

	payload = hex_buffer_get_payload_size (hex_document_get_buffer (data->doc));

	dex_return_error_if_fail (data->search_info->pos < payload);

	for (int i = 0;
			i < SEARCH_CHUNK_SIZE && data->search_info->pos >= 0;
			++i, --data->search_info->pos)
	{
		size_t found_len = hex_document_compare_data (data->doc, data->search_info);

		if (found_len > 0)
			return dex_future_new_for_int64 (found_len);
	}

	if (data->search_info->pos <= 0) {
		/* Result not found */
		return dex_future_new_for_int64 (0);
	}

	/* Still searching */
	return dex_future_new_for_int64 (-1);
}

static DexFuture *
generic_find_fiber (FindReplaceData *data, DexFiberFunc seek_fiber_func)
{
	gint64 found_len = -1;

	g_assert (data != NULL);
	g_assert (seek_fiber_func != NULL);

	/* seek_fiber_func will increment search_info->pos and do payload bounds checking */
	for (;;)
	{
		g_autoptr(DexFuture) chunk_future = NULL;
		g_autoptr(GError) error = NULL;

		chunk_future = dex_scheduler_spawn (dex_thread_pool_scheduler_get_default (), 0, seek_fiber_func, find_replace_data_ref (data), find_replace_data_unref);

		found_len = dex_await_int64 (g_steal_pointer (&chunk_future), &error);

		if (error) {
			g_debug ("%s: %s", __func__, error->message);

			return dex_future_new_for_error (g_steal_pointer (&error));
		}

		if (found_len >= 0)
			break;
	}

	if (found_len > 0)
	{
		_hex_search_info_found (data->search_info, data->search_info->pos, MIN (found_len, SIZE_MAX));

		return dex_future_new_true ();
	}

	return dex_future_new_false ();
}

static DexFuture *
find_forward_fiber (gpointer user_data)
{
	FindReplaceData *data = user_data;

	g_assert (data != NULL);

	return generic_find_fiber (data, fwd_seek_fiber);
}

static DexFuture *
find_backward_fiber (gpointer user_data)
{
	FindReplaceData *data = user_data;

	g_assert (data != NULL);

	return generic_find_fiber (data, bkw_seek_fiber);
}

static DexFuture *
common_find (HexDocument *doc, HexSearchInfo *search_info, DexFiberFunc fiber_func)
{
	g_autoptr(FindReplaceData) data = NULL;

	g_assert (fiber_func != NULL);

	data = g_atomic_rc_box_new0 (FindReplaceData);
	data->doc = g_object_ref (doc);
	data->search_info = g_object_ref (search_info);

	return dex_scheduler_spawn (NULL, 0, fiber_func, find_replace_data_ref (data), find_replace_data_unref);
}

/**
 * hex_document_find_forward:
 * @search_info: the search information
 *
 * Finds the next result of a search operation as defined by @search_info,
 * seeking forward.
 * 
 * By the time the future resolves, if the future resolved successfully, the
 * @search_info will be populated with the result of what was found.
 *
 * Returns: (transfer full): a future which resolves to true if a result was
 *   found, or false if it was not. The future may also be rejected with an
 *   error in the unlikely event of a failure to complete the search operation.
 */
DexFuture *
hex_document_find_forward (HexDocument *doc, HexSearchInfo *search_info)
{
	dex_return_error_if_fail (HEX_IS_DOCUMENT (doc));
	dex_return_error_if_fail (HEX_IS_SEARCH_INFO (search_info));

	return common_find (doc, search_info, find_forward_fiber);
}

/**
 * hex_document_find_backward:
 * @search_info: the search information
 *
 * Finds the next result of a search operation as defined by @search_info,
 * seeking backward.
 * 
 * By the time the future resolves, if the future resolved successfully, the
 * @search_info will be populated with the result of what was found.
 *
 * Returns: (transfer full): a future which resolves to true if a result was
 *   found, or false if it was not. The future may also be rejected with an error
 *   in the unlikely event of a failure to complete the search operation.
 */
DexFuture *
hex_document_find_backward (HexDocument *doc, HexSearchInfo *search_info)
{
	dex_return_error_if_fail (HEX_IS_DOCUMENT (doc));
	dex_return_error_if_fail (HEX_IS_SEARCH_INFO (search_info));

	return common_find (doc, search_info, find_backward_fiber);
}

/* transfer full */
static GBytes *
get_replace_bytes (GBytes *replace_with, size_t rep_len, gboolean insert_mode)
{
	if (replace_with)
	{
		const guint8 *replace_with_data = NULL;
		size_t replace_with_len = 0;
		size_t ins_len = 0;

		replace_with_data = g_bytes_get_data (replace_with, &replace_with_len);

		ins_len = insert_mode ? replace_with_len : rep_len;

		if (insert_mode || ins_len == replace_with_len)
		{
			return g_bytes_ref (replace_with);
		}
		else
		{
			guint8 *mod_data = g_malloc0 (ins_len);

			memcpy (mod_data, replace_with_data, MIN (replace_with_len, ins_len));

			return g_bytes_new_take (mod_data, ins_len);
		}
	}
	else
	{
		if (insert_mode)
			return NULL;
		else
			return g_bytes_new_take (g_malloc0 (rep_len), rep_len);
	}

	g_assert_not_reached ();
	return NULL;
}

static DexFuture *
replace_all_fiber (gpointer user_data)
{
	FindReplaceData *data = user_data;
	gint64 found_len = 0;
	HexBuffer *buf;

	g_assert (data != NULL);

	buf = hex_document_get_buffer (data->doc);

	data->change_list = hex_document_set_data_multi_start (data->doc);

	while (data->search_info->pos < hex_buffer_get_payload_size (buf))
	{
		for (;;)
		{
			g_autoptr(DexFuture) chunk_future = NULL;
			g_autoptr(GError) error = NULL;

			chunk_future = dex_scheduler_spawn (dex_thread_pool_scheduler_get_default (), 0, fwd_seek_fiber, find_replace_data_ref (data), find_replace_data_unref);

			found_len = dex_await_int64 (g_steal_pointer (&chunk_future), &error);

			if (error)
			{
				g_debug ("%s: error during seek: %s", __func__, error->message);

				hex_document_set_data_multi_end (data->doc, g_steal_pointer (&data->change_list), TRUE);

				return dex_future_new_for_error (g_steal_pointer (&error));
			}

			if (found_len >= 0)
				break;
		}

		if (found_len > 0)
		{
			g_autoptr(GBytes) real_replace_bytes = NULL;

			found_len = MIN (found_len, SIZE_MAX);

			_hex_search_info_found (data->search_info, data->search_info->pos, found_len);

			real_replace_bytes = get_replace_bytes (data->replace_with, found_len, data->insert_mode);

			hex_document_set_data_multi_add (data->doc, data->change_list, data->search_info->found_offset, real_replace_bytes, found_len);

			if (real_replace_bytes)
				data->search_info->pos += g_bytes_get_size (real_replace_bytes);
		}
	}

	hex_document_set_data_multi_end (data->doc, g_steal_pointer (&data->change_list), TRUE);

	return dex_future_new_true ();
}

/**
 * hex_document_replace_all:
 * @search_info: the search information representing what should be replaced
 * @replace_with: the data to replace any and all matches with
 * @insert_mode: `TRUE` if the operation should be insert mode, `FALSE` if in
 *   overwrite mode
 *
 * Seeks all throughout the document for the search information contained in
 * @search_info, and replaces any matches with @replace_with.
 *
 * By the time the future resolves, if the future resolved successfully, the
 * @search_info will be populated with the result of what was found.
 *
 * Returns: (transfer full): a future which resolves to true once the
 *   replace-all operation is completed, and will be rejected with an error if
 *   the operation fails.
 */
DexFuture *
hex_document_replace_all (HexDocument *doc, HexSearchInfo *search_info, GBytes *replace_with, gboolean insert_mode)
{
	g_autoptr(DexFuture) future = NULL;
	g_autoptr(FindReplaceData) data = NULL;

	dex_return_error_if_fail (HEX_IS_DOCUMENT (doc));
	dex_return_error_if_fail (HEX_IS_SEARCH_INFO (search_info));

	data = g_atomic_rc_box_new0 (FindReplaceData);
	data->doc = g_object_ref (doc);
	data->search_info = g_object_ref (search_info);
	if (replace_with)
		data->replace_with = g_bytes_ref (replace_with);
	data->insert_mode = insert_mode;

	future = dex_scheduler_spawn (NULL, 0, replace_all_fiber, find_replace_data_ref (data), find_replace_data_unref);

	return g_steal_pointer (&future);
}

/**
 * hex_document_replace:
 * @offset: offset in bytes within the payload
 * @replace_with: the replacement data
 * @rep_len: amount of bytes to replace/overwrite (if any)
 * @insert_mode: `TRUE` if the operation should be insert mode, `FALSE` if in
 *   overwrite mode
 *
 * Inserts @replace_with at @offset, replacing @rep_len bytes of data in the
 * process.
 *
 * Returns: `TRUE` if the operation was successful; `FALSE` in the unlikely
 *   event of a failure.
 */
gboolean
hex_document_replace (HexDocument *doc, gint64 offset, GBytes *replace_with, size_t rep_len, gboolean insert_mode)
{
	g_autoptr(GBytes) real_replace_bytes = NULL;

	g_return_val_if_fail (HEX_IS_DOCUMENT (doc), FALSE);

	real_replace_bytes = get_replace_bytes (replace_with, rep_len, insert_mode);

	hex_document_set_data (doc, offset, real_replace_bytes, rep_len, TRUE);

	return TRUE;
}

/**
 * hex_document_undo:
 *
 * Perform an undo operation.
 *
 * Returns: `TRUE` if the operation was successful; `FALSE` otherwise.
 */
gboolean
hex_document_undo (HexDocument *doc)
{
	g_return_val_if_fail (HEX_IS_DOCUMENT (doc), FALSE);

	if (!hex_document_get_can_undo (doc))
		return FALSE;

	g_signal_emit (doc, hex_signals[UNDO], 0);

	return TRUE;
}

static void
hex_document_real_undo (HexDocument *doc)
{
	GListModel *change_list = NULL;
	size_t len = 0;
	g_autoptr(GBytes) rep_data = NULL;
	char c_val = 0;
	gint64 offset_mod = 0;

	g_assert (HEX_IS_DOCUMENT (doc));

	if (!hex_document_get_can_undo (doc))
		return;

	g_assert (doc->undo_top != NULL);

	change_list = doc->undo_top->data;

	for (guint i = 0; i < g_list_model_get_n_items (change_list); ++i)
	{
		g_autoptr(HexChangeData) cd = g_list_model_get_item (change_list, i);

		switch(cd->type) {

		case HEX_CHANGE_BYTE:
		{
			gint64 payload = hex_buffer_get_payload_size (
					hex_document_get_buffer (doc));

			if (cd->end < payload)
			{
				c_val = hex_buffer_get_byte (doc->buffer, cd->start);
				if(cd->rep_len > 0)
					hex_document_set_byte (doc, cd->start, cd->v_byte, FALSE, FALSE);
				else if(cd->rep_len == 0)
					hex_document_delete_data(doc, cd->start, 1, FALSE);
				else
					hex_document_set_byte (doc, cd->start, cd->v_byte, TRUE, FALSE);
				cd->v_byte = c_val;
			}
		}
			break;

		case HEX_CHANGE_STRING:

			len = cd->end - cd->start + 1;
			cd->start += offset_mod;
			rep_data = hex_buffer_get_data (doc->buffer, cd->start, len);
			hex_buffer_set_data (doc->buffer, cd->start, cd->v_string, len);

			offset_mod += cd->rep_len - len;

			cd->end = cd->start + cd->rep_len - 1;
			cd->rep_len = len;
			g_bytes_unref (cd->v_string);
			cd->v_string = g_steal_pointer (&rep_data);

			break;

		default:
			break;
		}
	}

	hex_document_changed_multi (doc, change_list, FALSE);

	undo_stack_descend (doc);
}

/**
 * hex_document_redo:
 *
 * Perform a redo operation.
 *
 * Returns: `TRUE` if the operation was successful; `FALSE` otherwise.
 */
gboolean 
hex_document_redo (HexDocument *doc)
{
	g_return_val_if_fail (HEX_IS_DOCUMENT (doc), FALSE);

	if (!hex_document_get_can_redo (doc))
		return FALSE;

	g_signal_emit (doc, hex_signals[REDO], 0);

	return TRUE;
}

static void
hex_document_real_redo (HexDocument *doc)
{
	GListModel *change_list = NULL;
	size_t len = 0;
	g_autoptr(GBytes) rep_data = NULL;
	char c_val = 0;
	gint64 offset_mod = 0;

	g_assert (HEX_IS_DOCUMENT (doc));

	if (!hex_document_get_can_redo (doc))
		return;

	undo_stack_ascend (doc);

	g_assert (doc->undo_top != NULL);

	change_list = doc->undo_top->data;

	for (guint i = 0; i < g_list_model_get_n_items (change_list); ++i)
	{
		g_autoptr(HexChangeData) cd = g_list_model_get_item (change_list, i);

		switch(cd->type) {

		case HEX_CHANGE_BYTE:
		{
			gint64 payload = hex_buffer_get_payload_size (
					hex_document_get_buffer (doc));

			if (cd->end <= payload)
			{
				c_val = hex_buffer_get_byte (doc->buffer, cd->start);
				if(cd->rep_len > 0)
					hex_document_set_byte (doc, cd->start, cd->v_byte, FALSE, FALSE);
				else if(cd->rep_len == 0)
					hex_document_set_byte (doc, cd->start, cd->v_byte, cd->insert, FALSE);
				else
					hex_document_set_byte (doc, cd->start, cd->start, TRUE, FALSE);
				cd->v_byte = c_val;
			}
		}
			break;

		case HEX_CHANGE_STRING:

			len = cd->end - cd->start + 1;
			cd->start += offset_mod;
			rep_data = hex_buffer_get_data (doc->buffer, cd->start, len);
			hex_buffer_set_data (doc->buffer, cd->start, cd->v_string, len);

			offset_mod += cd->rep_len - len;

			cd->end = cd->start + cd->rep_len - 1;
			cd->rep_len = len;
			g_bytes_unref (cd->v_string);
			cd->v_string = g_steal_pointer (&rep_data);

			break;

		default:
			break;
		}
	}

	hex_document_changed_multi (doc, change_list, FALSE);
}

/**
 * hex_document_get_can_undo:
 *
 * Gets whether an undo operation is possible.
 *
 * Returns: `TRUE` if an undo operation is possible; `FALSE` otherwise
 */
gboolean
hex_document_get_can_undo (HexDocument *doc)
{
	g_return_val_if_fail (HEX_IS_DOCUMENT (doc), FALSE);

	return doc->undo_top != NULL;
}

/**
 * hex_document_get_can_redo:
 *
 * Gets whether a redo operation is possible.
 *
 * Returns: `TRUE` if a redo operation is possible; `FALSE` otherwise
 */
gboolean
hex_document_get_can_redo (HexDocument *doc)
{
	g_return_val_if_fail (HEX_IS_DOCUMENT (doc), FALSE);

	if (! doc->undo_stack)
		return FALSE;
	else if (doc->undo_stack != doc->undo_top)
		return TRUE;
	else
		return FALSE;
}

/**
 * hex_document_get_undo_data:
 *
 * Gets the undo data at the top of the undo stack of a `HexDocument`, if any.
 *
 * Returns: (transfer none): a `GListModel` of [type@Hex.ChangeData] at the
 *   at the top of the undo stack, or `NULL`
 */
GListModel *
hex_document_get_undo_data (HexDocument *doc)
{
	g_return_val_if_fail (HEX_IS_DOCUMENT (doc), NULL);

	return doc->undo_top->data;
}

/**
 * hex_document_get_buffer:
 *
 * Get the [type@Hex.Buffer] connected with the `HexDocument`.
 *
 * Returns: (transfer none): the buffer connected with the `HexDocument`, or
 *   `NULL` if there is no buffer connected.
 */
HexBuffer *
hex_document_get_buffer (HexDocument *doc)
{
	g_return_val_if_fail (HEX_IS_DOCUMENT (doc), NULL);

	return doc->buffer;
}

/**
 * hex_document_get_file:
 *
 * Gets the file connected with the `HexDocument`.
 *
 * Returns: (transfer none): the file connected with the `HexDocument`, or
 *   `NULL` if there is no file connected.
 */
GFile *
hex_document_get_file (HexDocument *doc)
{
	g_return_val_if_fail (HEX_IS_DOCUMENT (doc), NULL);

	return doc->file;
}

/**
 * hex_document_set_buffer:
 * @buf: (transfer full): a [type@Hex.Buffer]
 *
 * Sets the [type@Hex.Buffer] connected with the `HexDocument`.
 *
 * Returns: `TRUE` if the operation was successful; `FALSE` otherwise.
 */
gboolean
hex_document_set_buffer (HexDocument *doc, HexBuffer *buf)
{
	g_return_val_if_fail (HEX_IS_DOCUMENT (doc), FALSE);
	g_return_val_if_fail (HEX_IS_BUFFER (buf), FALSE);

	g_clear_object (&doc->buffer);
	doc->buffer = buf;

	g_object_notify_by_pspec (G_OBJECT(doc), properties[PROP_BUFFER]);
	return TRUE;
}

void
_hex_document_set_changed (HexDocument *doc, gboolean changed)
{
	g_return_if_fail (HEX_IS_DOCUMENT (doc));

	doc->changed = changed;

	g_object_notify_by_pspec (G_OBJECT(doc), properties[PROP_CHANGED]);
}

/**
 * hex_document_get_changed:
 *
 * Gets whether the document has changed.
 *
 * Returns: `TRUE` if the document has changed; `FALSE` otherwise
 */
gboolean
hex_document_get_changed (HexDocument *doc)
{
	g_return_val_if_fail (HEX_IS_DOCUMENT (doc), FALSE);

	return doc->changed;
}
