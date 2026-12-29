/* ghex-application-window.c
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

#include "ghex-application-window.h"

#include "libpoprocks.h"

#include "ghex-save-delegate.h"
#include "ghex-clipboard.h"
#include "preferences.h"
#include "common-ui.h"
#include "util.h"
#include "configuration.h"
#include "converter.h"
#include "chartable.h"
#include "print.h"


#include "config.h"

enum
{
	PROP_0,
	PROP_ACTIVE_VIEW,
	N_PROPERTIES
};

static GParamSpec *properties[N_PROPERTIES];

struct _GHexApplicationWindow
{
	AdwApplicationWindow parent_instance;

	GBinding *revert_binding;
	GBinding *save_binding;
	GBinding *save_as_binding;

	GtkWidget *prefs_dialog;

	GHexConverter *converter;
	GHexCharTable *chartable;

	GHexCopySpecialDialog *copy_special_dialog;
	GHexPasteSpecialDialog *paste_special_dialog;

	/* Template widgets */

	AdwWindowTitle *headerbar_window_title;
	AdwViewStack *stack;
	AdwTabView *hex_tab_view;
	GtkBox *tab_view_box;
};

G_DEFINE_FINAL_TYPE (GHexApplicationWindow, ghex_application_window, ADW_TYPE_APPLICATION_WINDOW)

/* Transfer none */
static HexDocument *
get_active_doc (GHexApplicationWindow *self)
{
	GHexViewContainer *container;
	HexDocument *doc;

	g_assert (GHEX_IS_APPLICATION_WINDOW (self));

	container = ghex_application_window_get_active_view (self);

	if (!container)
		return NULL;

	doc = ghex_view_container_get_document (container);
	g_assert (HEX_IS_DOCUMENT (doc));

	return doc;
}

void
ghex_application_window_set_active_view (GHexApplicationWindow *self, GHexViewContainer *container)
{
	g_return_if_fail (GHEX_IS_APPLICATION_WINDOW (self));
	g_return_if_fail (container == NULL || GHEX_IS_VIEW_CONTAINER (container));

	if (container)
	{
		AdwTabPage *page;

		adw_view_stack_set_visible_child_name (self->stack, "hex-display");

		page = adw_tab_view_get_page (self->hex_tab_view, GTK_WIDGET(container));
		adw_tab_view_set_selected_page (self->hex_tab_view, page);
	}
	else
	{
		adw_view_stack_set_visible_child_name (self->stack, "no-doc-loaded");
	}

	g_object_notify_by_pspec (G_OBJECT(self), properties[PROP_ACTIVE_VIEW]);
}

GHexViewContainer *
ghex_application_window_get_active_view (GHexApplicationWindow *self)
{
	g_return_val_if_fail (GHEX_IS_APPLICATION_WINDOW (self), NULL);

	if (g_strcmp0 (adw_view_stack_get_visible_child_name (self->stack), "no-doc-loaded") == 0)
	{
		return NULL;
	}
	else
	{
		AdwTabPage *page = adw_tab_view_get_selected_page (self->hex_tab_view);
		gpointer active_view;

		if (!page)	/* eg, last page is closed */
			return NULL;

		active_view = adw_tab_page_get_child (page);

		g_assert (GHEX_IS_VIEW_CONTAINER (active_view));

		return active_view;
	}
}

/* Wrapper around adw_tab_view_close_page_finish () to also go back to the
 * no-doc-loaded page if closing the last tab.
 */
static void
close_page_finish_helper (GHexApplicationWindow *self, AdwTabPage *page, gboolean confirm)
{
	const int n_pages_before_close = adw_tab_view_get_n_pages (self->hex_tab_view);

	adw_tab_view_close_page_finish (self->hex_tab_view, page, confirm);

	if (confirm && n_pages_before_close == 1)
		ghex_application_window_set_active_view (self, NULL);
}

static gboolean
doc_changed_icon_transform_to (GBinding *binding, const GValue *from_value, GValue *to_value, gpointer data)
{
	gboolean changed = g_value_get_boolean (from_value);

	if (changed)
		g_value_take_object (to_value, g_themed_icon_new ("document-modified-symbolic"));
	else
		g_value_set_object (to_value, NULL);

	return TRUE;
}

static GHexViewContainer *
add_container (GHexApplicationWindow *self, HexDocument *doc)
{
	gpointer container = NULL;
	AdwTabPage *page = NULL;

	g_assert (GHEX_IS_APPLICATION_WINDOW (self));
	g_assert (doc == NULL || HEX_IS_DOCUMENT (doc));

	container = ghex_view_container_new ();

	if (doc)
		ghex_view_container_set_document (container, doc);
	else
		doc = ghex_view_container_get_document (container);

	page = adw_tab_view_append (self->hex_tab_view, container);

	g_object_bind_property_full (doc, "file", page, "title", G_BINDING_SYNC_CREATE, file_title_transform_to, NULL, NULL, NULL);
	g_object_bind_property_full (doc, "changed", page, "icon", G_BINDING_DEFAULT, doc_changed_icon_transform_to, NULL, NULL, NULL);

	ghex_application_window_set_active_view (self, container);

	return container;
}

void
ghex_application_window_add_document (GHexApplicationWindow *self, HexDocument *doc)
{
	GtkWidget *container = NULL;
	AdwTabPage *page = NULL;

	g_return_if_fail (GHEX_IS_APPLICATION_WINDOW (self));
	g_return_if_fail (HEX_IS_DOCUMENT (doc));

	add_container (self, doc);
}

