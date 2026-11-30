#include "ghex-search-bar.h"

#include "common-ui.h"
#include "hex-highlight-list.h"
#include "hex-highlight-private.h"
#include "hex-auto-highlight-private.h"
#include "hex-search-info-private.h"
#include "libgtkhex-enums.h"
#include "util.h"

#include "config.h"

/* time (in ms) that we wait before processing a typeahead search query. */

#define TYPEAHEAD_DELAY_TIME	500

enum
{
	PROP_AUTO_HIGHLIGHT = 1,
	PROP_SELECTED_HIGHLIGHT,
	PROP_BUSY,
	PROP_WRAPAROUND,
	PROP_TYPEAHEAD,
	PROP_REPLACE_MODE,
	PROP_REGEX_ENABLED,
	PROP_IGNORE_CASE,
	PROP_SEARCH_FLAGS,
	N_PROPERTIES
};

static GParamSpec *properties[N_PROPERTIES];

struct _GHexSearchBar
{
	GHexPane parent_instance;

	HexAutoHighlight *auto_highlight;
	guint selected_highlight;

	gboolean busy;
	gboolean wraparound;
	gboolean replace_mode;

	gboolean typeahead;
	gulong typeahead_handler;

	gboolean regex_enabled;
	gboolean ignore_case;
	HexSearchFlags search_flags;

	guint search_entry_refresh_timeout_id;

	DexCancellable *replace_all_cancellable;

	/* From template: */

	/* direct parent; otherwise unused */
	GtkWidget *breakpoint_bin;
	GtkButton *replace_all_button;
	GtkButton *replace_button;
	HexView *replace_entry;
	GtkScrolledWindow *replace_entry_sw;
	HexView *search_entry;
	GtkRevealer *search_progress_revealer;
	GtkProgressBar *search_progress_bar;
	GtkButton *search_progress_cancel_button;
	GtkLabel *num_matches_label;
};

G_DEFINE_FINAL_TYPE (GHexSearchBar, ghex_search_bar, GHEX_TYPE_PANE)

static void _ghex_search_bar_set_auto_highlight (GHexSearchBar *self, HexAutoHighlight *auto_highlight);

static char *
get_search_string (HexDocument *doc, gint64 *sizep)
{
	char *retval = NULL;
	gint64 size = 0;

	g_assert (HEX_IS_DOCUMENT (doc));

	size = hex_buffer_get_payload_size (hex_document_get_buffer (doc));
	
	if (size > 0)
		retval = hex_buffer_get_data (hex_document_get_buffer (doc), 0, size);

	if (retval && sizep)
		*sizep = size;

	return retval;
}

static void
show_search_progress (GHexSearchBar *self)
{
	g_assert (GHEX_IS_SEARCH_BAR (self));

	gtk_widget_set_sensitive (GTK_WIDGET(self->search_progress_cancel_button), TRUE);
	gtk_revealer_set_reveal_child (self->search_progress_revealer, TRUE);
}

static void
clear_search_progress (GHexSearchBar *self)
{
	g_assert (GHEX_IS_SEARCH_BAR (self));

	gtk_widget_set_sensitive (GTK_WIDGET(self->search_progress_cancel_button), FALSE);
	gtk_revealer_set_reveal_child (self->search_progress_revealer, FALSE);
	gtk_progress_bar_set_fraction (self->search_progress_bar, 0.0);
}

static void
_ghex_search_bar_cancel_query (GHexSearchBar *self)
{
	DexCancellable *ahl_cancellable;

	g_assert (GHEX_IS_SEARCH_BAR (self));

	clear_search_progress (self);

	if (self->replace_all_cancellable)
		dex_cancellable_cancel (self->replace_all_cancellable);

	dex_clear (&self->replace_all_cancellable);

	if ((ahl_cancellable = hex_auto_highlight_get_cancellable (self->auto_highlight)) != NULL)
		dex_cancellable_cancel (ahl_cancellable);
}

static void
auto_highlight_search_progress_update_cb (GHexSearchBar *self, double progress, HexAutoHighlight *auto_highlight)
{
	g_assert (GHEX_IS_SEARCH_BAR (self));
	g_assert (HEX_IS_AUTO_HIGHLIGHT (auto_highlight));

	if (auto_highlight != self->auto_highlight)
		return;

	show_search_progress (self);

	gtk_progress_bar_set_fraction (self->search_progress_bar, progress);
}

static void
auto_highlight_refresh_complete_cb (GHexSearchBar *self, HexAutoHighlight *auto_highlight)
{
	g_assert (GHEX_IS_SEARCH_BAR (self));
	g_assert (HEX_IS_AUTO_HIGHLIGHT (auto_highlight));

	if (auto_highlight != self->auto_highlight)
		return;

	clear_search_progress (self);

	ghex_search_bar_set_selected_highlight (self, 0);
}

