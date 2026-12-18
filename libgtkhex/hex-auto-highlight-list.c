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
	HexList parent_instance;
};

G_DEFINE_FINAL_TYPE (HexAutoHighlightList, hex_auto_highlight_list, HEX_TYPE_LIST)

static void
hex_auto_highlight_list_class_init (HexAutoHighlightListClass *klass)
{
}

static void
hex_auto_highlight_list_init (HexAutoHighlightList *self)
{
}

/**
 * hex_auto_highlight_list_new:
 *
 * Creates a new `HexAutoHighlightList`.
 *
 * Returns: (transfer full): a new list.
 */
HexAutoHighlightList *
hex_auto_highlight_list_new (void)
{
	return g_object_new (HEX_TYPE_AUTO_HIGHLIGHT_LIST,
			"item-type", HEX_TYPE_AUTO_HIGHLIGHT,
			NULL);
}
