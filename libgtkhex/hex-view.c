// vim: linebreak breakindent breakindentopt=shift\:4

#include "hex-view.h"

#include "hex-private-common.h"
#include "hex-mark-private.h"
#include "hex-highlight-private.h"
#include "util.h"

/**
 * HexView:
 *
 * `HexView` is an abstract class which represents any widget which can view a
 * [type@Hex.Document].
 *
 * It cannot be instantiated on its own, but rather serves as a base class to
 * be derived from, which sets up the basic properties and signals required.
 *
 * Unless you are implementing a custom widget to view a `HexDocument`, you do
 * not need to know much about the underlying implementation. However, since
 * all descendant objects such as [type@Hex.Widget] derive from `HexView`, you
 * will often use `HexView` methods when utilizing such descendant objects.
 */
enum
{
	PROP_0,
	PROP_DOCUMENT,
	PROP_CPL,
	PROP_AUTO_GEOMETRY,
	PROP_FONT,
	PROP_CHAR_WIDTH,
	PROP_CHAR_HEIGHT,
	PROP_BLINK_CURSOR,
	PROP_SELECTION,
	PROP_MARKS,
	PROP_AUTO_HIGHLIGHTS,
	PROP_N_VIS_LINES,
	PROP_INSERT_MODE,

	/* GtkScrollable properties */
	PROP_VADJUSTMENT,
	PROP_HADJUSTMENT,
	PROP_VSCROLL_POLICY,
	PROP_HSCROLL_POLICY,

	N_PROPERTIES
};

static GParamSpec *properties[N_PROPERTIES];

enum
{
	SIG_FOUND_HIGHLIGHT,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

typedef struct
{
	HexDocument *document;
	int cpl;
	gboolean auto_geometry;
	char *font;
	gboolean blink_cursor;
	HexSelection *selection;
	GListModel *marks;
	GListModel *auto_highlights;
	gboolean insert_mode;
	gboolean finding_highlight;
	gboolean vadj_delegated;

	/* GtkScrollable interface */

	GtkAdjustment *vadj;
	GtkScrollablePolicy vscroll_policy;

} HexViewPrivate;

G_DEFINE_ABSTRACT_TYPE_WITH_CODE (HexView, hex_view, GTK_TYPE_WIDGET,
		G_ADD_PRIVATE (HexView)
		G_IMPLEMENT_INTERFACE (GTK_TYPE_SCROLLABLE, NULL))

/* --- */

#define HEX_TYPE_VIEW_SELECTION (hex_view_selection_get_type ())
G_DECLARE_FINAL_TYPE (HexViewSelection, hex_view_selection, HEX, VIEW_SELECTION, HexSelection)

static gint64 _hex_view_clamp_cursor_pos (HexView *self, gint64 cursor_pos) G_GNUC_WARN_UNUSED_RESULT;
static void hex_view_selection_real_set_cursor_pos (HexSelection *self, gint64 cursor_pos);
static void hex_view_selection_real_set_selection_anchor (HexSelection *self, gint64 selection_anchor);

/* --- */

struct _HexViewSelection
{
	HexSelection parent_instance;