static void
auto_highlight_refresh_cancelled_cb (GHexSearchBar *self, HexAutoHighlight *auto_highlight)
{
	g_assert (GHEX_IS_SEARCH_BAR (self));
	g_assert (HEX_IS_AUTO_HIGHLIGHT (auto_highlight));

	if (auto_highlight != self->auto_highlight)
		return;

	_ghex_search_bar_cancel_query (self);
}

static gboolean
refresh_search_query_source_func (gpointer data)
{
	GHexSearchBar *self = data;

	g_assert (GHEX_IS_SEARCH_BAR (self));

	ghex_search_bar_refresh_query (self);

	self->search_entry_refresh_timeout_id = 0;
	return G_SOURCE_REMOVE;
}

static void
search_entry_doc_changed_cb (GHexSearchBar *self)
{
	g_assert (GHEX_IS_SEARCH_BAR (self));

	g_clear_handle_id (&self->search_entry_refresh_timeout_id, g_source_remove);

	self->search_entry_refresh_timeout_id = g_timeout_add_full (G_PRIORITY_LOW, TYPEAHEAD_DELAY_TIME, refresh_search_query_source_func, g_object_ref (self), g_object_unref);
}

/* transfer none */
static void
_ghex_search_bar_set_auto_highlight (GHexSearchBar *self, HexAutoHighlight *auto_highlight)
{
	HexView *substantive_view = NULL;
	HexAutoHighlight *old_auto_highlight = NULL;

	g_return_if_fail (GHEX_IS_SEARCH_BAR (self));
	g_return_if_fail (auto_highlight == NULL || HEX_IS_AUTO_HIGHLIGHT (auto_highlight));

	if (auto_highlight == self->auto_highlight)
		return;

	/* self->auto_highlight needs to be cleared right at the beginning, because
	 * otherwise the semi-recursive nature of this function won't work.
	 */
	if (self->auto_highlight)
		old_auto_highlight = g_steal_pointer (&self->auto_highlight);

	substantive_view = ghex_pane_get_hex (GHEX_PANE(self));
	g_return_if_fail (HEX_IS_VIEW (substantive_view));

	if (old_auto_highlight)
	{
		DexCancellable *cancellable;

		hex_view_remove_auto_highlight (substantive_view, old_auto_highlight);

		if ((cancellable = hex_auto_highlight_get_cancellable (old_auto_highlight)) != NULL)
			dex_cancellable_cancel (cancellable);
	}
	g_clear_object (&old_auto_highlight);

	if (auto_highlight)
	{
		self->auto_highlight = g_object_ref (g_steal_pointer (&auto_highlight));

		g_signal_connect_object (self->auto_highlight, "search-progress-update", G_CALLBACK(auto_highlight_search_progress_update_cb), self, G_CONNECT_SWAPPED);

		g_signal_connect_object (self->auto_highlight, "refresh-complete", G_CALLBACK(auto_highlight_refresh_complete_cb), self, G_CONNECT_SWAPPED);

		g_signal_connect_object (self->auto_highlight, "refresh-cancelled", G_CALLBACK(auto_highlight_refresh_cancelled_cb), self, G_CONNECT_SWAPPED);

		hex_view_insert_auto_highlight (substantive_view, self->auto_highlight);
	}

	g_object_notify_by_pspec (G_OBJECT(self), properties[PROP_AUTO_HIGHLIGHT]);
}

/* transfer none */
HexAutoHighlight *
ghex_search_bar_get_auto_highlight (GHexSearchBar *self)
{
	g_return_val_if_fail (GHEX_IS_SEARCH_BAR (self), NULL);

	return self->auto_highlight;
}

void
ghex_search_bar_set_replace_mode (GHexSearchBar *self, gboolean replace_mode)
{
	g_return_if_fail (GHEX_IS_SEARCH_BAR (self));

	gpointer replace_widgets[] = {self->replace_all_button, self->replace_button, self->replace_entry_sw};

	if (replace_mode == self->replace_mode)
		return;

	for (guint i = 0; i < G_N_ELEMENTS (replace_widgets); ++i)
		gtk_widget_set_visible (replace_widgets[i], replace_mode);

	self->replace_mode = replace_mode;

	g_object_notify_by_pspec (G_OBJECT(self), properties[PROP_REPLACE_MODE]);
}

gboolean
ghex_search_bar_get_replace_mode (GHexSearchBar *self)
{
	g_return_val_if_fail (GHEX_IS_SEARCH_BAR (self), FALSE);

	return self->replace_mode;
}