void
ghex_application_window_new_file (GHexApplicationWindow *self)
{
	GHexViewContainer *container;
	gpointer hex;

	g_return_if_fail (GHEX_IS_APPLICATION_WINDOW (self));

	container = add_container (self, NULL);
	hex = ghex_view_container_get_hex (container);
	hex_view_set_insert_mode (hex, TRUE);
}

void
ghex_application_window_open_file (GHexApplicationWindow *self, GFile *file)
{
	g_autoptr(HexDocument) doc = NULL;

	g_return_if_fail (GHEX_IS_APPLICATION_WINDOW (self));
	g_return_if_fail (G_IS_FILE (file));

	doc = hex_document_new_from_file (file);

	ghex_application_window_add_document (self, doc);
}

static void
ghex_application_window_set_property (GObject *object,
		guint property_id,
		const GValue *value,
		GParamSpec *pspec)
{
	GHexApplicationWindow *self = GHEX_APPLICATION_WINDOW (object);

	switch (property_id)
	{
		case PROP_ACTIVE_VIEW:
			ghex_application_window_set_active_view (self, g_value_get_object (value));
			break;

		default:
			G_OBJECT_WARN_INVALID_PROPERTY_ID (object, property_id, pspec);
			break;
	}
}

static void
ghex_application_window_get_property (GObject *object,
		guint property_id,
		GValue *value,
		GParamSpec *pspec)
{
	GHexApplicationWindow *self = GHEX_APPLICATION_WINDOW (object);

	switch (property_id)
	{
		case PROP_ACTIVE_VIEW:
			g_value_set_object (value, ghex_application_window_get_active_view (self));
			break;

		default:
			G_OBJECT_WARN_INVALID_PROPERTY_ID (object, property_id, pspec);
			break;
	}
}

static DexFuture *
open_fiber (gpointer user_data)
{
	GHexApplicationWindow *self = user_data;
	GtkFileDialog *dialog = gtk_file_dialog_new ();
	g_autoptr(GListModel) model = NULL;
	g_autoptr(GError) error = NULL;

	gtk_file_dialog_set_title (dialog, _("Select a file or files to open"));

	model = dex_await_object (pop_file_dialog_open_multiple_future (dialog, GTK_WINDOW(self)), &error);

	if (error)
	{
		/* Likely just a cancellation. Just propagate it down the black hole for now. */
		return dex_future_new_for_error (g_steal_pointer (&error));
	}

	for (guint i = 0; i < g_list_model_get_n_items (model); ++i)
	{
		g_autoptr(GFile) file = g_list_model_get_item (model, i);

		ghex_application_window_open_file (self, file);
	}

	return dex_future_new_true ();
}

static void
ghex_application_window_open_action (GtkWidget *widget, const char *action_name, GVariant *parameter)
{
	GHexApplicationWindow *self = (GHexApplicationWindow *) widget;

	g_assert (GHEX_IS_APPLICATION_WINDOW (self));

	dex_future_disown (dex_scheduler_spawn (NULL, 0, open_fiber, g_object_ref (self), g_object_unref));
}

static DexFuture *
revert_fiber (gpointer user_data)
{
	GHexApplicationWindow *self = user_data;
	HexDocument *doc;
	AdwAlertDialog *dialog;
	gint reply;
	g_autofree char *heading = NULL;
	const char *basename = NULL;
	g_autofree char *response = NULL;
	g_autoptr(GError) error = NULL;

	g_assert (GHEX_IS_APPLICATION_WINDOW (self));

	doc = get_active_doc (self);

	if G_UNLIKELY (!doc) {
		return dex_future_new_reject (G_IO_ERROR, G_IO_ERROR_FAILED, "Invalid or no document found. This should not happen. Please report a bug.");
	}

	/* Yes, this *is* a programmer error. The Revert menu should not be shown
	 * to the user at all if there is nothing to revert. */
	g_assert (hex_document_get_changed (doc));

	basename = adw_tab_page_get_title (adw_tab_view_get_selected_page (self->hex_tab_view));

	/* Translators: %s here is the filename the user is being asked to
	 * confirm whether they want to revert. */
	heading = g_strdup_printf (_("Are you sure you want to revert %s?"), basename);
	dialog = (AdwAlertDialog *) adw_alert_dialog_new (heading, NULL);

	adw_alert_dialog_set_body (dialog,
			_("Your changes will be lost.\n"
			"This action cannot be undone."));
	adw_alert_dialog_add_responses (dialog,
			"cancel", _("_Cancel"),
			"revert", _("_Revert"),
			NULL);
	adw_alert_dialog_set_default_response (dialog, "cancel");
	adw_alert_dialog_set_response_appearance (dialog, "revert", ADW_RESPONSE_DESTRUCTIVE);

	/* This future cannot return an error */
	response = dex_await_string (pop_adw_alert_dialog_choose_future (dialog, GTK_WIDGET(self)), NULL);

	if (g_strcmp0 (response, "revert") == 0)
	{
		dex_await_boolean (hex_document_read (doc), &error);

		if (error)
		{
			g_autofree char *errmsg = g_strdup_printf ("%s\n\n%s",
					_("Error reverting file."),
					error->message);
			ghex_display_dialog (GTK_WINDOW(self), errmsg);
		}
	}

	if (error)
		return dex_future_new_for_error (g_steal_pointer (&error));

	return dex_future_new_true ();
}

static void
ghex_application_window_revert_action (GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
	GHexApplicationWindow *self = user_data;

	g_assert (GHEX_IS_APPLICATION_WINDOW (self));

	dex_future_disown (dex_scheduler_spawn (NULL, 0, revert_fiber, g_object_ref (self), g_object_unref));
}

