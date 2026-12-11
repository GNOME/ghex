// vim: linebreak breakindent breakindentopt=shift\:4

#include "hex-auto-highlight-list.h"

/**
 * HexAutoHighlightList:
 *
 * A [type@Gio.ListModel] implementation to store a list of
 * [type@Hex.AutoHighlight] objects.
 */

struct _HexAutoHighlightList
{
	GObject parent_instance;

	GListStore *store;
};

static void list_model_iface_init (GListModelInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (HexAutoHighlightList, hex_auto_highlight_list, G_TYPE_OBJECT,
		G_IMPLEMENT_INTERFACE (G_TYPE_LIST_MODEL, list_model_iface_init))

static GType
hex_auto_highlight_list_get_item_type (GListModel *model)
{
	return HEX_TYPE_AUTO_HIGHLIGHT;
}

static guint
hex_auto_highlight_list_get_n_items (GListModel *model)
{
	HexAutoHighlightList *self = HEX_AUTO_HIGHLIGHT_LIST(model);

	return g_list_model_get_n_items (G_LIST_MODEL(self->store));
}

static gpointer
hex_auto_highlight_list_get_item (GListModel *model, guint position)
{
	HexAutoHighlightList *self = HEX_AUTO_HIGHLIGHT_LIST(model);

	return g_list_model_get_item (G_LIST_MODEL (self->store), position);
}

static void
list_model_iface_init (GListModelInterface *iface)
{
	iface->get_item_type = hex_auto_highlight_list_get_item_type;
	iface->get_n_items = hex_auto_highlight_list_get_n_items;
	iface->get_item = hex_auto_highlight_list_get_item;
}

static void
hex_auto_highlight_list_dispose (GObject *object)
{
	HexAutoHighlightList *self = HEX_AUTO_HIGHLIGHT_LIST(object);

	g_clear_object (&self->store);

	G_OBJECT_CLASS (hex_auto_highlight_list_parent_class)->dispose (object);
}

static void
hex_auto_highlight_list_class_init (HexAutoHighlightListClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->dispose = hex_auto_highlight_list_dispose;
}

static void
hex_auto_highlight_list_init (HexAutoHighlightList *self)
{
	self->store = g_list_store_new (HEX_TYPE_AUTO_HIGHLIGHT);

	/* Forward items-changed signals from the internal store */

	g_signal_connect_object (self->store, "items-changed", G_CALLBACK(g_list_model_items_changed), self, G_CONNECT_SWAPPED);
}

HexAutoHighlightList *
hex_auto_highlight_list_new (void)
{
	return g_object_new (HEX_TYPE_AUTO_HIGHLIGHT_LIST, NULL);
}

void
hex_auto_highlight_list_append (HexAutoHighlightList *self, HexAutoHighlight *ahl)
{
	g_return_if_fail (HEX_IS_AUTO_HIGHLIGHT_LIST (self));
	g_return_if_fail (HEX_IS_AUTO_HIGHLIGHT (ahl));

	g_list_store_append (self->store, ahl);
}

void
hex_auto_highlight_list_remove (HexAutoHighlightList *self, HexAutoHighlight *ahl)
{
	guint pos;

	g_return_if_fail (HEX_IS_AUTO_HIGHLIGHT_LIST (self));
	g_return_if_fail (HEX_IS_AUTO_HIGHLIGHT (ahl));

	if (! g_list_store_find (self->store, ahl, &pos))
		return;

	g_list_store_remove (self->store, pos);
}

void
hex_auto_highlight_list_remove_all (HexAutoHighlightList *self)
{
	g_return_if_fail (HEX_IS_AUTO_HIGHLIGHT_LIST (self));

	g_list_store_remove_all (G_LIST_STORE(self->store));
}