static void
_ghex_search_bar_set_busy (GHexSearchBar *self, gboolean busy)
{
	g_return_if_fail (GHEX_IS_SEARCH_BAR (self));

	if (self->busy == busy)
		return;

	self->busy = busy;

	g_object_notify_by_pspec (G_OBJECT(self), properties[PROP_BUSY]);
}

gboolean
ghex_search_bar_get_busy (GHexSearchBar *self)
{
	g_return_val_if_fail (GHEX_IS_SEARCH_BAR (self), TRUE);

	return self->busy;
}

void
ghex_search_bar_set_wraparound (GHexSearchBar *self, gboolean wraparound)
{
	g_return_if_fail (GHEX_IS_SEARCH_BAR (self));

	if (self->wraparound == wraparound)
		return;

	self->wraparound = wraparound;

	g_object_notify_by_pspec (G_OBJECT(self), properties[PROP_WRAPAROUND]);
}

gboolean
ghex_search_bar_get_wraparound (GHexSearchBar *self)
{
	g_return_val_if_fail (GHEX_IS_SEARCH_BAR (self), TRUE);

	return self->wraparound;
}

void
ghex_search_bar_set_typeahead (GHexSearchBar *self, gboolean typeahead)
{
	HexDocument *search_entry_doc;

	g_return_if_fail (GHEX_IS_SEARCH_BAR (self));

	if (self->typeahead == typeahead)
		return;

	self->typeahead = typeahead;

	search_entry_doc = hex_view_get_document (self->search_entry);

	g_clear_signal_handler (&self->typeahead_handler, search_entry_doc);

	if (self->typeahead)
	{
		self->typeahead_handler = g_signal_connect_object (search_entry_doc, "document-changed", G_CALLBACK(search_entry_doc_changed_cb), self, G_CONNECT_SWAPPED);
	}

	g_object_notify_by_pspec (G_OBJECT(self), properties[PROP_TYPEAHEAD]);
}

gboolean
ghex_search_bar_get_typeahead (GHexSearchBar *self)
{
	g_return_val_if_fail (GHEX_IS_SEARCH_BAR (self), TRUE);

	return self->typeahead;
}

void
ghex_search_bar_refresh_query (GHexSearchBar *self)
{
	HexDocument *search_entry_doc;
	HexBuffer *search_entry_buf;
	HexView *substantive_view;
	HexDocument *substantive_doc;
	g_autoptr(GBytes) contents = NULL;
	g_autoptr(HexSearchInfo) search_info = NULL;
	g_autoptr(HexAutoHighlight) auto_highlight = NULL;

	g_assert (GHEX_IS_SEARCH_BAR (self));

	search_entry_doc = hex_view_get_document (self->search_entry);
	search_entry_buf = hex_document_get_buffer (search_entry_doc);

	const gint64 payload_size = hex_buffer_get_payload_size (search_entry_buf);

	if (payload_size == 0)
	{
		_ghex_search_bar_set_auto_highlight (self, NULL);
		return;
	}

	contents = g_bytes_new_take (hex_buffer_get_data (search_entry_buf, 0, payload_size), payload_size);

	search_info = g_object_new (HEX_TYPE_SEARCH_INFO,
			"what", contents,
			"flags", self->search_flags,
			NULL);

	substantive_view = ghex_pane_get_hex (GHEX_PANE(self));
	substantive_doc = hex_view_get_document (substantive_view);

	auto_highlight = hex_auto_highlight_new (substantive_doc, search_info);

	_ghex_search_bar_set_auto_highlight (self, auto_highlight);
}

static void
refresh_search_flags (GHexSearchBar *self)
{
	self->search_flags = 0;

	if (self->regex_enabled)
		self->search_flags |= HEX_SEARCH_REGEX;

	if (self->ignore_case)
		self->search_flags |= HEX_SEARCH_IGNORE_CASE;

	g_object_notify_by_pspec (G_OBJECT(self), properties[PROP_SEARCH_FLAGS]);
}

static void
_ghex_search_bar_set_regex_enabled (GHexSearchBar *self, gboolean regex_enabled)
{
	g_return_if_fail (GHEX_IS_SEARCH_BAR (self));

	self->regex_enabled = regex_enabled;

	refresh_search_flags (self);

	g_object_notify_by_pspec (G_OBJECT(self), properties[PROP_REGEX_ENABLED]);
}

static gboolean
_ghex_search_bar_get_regex_enabled (GHexSearchBar *self)
{
	g_return_val_if_fail (GHEX_IS_SEARCH_BAR (self), FALSE);

	return self->regex_enabled;
}