static DexFuture *
file_save_error_cb (DexFuture *future, gpointer user_data)
{
	GHexApplicationWindow *self = user_data;
	g_autoptr(GError) error = NULL;
	g_autofree char *errmsg = NULL;

	g_assert (GHEX_IS_APPLICATION_WINDOW (self));

	if (dex_future_get_value (future, &error) != NULL) {
		g_assert_not_reached ();
		return NULL;
	}

	errmsg = g_strdup_printf ("%s\n\n%s", _("There was an error saving the file."), error->message);

	ghex_display_dialog (GTK_WINDOW(self), errmsg);

	return dex_ref (future);
}

static void
ghex_application_window_save_action (GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
	GHexApplicationWindow *self = user_data;
   	HexDocument *doc;
	g_autoptr(DexFuture) future = NULL;

	g_assert (GHEX_IS_APPLICATION_WINDOW (self));

	doc = get_active_doc (self);

	if (!hex_document_get_file (doc))
	{
		gtk_widget_activate_action (GTK_WIDGET(self), "win.save-as", NULL);
		return;
	}

	future = hex_document_write_to_file (doc, NULL);
	future = dex_future_catch (g_steal_pointer (&future), file_save_error_cb, g_object_ref (self), g_object_unref);
	dex_future_disown (g_steal_pointer (&future));
}

static DexFuture *
save_as_fiber (gpointer user_data)
{
	GHexApplicationWindow *self = user_data;
	HexDocument *doc = get_active_doc (self);
	GtkFileDialog *dialog;
	GFile *default_file;
	g_autoptr(GFile) selected_file = NULL;
	g_autoptr(GError) error = NULL;

	g_assert (GHEX_IS_APPLICATION_WINDOW (self));
	g_assert (HEX_IS_DOCUMENT (doc));

	dialog = gtk_file_dialog_new ();
	gtk_file_dialog_set_title (dialog, _("Select a file to save buffer as"));

	/* Default suggested file == existing file. */
	if ((default_file = hex_document_get_file (doc)) != NULL)
		gtk_file_dialog_set_initial_file (dialog, default_file);

	selected_file = dex_await_object (pop_file_dialog_save_future (dialog, GTK_WINDOW(self)), &error);

	if (error)
	{
		/* Likely just a cancellation. Just propagate it down the black hole for now. */
		return dex_future_new_for_error (g_steal_pointer (&error));
	}

	dex_await_boolean (hex_document_write_to_file (doc, selected_file), &error);

	if (error)
	{
		g_autofree char *errmsg = g_strdup_printf ("%s\n\n%s",
				_("There was an error saving the file to the path specified."),
				error->message);

		ghex_display_dialog (GTK_WINDOW(self), errmsg);

		return dex_future_new_for_error (g_steal_pointer (&error));
	}

	if (hex_document_set_file (doc, selected_file))
	{
		/* Refresh the title and subtitle */
		g_object_notify_by_pspec (G_OBJECT(self), properties[PROP_ACTIVE_VIEW]);

		dex_await_boolean (hex_document_read (doc), &error);

		if (error)
		{
			g_autofree char *errmsg = g_strdup_printf ("%s\n\n%s",
					_("Error reading file."),
					error->message);
			ghex_display_dialog (GTK_WINDOW(self), errmsg);

			return dex_future_new_for_error (g_steal_pointer (&error));
		}
	}
	else
	{
		error = g_error_new (G_IO_ERROR, G_IO_ERROR_FAILED, _("An unknown error has occurred in attempting to reload the file you have just saved."));
		ghex_display_dialog (GTK_WINDOW(self), error->message);

		return dex_future_new_for_error (g_steal_pointer (&error));
	}

	return dex_future_new_true ();
}

static void
ghex_application_window_save_as_action (GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
	GHexApplicationWindow *self = user_data;

	g_assert (GHEX_IS_APPLICATION_WINDOW (self));

	dex_future_disown (dex_scheduler_spawn (NULL, 0, save_as_fiber, g_object_ref (self), g_object_unref));
}

static void
ghex_application_window_close_tab_action (GtkWidget *widget, const char *action_name, GVariant *parameter)
{
	GHexApplicationWindow *self = (GHexApplicationWindow *) widget;

	g_assert (GHEX_IS_APPLICATION_WINDOW (self));

	const int n_pages = adw_tab_view_get_n_pages (self->hex_tab_view);

	if (n_pages == 0)
	{
		gtk_window_close (GTK_WINDOW(self));
	}
	else
	{
		gpointer page = adw_tab_view_get_selected_page (self->hex_tab_view);

		adw_tab_view_close_page (self->hex_tab_view, page);
	}
}

static void
ghex_application_window_preferences_action (GtkWidget *widget, const char *action_name, GVariant *parameter)
{
	GHexApplicationWindow *self = (GHexApplicationWindow *) widget;

	g_assert (GHEX_IS_APPLICATION_WINDOW (self));

	if (! self->prefs_dialog)
		self->prefs_dialog = ghex_create_preferences_dialog (GTK_WINDOW(self));

	gtk_widget_set_visible (self->prefs_dialog, TRUE);
}

static void
ghex_application_window_find_next_action (GtkWidget *widget, const char *action_name, GVariant *parameter)
{
	GHexApplicationWindow *self = (GHexApplicationWindow *) widget;
	GHexViewContainer *container;
	GHexSearchBar *search_bar;

	g_assert (GHEX_IS_APPLICATION_WINDOW (self));

	container = ghex_application_window_get_active_view (self);
	if (! container) return;

	search_bar = ghex_view_container_get_search_bar (container);

	gtk_widget_activate_action (GTK_WIDGET(search_bar), "find.next-match", NULL);
}

