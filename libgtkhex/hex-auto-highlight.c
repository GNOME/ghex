// vim: linebreak breakindent breakindentopt=shift\:4

#include "hex-auto-highlight-private.h"
#include "hex-highlight-private.h"
#include "hex-search-info-private.h"
#include "util.h"

/**
 * HexAutoHighlight:
 *
 * `HexAutoHighlight` is an object to automatically produce a list of
 * highlights based on the search criteria in a [type@Hex.SearchInfo] object.
 */

/* Rate in number of seconds (as double) that the auto-highlight will report a progress update for a search operation.
 */
#define PROGRESS_REFRESH_RATE 1.0

enum
{
	PROP_0,
	PROP_DOCUMENT,
	PROP_SEARCH_INFO,
	PROP_HIGHLIGHTS,
	N_PROPERTIES
};

static GParamSpec *properties[N_PROPERTIES];

enum
{
	SIG_SEARCH_PROGRESS_UPDATE,
	SIG_REFRESH_COMPLETE,
	SIG_REFRESH_CANCELLED,
	SIG_HIGHLIGHTS_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE (HexAutoHighlight, hex_auto_highlight, G_TYPE_OBJECT)

static void _hex_auto_highlight_add_highlight (HexAutoHighlight *self, HexHighlight *highlight);

#if 0
static void
_hex_auto_highlight_sort (HexAutoHighlight *self)
{
	g_return_if_fail (HEX_IS_AUTO_HIGHLIGHT (self));

	if (self->freeze_sorting)
		self->sort_queued = TRUE;
	else
		g_list_store_sort (self->highlights, _hex_highlight_compare_func, NULL);
}

static void
_hex_auto_highlight_freeze_sorting (HexAutoHighlight *self)
{
	g_return_if_fail (HEX_IS_AUTO_HIGHLIGHT (self));

	self->freeze_sorting = TRUE;
}

static void
_hex_auto_highlight_thaw_sorting (HexAutoHighlight *self)
{
	g_return_if_fail (HEX_IS_AUTO_HIGHLIGHT (self));

	if (self->freeze_sorting && self->sort_queued)
		_hex_auto_highlight_sort (self);

	self->freeze_sorting = FALSE;
	self->sort_queued = FALSE;
}
#endif

static void
reset_view_min_and_max (HexAutoHighlight *self)
{
	g_assert (HEX_IS_AUTO_HIGHLIGHT (self));

	self->view_min = 0;

	if (!self->document)
	{
		self->view_max = 0;
	}
	else
	{
		HexBuffer *buf = hex_document_get_buffer (self->document);

		self->view_max = hex_buffer_get_payload_size (buf);
	}
}

static DexFuture *
refresh_fiber (gpointer user_data)
{
	HexAutoHighlight *self = user_data;
	g_autoptr(GError) error = NULL;
	g_autoptr(GTimer) timer = NULL;

	if (self->search_pending)
		return dex_future_new_reject (G_IO_ERROR, G_IO_ERROR_PENDING, "Search already pending");

	self->search_pending = TRUE;
	dex_clear (&self->cancellable);
	self->cancellable = dex_cancellable_new ();

	hex_highlight_list_remove_all (self->highlights);

	timer = g_timer_new ();

	for (;;)
	{
		gboolean ret;
		g_autoptr(DexFuture) future = NULL;

		future = hex_document_find_forward (self->document, self->search_info);

		future = dex_future_first (g_steal_pointer (&future), dex_ref (self->cancellable), NULL);

		ret = dex_await_boolean (g_steal_pointer (&future), &error);
		if (!ret)
		{
			if (error) {
				if (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
					g_debug ("%s: %s", __func__, error->message);
				else
					g_critical ("%s: %s", __func__, error->message);
			}
			break;
		}

		/* Create and add highlight */
		{
			g_autoptr(HexHighlight) highlight = NULL;
			gint64 start_offset, end_offset;

			start_offset = self->search_info->pos;
			end_offset = self->search_info->pos + self->search_info->found_len - 1;

			highlight = hex_highlight_new ();
			hex_highlight_update (highlight, start_offset, end_offset);

			_hex_auto_highlight_add_highlight (self, highlight);
		}

		/* Update percent */

		if (g_timer_elapsed (timer, NULL) >= PROGRESS_REFRESH_RATE)
		{
			double percent = CLAMP ((double) self->search_info->pos / (double) self->view_max, 0.0, 1.0);

			self->search_progress = percent;

			g_debug ("%s: search progress: %.4f%%", __func__, 100.0 * self->search_progress);

			g_signal_emit (self, signals[SIG_SEARCH_PROGRESS_UPDATE], 0, self->search_progress);

			g_timer_start (timer);
		}

		self->search_info->pos += self->search_info->found_len;
	}

	self->search_pending = FALSE;
	dex_clear (&self->cancellable);

	g_signal_emit (self, signals[SIG_REFRESH_COMPLETE], 0);

	return dex_future_new_true ();
}

/**
 * hex_auto_highlight_refresh:
 *
 * Refreshes the `HexAutoHighlight`. This will asynchronously populate the
 * `HexAutoHighlight` with an internal list (if any) of [type@Hex.Highlight]
 * objects that match the criteria of the `:search-info` of the
 * `HexAutoHighlight`.
 *
 * Returns: (transfer full): a future resolving to true when the refresh is
 *   complete, or to an error if refresh fails, including by being cancelled or
 *   interrupted.
 */
DexFuture *
hex_auto_highlight_refresh (HexAutoHighlight *self)
{
	g_autoptr(DexFuture) future = NULL;

	dex_return_error_if_fail (HEX_IS_AUTO_HIGHLIGHT (self));
	dex_return_error_if_fail (HEX_IS_SEARCH_INFO (self->search_info));

	future = dex_scheduler_spawn (NULL, 0, refresh_fiber, g_object_ref (self), g_object_unref);

	return g_steal_pointer (&future);
}

/* Transfer none */
static void
_hex_auto_highlight_add_highlight (HexAutoHighlight *self, HexHighlight *highlight)
{
	g_return_if_fail (HEX_IS_AUTO_HIGHLIGHT (self));
	g_return_if_fail (HEX_IS_HIGHLIGHT (highlight));

	// FIXME - disable checking for dupes for now - seems too slow.
#if 0
	for (guint i = 0; i < g_list_model_get_n_items (G_LIST_MODEL(self->highlights)); ++i)
	{
		g_autoptr(HexHighlight) existing_hl = g_list_model_get_item (G_LIST_MODEL(self->highlights), i);

		if (highlight->start_offset == existing_hl->start_offset && highlight->end_offset == existing_hl->end_offset)
		{
			return;
		}
	}
#endif

	hex_highlight_list_append (self->highlights, highlight);

//	_hex_auto_highlight_sort (self);

	g_signal_emit (self, signals[SIG_HIGHLIGHTS_CHANGED], 0);
}

/**
 * hex_auto_highlight_get_highlights:
 *
 * Gets a list of the highlights within the `HexAutoHighlight`.
 *
 * Returns: (transfer none): a list of highlights
 */
HexHighlightList *
hex_auto_highlight_get_highlights (HexAutoHighlight *self)
{
	g_return_val_if_fail (HEX_IS_AUTO_HIGHLIGHT (self), NULL);

	return self->highlights;
}

/**
 * hex_auto_highlight_set_search_info:
 * @search_info: the search info
 *
 * Sets the search info object to be utilized by the `HexAutoHighlight`.
 */
void
hex_auto_highlight_set_search_info (HexAutoHighlight *self, HexSearchInfo *search_info)
{
	g_return_if_fail (HEX_IS_AUTO_HIGHLIGHT (self));
	g_return_if_fail (HEX_IS_SEARCH_INFO (search_info));

	self->search_info = g_object_ref (search_info);

	g_object_notify_by_pspec (G_OBJECT(self), properties[PROP_SEARCH_INFO]);
}

/**
 * hex_auto_highlight_get_search_info:
 *
 * Gets the search info associated with the `HexAutoHighlight`.
 *
 * Returns: (transfer none): the search info
 */
HexSearchInfo *
hex_auto_highlight_get_search_info (HexAutoHighlight *self)
{
	g_return_val_if_fail (HEX_IS_AUTO_HIGHLIGHT (self), NULL);

	return self->search_info;
}

/**
 * hex_auto_highlight_set_document:
 * @document: the document
 *
 * Sets the document to be associated with the `HexAutoHighlight`.
 */
static void
hex_auto_highlight_set_document (HexAutoHighlight *self, HexDocument *document)
{
	g_return_if_fail (HEX_IS_AUTO_HIGHLIGHT (self));
	g_return_if_fail (HEX_IS_DOCUMENT (document));

	if (g_set_object (&self->document, document))
	{
		reset_view_min_and_max (self);

		g_signal_handlers_disconnect_by_data (self->document, self);

		g_signal_connect_object (self->document, "file-loaded", G_CALLBACK(reset_view_min_and_max), self, G_CONNECT_SWAPPED);
		g_signal_connect_object (self->document, "document-changed", G_CALLBACK(reset_view_min_and_max), self, G_CONNECT_SWAPPED);
		g_signal_connect_object (self->document, "file-name-changed", G_CALLBACK(reset_view_min_and_max), self, G_CONNECT_SWAPPED);

		g_object_notify_by_pspec (G_OBJECT(self), properties[PROP_DOCUMENT]);
	}
}

/**
 * hex_auto_highlight_get_document:
 *
 * Gets the document associated with the `HexAutoHighlight`.
 *
 * Returns: (transfer none): the document
 */
HexDocument *
hex_auto_highlight_get_document (HexAutoHighlight *self)
{
	g_return_val_if_fail (HEX_IS_AUTO_HIGHLIGHT (self), NULL);

	return self->document;
}

static void
hex_auto_highlight_set_property (GObject *object,
		guint property_id,
		const GValue *value,
		GParamSpec *pspec)
{
	HexAutoHighlight *self = HEX_AUTO_HIGHLIGHT(object);

	switch (property_id)
	{
		case PROP_DOCUMENT:
			hex_auto_highlight_set_document (self, g_value_get_object (value));
			break;

		case PROP_SEARCH_INFO:
			hex_auto_highlight_set_search_info (self, g_value_get_object (value));
			break;
			
		default:
			G_OBJECT_WARN_INVALID_PROPERTY_ID (object, property_id, pspec);
			break;
	}
}

static void
hex_auto_highlight_get_property (GObject *object,
		guint property_id,
		GValue *value,
		GParamSpec *pspec)
{
	HexAutoHighlight *self = HEX_AUTO_HIGHLIGHT(object);

	switch (property_id)
	{
		case PROP_DOCUMENT:
			g_value_set_object (value, hex_auto_highlight_get_document (self));
			break;

		case PROP_SEARCH_INFO:
			g_value_set_object (value, hex_auto_highlight_get_search_info (self));
			break;

		case PROP_HIGHLIGHTS:
			g_value_set_object (value, hex_auto_highlight_get_highlights (self));
			break;

		default:
			G_OBJECT_WARN_INVALID_PROPERTY_ID (object, property_id, pspec);
			break;
	}
}

static void
hex_auto_highlight_init (HexAutoHighlight *self)
{
	self->highlights = hex_highlight_list_new ();
}

static void
hex_auto_highlight_dispose (GObject *object)
{
	HexAutoHighlight *self = HEX_AUTO_HIGHLIGHT(object);

	if (self->cancellable)
		dex_cancellable_cancel (self->cancellable);
	dex_clear (&self->cancellable);

	g_clear_object (&self->document);
	g_clear_object (&self->highlights); 
	g_clear_object (&self->search_info);

	/* Chain up */
	G_OBJECT_CLASS(hex_auto_highlight_parent_class)->dispose (object);
}

static void
hex_auto_highlight_finalize (GObject *object)
{
	HexAutoHighlight *self = HEX_AUTO_HIGHLIGHT(object);

	/* Chain up */
	G_OBJECT_CLASS(hex_auto_highlight_parent_class)->finalize (object);
}

static void
hex_auto_highlight_class_init (HexAutoHighlightClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS(klass);
	GParamFlags default_flags = G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY;

	object_class->dispose =  hex_auto_highlight_dispose;
	object_class->finalize = hex_auto_highlight_finalize;
	object_class->set_property = hex_auto_highlight_set_property;
	object_class->get_property = hex_auto_highlight_get_property;

	properties[PROP_DOCUMENT] = g_param_spec_object ("document", NULL, NULL,
			HEX_TYPE_DOCUMENT,
			default_flags | G_PARAM_READWRITE);

	properties[PROP_SEARCH_INFO] = g_param_spec_object ("search-info", NULL, NULL,
			HEX_TYPE_SEARCH_INFO,
			default_flags | G_PARAM_READWRITE);

	properties[PROP_HIGHLIGHTS] = g_param_spec_object ("highlights", NULL, NULL,
			HEX_TYPE_HIGHLIGHT_LIST,
			default_flags | G_PARAM_READABLE);

	g_object_class_install_properties (object_class, N_PROPERTIES, properties);

	/* Signals */

	/**
	 * HexAutoHighlight::search-progress-update:
	 * @self: the `HexAutoHighlight` receiving the signal
	 * @progress: percentage of the search progress (between 0.0 and 1.0)
	 *
	 * Emitted to provide an update of the search progress after a refresh is
	 * commenced. This can be used to create a progress bar, for instance.
	 *
	 * Note that if the search completes quickly, this signal will not be
	 * emitted; this is intentional. It is only meant to be emitted to signify
	 * that a search progress is taking a bit longer than a 'split second' or
	 * so.
	 */
	signals[SIG_SEARCH_PROGRESS_UPDATE] = g_signal_new_class_handler (
			"search-progress-update",
			G_TYPE_FROM_CLASS (klass),
			G_SIGNAL_RUN_LAST,
			NULL,
			NULL, NULL, NULL,
			G_TYPE_NONE,
			1,
			G_TYPE_DOUBLE
			);

	/**
	 * HexAutoHighlight::refresh-complete:
	 *
	 * Emitted when a refresh operation is complete.
	 */
	signals[SIG_REFRESH_COMPLETE] = g_signal_new_class_handler (
			"refresh-complete",
			G_TYPE_FROM_CLASS (klass),
			G_SIGNAL_RUN_LAST,
			NULL,
			NULL, NULL, NULL,
			G_TYPE_NONE,
			0);

	/**
	 * HexAutoHighlight::refresh-cancelled:
	 *
	 * Emitted when a refresh operation is cancelled.
	 */
	signals[SIG_REFRESH_CANCELLED] = g_signal_new_class_handler (
			"refresh-cancelled",
			G_TYPE_FROM_CLASS (klass),
			G_SIGNAL_RUN_LAST,
			NULL,
			NULL, NULL, NULL,
			G_TYPE_NONE,
			0);

	/**
	 * HexAutoHighlight::highlights-changed:
	 *
	 * Emitted when the [type@Hex.Highlight]s of the `HexAutoHighlight` have
	 * changed.
	 */
	signals[SIG_HIGHLIGHTS_CHANGED] = g_signal_new_class_handler (
			"highlights-changed",
			G_TYPE_FROM_CLASS (klass),
			G_SIGNAL_RUN_LAST,
			NULL,
			NULL, NULL, NULL,
			G_TYPE_NONE,
			0);
}

/**
 * hex_auto_highlight_new:
 * @document: the document to be associated with the `HexAutoHighlight`
 * @search_info: the search info to be utilized by the `HexAutoHighlight`
 *
 * Create a new `HexAutoHighlight` object.
 *
 * Returns: a new `HexAutoHighlight`.
 */
HexAutoHighlight *
hex_auto_highlight_new (HexDocument *document, HexSearchInfo *search_info)
{
	g_return_val_if_fail (HEX_IS_DOCUMENT (document), NULL);
	g_return_val_if_fail (search_info == NULL || HEX_IS_SEARCH_INFO (search_info), NULL);

	return g_object_new (HEX_TYPE_AUTO_HIGHLIGHT,
			"document", document,
			"search-info", search_info,
			NULL);
}

#if 0
//FIXME- publicize??
GListModel *
_hex_auto_highlight_build_1d_list (GListModel *auto_highlights)
{
	g_autoptr(GListStore) retval = NULL;

	g_assert (g_list_model_get_item_type (auto_highlights) == HEX_TYPE_AUTO_HIGHLIGHT);

	retval = g_list_store_new (HEX_TYPE_HIGHLIGHT);

	for (guint i = 0; i < g_list_model_get_n_items (auto_highlights); ++i)
	{
		g_autoptr(HexAutoHighlight) ahl = g_list_model_get_item (auto_highlights, i);

		for (guint j = 0; j < g_list_model_get_n_items (G_LIST_MODEL(ahl->highlights)); ++j)
		{
			g_autoptr(HexHighlight) hl = g_list_model_get_item (G_LIST_MODEL(ahl->highlights), j);

			g_list_store_append (retval, hl);
		}
	}

	g_list_store_sort (retval, _hex_highlight_compare_func, NULL);

	return (GListModel *) g_steal_pointer (&retval);
}
#endif

/**
 * hex_auto_highlight_get_cancellable:
 *
 * Gets the cancellable to cancel a refresh operation.
 *
 * This will generally only be possible if the operation is actually currently
 * active and therefore able to be cancelled. Otherwise, `NULL` will be
 * returned and it should thus be assumed that there is no refresh to cancel,
 * or it is not possible to do at the present time.
 *
 * Returns: (transfer none): a cancellable, or `NULL`.
 */
DexCancellable *
hex_auto_highlight_get_cancellable (HexAutoHighlight *self)
{
	g_return_val_if_fail (HEX_IS_AUTO_HIGHLIGHT (self), NULL);

	return self->cancellable;
}
