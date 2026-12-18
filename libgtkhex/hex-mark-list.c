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
	HexList parent_instance;
};

G_DEFINE_FINAL_TYPE (HexMarkList, hex_mark_list, HEX_TYPE_LIST)

static void
hex_mark_list_class_init (HexMarkListClass *klass)
{
}

static void
hex_mark_list_init (HexMarkList *self)
{
}

/**
 * hex_mark_list_new:
 *
 * Creates a new `HexMarkList`.
 *
 * Returns: (transfer full): a new list.
 */
HexMarkList *
hex_mark_list_new (void)
{
	return g_object_new (HEX_TYPE_MARK_LIST,
			"item-type", HEX_TYPE_MARK,
			NULL);
}