static void
ghex_application_window_find_prev_action (GtkWidget *widget, const char *action_name, GVariant *parameter)
{
	GHexApplicationWindow *self = (GHexApplicationWindow *) widget;
	GHexViewContainer *container;
	GHexSearchBar *search_bar;

	g_assert (GHEX_IS_APPLICATION_WINDOW (self));

	container = ghex_application_window_get_active_view (self);
	if (! container) return;

	search_bar = ghex_view_container_get_search_bar (container);

	gtk_widget_activate_action (GTK_WIDGET(search_bar), "find.prev-match", NULL);
}

static void
ghex_application_window_copy_special_action (GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
	GHexApplicationWindow *self = user_data;

	g_assert (GHEX_IS_APPLICATION_WINDOW (self));

	gtk_window_present (GTK_WINDOW(self->copy_special_dialog));
}

static void
ghex_application_window_paste_special_action (GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
	GHexApplicationWindow *self = user_data;

	g_assert (GHEX_IS_APPLICATION_WINDOW (self));

	gtk_window_present (GTK_WINDOW(self->paste_special_dialog));
}

static void
ghex_application_window_marks_action (GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
	GHexApplicationWindow *self = user_data;
	GHexViewContainer *container;

	g_assert (GHEX_IS_APPLICATION_WINDOW (self));

	container = ghex_application_window_get_active_view (self);
	g_assert (GHEX_IS_VIEW_CONTAINER (container));

	gtk_widget_activate_action (GTK_WIDGET(container), "container.mark-pane", NULL);
}

static void
ghex_application_window_find_action (GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
	GHexApplicationWindow *self = user_data;
	GHexViewContainer *container;

	g_assert (GHEX_IS_APPLICATION_WINDOW (self));

	container = ghex_application_window_get_active_view (self);
	g_assert (GHEX_IS_VIEW_CONTAINER (container));

	gtk_widget_activate_action (GTK_WIDGET(container), "container.search-bar", NULL);
}

inline static void
do_print (GHexApplicationWindow *self, gboolean preview)
{
	GHexViewContainer *container = ghex_application_window_get_active_view (self);

	if (container)
	{
		HexWidget *hex = ghex_view_container_get_hex (container);

		ghex_print (GTK_WINDOW(self), hex, preview);
	}
}

static void
ghex_application_window_print_action (GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
	GHexApplicationWindow *self = user_data;

	g_assert (GHEX_IS_APPLICATION_WINDOW (self));

	do_print (self, FALSE);
}

static void
ghex_application_window_print_preview_action (GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
	GHexApplicationWindow *self = user_data;
	GHexViewContainer *container = NULL;

	g_assert (GHEX_IS_APPLICATION_WINDOW (self));

	do_print (self, TRUE);
}

static GPtrArray *
get_unsaved_documents (GHexApplicationWindow *self)
{
	g_autoptr(GPtrArray) ret = NULL;
	const int num_pages = adw_tab_view_get_n_pages (self->hex_tab_view);

	for (int i = num_pages - 1; i >= 0; --i)
	{
		AdwTabPage *page = adw_tab_view_get_nth_page (self->hex_tab_view, i);
		GHexViewContainer *container = GHEX_VIEW_CONTAINER(adw_tab_page_get_child (page));
		HexDocument *doc = ghex_view_container_get_document (container);

		if (hex_document_get_changed (doc))
		{
			if (!ret)
				ret = g_ptr_array_new_with_free_func (g_object_unref);

			g_ptr_array_add (ret, g_object_ref (doc));
		}
	}

	return g_steal_pointer (&ret);
}

static DexFuture *
close_all_tabs_confirmation_fiber (gpointer user_data)
{
	PopHash *hash = user_data;
	GHexApplicationWindow *self = pop_hash_get (hash, "self");
	GPtrArray *unsaved = pop_hash_get (hash, "unsaved");
	PopChangesDialog *dialog = NULL;
	g_autoptr(GError) error = NULL;

	g_assert (GHEX_IS_APPLICATION_WINDOW (self));
	g_assert (unsaved != NULL);

	for (guint i = 0; i < unsaved->len; ++i)
	{
		HexDocument *doc = g_ptr_array_index (unsaved, i);
		GFile *file = hex_document_get_file (doc);

		if (!file)
		{
			g_autofree char *response = NULL;
			AdwAlertDialog *unsaved_dialog = (AdwAlertDialog *) adw_alert_dialog_new (_("Unsaved Documents"), _("One or more documents are untitled and have no file name.\n\nAll open documents (including untitled documents) can be discarded, or you can go back and decide what to do."));

			adw_alert_dialog_add_responses (unsaved_dialog,
					"cancel",  _("_Go Back"),
					"discard", _("_Discard All"),
					NULL);

			adw_alert_dialog_set_default_response (unsaved_dialog, "cancel");
			adw_alert_dialog_set_close_response (unsaved_dialog, "cancel");
			adw_alert_dialog_set_response_appearance (unsaved_dialog, "discard", ADW_RESPONSE_DESTRUCTIVE);

			/* This future cannot return an error */
			response = dex_await_string (pop_adw_alert_dialog_choose_future (unsaved_dialog, GTK_WIDGET(self)), NULL);

			if (g_strcmp0 (response, "discard") == 0)
				gtk_window_destroy (GTK_WINDOW(self));

			return dex_future_new_true ();
		}
	}

	dialog = (PopChangesDialog *) pop_changes_dialog_new ();

	for (guint i = 0; i < unsaved->len; ++i)
	{
		HexDocument *doc = g_ptr_array_index (unsaved, i);
		GFile *file = hex_document_get_file (doc);
		g_autoptr(GHexSaveDelegate) delegate = NULL;

		g_assert (G_IS_FILE (file));
		
		delegate = ghex_save_delegate_new (doc, file);

		pop_changes_dialog_add_delegate (dialog, POP_SAVE_DELEGATE(delegate));
	}

	dex_await_boolean (pop_changes_dialog_run_future (dialog, GTK_WIDGET(self)), &error);

	if (error)
	{
		if (pop_dex_error_is_cancellation (error))
			return dex_future_new_true ();

		ghex_display_dialog (GTK_WINDOW(self), error->message);

		return dex_future_new_for_error (g_steal_pointer (&error));
	}

	gtk_window_destroy (GTK_WINDOW(self));

	return dex_future_new_true ();
}