static void
_ghex_search_bar_set_ignore_case (GHexSearchBar *self, gboolean ignore_case)
{
	g_return_if_fail (GHEX_IS_SEARCH_BAR (self));

	self->ignore_case = ignore_case;

	refresh_search_flags (self);

	g_object_notify_by_pspec (G_OBJECT(self), properties[PROP_IGNORE_CASE]);
}

static gboolean
_ghex_search_bar_get_ignore_case (GHexSearchBar *self)
{
	g_return_val_if_fail (GHEX_IS_SEARCH_BAR (self), FALSE);

	return self->ignore_case;
}

static HexSearchFlags
_ghex_search_bar_get_search_flags (GHexSearchBar *self)
{
	g_return_val_if_fail (GHEX_IS_SEARCH_BAR (self), HEX_SEARCH_NONE);

	return self->search_flags;
}

void
ghex_search_bar_set_selected_highlight (GHexSearchBar *self, guint selected_highlight)
{
	g_autofree char *label = NULL;

	g_return_if_fail (GHEX_IS_SEARCH_BAR (self));

	if (self->auto_highlight == NULL)
	{
		if G_UNLIKELY (selected_highlight != 0)
		{
			g_warning ("%s: %s %p has no auto_highlight set, so the only valid value for selected_highlight is 0; setting selected_highlight to 0.", __func__, G_OBJECT_TYPE_NAME (self), self);
		}

		self->selected_highlight = 0;
	}
	else
	{
		HexHighlightList *hl_list = hex_auto_highlight_get_highlights (self->auto_highlight);

		if (hl_list)
		{
			guint n_highlights = g_list_model_get_n_items (G_LIST_MODEL(hl_list));

			self->selected_highlight = MIN (selected_highlight, n_highlights);

			if (self->selected_highlight == 0)
			{
				/* Translators: This is the number of total search results. */
				label = g_strdup_printf (_("%u matches"), n_highlights);
			}
			else
			{
				HexView *view;
				g_autoptr(HexHighlight) highlight = NULL;

				highlight = g_list_model_get_item (G_LIST_MODEL(hl_list), self->selected_highlight - 1);

				view = ghex_pane_get_hex (GHEX_PANE(self));
				if (view)
				{
					HexSelection *selection = hex_view_get_selection (view);

					hex_selection_collapse (selection, highlight->start_offset);

					gtk_widget_grab_focus (GTK_WIDGET(view));
				}

				/* Translators: This is the selected search result out of the
				 * number of total search results.
				*/
				label = g_strdup_printf (_("%u of %u"), self->selected_highlight, n_highlights);
			}
		}
	}

	gtk_label_set_label (self->num_matches_label, label);

	g_object_notify_by_pspec (G_OBJECT(self), properties[PROP_SELECTED_HIGHLIGHT]);
}

guint
ghex_search_bar_get_selected_highlight (GHexSearchBar *self)
{
	g_return_val_if_fail (GHEX_IS_SEARCH_BAR (self), 0);

	return self->selected_highlight;
}

static void
ghex_search_bar_set_property (GObject *object,
		guint property_id,
		const GValue *value,
		GParamSpec *pspec)
{
	GHexSearchBar *self = GHEX_SEARCH_BAR(object);

	switch (property_id)
	{
		case PROP_SELECTED_HIGHLIGHT:
			ghex_search_bar_set_selected_highlight (self, g_value_get_uint (value));
			break;

		case PROP_WRAPAROUND:
			ghex_search_bar_set_wraparound (self, g_value_get_boolean (value));
			break;

		case PROP_TYPEAHEAD:
			ghex_search_bar_set_typeahead (self, g_value_get_boolean (value));
			break;

		case PROP_REPLACE_MODE:
			ghex_search_bar_set_replace_mode (self, g_value_get_boolean (value));
			break;

		case PROP_REGEX_ENABLED:
			_ghex_search_bar_set_regex_enabled (self, g_value_get_boolean (value));
			break;

		case PROP_IGNORE_CASE:
			_ghex_search_bar_set_ignore_case (self, g_value_get_boolean (value));
			break;

		default:
			G_OBJECT_WARN_INVALID_PROPERTY_ID (object, property_id, pspec);
			break;
	}
}

