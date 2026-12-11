// vim: linebreak breakindent breakindentopt=shift\:4

#pragma once

#include "hex-auto-highlight.h"

G_BEGIN_DECLS

#define HEX_TYPE_AUTO_HIGHLIGHT_LIST (hex_auto_highlight_list_get_type ())
G_DECLARE_FINAL_TYPE (HexAutoHighlightList, hex_auto_highlight_list, HEX, AUTO_HIGHLIGHT_LIST, GObject)

HexAutoHighlightList * hex_auto_highlight_list_new (void);
void hex_auto_highlight_list_append (HexAutoHighlightList *self, HexAutoHighlight *ahl);
void hex_auto_highlight_list_remove (HexAutoHighlightList *self, HexAutoHighlight *ahl);
void hex_auto_highlight_list_remove_all (HexAutoHighlightList *self);

G_END_DECLS