/* Use close_request to check unsaved, etc; use destroy() to force-close */

static gboolean
ghex_application_window_close_request (GtkWindow *window)
{
	GHexApplicationWindow *self = GHEX_APPLICATION_WINDOW(window);
	g_autoptr(GPtrArray) unsaved = get_unsaved_documents (self);
	g_autoptr(PopHash) hash = NULL;

	if (! unsaved)
		return GTK_WINDOW_CLASS(ghex_application_window_parent_class)->close_request (window);

	hash = pop_hash_new (
			"self",		g_object_ref (self),		g_object_unref,
			"unsaved",	g_ptr_array_ref (unsaved),	g_ptr_array_unref,
			NULL);

	dex_future_disown (dex_scheduler_spawn (NULL, 0, close_all_tabs_confirmation_fiber, g_steal_pointer (&hash), pop_hash_unref));

	return GDK_EVENT_STOP;
}

static void
ghex_application_window_dispose (GObject *object)
{
	GHexApplicationWindow *self = GHEX_APPLICATION_WINDOW(object);

	gtk_widget_dispose_template (GTK_WIDGET(self), GHEX_TYPE_APPLICATION_WINDOW);

	g_clear_pointer (&self->revert_binding, g_binding_unbind);
	g_clear_pointer (&self->save_binding, g_binding_unbind);
	g_clear_pointer (&self->save_as_binding, g_binding_unbind);
	g_clear_pointer ((GtkWindow**)&self->prefs_dialog, gtk_window_destroy);
	g_clear_pointer ((GtkWindow**)&self->converter, gtk_window_destroy);
	g_clear_pointer ((GtkWindow**)&self->chartable, gtk_window_destroy);
	g_clear_pointer ((GtkWindow**)&self->copy_special_dialog, gtk_window_destroy);
	g_clear_pointer ((GtkWindow**)&self->paste_special_dialog, gtk_window_destroy);

	G_OBJECT_CLASS(ghex_application_window_parent_class)->dispose (object);
}

