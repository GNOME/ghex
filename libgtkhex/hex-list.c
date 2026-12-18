// vim: linebreak breakindent breakindentopt=shift\:4

#include "hex-list.h"

/**
 * HexList:
 *
 * An abstract [type@Gio.ListModel] implementation.
 */

enum
{
	SIG_CHANGED,
	LAST_SIGNAL
};

static guint signals[LAST_SIGNAL];

enum
{
	PROP_0,
	PROP_ITEM_TYPE,
	N_PROPERTIES
};

static GParamSpec *properties[N_PROPERTIES];

typedef struct
{
	GListStore *store;
	GType item_type;

} HexListPrivate;

static void list_model_iface_init (GListModelInterface *iface);

G_DEFINE_TYPE_WITH_CODE (HexList, hex_list, G_TYPE_OBJECT,
		G_ADD_PRIVATE (HexList)
		G_IMPLEMENT_INTERFACE (G_TYPE_LIST_MODEL, list_model_iface_init))

static GType
hex_list_get_item_type (GListModel *model)
{
	HexList *self = HEX_LIST(model);
	HexListPrivate *priv = hex_list_get_instance_private (self);

	return priv->item_type;
}

static guint
hex_list_get_n_items (GListModel *model)
{
	HexList *self = HEX_LIST(model);
	HexListPrivate *priv = hex_list_get_instance_private (self);

	return g_list_model_get_n_items (G_LIST_MODEL(priv->store));
}

static gpointer
hex_list_get_item (GListModel *model, guint position)
{
	HexList *self = HEX_LIST(model);
	HexListPrivate *priv = hex_list_get_instance_private (self);

	return g_list_model_get_item (G_LIST_MODEL (priv->store), position);
}

static void
list_model_iface_init (GListModelInterface *iface)
{
	iface->get_item_type = hex_list_get_item_type;
	iface->get_n_items = hex_list_get_n_items;
	iface->get_item = hex_list_get_item;
}

static void
hex_list_set_property (GObject *object,
		guint property_id,
		const GValue *value,
		GParamSpec *pspec)
{
	HexList *self = HEX_LIST(object);
	HexListPrivate *priv = hex_list_get_instance_private (self);

	switch (property_id)
	{
		case PROP_ITEM_TYPE:
			priv->item_type = g_value_get_gtype (value);
			break;

		default:
			G_OBJECT_WARN_INVALID_PROPERTY_ID (object, property_id, pspec);
			break;
	}
}

static void
hex_list_get_property (GObject *object,
		guint property_id,
		GValue *value,
		GParamSpec *pspec)
{
	HexList *self = HEX_LIST(object);
	HexListPrivate *priv = hex_list_get_instance_private (self);

	switch (property_id)
	{
		case PROP_ITEM_TYPE:
			g_value_set_gtype (value, hex_list_get_item_type (G_LIST_MODEL(self)));
			break;

		default:
			G_OBJECT_WARN_INVALID_PROPERTY_ID (object, property_id, pspec);
			break;
	}
}

static void
items_changed_cb (HexList *self, guint position, guint removed, guint added, GListModel *store)
{
	g_assert (HEX_IS_LIST (self));
	g_assert (G_IS_LIST_STORE (store));

	g_list_model_items_changed (G_LIST_MODEL(self), position, removed, added);

	hex_list_emit_changed (self);
}

static void
hex_list_dispose (GObject *object)
{
	HexList *self = HEX_LIST(object);
	HexListPrivate *priv = hex_list_get_instance_private (self);

	g_clear_object (&priv->store);

	G_OBJECT_CLASS (hex_list_parent_class)->dispose (object);
}

static void
hex_list_constructed (GObject *object)
{
	HexList *self = HEX_LIST(object);
	HexListPrivate *priv = hex_list_get_instance_private (self);

	priv->store = g_list_store_new (priv->item_type);

	/* Forward items-changed signals from the internal store */

	g_signal_connect_object (priv->store, "items-changed", G_CALLBACK(items_changed_cb), self, G_CONNECT_SWAPPED);

	/* Chain up */
	G_OBJECT_CLASS(hex_list_parent_class)->constructed (object);
}

