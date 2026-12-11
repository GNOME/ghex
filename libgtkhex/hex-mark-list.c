// vim: linebreak breakindent breakindentopt=shift\:4

#include "hex-mark-list.h"

/**
 * HexMarkList:
 *
 * A [type@Gio.ListModel] implementation to store a list of [type@Hex.Mark]
 * objects.
 */

struct _HexMarkList
{
	GObject parent_instance;

	GListStore *store;
};

static void list_model_iface_init (GListModelInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (HexMarkList, hex_mark_list, G_TYPE_OBJECT,
		G_IMPLEMENT_INTERFACE (G_TYPE_LIST_MODEL, list_model_iface_init))

static GType
hex_mark_list_get_item_type (GListModel *model)
{
	return HEX_TYPE_MARK;
}

static guint
hex_mark_list_get_n_items (GListModel *model)
{
	HexMarkList *self = HEX_MARK_LIST(model);

	return g_list_model_get_n_items (G_LIST_MODEL(self->store));
}

static gpointer
hex_mark_list_get_item (GListModel *model, guint position)
{
	HexMarkList *self = HEX_MARK_LIST(model);

	return g_list_model_get_item (G_LIST_MODEL (self->store), position);
}

static void
list_model_iface_init (GListModelInterface *iface)
{
	iface->get_item_type = hex_mark_list_get_item_type;
	iface->get_n_items = hex_mark_list_get_n_items;
	iface->get_item = hex_mark_list_get_item;
}

static void
hex_mark_list_dispose (GObject *object)
{
	HexMarkList *self = HEX_MARK_LIST(object);

	g_clear_object (&self->store);

	G_OBJECT_CLASS (hex_mark_list_parent_class)->dispose (object);
}

static void
hex_mark_list_class_init (HexMarkListClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->dispose = hex_mark_list_dispose;
}

static void
hex_mark_list_init (HexMarkList *self)
{
	self->store = g_list_store_new (HEX_TYPE_MARK);

	/* Forward items-changed signals from the internal store */

	g_signal_connect_object (self->store, "items-changed", G_CALLBACK(g_list_model_items_changed), self, G_CONNECT_SWAPPED);
}

HexMarkList *
hex_mark_list_new (void)
{
	return g_object_new (HEX_TYPE_MARK_LIST, NULL);
}

void
hex_mark_list_append (HexMarkList *self, HexMark *mark)
{
	g_return_if_fail (HEX_IS_MARK_LIST (self));
	g_return_if_fail (HEX_IS_MARK (mark));

	g_list_store_append (self->store, mark);
}

void
hex_mark_list_remove (HexMarkList *self, HexMark *mark)
{
	guint pos;

	g_return_if_fail (HEX_IS_MARK_LIST (self));
	g_return_if_fail (HEX_IS_MARK (mark));

	if (! g_list_store_find (self->store, mark, &pos))
		return;

	g_list_store_remove (self->store, pos);
}