static void
ghex_application_window_class_init (GHexApplicationWindowClass *klass)
{
	GtkWidgetClass *widget_class = GTK_WIDGET_CLASS(klass);
	GtkWindowClass *window_class = GTK_WINDOW_CLASS(klass);
	GObjectClass *object_class = G_OBJECT_CLASS(klass);
	GParamFlags default_flags = G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY;

	object_class->set_property = ghex_application_window_set_property;
	object_class->get_property = ghex_application_window_get_property;
	object_class->dispose = ghex_application_window_dispose;

	window_class->close_request = ghex_application_window_close_request;

	/* Properties */

	properties[PROP_ACTIVE_VIEW] = g_param_spec_object ("active-view", NULL, NULL,
			GHEX_TYPE_VIEW_CONTAINER,
			default_flags | G_PARAM_READWRITE);

	g_object_class_install_properties (object_class, N_PROPERTIES, properties);

	/* Actions */

	/* These are the actions that don't require GObject property bindings to be
	 * applied. For those that do, see init()
	 */
	gtk_widget_class_install_action (widget_class, "win.new-file", NULL, (GtkWidgetActionActivateFunc) ghex_application_window_new_file);

	gtk_widget_class_install_action (widget_class, "win.open", NULL, ghex_application_window_open_action);

	gtk_widget_class_install_action (widget_class, "win.close-tab", NULL, ghex_application_window_close_tab_action);

	gtk_widget_class_install_action (widget_class, "win.preferences", NULL, ghex_application_window_preferences_action);

	gtk_widget_class_install_action (widget_class, "win.find-next", NULL, ghex_application_window_find_next_action);

	gtk_widget_class_install_action (widget_class, "win.find-prev", NULL, ghex_application_window_find_prev_action);

	/* Key Bindings */

	/* Ctrl+T - new file */
	gtk_widget_class_add_binding_action (widget_class,
			GDK_KEY_t,
			GDK_CONTROL_MASK,
			"win.new-file",
			NULL);

	/* Ctrl+O - open */
	gtk_widget_class_add_binding_action (widget_class,
			GDK_KEY_o,
			GDK_CONTROL_MASK,
			"win.open",
			NULL);

	/* Ctrl+S - save */
	gtk_widget_class_add_binding_action (widget_class,
			GDK_KEY_s,
			GDK_CONTROL_MASK,
			"win.save",
			NULL);

	/* Ctrl+Shift+S - save as */
	gtk_widget_class_add_binding_action (widget_class,
			GDK_KEY_s,
			GDK_CONTROL_MASK | GDK_SHIFT_MASK,
			"win.save-as",
			NULL);

	/* Ctrl+W - close tab */
	gtk_widget_class_add_binding_action (widget_class,
			GDK_KEY_w,
			GDK_CONTROL_MASK,
			"win.close-tab",
			NULL);

	/* Ctrl+comma - show preferences */
	gtk_widget_class_add_binding_action (widget_class,
			GDK_KEY_comma,
			GDK_CONTROL_MASK,
			"win.preferences",
			NULL);

	/* Ctrl+P - print */
	gtk_widget_class_add_binding_action (widget_class,
			GDK_KEY_p,
			GDK_CONTROL_MASK,
			"win.print",
			NULL);

	/* Ctrl+M - marks */
	gtk_widget_class_add_binding_action (widget_class,
			GDK_KEY_m,
			GDK_CONTROL_MASK,
			"win.marks",
			NULL);

	// TEST
	/* Ctrl+F - find */
	gtk_widget_class_add_binding_action (widget_class,
			GDK_KEY_f,
			GDK_CONTROL_MASK,
			"win.find",
			NULL);

	/* Ctrl+Shift+V - paste special */
	gtk_widget_class_add_binding_action (widget_class,
			GDK_KEY_v,
			GDK_CONTROL_MASK | GDK_SHIFT_MASK,
			"win.paste-special",
			NULL);

	/* Ctrl+Shift+C - copy special */
	gtk_widget_class_add_binding_action (widget_class,
			GDK_KEY_c,
			GDK_CONTROL_MASK | GDK_SHIFT_MASK,
			"win.copy-special",
			NULL);

	/* F3 - next match */
	gtk_widget_class_add_binding_action (widget_class,
			GDK_KEY_F3,
			0,
			"win.find-next",
			NULL);

	/* Shift+F3 - prev match */
	gtk_widget_class_add_binding_action (widget_class,
			GDK_KEY_F3,
			GDK_SHIFT_MASK,
			"win.find-prev",
			NULL);

	/* Template */

	gtk_widget_class_set_template_from_resource (widget_class, RESOURCE_BASE_PATH "/ghex-application-window.ui");

	gtk_widget_class_bind_template_child (widget_class, GHexApplicationWindow, headerbar_window_title);
	gtk_widget_class_bind_template_child (widget_class, GHexApplicationWindow, stack);
	gtk_widget_class_bind_template_child (widget_class, GHexApplicationWindow, hex_tab_view);
	gtk_widget_class_bind_template_child (widget_class, GHexApplicationWindow, tab_view_box);
}

static void
tab_view_selected_notify_cb (GHexApplicationWindow *self, GParamSpec *pspec, AdwTabView *tab_view)
{
	g_object_notify_by_pspec (G_OBJECT(self), properties[PROP_ACTIVE_VIEW]);
}

static void
active_view_notify_cb (GHexApplicationWindow *self)
{
	HexDocument *doc;
	GHexViewContainer *container;

	g_assert (GHEX_IS_APPLICATION_WINDOW (self));
	
	container = ghex_application_window_get_active_view (self);

	/* Set converter and chartable's hex to that of container if applicable */

	if (!container)
	{
		ghex_converter_set_hex (self->converter, NULL);
		ghex_char_table_set_hex (self->chartable, NULL);
		ghex_clipboard_dialog_set_hex (GHEX_CLIPBOARD_DIALOG(self->copy_special_dialog), NULL);
		ghex_clipboard_dialog_set_hex (GHEX_CLIPBOARD_DIALOG(self->paste_special_dialog), NULL);
	}
	else
	{
		HexView *view = HEX_VIEW (ghex_view_container_get_hex (container));

		ghex_converter_set_hex (self->converter, view);
		ghex_char_table_set_hex (self->chartable, view);
		ghex_clipboard_dialog_set_hex (GHEX_CLIPBOARD_DIALOG(self->copy_special_dialog), HEX_WIDGET(view));
		ghex_clipboard_dialog_set_hex (GHEX_CLIPBOARD_DIALOG(self->paste_special_dialog), HEX_WIDGET(view));
	}

	/* Bind document actions if applicable */

	g_clear_pointer (&self->revert_binding, g_binding_unbind);
	g_clear_pointer (&self->save_binding, g_binding_unbind);
	g_clear_pointer (&self->save_as_binding, g_binding_unbind);

	doc = get_active_doc (self);
	if (doc)
	{
		GAction *action;

		action = g_action_map_lookup_action (G_ACTION_MAP(self), "revert");

		self->revert_binding = g_object_bind_property (doc, "changed", action, "enabled", G_BINDING_SYNC_CREATE);

		action = g_action_map_lookup_action (G_ACTION_MAP(self), "save");

		self->save_binding = g_object_bind_property (doc, "changed", action, "enabled", G_BINDING_SYNC_CREATE);

		action = g_action_map_lookup_action (G_ACTION_MAP(self), "save-as");

		self->save_as_binding = g_object_bind_property (doc, "changed", action, "enabled", G_BINDING_SYNC_CREATE);
	}
}