static void
ghex_search_bar_get_property (GObject *object,
		guint property_id,
		GValue *value,
		GParamSpec *pspec)
{
	GHexSearchBar *self = GHEX_SEARCH_BAR(object);

	switch (property_id)
	{
		case PROP_AUTO_HIGHLIGHT:
			g_value_set_object (value, ghex_search_bar_get_auto_highlight (self));
			break;

		case PROP_SELECTED_HIGHLIGHT:
			g_value_set_uint (value, ghex_search_bar_get_selected_highlight (self));
			break;

		case PROP_BUSY:
			g_value_set_boolean (value, ghex_search_bar_get_busy (self));
			break;

		case PROP_WRAPAROUND:
			g_value_set_boolean (value, ghex_search_bar_get_wraparound (self));
			break;

		case PROP_TYPEAHEAD:
			g_value_set_boolean (value, ghex_search_bar_get_typeahead (self));
			break;

		case PROP_REPLACE_MODE:
			g_value_set_boolean (value, ghex_search_bar_get_replace_mode (self));
			break;

		case PROP_REGEX_ENABLED:
			g_value_set_boolean (value, _ghex_search_bar_get_regex_enabled (self));
			break;

		case PROP_IGNORE_CASE:
			g_value_set_boolean (value, _ghex_search_bar_get_ignore_case (self));
			break;
			
		case PROP_SEARCH_FLAGS:
			g_value_set_flags (value, _ghex_search_bar_get_search_flags (self));
			break;

		default:
			G_OBJECT_WARN_INVALID_PROPERTY_ID (object, property_id, pspec);
			break;
	}
}

static DexFuture *
generic_goto_highlight_fiber (gpointer user_data, gboolean prev)
{
	GHexSearchBar *self = user_data;
	HexView *view;
	g_autoptr(DexFuture) future = NULL;
	g_autoptr(GError) error = NULL;
	guint highlight_idx;
	guint highlight_num;
	HexHighlightList *hl_list;

	g_assert (GHEX_IS_SEARCH_BAR (self));

	view = ghex_pane_get_hex (GHEX_PANE(self));
	hl_list = hex_auto_highlight_get_highlights (self->auto_highlight);

	future = prev ? hex_view_find_prev_highlight (view, hl_list) : hex_view_find_next_highlight (view, hl_list);

	highlight_idx = dex_await_uint (g_steal_pointer (&future), &error);

	if (error)
	{
		g_debug ("%s: %s", __func__, error->message);

		if (!g_error_matches (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND) &&
				!g_error_matches (error, G_IO_ERROR, G_IO_ERROR_PENDING))
		{
			g_critical ("%s: %s", __func__, error->message);
		}

		return dex_future_new_for_error (g_steal_pointer (&error));
	}

	highlight_num = highlight_idx + 1;

	ghex_search_bar_set_selected_highlight (self, highlight_num);

	return dex_future_new_true ();
}

static DexFuture *
next_highlight_fiber (gpointer user_data)
{
	return generic_goto_highlight_fiber (user_data, FALSE);
}

static DexFuture *
prev_highlight_fiber (gpointer user_data)
{
	return generic_goto_highlight_fiber (user_data, TRUE);
}

static void
next_match_action (GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
	GHexSearchBar *self = GHEX_SEARCH_BAR(user_data);
	HexView *view = ghex_pane_get_hex (GHEX_PANE(self));
	HexHighlightList *hl_list;
	guint n_highlights;

	if (!self->auto_highlight || !view)
		return;

	hl_list = hex_auto_highlight_get_highlights (self->auto_highlight);
	n_highlights = g_list_model_get_n_items (G_LIST_MODEL(hl_list));

	if (n_highlights != 0)
	{

		if (self->selected_highlight)
		{
			guint next_highlight_num = 0;

			if (self->wraparound)
			{
				next_highlight_num = self->selected_highlight + 1;

				if (next_highlight_num > n_highlights)
					next_highlight_num = 1;
			}
			else
			{
				next_highlight_num = CLAMP (self->selected_highlight + 1, 1, n_highlights);
			}

			ghex_search_bar_set_selected_highlight (self, next_highlight_num);
		}
		else
		{
			g_autoptr(DexFuture) future = NULL;

			future = dex_scheduler_spawn (NULL, 0, next_highlight_fiber, g_object_ref (self), g_object_unref);
			dex_future_disown (g_steal_pointer (&future));
		}
	}
}

static void
prev_match_action (GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
	GHexSearchBar *self = GHEX_SEARCH_BAR(user_data);
	HexView *view = ghex_pane_get_hex (GHEX_PANE(self));
	HexHighlightList *hl_list;
	guint n_highlights;

	if (!self->auto_highlight || !view)
		return;

	hl_list = hex_auto_highlight_get_highlights (self->auto_highlight);
	n_highlights = g_list_model_get_n_items (G_LIST_MODEL(hl_list));

	if (n_highlights != 0)
	{
		if (self->selected_highlight)
		{
			guint prev_highlight_num = 0;

			if (self->wraparound)
			{
				if (self->selected_highlight == 1)
					prev_highlight_num = n_highlights;
				else
					prev_highlight_num = self->selected_highlight - 1;
			}
			else
			{
				prev_highlight_num = CLAMP (self->selected_highlight - 1, 1, n_highlights);
			}

			ghex_search_bar_set_selected_highlight (self, prev_highlight_num);
		}
		else
		{
			g_autoptr(DexFuture) future = NULL;

			future = dex_scheduler_spawn (NULL, 0, prev_highlight_fiber, g_object_ref (self), g_object_unref);
			dex_future_disown (g_steal_pointer (&future));
		}
	}
}