	HexView *parent;
};

G_DEFINE_FINAL_TYPE (HexViewSelection, hex_view_selection, HEX_TYPE_SELECTION)

/* --- */

static void
hex_view_selection_dispose (GObject *object)
{
	HexViewSelection *self = HEX_VIEW_SELECTION(object);

	self->parent = NULL;

	/* Chain up */
	G_OBJECT_CLASS(hex_view_selection_parent_class)->dispose (object);
}

static void
hex_view_selection_class_init (HexViewSelectionClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS(klass);

	object_class->dispose = hex_view_selection_dispose;
	HEX_SELECTION_CLASS(klass)->set_cursor_pos = hex_view_selection_real_set_cursor_pos;
	HEX_SELECTION_CLASS(klass)->set_selection_anchor = hex_view_selection_real_set_selection_anchor;
}

static void
hex_view_selection_init (HexViewSelection *self)
{
}

static HexSelection *
hex_view_selection_new (HexView *parent)
{
	HexViewSelection *self;

	g_assert (HEX_IS_VIEW (parent));

	self = g_object_new (HEX_TYPE_VIEW_SELECTION, NULL);

	self->parent = parent;

	return HEX_SELECTION(self);
}

static gint64
_hex_view_clamp_cursor_pos (HexView *self, gint64 cursor_pos)
{
	HexViewPrivate *priv = hex_view_get_instance_private (self);
	HexBuffer *buf = hex_document_get_buffer (priv->document);
	const gint64 payload_size = hex_buffer_get_payload_size (buf);
	const gboolean insert_mode = hex_view_get_insert_mode (self);

	if (cursor_pos < 0)
	{
		cursor_pos = 0;
	}
	/* This logic certainly doesn't need to be this complicated, but for now we
	 * want to be somewhat verbose if the cursor_pos is programmatically set
	 * out of bounds.
	 */
	else if (cursor_pos >= payload_size)
	{
		if (cursor_pos == payload_size && insert_mode)
			;	/* this is fine. */
		else
		{
			cursor_pos = CLAMP (insert_mode ? payload_size : payload_size - 1, 0, INT64_MAX);
		}
	}

	return cursor_pos;
}

static void
hex_view_selection_real_set_cursor_pos (HexSelection *selection, gint64 cursor_pos)
{
	HexViewSelection *self = HEX_VIEW_SELECTION(selection);

	g_assert (HEX_IS_VIEW (self->parent));

	cursor_pos = _hex_view_clamp_cursor_pos (self->parent, cursor_pos);

	HEX_SELECTION_CLASS(hex_view_selection_parent_class)->set_cursor_pos (selection, cursor_pos);
}

static void
hex_view_selection_real_set_selection_anchor (HexSelection *selection, gint64 selection_anchor)
{
	HexViewSelection *self = HEX_VIEW_SELECTION(selection);

	g_assert (HEX_IS_VIEW (self->parent));

	selection_anchor = _hex_view_clamp_cursor_pos (self->parent, selection_anchor);

	HEX_SELECTION_CLASS(hex_view_selection_parent_class)->set_selection_anchor (selection, selection_anchor);
}


/**
 * hex_view_set_document:
 * @document: (nullable) (transfer none): the document, or `NULL`
 *
 * Sets the document to be associated with the view.
 *
 * If @document is `NULL`, a new blank document, owned by the `HexView`, will
 * be created.
 */
void
hex_view_set_document (HexView *self, HexDocument *document)
{
	HexViewPrivate *priv;

	g_return_if_fail (HEX_IS_VIEW (self));
	g_return_if_fail (document == NULL || HEX_IS_DOCUMENT (document));

	priv = hex_view_get_instance_private (self);

	if (document != NULL && document == priv->document)
		return;

	g_clear_object (&priv->document);
	priv->document = document ? g_object_ref (document) : hex_document_new ();

	g_signal_connect_object (priv->document, "document-changed", G_CALLBACK(gtk_widget_queue_draw), self, G_CONNECT_SWAPPED);
	g_signal_connect_object (priv->document, "document-changed", G_CALLBACK(gtk_widget_queue_allocate), self, G_CONNECT_SWAPPED);

	g_signal_connect_object (priv->document, "file-loaded", G_CALLBACK(gtk_widget_queue_draw), self, G_CONNECT_SWAPPED);
	g_signal_connect_object (priv->document, "file-loaded", G_CALLBACK(gtk_widget_queue_allocate), self, G_CONNECT_SWAPPED);

	g_debug ("%s: %s document set to: %p", __func__, G_OBJECT_TYPE_NAME (self), priv->document);
	if (document == NULL)
		g_debug ("\t(NULL originally passed as `document`)");

	g_object_notify_by_pspec (G_OBJECT(self), properties[PROP_DOCUMENT]);
}

/**
 * hex_view_get_document:
 *
 * Gets the document associated with the `HexView`.
 *
 * Returns: (transfer none): the document
 */
HexDocument *
hex_view_get_document (HexView *self)
{
	HexViewPrivate *priv;

	g_return_val_if_fail (HEX_IS_VIEW (self), NULL);

	priv = hex_view_get_instance_private (self);

	return priv->document;
}

/**
 * hex_view_set_cpl:
 * @cpl: characters per line
 *
 * Sets the number of characters per line (`cpl`) for the view.
 *
 * How if at all this property should interact with whether
 * [property@Hex.View:auto-geometry] is set is left to the implementation.
 */
void
hex_view_set_cpl (HexView *self, int cpl)
{
	HexViewPrivate *priv;

	g_return_if_fail (HEX_IS_VIEW (self));

	priv = hex_view_get_instance_private (self);

	priv->cpl = cpl;

	gtk_widget_queue_allocate (GTK_WIDGET(self));

	g_object_notify_by_pspec (G_OBJECT(self), properties[PROP_CPL]);
}

/**
 * hex_view_get_cpl:
 *
 * Gets the number of characters per line (`cpl`).
 *
 * Returns: the number of characters per line.
 */
int
hex_view_get_cpl (HexView *self)
{
	HexViewPrivate *priv;

	g_return_val_if_fail (HEX_IS_VIEW (self), 1);

	priv = hex_view_get_instance_private (self);

	return priv->cpl;
}

/**
 * hex_view_set_auto_geometry:
 * @auto_geometry:
 *
 * Sets whether the view should use auto-geometry; ie, if it should calculate
 * characters per line on its own, typically based upon the widget size.
 *
 * How this property may interact with [property@Hex.View:cpl] is
 * implementation-defined.
 */
void
hex_view_set_auto_geometry (HexView *self, gboolean auto_geometry)
{
	HexViewPrivate *priv;

	g_return_if_fail (HEX_IS_VIEW (self));

	priv = hex_view_get_instance_private (self);

	priv->auto_geometry = auto_geometry;

	g_object_notify_by_pspec (G_OBJECT(self), properties[PROP_AUTO_GEOMETRY]);
}

/**
 * hex_view_get_auto_geometry:
 *
 * Gets whether auto-geometry is set.
 *
 * Returns: `TRUE` if auto-geometry is set; `FALSE` otherwise.
 */
gboolean
hex_view_get_auto_geometry (HexView *self)
{
	HexViewPrivate *priv;

	g_return_val_if_fail (HEX_IS_VIEW (self), TRUE);

	priv = hex_view_get_instance_private (self);

	return priv->auto_geometry;
}

/**
 * hex_view_set_vadjustment:
 * @vadj: (nullable) (transfer none): the vertical adjustment, or `NULL`
 *
 * Sets the vertical adjustment of the `HexView`.
 *
 * If @vadj is `NULL`, a new zeroed-out adjustment, owned by the `HexView`,
 * will be created.
 */
void
hex_view_set_vadjustment (HexView *self, GtkAdjustment *vadj)
{
	HexViewPrivate *priv;

	g_return_if_fail (HEX_IS_VIEW (self));
	g_return_if_fail (vadj == NULL || GTK_IS_ADJUSTMENT (vadj));

	priv = hex_view_get_instance_private (self);

	if (!vadj)
	{
		g_clear_object (&priv->vadj);
		priv->vadj = g_object_ref_sink (gtk_adjustment_new (0.0, 0.0, 0.0, 0.0, 0.0, 0.0));
		priv->vadj_delegated = FALSE;
	}
	else
	{
		if (vadj == priv->vadj)
			return;

		g_clear_object (&priv->vadj);
		priv->vadj_delegated = g_object_is_floating (vadj);
		priv->vadj = g_object_ref_sink (g_steal_pointer (&vadj));
	}

	g_object_notify_by_pspec (G_OBJECT(self), properties[PROP_VADJUSTMENT]);
}

/**
 * hex_view_get_vadjustment:
 *
 * Gets the vertical adjustment connected with the view.
 *
 * Returns: (transfer none): the adjustment
 */
GtkAdjustment *
hex_view_get_vadjustment (HexView *self)
{
	HexViewPrivate *priv;

	g_return_val_if_fail (HEX_IS_VIEW (self), NULL);

	priv = hex_view_get_instance_private (self);

	return priv->vadj;
}

/**
 * hex_view_get_font:
 *
 * Gets the string representation of the font being used by the view.
 *
 * The string is owned by the `HexView` and must not be freed.
 *
 * See [id@hex_view_set_font] for more information as to what this string
 * means.
 *
 * Returns: the font string
 */
const char *
hex_view_get_font (HexView *self)
{
	HexViewPrivate *priv;

	g_return_val_if_fail (HEX_IS_VIEW (self), NULL);

	priv = hex_view_get_instance_private (self);

	return priv->font;
}

/**
 * hex_view_set_font:
 * @font: font description string
 *
 * Sets the font to be used by the `HexView`.
 *
 * The @font string must meet the criteria of a string representation of a font
 * in the standard Pango format. See [func@Pango.FontDescription.from_string]
 * for more details.
 *
 * If a font is passed to this method that does not meet validation by Pango, a
 * runtime warning will be issued and the font will not be set.
 */
void
hex_view_set_font (HexView *self, const char *font)
{
	HexViewPrivate *priv;

	g_return_if_fail (HEX_IS_VIEW (self));
	g_return_if_fail (font != NULL);

	priv = hex_view_get_instance_private (self);

	if (g_strcmp0 (font, priv->font) == 0)
		return;

	if (! util_validate_font_str (font))
	{
		g_warning ("%s: Invalid font string: %s", __func__, font);
		return;
	}

	g_free (priv->font);
	priv->font = g_strdup (font);

	g_object_notify_by_pspec (G_OBJECT(self), properties[PROP_FONT]);
	g_object_notify_by_pspec (G_OBJECT(self), properties[PROP_CHAR_WIDTH]);
	g_object_notify_by_pspec (G_OBJECT(self), properties[PROP_CHAR_HEIGHT]);

	gtk_widget_queue_resize (GTK_WIDGET(self));
}

/**
 * hex_view_set_blink_cursor:
 * @blink: `TRUE` if the cursor should blink; `FALSE` otherwise
 *
 * Sets whether the cursor should blink.
 */
void
hex_view_set_blink_cursor (HexView *self, gboolean blink)
{
	HexViewPrivate *priv = hex_view_get_instance_private (self);

	priv->blink_cursor = blink;

	g_object_notify_by_pspec (G_OBJECT(self), properties[PROP_BLINK_CURSOR]);
}

/**
 * hex_view_get_blink_cursor:
 *
 * Gets whether the cursor should blink.
 *
 * Returns: `TRUE` if the cursor should blink, or `FALSE` otherwise.
 */
gboolean
hex_view_get_blink_cursor (HexView *self)
{
	HexViewPrivate *priv = hex_view_get_instance_private (self);

	return priv->blink_cursor;
}

/**
 * hex_view_set_selection:
 * @selection: the selection, or `NULL` for no selection
 *
 * Sets the `HexSelection` to show the primary selection (ie, cursor position,
 * selected region, etc.) of the `HexView`.
 */
void
hex_view_set_selection (HexView *self, HexSelection *selection)
{
	HexViewPrivate *priv = hex_view_get_instance_private (self);

	g_clear_object (&priv->selection);

	if (selection)
	{
		g_signal_connect_object (hex_selection_get_highlight (selection), "changed", G_CALLBACK(gtk_widget_queue_draw), self, G_CONNECT_SWAPPED);

		priv->selection =  g_object_ref (selection);
	}

	g_object_notify_by_pspec (G_OBJECT(self), properties[PROP_SELECTION]);
}

/**
 * hex_view_get_selection:
 *
 * Gets the selection associated with the view.
 *
 * Returns: (transfer none): the selection
 */
HexSelection *
hex_view_get_selection (HexView *self)
{
	HexViewPrivate *priv = hex_view_get_instance_private (self);

	return priv->selection;
}

/**
 * hex_view_set_marks:
 * @marks: a list model of [type@Hex.Mark], or `NULL` for no marks
 *
 * Sets the marks to be associated with the view.
 */
void
hex_view_set_marks (HexView *self, GListModel *marks)
{
	HexViewPrivate *priv = hex_view_get_instance_private (self);

	g_clear_object (&priv->marks);

	if (marks && g_list_model_get_item_type (marks) == HEX_TYPE_MARK)
	{
		priv->marks =  g_object_ref (marks);
		g_signal_connect_object (priv->marks, "items-changed", G_CALLBACK(gtk_widget_queue_draw), self, G_CONNECT_SWAPPED);
	}

	g_object_notify_by_pspec (G_OBJECT(self), properties[PROP_MARKS]);
}

/**
 * hex_view_get_marks:
 *
 * Gets the marks associated with the view.
 *
 * Returns: (transfer none): a list model of marks
 */
GListModel *
hex_view_get_marks (HexView *self)
{
	HexViewPrivate *priv = hex_view_get_instance_private (self);

	return priv->marks;
}

/**
 * hex_view_set_auto_highlights:
 * @auto_highlights: a list model of type [type@Hex.AutoHighlight]
 *
 * Sets the auto-highlights to be connected with the view.
 */
void
hex_view_set_auto_highlights (HexView *self, GListModel *auto_highlights)
{
	HexViewPrivate *priv;
	
	g_return_if_fail (HEX_IS_VIEW (self));
	g_return_if_fail (G_IS_LIST_MODEL (auto_highlights) && g_list_model_get_item_type (auto_highlights) == HEX_TYPE_AUTO_HIGHLIGHT);

	priv = hex_view_get_instance_private (self);

	g_clear_object (&priv->auto_highlights);

	priv->auto_highlights =  g_object_ref (auto_highlights);

	g_signal_connect_object (priv->auto_highlights, "items-changed", G_CALLBACK(gtk_widget_queue_draw), self, G_CONNECT_SWAPPED);

	g_object_notify_by_pspec (G_OBJECT(self), properties[PROP_AUTO_HIGHLIGHTS]);
}

/**
 * hex_view_get_auto_highlights:
 *
 * Gets the auto-highlights associated with the view.
 *
 * Returns: (transfer none): a list model of highlights
 */
GListModel *
hex_view_get_auto_highlights (HexView *self)
{
	HexViewPrivate *priv = hex_view_get_instance_private (self);

	return priv->auto_highlights;
}

/**
 * hex_view_get_n_vis_lines:
 *
 * Gets the number of currently visible lines in the `HexView`.
 *
 * This is not to be confused with the number of total lines in the entirety of
 * the document.
 *
 * Returns: the number of visible lines
 */
int
hex_view_get_n_vis_lines (HexView *self)
{
	HexViewPrivate *priv;
	int retval;

	g_return_val_if_fail (HEX_IS_VIEW (self), 0);

	priv = hex_view_get_instance_private (self);

	retval = gtk_adjustment_get_page_size (priv->vadj) / HEX_ADJ_PIXEL_MULTIPLIER;

	return retval;
}

/**
 * hex_view_set_insert_mode:
 * @insert_mode: `TRUE` for insert mode; `FALSE` for overwrite mode
 *
 * Sets whether the view should be in insert mode (`TRUE`) or overwrite mode
 * (`FALSE`).
 *
 * Insert mode is meant to work under the general assumption that the document
 * size can change. Overwrite mode is meant to work under the assumption that
 * the document size must remain constant, which is often important when
 * working with hex documents.
 */
void
hex_view_set_insert_mode (HexView *self, gboolean insert_mode)
{
	HexViewPrivate *priv;

	g_return_if_fail (HEX_IS_VIEW (self));

	priv = hex_view_get_instance_private (self);

	priv->insert_mode = insert_mode;

	g_object_notify_by_pspec (G_OBJECT(self), properties[PROP_INSERT_MODE]);
}

/**
 * hex_view_get_insert_mode:
 *
 * Gets whether the view is in insert mode (`TRUE`) or overwrite mode
 * (`FALSE`).
 */
gboolean
hex_view_get_insert_mode (HexView *self)
{
	HexViewPrivate *priv;

	g_return_val_if_fail (HEX_IS_VIEW (self), FALSE);

	priv = hex_view_get_instance_private (self);

	return priv->insert_mode;
}

/* HexAutoHighlight operations */

static void
ahl_refresh_complete_cb (HexView *self, HexAutoHighlight *auto_highlight)
{
	HexViewPrivate *priv = hex_view_get_instance_private (self);
	guint ahl_pos;

	/* Emit an ::items-changed signal to signify that an individual item has
	 * changed *within* the list, to force a redraw. Note that this is somewhat
	 * of an abuse of the GListModel API, since TFM states that the
	 * ::items-changed signal is only emitted when an item is added/removed
	 * from the list. Whoopsie-doodle.
	 *
	 * FIXME/TODO: Do we want our own custom listmodel with its own refresh
	 * signal? Need to decide that before finalizing this API.
	 */
	if (g_list_store_find (G_LIST_STORE(priv->auto_highlights), auto_highlight, &ahl_pos))
	{
		g_list_model_items_changed (priv->auto_highlights, ahl_pos, 0, 0);
	}
}

typedef struct
{
	HexView *view;
	HexAutoHighlight *auto_highlight;
} InsertAhlData;

static void
insert_ahl_data_destroy (InsertAhlData *data)
{
	g_assert (data != NULL);

	g_clear_object (&data->view);
	g_clear_object (&data->auto_highlight);
}

G_DEFINE_AUTOPTR_CLEANUP_FUNC (InsertAhlData, insert_ahl_data_destroy)

static DexFuture *
insert_ahl_fiber (gpointer user_data)
{
	InsertAhlData *data = user_data;
	HexView *self;
	HexAutoHighlight *auto_highlight;
	HexViewPrivate *priv;
	gboolean ret;
	g_autoptr(DexFuture) future = NULL;
	g_autoptr(GError) error = NULL;

	g_assert (data != NULL);

	self = data->view;
	auto_highlight = data->auto_highlight;
	priv = hex_view_get_instance_private (self);

	g_list_store_append (G_LIST_STORE(priv->auto_highlights), auto_highlight);

	g_signal_connect_object (auto_highlight, "refresh-complete", G_CALLBACK(ahl_refresh_complete_cb), self, G_CONNECT_SWAPPED); 

	future = hex_auto_highlight_refresh (auto_highlight);

	ret = dex_await_boolean (g_steal_pointer (&future), &error);

	if (!ret)
	{
		g_debug ("%s: search cancelled", __func__);

		if (error)
			g_debug ("%s: %s", __func__, error->message);

		hex_view_remove_auto_highlight (self, auto_highlight);

		return dex_future_new_for_error (g_steal_pointer (&error));
	}

	g_debug ("%s: search finished", __func__);

	return dex_future_new_true ();
}

// FIXME - I think, writing the docs, this should maybe return a future. Otherwise it can't be cancelled and it's a bit unclear that it's asynchronous but with no control over what happens.
/**
 * hex_view_insert_auto_highlight:
 * @auto_highlight: an auto-highlight
 *
 * Insert an auto-highlight into the document, and refresh it immediately.
 */
void
hex_view_insert_auto_highlight (HexView *self, HexAutoHighlight *auto_highlight)
{
	HexViewPrivate *priv;
	g_autoptr(InsertAhlData) data = NULL;
	g_autoptr(DexFuture) future = NULL;

	g_return_if_fail (HEX_IS_VIEW (self));
	g_return_if_fail (HEX_IS_AUTO_HIGHLIGHT (auto_highlight));

	data = g_new0 (InsertAhlData, 1);
	data->view = g_object_ref (self);
	data->auto_highlight = g_object_ref (auto_highlight);

	future = dex_scheduler_spawn (NULL, 0, insert_ahl_fiber, g_steal_pointer (&data), (GDestroyNotify) insert_ahl_data_destroy);

	dex_future_disown (g_steal_pointer (&future));
}

/**
 * hex_view_remove_auto_highlight:
 * @auto_highlight: the auto-highlight to remove
 *
 * Removes an auto-highlight from the view.
 *
 * Returns: `TRUE` if the auto-highlight was found and removed; `FALSE` if the
 *   auto-highlight was not found (and therefore not removed).
 */
gboolean
hex_view_remove_auto_highlight (HexView *self, HexAutoHighlight *auto_highlight)
{
	guint pos;
	HexViewPrivate *priv;

	g_return_val_if_fail (HEX_IS_VIEW (self), FALSE);
	g_return_val_if_fail (HEX_IS_AUTO_HIGHLIGHT (auto_highlight), FALSE);

	priv = hex_view_get_instance_private (self);

	if (! g_list_store_find (G_LIST_STORE(priv->auto_highlights), auto_highlight, &pos))
		return FALSE;

	g_list_store_remove (G_LIST_STORE(priv->auto_highlights), pos);

	return TRUE;
}

/**
 * hex_view_clear_auto_highlights:
 *
 * Removes all auto-highlights from the view.
 */
void
hex_view_clear_auto_highlights (HexView *self)
{
	HexViewPrivate *priv;

	g_return_if_fail (HEX_IS_VIEW (self));

	priv = hex_view_get_instance_private (self);

	g_list_store_remove_all (G_LIST_STORE(priv->auto_highlights));
}

static void
get_char_metrics (HexView *self, int *width_retval, int *height_retval)
{
	HexViewPrivate *priv;
	/* No autoptr available :( */
	PangoContext *context;
	PangoFont *pango_font;
	PangoFontMetrics *metrics;
	PangoFontDescription *font_desc;
	int default_width = 0, width = 0;
	int default_height = 0, height = 0;

	g_assert (HEX_IS_VIEW (self));

	priv = hex_view_get_instance_private (self);

	context = gtk_widget_create_pango_context (GTK_WIDGET(self));

	/* Get default */

	metrics = pango_context_get_metrics (context, NULL, NULL);

	default_width = MAX (pango_font_metrics_get_approximate_digit_width (metrics),
			pango_font_metrics_get_approximate_char_width (metrics));
	default_width = PANGO_PIXELS (default_width);

	default_height = pango_font_metrics_get_height (metrics);
	default_height = PANGO_PIXELS (default_height);

	g_clear_pointer (&metrics, pango_font_metrics_unref);

	/* Get custom */

	font_desc = pango_font_description_from_string (priv->font);
	pango_font = pango_context_load_font (context, font_desc);

	if (pango_font)
	{
		metrics = pango_font_get_metrics (pango_font, NULL);

		width = MAX (pango_font_metrics_get_approximate_digit_width (metrics), pango_font_metrics_get_approximate_char_width (metrics));
		width = PANGO_PIXELS (width);

		height = pango_font_metrics_get_height (metrics);
		height = PANGO_PIXELS (height);
	}

	/* A height or width of 0 means either the font is invalid or no size info
	 * was provided, so grab the context's default width info instead.
	 */
	if (width_retval)
		*width_retval = width > 0 ? width : default_width;

	if (height_retval)
		*height_retval = height > 0 ? height : default_height;
	
	g_object_unref (context);
	g_object_unref (pango_font);
	pango_font_description_free (font_desc);
	pango_font_metrics_unref (metrics);
}

/**
 * hex_view_get_char_width:
 *
 * Gets the width in pixels of an individual character with the `HexView`.
 *
 * Since only monospace fonts are supported, this size should remain reasonably
 * accurate for all characters within a font. However, it should mostly just be
 * used for size estimation purposes and should not be assumed to be
 * infallible.
 *
 * Returns: the character width
 */
int
hex_view_get_char_width (HexView *self)
{
	int retval;

	g_return_val_if_fail (HEX_IS_VIEW (self), 10);

	get_char_metrics (self, &retval, NULL);

	return retval;
}

/**
 * hex_view_get_char_height:
 *
 * Gets the height in pixels of an individual character with the `HexView`.
 *
 * Since only monospace fonts are supported, this size should remain reasonably
 * accurate for all characters within a font. However, it should mostly just be
 * used for size estimation purposes and should not be assumed to be
 * infallible.
 *
 * Returns: the character height
 */
int
hex_view_get_char_height (HexView *self)
{
	int retval;

	g_return_val_if_fail (HEX_IS_VIEW (self), 10);

	get_char_metrics (self, NULL, &retval);

	return retval;
}

static int
calc_n_vis_lines (HexView *self)
{
	int char_height = 0;
	int pane_height = 0;

	g_assert (HEX_IS_VIEW (self));

	char_height = hex_view_get_char_height (self);
	pane_height = gtk_widget_get_height (GTK_WIDGET(self));

	if (pane_height && char_height)
		return pane_height / char_height;

	return 0;
}

static void
recalc_adjustment (HexView *self)
{
	HexViewPrivate *priv = hex_view_get_instance_private (self);
	HexBuffer *buf = hex_document_get_buffer (priv->document);
	const gint64 payload = hex_buffer_get_payload_size (buf);
	int num_total_lines;
	int num_disp_lines;
	double upper;

	if (! (payload && priv->cpl))
		return;

	num_disp_lines = calc_n_vis_lines (self);
	num_total_lines = payload / priv->cpl;

	upper = MAX (payload / priv->cpl * HEX_ADJ_PIXEL_MULTIPLIER,
			(num_total_lines + num_disp_lines / 2) * HEX_ADJ_PIXEL_MULTIPLIER
			);

	gtk_adjustment_set_lower (priv->vadj, 0.0);
	gtk_adjustment_set_upper (priv->vadj, upper);
	gtk_adjustment_set_step_increment (priv->vadj, 1.0 * HEX_ADJ_PIXEL_MULTIPLIER);
	gtk_adjustment_set_page_increment (priv->vadj, (num_disp_lines - 1) * HEX_ADJ_PIXEL_MULTIPLIER);
	gtk_adjustment_set_page_size (priv->vadj, num_disp_lines * HEX_ADJ_PIXEL_MULTIPLIER);
}

static void
hex_view_size_allocate (GtkWidget *widget, int width, int height, int baseline)
{
	HexView *self = HEX_VIEW(widget);
	HexViewPrivate *priv = hex_view_get_instance_private (self);

	if (!priv->vadj_delegated)
		recalc_adjustment (self);

	GTK_WIDGET_CLASS(hex_view_parent_class)->size_allocate (widget, width, height, baseline);
}

static void
hex_view_set_property (GObject *object,
		guint property_id,
		const GValue *value,
		GParamSpec *pspec)
{
	HexView *self = HEX_VIEW(object);
	HexViewPrivate *priv = hex_view_get_instance_private (self);

	switch (property_id)
	{
		case PROP_DOCUMENT:
			hex_view_set_document (self, g_value_get_object (value));
			break;

		case PROP_CPL:
			hex_view_set_cpl (self, g_value_get_int (value));
			break;
			
		case PROP_AUTO_GEOMETRY:
			hex_view_set_auto_geometry (self, g_value_get_boolean (value));
			break;

		case PROP_FONT:
			hex_view_set_font (self, g_value_get_string (value));
			break;

		case PROP_BLINK_CURSOR:
			hex_view_set_blink_cursor (self, g_value_get_boolean (value));
			break;

		case PROP_SELECTION:
			hex_view_set_selection (self, g_value_get_object (value));
			break;

		case PROP_MARKS:
			hex_view_set_marks (self, g_value_get_object (value));
			break;

		case PROP_AUTO_HIGHLIGHTS:
			hex_view_set_auto_highlights (self, g_value_get_object (value));
			break;

		case PROP_INSERT_MODE:
			hex_view_set_insert_mode (self, g_value_get_boolean (value));
			break;

		/* GtkScrollable */

		case PROP_VADJUSTMENT:
			hex_view_set_vadjustment (self, g_value_get_object (value));
			break;

		case PROP_HADJUSTMENT:
			break;

		case PROP_VSCROLL_POLICY:
			priv->vscroll_policy = g_value_get_enum (value);
			break;

		case PROP_HSCROLL_POLICY:
			break;

		default:
			G_OBJECT_WARN_INVALID_PROPERTY_ID (object, property_id, pspec);
			break;
	}
}

static void
hex_view_get_property (GObject *object,
		guint property_id,
		GValue *value,
		GParamSpec *pspec)
{
	HexView *self = HEX_VIEW(object);
	HexViewPrivate *priv = hex_view_get_instance_private (self);

	switch (property_id)
	{
		case PROP_DOCUMENT:
			g_value_set_object (value, hex_view_get_document (self));
			break;

		case PROP_CPL:
			g_value_set_int (value, hex_view_get_cpl (self));
			break;
			
		case PROP_AUTO_GEOMETRY:
			g_value_set_boolean (value, hex_view_get_auto_geometry (self));
			break;

		case PROP_FONT:
			g_value_set_string (value, hex_view_get_font (self));
			break;

		case PROP_CHAR_WIDTH:
			g_value_set_int (value, hex_view_get_char_width (self));
			break;

		case PROP_CHAR_HEIGHT:
			g_value_set_int (value, hex_view_get_char_height (self));
			break;

		case PROP_BLINK_CURSOR:
			g_value_set_boolean (value, hex_view_get_blink_cursor (self));
			break;

		case PROP_SELECTION:
			g_value_set_object (value, hex_view_get_selection (self));
			break;

		case PROP_MARKS:
			g_value_set_object (value, hex_view_get_marks (self));
			break;

		case PROP_AUTO_HIGHLIGHTS:
			g_value_set_object (value, hex_view_get_auto_highlights (self));
			break;

		case PROP_INSERT_MODE:
			g_value_set_boolean (value, hex_view_get_insert_mode (self));
			break;

		case PROP_N_VIS_LINES:
			g_value_set_int (value, hex_view_get_n_vis_lines (self));
			break;

		/* GtkScrollable */

		case PROP_VADJUSTMENT:
			g_value_set_object (value, priv->vadj);
			break;

		case PROP_HADJUSTMENT:
			g_value_set_object (value, NULL);
			break;

		case PROP_VSCROLL_POLICY:
			g_value_set_enum (value, priv->vscroll_policy);
			break;

		case PROP_HSCROLL_POLICY:
			g_value_set_enum (value, 0);
			break;

		default:
			G_OBJECT_WARN_INVALID_PROPERTY_ID (object, property_id, pspec);
			break;
	}
}

static void
hex_view_dispose (GObject *object)
{
	HexView *self = HEX_VIEW(object);
	HexViewPrivate *priv = hex_view_get_instance_private (self);

	g_clear_object (&priv->document);

	g_clear_object (&priv->selection);

	if (priv->marks)
	{
		for (guint i = 0; i < g_list_model_get_n_items (priv->marks); ++i)
		{
			HexMark *mark = g_list_model_get_item (priv->marks, i);

			g_signal_handlers_disconnect_by_data (mark, self);

			g_object_unref (mark);
		}

		g_clear_object (&priv->marks);
	}

	g_clear_object (&priv->auto_highlights);

	/* Chain up */
	G_OBJECT_CLASS(hex_view_parent_class)->dispose (object);
}

static void
hex_view_finalize (GObject *object)
{
	/* Chain up */
	G_OBJECT_CLASS(hex_view_parent_class)->finalize (object);
}

static void
hex_view_class_init (HexViewClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS(klass);
	GtkWidgetClass *widget_class = GTK_WIDGET_CLASS(klass);
	gpointer scrollable_iface = g_type_default_interface_peek (GTK_TYPE_SCROLLABLE);
	GParamFlags default_flags = G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY;

	object_class->dispose = hex_view_dispose;
	object_class->finalize = hex_view_finalize;
	object_class->set_property = hex_view_set_property;
	object_class->get_property = hex_view_get_property;

	widget_class->size_allocate = hex_view_size_allocate;

	/**
	 * HexView:document:
	 *
	 * The document associated with the view.
	 */
	properties[PROP_DOCUMENT] = g_param_spec_object ("document", NULL, NULL,
			HEX_TYPE_DOCUMENT,
			default_flags | G_PARAM_READWRITE);

	/**
	 * HexView:cpl:
	 *
	 * Characters per line (`cpl`) for the view.
	 */
	properties[PROP_CPL] = g_param_spec_int ("cpl", NULL, NULL,
			1, 10000, 1,
			default_flags | G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

	/**
	 * HexView:auto-geometry:
	 *
	 * Whether the view should use auto-geometry; ie, if it should calculate
	 * characters per line on its own.
	 */
	properties[PROP_AUTO_GEOMETRY] = g_param_spec_boolean ("auto-geometry", NULL, NULL,
			TRUE,
			default_flags | G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

	/**
	 * HexView:font:
	 *
	 * String representation of the font of the view.
	 */
	properties[PROP_FONT] = g_param_spec_string ("font", NULL, NULL,
			"monospace 10",
			default_flags | G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

	/**
	 * HexView:char-width:
	 *
	 * Character width, in pixels.
	 */
	properties[PROP_CHAR_WIDTH] = g_param_spec_int ("char-width", NULL, NULL,
			0, 1000, 10,
			default_flags | G_PARAM_READABLE);

	/**
	 * HexView:char-height:
	 *
	 * Character height, in pixels.
	 */
	properties[PROP_CHAR_HEIGHT] = g_param_spec_int ("char-height", NULL, NULL,
			0, 1000, 10,
			default_flags | G_PARAM_READABLE);

	/**
	 * HexView:blink-cursor:
	 *
	 * Whether the cursor should blink.
	 */
	properties[PROP_BLINK_CURSOR] = g_param_spec_boolean ("blink-cursor", NULL, NULL,
			FALSE,
			default_flags | G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

	/**
	 * HexView:selection:
	 *
	 * Primary selection of the view.
	 */
	properties[PROP_SELECTION] = g_param_spec_object ("selection", NULL, NULL,
			HEX_TYPE_SELECTION,
			default_flags | G_PARAM_READWRITE);

	/**
	 * HexView:marks:
	 *
	 * A list model of type [type@Hex.Mark] of the marks of the view.
	 */
	properties[PROP_MARKS] = g_param_spec_object ("marks", NULL, NULL,
			G_TYPE_LIST_MODEL,
			default_flags | G_PARAM_READWRITE);

	/**
	 * HexView:auto-highlights:
	 *
	 * A list model of type [type@Hex.AutoHighlight] of the auto-highlights in
	 * the view.
	 */
	properties[PROP_AUTO_HIGHLIGHTS] = g_param_spec_object ("auto-highlights", NULL, NULL,
			G_TYPE_LIST_MODEL,
			default_flags | G_PARAM_READWRITE);

	/**
	 * HexView:n-vis-lines:
	 *
	 * The number of visible lines in the view.
	 */
	properties[PROP_N_VIS_LINES] = g_param_spec_int ("n-vis-lines", NULL, NULL,
			0, INT_MAX, 0,
			default_flags | G_PARAM_READABLE);

	/**
	 * HexView:insert-mode:
	 *
	 * Whether the view is in insert mode (`TRUE`) or overwrite mode (`FALSE`).
	 */
	properties[PROP_INSERT_MODE] = g_param_spec_boolean ("insert-mode", NULL, NULL,
			FALSE,
			default_flags | G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

	/* GtkScrollableInterface */

	properties[PROP_VADJUSTMENT] = g_param_spec_override ("vadjustment", g_object_interface_find_property (scrollable_iface, "vadjustment"));

	properties[PROP_HADJUSTMENT] = g_param_spec_override ("hadjustment", g_object_interface_find_property (scrollable_iface, "hadjustment"));

	properties[PROP_VSCROLL_POLICY] = g_param_spec_override ("vscroll-policy", g_object_interface_find_property (scrollable_iface, "vscroll-policy"));

	properties[PROP_HSCROLL_POLICY] = g_param_spec_override ("hscroll-policy", g_object_interface_find_property (scrollable_iface, "hscroll-policy"));

	g_object_class_install_properties (object_class, N_PROPERTIES, properties);

	signals[SIG_FOUND_HIGHLIGHT] = g_signal_new_class_handler ("found-highlight",
			G_TYPE_FROM_CLASS (klass),
			G_SIGNAL_RUN_LAST,
			NULL,
			NULL, NULL, NULL,
			G_TYPE_NONE,
			2,
			HEX_TYPE_HIGHLIGHT,
			G_TYPE_UINT
			);
}

static void
hex_view_init (HexView *self)
{
	/* Set up dummy objects */

	hex_view_set_vadjustment (self, NULL);

	hex_view_set_document (self, NULL);

	/* Set up a dummy selection - this property will almost certainly be subsequently bound to its parent's */
	{
		g_autoptr(HexSelection) selection = hex_view_selection_new (self);

		hex_view_set_selection (self, selection);
	}

	/* Set up a dummy marks model - this property will almost certainly be subsequently bound to its parent's */
	{
		g_autoptr(GListStore) store = g_list_store_new (HEX_TYPE_MARK);
		hex_view_set_marks (self, G_LIST_MODEL(store));
	}

	{
		g_autoptr(GListStore) store = g_list_store_new (HEX_TYPE_AUTO_HIGHLIGHT);
		hex_view_set_auto_highlights (self, G_LIST_MODEL(store));
	}
}

/* <Marks> */

static void
custom_color_notify_cb (HexView *self, GParamSpec *pspec, HexMark *mark)
{
	HexViewPrivate *priv;

	g_assert (HEX_IS_VIEW (self));
	g_assert (HEX_IS_MARK (mark));

	priv = hex_view_get_instance_private (self);

	// FIXME - same 'API abuse' comment applies here as with auto_highlights.

	g_list_model_items_changed (priv->marks, 0, 0, 0);
}

void
hex_view_add_mark (HexView *self, HexMark *mark)
{
	HexViewPrivate *priv;
	GListModel *marks;

	g_return_if_fail (HEX_IS_VIEW (self));
	g_return_if_fail (HEX_IS_MARK (mark));

	priv = hex_view_get_instance_private (self);

	g_signal_connect_object (mark, "notify::custom-color", G_CALLBACK(custom_color_notify_cb), self, G_CONNECT_SWAPPED);

	g_list_store_append (G_LIST_STORE(priv->marks), mark);
}

/**
 * hex_view_delete_mark:
 * @mark: The [class@Hex.Mark] to delete
 *
 * Delete a mark from the internal list held by the `HexView`.
 */
void
hex_view_delete_mark (HexView *self, HexMark *mark)
{
	HexViewPrivate *priv;
	guint pos;

	g_return_if_fail (HEX_IS_VIEW (self));
	g_return_if_fail (HEX_IS_MARK (mark));

	priv = hex_view_get_instance_private (self);

	if (! g_list_store_find (G_LIST_STORE(priv->marks), mark, &pos))
		return;

	g_signal_handlers_disconnect_by_data (mark, self);

	g_list_store_remove (G_LIST_STORE(priv->marks), pos);
}

/**
 * hex_view_goto_mark:
 * @mark: The mark to jump to
 *
 * Jump the cursor to the mark in question.
 */
void
hex_view_goto_mark (HexView *self, HexMark *mark)
{
	HexViewPrivate *priv;

	g_return_if_fail (HEX_IS_VIEW (self));
	g_return_if_fail (HEX_IS_MARK (mark));
	
	priv = hex_view_get_instance_private (self);

	hex_selection_collapse (priv->selection, mark->highlight->start_offset);
}

/* </Marks> */

/* transfer none, index (out) & can-null */
static HexHighlight *
hex_view_find_next_highlight_sync (HexView *self, HexHighlightList *highlights, guint *index)
{
	HexViewPrivate *priv;
	HexBuffer *buf;
	gint64 cursor_pos;
	gint64 payload_size;
	g_autofree HexHighlight **hl_arr = NULL;
	guint n_highlights;

	g_return_val_if_fail (HEX_IS_VIEW (self), NULL);
	g_return_val_if_fail (HEX_IS_HIGHLIGHT_LIST (highlights), NULL);

	priv = hex_view_get_instance_private (self);

	buf = hex_document_get_buffer (priv->document);
	payload_size = hex_buffer_get_payload_size (buf);
	cursor_pos = hex_selection_get_cursor_pos (priv->selection);

	hl_arr = hex_highlight_list_get_highlights_for_range (highlights, 0, payload_size-1, &n_highlights);

	if (!hl_arr)
		return NULL;

	for (guint i = 0; i < n_highlights; ++i)
	{
		HexHighlight *hl = hl_arr[i];

		if (hl->start_offset > cursor_pos)
		{
			g_signal_emit (self, signals[SIG_FOUND_HIGHLIGHT], 0, hl, i);

			if (index)
				*index = i;

			return hl;
		}
	}

	return NULL;
}

/* transfer none, index (out) & can-null */
static HexHighlight *
hex_view_find_prev_highlight_sync (HexView *self, HexHighlightList *highlights, guint *index)
{
	HexViewPrivate *priv;
	gint64 cursor_pos;
	g_autofree HexHighlight **hl_arr = NULL;
	guint n_highlights;

	g_return_val_if_fail (HEX_IS_VIEW (self), NULL);
	g_return_val_if_fail (HEX_IS_HIGHLIGHT_LIST (highlights), NULL);

	priv = hex_view_get_instance_private (self);

	cursor_pos = hex_selection_get_cursor_pos (priv->selection);

	/* Since we're finding backwards, we don't need any of the highlights after the cursor_pos. */
	hl_arr = hex_highlight_list_get_highlights_for_range (highlights, 0, cursor_pos, &n_highlights);

	if (!hl_arr)
		return NULL;

	/* n_highlights is a guint which will wraparound, so it makes the test overly
	 * convoluted. Just assert that there are no more than INT_MAX items, which
	 * would be a nutso amount of items to have in a highlight list anyway.
	 */
	g_return_val_if_fail (n_highlights <= INT_MAX, NULL);

	for (int i = (int) n_highlights - 1; i >= 0; --i)
	{
		HexHighlight *hl = hl_arr[i];

		if (hl->start_offset < cursor_pos)
		{
			g_signal_emit (self, signals[SIG_FOUND_HIGHLIGHT], 0, hl, i);

			if (index)
				*index = i;

			return hl;
		}
	}

	return NULL;
}

typedef HexHighlight * (*HexViewFindHighlightSyncFunc) (HexView *self, HexHighlightList *highlights, guint *index);

typedef struct
{
	HexView *view;
	HexHighlightList *highlights;
} FindHighlightData;

static void
find_highlight_data_clear (FindHighlightData *data)
{
	g_assert (data != NULL);

	g_clear_object (&data->view);
	g_clear_object (&data->highlights);
}

static FindHighlightData *
find_highlight_data_ref (FindHighlightData *data)
{
	return g_atomic_rc_box_acquire (data);
}

static void
find_highlight_data_unref (FindHighlightData *data)
{
	g_atomic_rc_box_release_full (data, (GDestroyNotify) find_highlight_data_clear);
}

G_DEFINE_AUTOPTR_CLEANUP_FUNC (FindHighlightData, find_highlight_data_unref)

static DexFuture *
generic_highlight_thread_func (FindHighlightData *data, HexViewFindHighlightSyncFunc sync_func)
{
	HexHighlight *highlight_ret;
	guint index_ret;

	g_assert (data != NULL);
	g_assert (sync_func != NULL);

	highlight_ret = sync_func (data->view, data->highlights, &index_ret);

	if (highlight_ret)
		return dex_future_new_for_uint (index_ret);

	return dex_future_new_reject (G_IO_ERROR, G_IO_ERROR_NOT_FOUND, "No next highlight found");
}

static DexFuture *
find_next_highlight_thread_func (gpointer user_data)
{
	FindHighlightData *data = user_data;

	return generic_highlight_thread_func (data, hex_view_find_next_highlight_sync);
}

static DexFuture *
find_prev_highlight_thread_func (gpointer user_data)
{
	FindHighlightData *data = user_data;

	return generic_highlight_thread_func (data, hex_view_find_prev_highlight_sync);
}

static DexFuture *
find_highlight_finally (DexFuture *future, gpointer user_data)
{
	HexView *self = user_data;
	HexViewPrivate *priv;
	const GValue *idx_gval;
	g_autoptr(GError) error = NULL;

	g_assert (HEX_IS_VIEW (self));

	priv = hex_view_get_instance_private (self);

	priv->finding_highlight = FALSE;

	idx_gval = dex_future_get_value (future, &error);
	if (!idx_gval)
		return dex_future_new_for_error (g_steal_pointer (&error));

	return dex_future_new_for_uint (g_value_get_uint (idx_gval));
}

/* transfer full */
static DexFuture *
generic_find_highlight_future (HexView *self, HexHighlightList *highlights, gboolean prev)
{
	HexViewPrivate *priv;
	g_autoptr(DexFuture) future = NULL;
	g_autoptr(FindHighlightData) data = NULL;
	DexThreadFunc thread_func = prev ? find_prev_highlight_thread_func : find_next_highlight_thread_func;

	dex_return_error_if_fail (HEX_IS_VIEW (self));
	dex_return_error_if_fail (HEX_IS_HIGHLIGHT_LIST (highlights));

	priv = hex_view_get_instance_private (self);

	if (priv->finding_highlight)
		return dex_future_new_reject (G_IO_ERROR, G_IO_ERROR_PENDING, "Operation pending");

	priv->finding_highlight = TRUE;

	data = g_atomic_rc_box_new0 (FindHighlightData);
	data->view = g_object_ref (self);
	data->highlights = g_object_ref (highlights);

	future = dex_thread_spawn ("[find-next-highlight-worker]", thread_func, find_highlight_data_ref (data), (GDestroyNotify) find_highlight_data_unref);

	future = dex_future_finally (future, find_highlight_finally, g_object_ref (self), g_object_unref);

	return g_steal_pointer (&future);
}

/**
 * hex_view_find_next_highlight:
 * @highlights: the highlight list to search
 *
 * Find the next highlight from the cursor position. This is performed
 * asynchronously because depending on the size of the file and how far away
 * the next match is, the next highlight could take some time to locate.
 *
 * Returns: (transfer full): a future which will resolve to a `guint`
 *   representing the index of the next highlight found within the list, or an
 *   error.
 */
DexFuture *
hex_view_find_next_highlight (HexView *self, HexHighlightList *highlights)
{
	return generic_find_highlight_future (self, highlights, FALSE);
}

/**
 * hex_view_find_prev_highlight:
 * @highlights: the highlight list to search
 *
 * Find the previous highlight from the cursor position. This is performed
 * asynchronously because depending on the size of the file and how far away
 * the next match is, the previous highlight could take some time to locate.
 *
 * Returns: (transfer full): a future which will resolve to a `guint`
 *   representing the index of the previous highlight found within the list, or
 *   an error.
 */
DexFuture *
hex_view_find_prev_highlight (HexView *self, HexHighlightList *highlights)
{
	return generic_find_highlight_future (self, highlights, TRUE);
}
