// vim: linebreak breakindent breakindentopt=shift\:4

#pragma once

#include "hex-list.h"
#include "hex-auto-highlight.h"

G_BEGIN_DECLS

#define HEX_TYPE_AUTO_HIGHLIGHT_LIST (hex_auto_highlight_list_get_type ())
G_DECLARE_FINAL_TYPE (HexAutoHighlightList, hex_auto_highlight_list, HEX, AUTO_HIGHLIGHT_LIST, HexList)

HexAutoHighlightList * hex_auto_highlight_list_new (void);

G_END_DECLS
