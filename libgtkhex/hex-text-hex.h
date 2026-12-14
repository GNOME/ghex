// vim: linebreak breakindent breakindentopt=shift\:4

#pragma once

#include "hex-text-editable.h"
#include "hex-common.h"

G_BEGIN_DECLS

#define HEX_TYPE_TEXT_HEX (hex_text_hex_get_type ())
G_DECLARE_FINAL_TYPE (HexTextHex, hex_text_hex, HEX, TEXT_HEX, HexTextEditable)

GtkWidget * hex_text_hex_new (void);
void hex_text_hex_set_group_type (HexTextHex *self, HexGroupType group_type);
HexGroupType hex_text_hex_get_group_type (HexTextHex *self);
void hex_text_hex_set_fade_zeroes (HexTextHex *self, gboolean fade_zeroes);
gboolean hex_text_hex_get_fade_zeroes (HexTextHex *self);

G_END_DECLS
