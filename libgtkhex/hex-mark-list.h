// vim: linebreak breakindent breakindentopt=shift\:4

#pragma once

#include "hex-mark.h"

G_BEGIN_DECLS

#define HEX_TYPE_MARK_LIST (hex_mark_list_get_type ())
G_DECLARE_FINAL_TYPE (HexMarkList, hex_mark_list, HEX, MARK_LIST, GObject)

HexMarkList * hex_mark_list_new (void);
void hex_mark_list_append (HexMarkList *self, HexMark *mark);
void hex_mark_list_remove (HexMarkList *self, HexMark *mark);

G_END_DECLS