static void
hex_list_class_init (HexListClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->dispose = hex_list_dispose;
	object_class->constructed = hex_list_constructed;

	object_class->set_property = hex_list_set_property;
	object_class->get_property = hex_list_get_property;

	/**
	 * HexList:item-type:
	 *
	 * The `GType` of the items held by the list.
	 */
	properties[PROP_ITEM_TYPE] = g_param_spec_gtype ("item-type", NULL, NULL,
			G_TYPE_OBJECT,
			G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY | G_PARAM_STATIC_STRINGS);

	g_object_class_install_properties (object_class, N_PROPERTIES, properties);

	/**
	 * HexList::changed:
	 *
	 * Emitted when there has been any change to the list to report, including
	 * when an item within the list has changed.
	 *
	 * In this way, this signal differs from
	 * [signal@Gio.ListModel::items-changed] which is only meant to report that
	 * items have been added/removed from a list.
	 *
	 * All `::items-changed` signals will also be `::changed` signals but not
	 * all `::changed` signals will be `::items-changed` signals.
	 */
	signals[SIG_CHANGED] = g_signal_new_class_handler ("changed",
			G_TYPE_FROM_CLASS (klass),
			G_SIGNAL_RUN_LAST,
			NULL,
			NULL, NULL, NULL,
			G_TYPE_NONE,
			0);
}

static void
hex_list_init (HexList *self)
{
	HexListPrivate *priv = hex_list_get_instance_private (self);

	priv->item_type = G_TYPE_INVALID;
}

/**
 * hex_list_append:
 * @item: the item to add
 *
 * Appends @item to the end of the list.
 */
void
hex_list_append (HexList *self, gpointer item)
{
	HexListPrivate *priv;

	g_return_if_fail (HEX_IS_LIST (self));
	priv = hex_list_get_instance_private (self);
	g_return_if_fail (g_type_is_a (G_OBJECT_TYPE (item), priv->item_type));

	g_list_store_append (priv->store, item);
}

/**
 * hex_list_remove:
 * @item: the item to remove
 *
 * Removes @item from the list.
 *
 * Returns: `TRUE` if the item was found and removed; `FALSE` if it could not
 *   be found and was therefore not removed.
 */
gboolean
hex_list_remove (HexList *self, gpointer item)
{
	HexListPrivate *priv;
	guint pos;

	g_return_val_if_fail (HEX_IS_LIST (self), FALSE);
	priv = hex_list_get_instance_private (self);
	g_return_val_if_fail (g_type_is_a (G_OBJECT_TYPE (item), priv->item_type), FALSE);

	if (! g_list_store_find (priv->store, item, &pos))
		return FALSE;

	g_list_store_remove (priv->store, pos);

	return TRUE;
}

/**
 * hex_list_remove_all:
 *
 * Removes all items in the list.
 */
void
hex_list_remove_all (HexList *self)
{
	HexListPrivate *priv;

	g_return_if_fail (HEX_IS_LIST (self));

	priv = hex_list_get_instance_private (self);

	g_list_store_remove_all (priv->store);
}

/**
 * hex_list_emit_changed:
 *
 * Convenience method to emit the `::changed` signal.
 */
void
hex_list_emit_changed (HexList *self)
{
	g_return_if_fail (HEX_IS_LIST (self));

	g_signal_emit (self, signals[SIG_CHANGED], 0);
}

/**
 * hex_list_find:
 * @item: item to find in list
 * @pos: (out) (optional): return location for the position of the item, if
 *   found
 *
 * Finds the position of @item in the list. If it is found, `TRUE` will be
 *   returned and @pos will be set to the found index of the item.
 *
 * Returns: `TRUE` if the item was found.
 */
gboolean
hex_list_find (HexList *self, gpointer item, guint *pos)
{
	HexListPrivate *priv;

	g_return_val_if_fail (HEX_IS_LIST (self), FALSE);
	priv = hex_list_get_instance_private (self);
	g_return_val_if_fail (g_type_is_a (G_OBJECT_TYPE (item), priv->item_type), FALSE);

	return g_list_store_find (priv->store, item, pos);
}
