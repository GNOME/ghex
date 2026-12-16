// vim: linebreak breakindent breakindentopt=shift\:4

#pragma once

#include "hex-list.h"
#include "hex-mark.h"

G_BEGIN_DECLS

#define HEX_TYPE_MARK_LIST (hex_mark_list_get_type ())
G_DECLARE_FINAL_TYPE (HexMarkList, hex_mark_list, HEX, MARK_LIST, HexList)

HexMarkList * hex_mark_list_new (void);

G_END_DECLS