/* Helper. If this is a batch operation, for @change_list pass the list model
 * retrieved from hex_document_set_data_multi_start(). If it is a single
 * operation, pass NULL.
 */
static gboolean
replace_highlight_at_idx (GHexSearchBar *self, HexHighlightList *hl_list, guint highlight_idx, GListModel *change_list)
{
	HexView *view;
	HexDocument *replace_entry_doc, *substantive_doc;
	gboolean insert_mode;
	g_autofree char *replace_entry_str = NULL;
	gint64 replace_entry_len = 0;
	size_t rep_len, data_len;
	g_autoptr(HexHighlight) highlight = NULL;

	g_assert (GHEX_IS_SEARCH_BAR (self));
	g_assert (HEX_IS_HIGHLIGHT_LIST (hl_list));
	g_assert (highlight_idx < g_list_model_get_n_items (G_LIST_MODEL(hl_list)));
	g_assert (change_list == NULL || G_IS_LIST_MODEL (change_list));

	view = ghex_pane_get_hex (GHEX_PANE(self));
	if (!view)
		return FALSE;

	highlight = g_list_model_get_item (G_LIST_MODEL(hl_list), highlight_idx);

	replace_entry_doc = hex_view_get_document (self->replace_entry);
	substantive_doc = hex_view_get_document (view);

	insert_mode = hex_view_get_insert_mode (view);
	replace_entry_str = get_search_string (replace_entry_doc, &replace_entry_len);
	rep_len = highlight->end_offset - highlight->start_offset + 1;
	data_len = insert_mode ? replace_entry_len : rep_len;

	if (change_list)
	{
		return hex_document_set_data_multi_add (substantive_doc, change_list, highlight->start_offset, data_len, rep_len, replace_entry_str);
	}
	else
	{
		hex_document_set_data (substantive_doc, highlight->start_offset, data_len, rep_len, replace_entry_str, TRUE);

		return TRUE;
	}

	return FALSE;
}

static void
replace_selected_highlight (GHexSearchBar *self)
{
	HexHighlightList *hl_list;
	guint highlight_idx;

	if (!self->auto_highlight)
		return;

	hl_list = hex_auto_highlight_get_highlights (self->auto_highlight);
	highlight_idx = self->selected_highlight - 1;

	replace_highlight_at_idx (self, hl_list, highlight_idx, NULL);
}

static void
replace_one_action (GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
	GHexSearchBar *self = user_data;

	g_assert (GHEX_IS_SEARCH_BAR (self));

	/* If we've got this far, this can't be true because the action would be
	 * disabled otherwise */
	g_assert (self->selected_highlight != 0);

	replace_selected_highlight (self);

	ghex_search_bar_refresh_query (self);
}

static DexFuture *
replace_all_fiber (gpointer user_data)
{
	GHexSearchBar *self = user_data;
	gboolean retval = FALSE;
	g_autoptr(GError) error = NULL;
	g_autoptr(DexFuture) future = NULL;
	HexView *view;
	HexDocument *doc;
	HexSearchInfo *ahl_search_info;
	g_autoptr(HexSearchInfo) search_info = NULL;

	g_assert (GHEX_IS_SEARCH_BAR (self));

	view = ghex_pane_get_hex (GHEX_PANE(self));
	g_assert (HEX_IS_VIEW (view));

	doc = hex_view_get_document (view);
	ahl_search_info = hex_auto_highlight_get_search_info (self->auto_highlight);
	search_info = g_object_new (HEX_TYPE_SEARCH_INFO,
			"what", hex_search_info_get_what (ahl_search_info),
			"flags", hex_search_info_get_flags (ahl_search_info),
			NULL);

	g_signal_handlers_disconnect_by_data (self->auto_highlight, self);

	_ghex_search_bar_set_busy (self, TRUE);

	dex_clear (&self->replace_all_cancellable);
	self->replace_all_cancellable = dex_cancellable_new ();

	{
		gint64 replace_entry_len = 0;
		const gboolean insert_mode = hex_view_get_insert_mode (view);
		HexDocument *replace_entry_doc = hex_view_get_document (self->replace_entry);
		g_autofree char *replace_entry_str = get_search_string (replace_entry_doc, &replace_entry_len);
		g_autoptr(GBytes) replace_with = g_bytes_new (replace_entry_str, replace_entry_len);

		future = hex_document_replace_all (doc, search_info, replace_with, insert_mode);
	}

	future = dex_future_first (g_steal_pointer (&future), dex_ref (self->replace_all_cancellable), NULL);

	retval = dex_await_boolean (g_steal_pointer (&future), &error);

	_ghex_search_bar_set_busy (self, FALSE);
	_ghex_search_bar_set_auto_highlight (self, NULL);
	ghex_search_bar_set_selected_highlight (self, 0);

	ghex_search_bar_refresh_query (self);

	if (!retval)
	{
		g_debug ("%s: %s", __func__, error->message);
		return dex_future_new_for_error (g_steal_pointer (&error));
	}

	return dex_future_new_true ();
}

