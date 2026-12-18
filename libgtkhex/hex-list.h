// vim: linebreak breakindent breakindentopt=shift\:4

#pragma once

#include <gio/gio.h>

G_BEGIN_DECLS

#define HEX_TYPE_LIST (hex_list_get_type ())
G_DECLARE_DERIVABLE_TYPE (HexList, hex_list, HEX, LIST, GObject)

struct _HexListClass
{
	GObjectClass parent_class;

	gpointer padding[12];
};

void hex_list_append (HexList *self, gpointer item);
gboolean hex_list_remove (HexList *self, gpointer item);
void hex_list_remove_all (HexList *self);
void hex_list_emit_changed (HexList *self);
gboolean hex_list_find (HexList *self, gpointer item, guint *pos);

G_END_DECLS