static DexFuture *
close_doc_confirmation_fiber (gpointer user_data)
{
	PopHash *hash = user_data;
	GHexApplicationWindow *self = pop_hash_get (hash, "self");
	AdwTabPage *page = pop_hash_get (hash, "page");
	HexDocument *doc = pop_hash_get (hash, "doc");
	GFile *file = hex_document_get_file (doc);
	gboolean page_should_close = FALSE;

	if (!file)
	{
		g_autofree char *response = NULL;
		AdwAlertDialog *unsaved_dialog = (AdwAlertDialog *) adw_alert_dialog_new (_("Unsaved Document"), _("This untitled buffer has been modified.\n\nYou can save your changes to a file, discard this document, or go back."));

		adw_alert_dialog_add_responses (unsaved_dialog,
				"cancel",  _("_Go Back"),
				"save",    _("_Save As"),
				"discard", _("_Discard"),
				NULL);

		adw_alert_dialog_set_default_response (unsaved_dialog, "cancel");
		adw_alert_dialog_set_response_appearance (unsaved_dialog, "save", ADW_RESPONSE_SUGGESTED);
		adw_alert_dialog_set_close_response (unsaved_dialog, "cancel");
		adw_alert_dialog_set_response_appearance (unsaved_dialog, "discard", ADW_RESPONSE_DESTRUCTIVE);

		/* This future cannot return an error */
		response = dex_await_string (pop_adw_alert_dialog_choose_future (unsaved_dialog, GTK_WIDGET(self)), NULL);

		if (g_strcmp0 (response, "discard") == 0)
		{
			page_should_close = TRUE;
		}
		else if (g_strcmp0 (response, "save") == 0)
		{
			g_autoptr(GError) error = NULL;

			if (dex_await_boolean (save_as_fiber (self), &error))
			{
				page_should_close = TRUE;
			}
			else if (pop_dex_error_is_substantive (error))
			{
				ghex_display_dialog (GTK_WINDOW(self), error->message);
			}
		}
	}
	else
	{
		g_autoptr(GHexSaveDelegate) delegate = ghex_save_delegate_new (doc, file);
		PopChangesDialog *dialog = (PopChangesDialog *) pop_changes_dialog_new ();
		g_autoptr(GError) error = NULL;

		pop_changes_dialog_add_delegate (dialog, POP_SAVE_DELEGATE(delegate));

		dex_await_boolean (pop_changes_dialog_run_future (dialog, GTK_WIDGET(self)), &error);

		if (error)
		{
			if (pop_dex_error_is_substantive (error))
				ghex_display_dialog (GTK_WINDOW(self), error->message);
		}
		else
		{
			page_should_close = TRUE;
		}
	}

	close_page_finish_helper (self, page, page_should_close);

	return dex_future_new_true ();
}

static void
close_doc_confirmation_dialog (GHexApplicationWindow *self, AdwTabPage *page, HexDocument *doc)
{
	g_autoptr(PopHash) hash = NULL;

	g_assert (GHEX_IS_APPLICATION_WINDOW (self));
	g_assert (ADW_IS_TAB_PAGE (page));
	g_assert (HEX_IS_DOCUMENT (doc));

	hash = pop_hash_new (
			"self", g_object_ref (self), g_object_unref,
			"page", g_object_ref (page), g_object_unref,
			"doc",  g_object_ref (doc),  g_object_unref,
			NULL);

	dex_future_disown (dex_scheduler_spawn (NULL, 0, close_doc_confirmation_fiber, g_steal_pointer (&hash), pop_hash_unref));
}

static gboolean
tab_view_close_page_cb (GHexApplicationWindow *self, AdwTabPage *page, AdwTabView *tab_view)
{
	GHexViewContainer *container;
	HexDocument *doc;

	g_assert (GHEX_IS_APPLICATION_WINDOW (self));
	g_assert (ADW_IS_TAB_VIEW (tab_view));

	container = GHEX_VIEW_CONTAINER (adw_tab_page_get_child (page));
	doc = ghex_view_container_get_document (container);

	if (!hex_document_get_changed (doc))
	{
		close_page_finish_helper (self, page, TRUE);
		return GDK_EVENT_STOP;
	}
	else
	{
		ghex_application_window_set_active_view (self, container);
		close_doc_confirmation_dialog (self, page, doc);
	}

	return GDK_EVENT_STOP;
}

static void
tab_view_page_attached_cb (GHexApplicationWindow *self, AdwTabPage *page, int position, AdwTabView *tab_view)
{
	GHexViewContainer *container = GHEX_VIEW_CONTAINER(adw_tab_page_get_child (page));

	ghex_application_window_set_active_view (self, container);
}

static AdwTabView *
tab_view_create_window_cb (AdwTabView *self, gpointer user_data)
{
	GHexApplicationWindow *new_win = GHEX_APPLICATION_WINDOW (ghex_application_window_new (ADW_APPLICATION(g_application_get_default ())));

	gtk_window_present (GTK_WINDOW(new_win));

	return new_win->hex_tab_view;
}

static gboolean
active_view_title_transform_to (GBinding *binding, const GValue *from_value, GValue *to_value, gpointer data)
{
	GHexViewContainer *container = g_value_get_object (from_value);

	if (!container)
	{
		g_value_set_string (to_value, _("GHex"));
		return TRUE;
	}
	else
	{
		HexDocument *doc = NULL;
		GFile *file = NULL;

		g_assert (GHEX_IS_VIEW_CONTAINER (container));

		doc = ghex_view_container_get_document (container);
		file = hex_document_get_file (doc);

		if (file)
		{
			g_value_take_string (to_value, g_file_get_basename (file));
			return TRUE;
		}
		else
		{
			g_value_set_string (to_value, _("Untitled"));
			return TRUE;
		}
	}

	return FALSE;
}