static void
replace_all_action (GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
	GHexSearchBar *self = user_data;
	g_autoptr(DexFuture) future = NULL;

	g_assert (GHEX_IS_SEARCH_BAR (self));

	if (!self->auto_highlight || !ghex_pane_get_hex (GHEX_PANE(self)))
		return;

	future = dex_scheduler_spawn (NULL, 0, replace_all_fiber, g_object_ref (self), g_object_unref);
	dex_future_disown (g_steal_pointer (&future));
}

static void
ghex_search_bar_close (GHexPane *pane)
{
	GHexSearchBar *self = GHEX_SEARCH_BAR(pane);

	_ghex_search_bar_cancel_query (self);

	GHEX_PANE_CLASS(ghex_search_bar_parent_class)->close (pane);
}

static gboolean
ghex_search_bar_grab_focus (GtkWidget *widget)
{
	GHexSearchBar *self = GHEX_SEARCH_BAR(widget);

	return gtk_widget_grab_focus (GTK_WIDGET(self->search_entry));
}

static void
ghex_search_bar_init (GHexSearchBar *self)
{
	gtk_widget_init_template (GTK_WIDGET(self));

	self->replace_all_cancellable = dex_cancellable_new ();

	g_signal_connect_object (self, "notify::search-flags", G_CALLBACK(ghex_search_bar_refresh_query), self, G_CONNECT_SWAPPED);

	/* Setup actions which use bindings to determine when they should be enabled/disabled.
	 * XREF: class_init, for other actions.
	 */
	{
		GActionEntry find_entries[] = {
			{"next-match", next_match_action},
			{"prev-match", prev_match_action},
			{"replace-one", replace_one_action},
			{"replace-all", replace_all_action},
		};
		g_autoptr(GSimpleActionGroup) find_actions = g_simple_action_group_new ();
		GAction *action;

		g_action_map_add_action_entries (G_ACTION_MAP(find_actions), find_entries, G_N_ELEMENTS (find_entries), self);

		gtk_widget_insert_action_group (GTK_WIDGET(self), "find", G_ACTION_GROUP(find_actions));

		action = g_action_map_lookup_action (G_ACTION_MAP(find_actions), "next-match");
		g_object_bind_property_full (self, "auto-highlight", action, "enabled", G_BINDING_SYNC_CREATE, util_have_object_transform_to, NULL, NULL, NULL);

		action = g_action_map_lookup_action (G_ACTION_MAP(find_actions), "prev-match");
		g_object_bind_property_full (self, "auto-highlight", action, "enabled", G_BINDING_SYNC_CREATE, util_have_object_transform_to, NULL, NULL, NULL);

		action = g_action_map_lookup_action (G_ACTION_MAP(find_actions), "replace-one");
		/* Abuse the fact that gboolean isn't really a boolean (ie, 0 is false, anything else is true) to avoid using a transform_to */
		g_object_bind_property (self, "selected-highlight", action, "enabled", G_BINDING_SYNC_CREATE);

		action = g_action_map_lookup_action (G_ACTION_MAP(find_actions), "replace-all");
		g_object_bind_property_full (self, "auto-highlight", action, "enabled", G_BINDING_SYNC_CREATE, util_have_object_transform_to, NULL, NULL, NULL);
	}
}

static void
ghex_search_bar_dispose (GObject *object)
{
	GHexSearchBar *self = GHEX_SEARCH_BAR(object);

	if (self->replace_all_cancellable)
		dex_cancellable_cancel (self->replace_all_cancellable);
	dex_clear (&self->replace_all_cancellable);

	g_clear_handle_id (&self->search_entry_refresh_timeout_id, g_source_remove);

	{
		HexDocument *search_entry_doc = hex_view_get_document (self->search_entry);

		g_clear_signal_handler (&self->typeahead_handler, search_entry_doc);
	}

	g_clear_object (&self->auto_highlight);

	gtk_widget_dispose_template (GTK_WIDGET(self), GHEX_TYPE_SEARCH_BAR);

	G_OBJECT_CLASS(ghex_search_bar_parent_class)->dispose (object);
}

