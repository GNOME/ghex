// vim: linebreak breakindent breakindentopt=shift\:4

#include "hex-text-offsets.h"

#include "hex-text-private.h"

/**
 * HexTextOffsets:
 *
 * `HexTextOffsets` is a widget that displays the offset line numbers of a
 * [type@Hex.Document]. Most frequently it is used side by side with
 * [type@Hex.TextHex] and [type@Hex.TextAscii] within [type@Hex.Widget].
 */

#define DEFAULT_MIN_OFFSET_CPL	8

enum
{
	PROP_0,
	PROP_MIN_OFFSET_CPL,
	N_PROPERTIES
};

static GParamSpec *properties[N_PROPERTIES];

struct _HexTextOffsets
{
	HexText parent_instance;

	int min_offset_cpl;
	int offset_cpl;
};

G_DEFINE_FINAL_TYPE (HexTextOffsets, hex_text_offsets, HEX_TYPE_TEXT)

/**
 * hex_text_offsets_get_min_offset_cpl:
 *
 * Gets the minimum characters per line for the offset display.
 *
 * Returns: the minimum characters per line.
 */
int
hex_text_offsets_get_min_offset_cpl (HexTextOffsets *self)
{
	g_return_val_if_fail (HEX_IS_TEXT_OFFSETS (self), DEFAULT_MIN_OFFSET_CPL);

	return self->min_offset_cpl;
}

/**
 * hex_text_offsets_set_min_offset_cpl:
 * @min_offset_cpl: minimum characters per line
 *
 * Sets the minimum characters per line for the offset display.
 */
void
hex_text_offsets_set_min_offset_cpl (HexTextOffsets *self, int min_offset_cpl)
{
	g_return_if_fail (HEX_IS_TEXT_OFFSETS (self));

	if (self->min_offset_cpl == min_offset_cpl)
		return;

	self->min_offset_cpl = min_offset_cpl;

	g_object_notify_by_pspec (G_OBJECT(self), properties[PROP_MIN_OFFSET_CPL]);
}

static void
hex_text_offsets_set_property (GObject *object,
		guint property_id,
		const GValue *value,
		GParamSpec *pspec)
{
	HexTextOffsets *self = HEX_TEXT_OFFSETS(object);

	switch (property_id)
	{
		case PROP_MIN_OFFSET_CPL:
			hex_text_offsets_set_min_offset_cpl (self, g_value_get_int (value));
			break;

		default:
			G_OBJECT_WARN_INVALID_PROPERTY_ID (object, property_id, pspec);
			break;
	}
}

static void
hex_text_offsets_get_property (GObject *object,
		guint property_id,
		GValue *value,
		GParamSpec *pspec)
{
	HexTextOffsets *self = HEX_TEXT_OFFSETS(object);

	switch (property_id)
	{
		case PROP_MIN_OFFSET_CPL:
			g_value_set_int (value, hex_text_offsets_get_min_offset_cpl (self));
			break;

		default:
			G_OBJECT_WARN_INVALID_PROPERTY_ID (object, property_id, pspec);
			break;
	}
}

static char *
hex_text_offsets_format_line (HexText *ht, int line_num, gint64 line_start_offset, size_t line_len)
{
	HexTextOffsets *self = HEX_TEXT_OFFSETS(ht);
	HexTextRenderData *render_data = hex_text_get_render_data (HEX_TEXT(self));
	int data_cpl = hex_view_get_cpl (HEX_VIEW(ht));
	gint64 offset_line_num = (render_data->top_disp_line + line_num) * data_cpl;
	g_autofree char *offset_fmt = NULL;
	g_autofree char *offset_str = NULL;
	size_t offset_str_len;
	g_autofree char *offset_str_markup = NULL;
	gint64 new_offset_cpl;

	offset_fmt = g_strdup_printf ("%%0%dlX", self->min_offset_cpl);

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-nonliteral"
	offset_str = g_strdup_printf (offset_fmt, offset_line_num);
#pragma GCC diagnostic pop
	offset_str_len = strlen (offset_str);

	offset_str_markup = g_strdup_printf ("<span font=\"%s\">%s</span>", hex_view_get_font (HEX_VIEW(self)), offset_str);

	/* Set the 'real' offset_cpl - because it could be larger than the minimum */

	new_offset_cpl = MAX (self->min_offset_cpl, offset_str_len);

	if (new_offset_cpl != self->offset_cpl)
	{
		self->offset_cpl = new_offset_cpl;
		gtk_widget_queue_resize (GTK_WIDGET(self));
	}

	return g_steal_pointer (&offset_str_markup);
}

static void
hex_text_offsets_measure (GtkWidget *widget, GtkOrientation orientation, int for_size, int *minimum, int *natural, int *minimum_baseline, int *natural_baseline)
{
	HexTextOffsets *self = HEX_TEXT_OFFSETS(widget);
	const int char_width = hex_view_get_char_width (HEX_VIEW(self));
	const int nat = char_width * self->offset_cpl;

	if (minimum)
		*minimum = char_width;
	if (natural)
		*natural = nat;
}

static void
hex_text_offsets_dispose (GObject *object)
{
	HexTextOffsets *self = HEX_TEXT_OFFSETS(object);

	/* Chain up */
	G_OBJECT_CLASS(hex_text_offsets_parent_class)->dispose (object);
}

static void
hex_text_offsets_finalize (GObject *object)
{
	HexTextOffsets *self = HEX_TEXT_OFFSETS(object);

	/* Chain up */
	G_OBJECT_CLASS(hex_text_offsets_parent_class)->finalize (object);
}

static void
hex_text_offsets_class_init (HexTextOffsetsClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS(klass);
	GtkWidgetClass *widget_class = GTK_WIDGET_CLASS(klass);
	GParamFlags default_flags = G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY;

	object_class->dispose = hex_text_offsets_dispose;
	object_class->finalize = hex_text_offsets_finalize;
	object_class->set_property = hex_text_offsets_set_property;
	object_class->get_property = hex_text_offsets_get_property;

	widget_class->measure = hex_text_offsets_measure;

	HEX_TEXT_CLASS(klass)->format_line = hex_text_offsets_format_line;

	/**
	 * HexTextOffsets:min-offset-cpl:
	 *
	 * Minimum number of characters per line that will be displayed in the
	 * offset display.
	 *
	 * If the line number is high enough that it needs to grow, it will, but it
	 * will not drop below this number.
	 */
	properties[PROP_MIN_OFFSET_CPL] = g_param_spec_int ("min-offset-cpl", NULL, NULL,
			0, 100, DEFAULT_MIN_OFFSET_CPL,
			default_flags | G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

	g_object_class_install_properties (object_class, N_PROPERTIES, properties);
}

static void
hex_text_offsets_init (HexTextOffsets *self)
{
	self->offset_cpl = DEFAULT_MIN_OFFSET_CPL;
}

/**
 * hex_text_offsets_new:
 *
 * Creates a new `HexTextOffsets` widget with a blank [type@Hex.Document].
 *
 * Returns: a new `HexTextOffsets`.
 */
GtkWidget *
hex_text_offsets_new (void)
{
	return g_object_new (HEX_TYPE_TEXT_OFFSETS, NULL);
}
