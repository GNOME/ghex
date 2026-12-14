// vim: linebreak breakindent breakindentopt=shift\:4

#pragma once

#include "hex-view.h"

G_BEGIN_DECLS

#define HEX_TYPE_TEXT (hex_text_get_type ())
G_DECLARE_DERIVABLE_TYPE (HexText, hex_text, HEX, TEXT, HexView)

struct _HexTextClass
{
	GtkWidgetClass parent_class;

	char *	(*format_line)	(HexText *self, int disp_line_num, gint64 line_start_offset, size_t line_len);

	void	(*render_line)	(HexText *self, GtkSnapshot *snapshot, int disp_line_num, PangoLayout *layout);

	void	(*pressed)		(HexText *self, GdkModifierType state, PangoLayout *layout, int click_line, int rel_x, int rel_y);

	void	(*released)		(HexText *self, PangoLayout *layout, int click_line, int rel_x, int rel_y);

	void	(*dragged)		(HexText *self, PangoLayout *layout, int click_line, int rel_x, int rel_y, GtkScrollType scroll);

	void	(*right_click)	(HexText *self, PangoLayout *layout, int click_line, int rel_x, int rel_y, int abs_x, int abs_y);

	gpointer padding[12];
};

void hex_text_set_cursor_visible (HexText *self, gboolean visible);
gboolean hex_text_get_cursor_visible (HexText *self);
gboolean hex_text_offset_is_visible (HexText *self, gint64 offset, int *disp_line_num);
gboolean hex_text_highlight_is_visible (HexText *self, HexHighlight *highlight, int disp_line_num, int *disp_line_offset_start, int *disp_line_offset_end);

/* Vfunc wrapper functions */
char * hex_text_format_line (HexText *self, int disp_line_num, gint64 line_start_offset, size_t line_len);
void hex_text_render_line (HexText *self, GtkSnapshot *snapshot, int disp_line_num, PangoLayout *layout);
void hex_text_pressed (HexText *self, GdkModifierType state, PangoLayout *layout, int click_line, int rel_x, int rel_y);
void hex_text_released (HexText *self, PangoLayout *layout, int click_line, int rel_x, int rel_y);
void hex_text_dragged (HexText *self, PangoLayout *layout, int click_line, int rel_x, int rel_y, GtkScrollType scroll);
void hex_text_right_click (HexText *self, PangoLayout *layout, int click_line, int rel_x, int rel_y, int abs_x, int abs_y);

G_END_DECLS