static gboolean
active_view_subtitle_transform_to (GBinding *binding, const GValue *from_value, GValue *to_value, gpointer data)
{
	GHexViewContainer *container = g_value_get_object (from_value);
	HexDocument *doc = NULL;
	GFile *file = NULL;

	if (!container)
		goto out;

	g_assert (GHEX_IS_VIEW_CONTAINER (container));

	doc = ghex_view_container_get_document (container);
	file = hex_document_get_file (doc);

	if (file)
	{
		g_autoptr(GFile) parent = g_file_get_parent (file);

		if (!parent)
			return FALSE;

		g_value_take_string (to_value, g_utf8_make_valid (g_file_peek_path (parent), -1));

		return TRUE;
	}

out:
	g_value_set_string (to_value, NULL);
	return TRUE;
}

static void
ghex_application_window_init (GHexApplicationWindow *self)
{
	gtk_widget_init_template (GTK_WIDGET (self));

	/* Bind title and subtitle via closure */

	g_object_bind_property_full (self, "active-view", self->headerbar_window_title, "title", G_BINDING_SYNC_CREATE, active_view_title_transform_to, NULL, NULL, NULL);
	g_object_bind_property_full (self, "active-view", self->headerbar_window_title, "subtitle", G_BINDING_SYNC_CREATE, active_view_subtitle_transform_to, NULL, NULL, NULL);

	/* Setup converter */

	self->converter = (GHexConverter *) ghex_converter_new (GTK_WINDOW(self));

	{
		g_autoptr(GPropertyAction) action = g_property_action_new ("converter", self->converter, "visible");
		g_action_map_add_action (G_ACTION_MAP(self), G_ACTION(action));
	}

	/* Setup chartable */

	self->chartable = (GHexCharTable *) ghex_char_table_new (GTK_WINDOW(self));

	{
		g_autoptr(GPropertyAction) action = g_property_action_new ("chartable", self->chartable, "visible");
		g_action_map_add_action (G_ACTION_MAP(self), G_ACTION(action));
	}

	/* Setup clipboard dialogs */

	self->copy_special_dialog = (GHexCopySpecialDialog *) ghex_copy_special_dialog_new (GTK_WINDOW(self));

	self->paste_special_dialog = (GHexPasteSpecialDialog *) ghex_paste_special_dialog_new (GTK_WINDOW(self));

	/* Tab view: Don't trample over Ctrl+Home/End & friends. */

	adw_tab_view_remove_shortcuts (ADW_TAB_VIEW(self->hex_tab_view),
			ADW_TAB_VIEW_SHORTCUT_CONTROL_END |
			ADW_TAB_VIEW_SHORTCUT_CONTROL_HOME |
			ADW_TAB_VIEW_SHORTCUT_CONTROL_SHIFT_END |
			ADW_TAB_VIEW_SHORTCUT_CONTROL_SHIFT_HOME);

	/* Tab view signals */

	g_signal_connect (self->hex_tab_view, "create-window", G_CALLBACK(tab_view_create_window_cb), NULL);

	g_signal_connect_object (self->hex_tab_view, "close-page", G_CALLBACK(tab_view_close_page_cb), self, G_CONNECT_SWAPPED);

	g_signal_connect_object (self->hex_tab_view, "notify::selected-page", G_CALLBACK(tab_view_selected_notify_cb), self, G_CONNECT_SWAPPED);

	g_signal_connect_object (self->hex_tab_view, "page-attached", G_CALLBACK(tab_view_page_attached_cb), self, G_CONNECT_SWAPPED);

	g_signal_connect_after (self, "notify::active-view", G_CALLBACK(active_view_notify_cb), NULL);

	/* Settings actions */

	{
		GSettings *settings = ghex_get_global_settings ();
		g_autoptr(GAction) action = g_settings_create_action (settings, "group-data-by");
		g_action_map_add_action (G_ACTION_MAP(self), action);
	}

	/* Setup actions which can use bindings to determine when they should be
	 * enabled/disabled.*/
	{
		GActionEntry entries[] = {
			{"revert", ghex_application_window_revert_action},
			{"save", ghex_application_window_save_action},
			{"save-as", ghex_application_window_save_as_action},
			{"print", ghex_application_window_print_action},
			{"print-preview", ghex_application_window_print_preview_action},
			{"copy-special", ghex_application_window_copy_special_action},
			{"paste-special", ghex_application_window_paste_special_action},
			{"marks", ghex_application_window_marks_action},
			{"find", ghex_application_window_find_action},
		};

		g_action_map_add_action_entries (G_ACTION_MAP(self), entries, G_N_ELEMENTS (entries), self);

		/* Disable all by default */
		for (guint i = 0; i < G_N_ELEMENTS (entries); ++i)
		{
			GActionEntry entry = entries[i];
			GSimpleAction *action = G_SIMPLE_ACTION(g_action_map_lookup_action (G_ACTION_MAP(self), entry.name));

			g_simple_action_set_enabled (action, FALSE);
		}
	}

	/* Bind certain actions to whether we have an active document or not */
	{
		const char *action_names[] = {
			"print", "print-preview", "copy-special", "paste-special", "marks", "find"
		};

		for (guint i = 0; i < G_N_ELEMENTS (action_names); ++i)
		{
			const char *action_name = action_names[i];
			GAction *action = g_action_map_lookup_action (G_ACTION_MAP(self), action_name);

			g_assert (G_IS_ACTION (action));

			g_object_bind_property_full (self, "active-view", action, "enabled", G_BINDING_SYNC_CREATE, util_have_object_transform_to, NULL, NULL, NULL);
		}
	}
}

GtkWidget *
ghex_application_window_new (AdwApplication *app)
{
	return g_object_new (GHEX_TYPE_APPLICATION_WINDOW,
			"application", app,
			NULL);
}