static void
ghex_search_bar_finalize (GObject *object)
{
	GHexSearchBar *self = GHEX_SEARCH_BAR(object);

	G_OBJECT_CLASS(ghex_search_bar_parent_class)->finalize (object);
}

static void
ghex_search_bar_class_init (GHexSearchBarClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS(klass);
	GtkWidgetClass *widget_class = GTK_WIDGET_CLASS(klass);
	GParamFlags default_flags = G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY;

	object_class->dispose =  ghex_search_bar_dispose;
	object_class->finalize = ghex_search_bar_finalize;
	object_class->set_property = ghex_search_bar_set_property;
	object_class->get_property = ghex_search_bar_get_property;

	widget_class->grab_focus = ghex_search_bar_grab_focus;

	GHEX_PANE_CLASS(klass)->close = ghex_search_bar_close;

	properties[PROP_AUTO_HIGHLIGHT] = g_param_spec_object ("auto-highlight", NULL, NULL,
			HEX_TYPE_AUTO_HIGHLIGHT,
			default_flags | G_PARAM_READABLE);

	properties[PROP_SELECTED_HIGHLIGHT] = g_param_spec_uint ("selected-highlight", NULL, NULL,
			0, UINT_MAX, 0,
			default_flags | G_PARAM_READWRITE);

	properties[PROP_BUSY] = g_param_spec_boolean ("busy", NULL, NULL,
			FALSE,
			default_flags | G_PARAM_READABLE);

	properties[PROP_WRAPAROUND] = g_param_spec_boolean ("wraparound", NULL, NULL,
			TRUE,
			default_flags | G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

	properties[PROP_TYPEAHEAD] = g_param_spec_boolean ("typeahead", NULL, NULL,
			TRUE,
			default_flags | G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

	properties[PROP_REPLACE_MODE] = g_param_spec_boolean ("replace-mode", NULL, NULL,
			FALSE,
			default_flags | G_PARAM_READWRITE);

	properties[PROP_REGEX_ENABLED] = g_param_spec_boolean ("regex-enabled", NULL, NULL,
			FALSE,
			default_flags | G_PARAM_READWRITE);

	properties[PROP_IGNORE_CASE] = g_param_spec_boolean ("ignore-case", NULL, NULL,
			FALSE,
			default_flags | G_PARAM_READWRITE);

	properties[PROP_SEARCH_FLAGS] = g_param_spec_flags ("search-flags", NULL, NULL,
			HEX_TYPE_SEARCH_FLAGS,
			HEX_SEARCH_NONE,
			default_flags | G_PARAM_READABLE);

	g_object_class_install_properties (object_class, N_PROPERTIES, properties);

	gtk_widget_class_install_property_action (widget_class, "search-options.regex", "regex-enabled");
	gtk_widget_class_install_property_action (widget_class, "search-options.ignore-case", "ignore-case");

	gtk_widget_class_install_action (widget_class, "search.submit", NULL, (GtkWidgetActionActivateFunc) ghex_search_bar_refresh_query);
	gtk_widget_class_add_binding_action (widget_class, GDK_KEY_Return, 0, "search.submit", NULL);
	gtk_widget_class_add_binding_action (widget_class, GDK_KEY_KP_Enter, 0, "search.submit", NULL);

	gtk_widget_class_set_css_name (widget_class, "searchbar");

	gtk_widget_class_set_template_from_resource (widget_class, RESOURCE_BASE_PATH "/ghex-search-bar.ui");

	gtk_widget_class_bind_template_child (widget_class, GHexSearchBar, breakpoint_bin);
	gtk_widget_class_bind_template_child (widget_class, GHexSearchBar, replace_all_button);
	gtk_widget_class_bind_template_child (widget_class, GHexSearchBar, replace_button);
	gtk_widget_class_bind_template_child (widget_class, GHexSearchBar, replace_entry);
	gtk_widget_class_bind_template_child (widget_class, GHexSearchBar, replace_entry_sw);
	gtk_widget_class_bind_template_child (widget_class, GHexSearchBar, search_entry);
	gtk_widget_class_bind_template_child (widget_class, GHexSearchBar, search_progress_revealer);
	gtk_widget_class_bind_template_child (widget_class, GHexSearchBar, search_progress_bar);
	gtk_widget_class_bind_template_child (widget_class, GHexSearchBar, search_progress_cancel_button);
	gtk_widget_class_bind_template_child (widget_class, GHexSearchBar, num_matches_label);

	gtk_widget_class_bind_template_callback (widget_class, _ghex_search_bar_cancel_query);
}

GtkWidget *
ghex_search_bar_new (void)
{
	return g_object_new (GHEX_TYPE_SEARCH_BAR, NULL);
}
