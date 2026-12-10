#include "hex-search-info.h"

#include "hex-search-info-private.h"
#include "libgtkhex-enums.h"

#include <stdint.h>

/**
 * HexSearchInfo:
 *
 * `HexSearchInfo` is an object that contains the metadata of a search
 * operation, and also serves as an iterator and a container for search results
 * that have been found.
 *
 * To that end, `HexSearchInfo` has "in" properties that can only be provided
 * upon construction of the object, and "out" properties which are read-only
 * and immutable. These "out" properties are set internally by libgtkhex.
 *
 * Since `HexSearchInfo` is an opaque object and additional construct-only "in"
 * parameters may be added in the future, there is no constructor for it other
 * than `g_object_new()`.
 *
 * At the present time, the "in" parameters are:
 *
 * * [property@Hex.SearchInfo:what]
 * * [property@Hex.SearchInfo:start]
 * * [property@Hex.SearchInfo:flags]
 *
 * The "out" parameters are:
 *
 * * [property@Hex.SearchInfo:found]
 * * [property@Hex.SearchInfo:found-offset]
 * * [property@Hex.SearchInfo:found-len]
 *
 * The `:found` property can, for instance, be monitored via the
 * `notify::found` signal to act upon a found search result.
 *
 * In the vast majority of circumstances, however, `HexSearchInfo` objects are
 * utilized by passing them to other functions within libgtkhex after being
 * instantiated. Thus, the "in" parameters will be more frequently utilized
 * than the "out" parameters, except for customized widget implementations.
 */

enum
{
	PROP_0,
	PROP_WHAT,
	PROP_START,
	PROP_FLAGS,
	PROP_POS,
	PROP_FOUND,
	PROP_FOUND_OFFSET,
	PROP_FOUND_LEN,
	N_PROPERTIES
};

static GParamSpec *properties[N_PROPERTIES];

G_DEFINE_FINAL_TYPE (HexSearchInfo, hex_search_info, G_TYPE_OBJECT)

/* transfer none */
static void
hex_search_info_set_what (HexSearchInfo *self, GBytes *what)
{
	g_return_if_fail (HEX_IS_SEARCH_INFO (self));
	g_return_if_fail (what != NULL);
	g_return_if_fail (self->what == NULL);

	self->what = g_bytes_ref (what);

	g_object_notify_by_pspec (G_OBJECT(self), properties[PROP_WHAT]);
}

/**
 * hex_search_info_get_what:
 *
 * Gets the raw bytes of search query (ie, 'what' is being searched for).
 *
 * Returns: (transfer none): the search query.
 */
GBytes *
hex_search_info_get_what (HexSearchInfo *self)
{
	g_return_val_if_fail (HEX_IS_SEARCH_INFO (self), NULL);

	return self->what;
}

static void
hex_search_info_set_start (HexSearchInfo *self, gint64 start)
{
	g_return_if_fail (HEX_SEARCH_INFO (self));

	self->start = start;
	self->pos = start;

	g_object_notify_by_pspec (G_OBJECT(self), properties[PROP_START]);
}

/**
 * hex_search_info_get_start:
 *
 * Gets the requested start offset of the search query.
 *
 * Returns: the start offset.
 */
gint64
hex_search_info_get_start (HexSearchInfo *self)
{
	g_return_val_if_fail (HEX_IS_SEARCH_INFO (self), 0);

	return self->start;
}

static void
hex_search_info_set_flags (HexSearchInfo *self, HexSearchFlags flags)
{
	g_return_if_fail (HEX_SEARCH_INFO (self));

	self->flags = flags;

	g_object_notify_by_pspec (G_OBJECT(self), properties[PROP_FLAGS]);
}

/**
 * hex_search_info_get_flags:
 *
 * Gets the flags associated with the search query.
 *
 * Returns: the search flags.
 */
HexSearchFlags
hex_search_info_get_flags (HexSearchInfo *self)
{
	g_return_val_if_fail (HEX_IS_SEARCH_INFO (self), HEX_SEARCH_NONE);

	return self->flags;
}

/**
 * hex_search_info_get_found:
 *
 * Gets whether a search result has been found.
 *
 * Returns: `TRUE` if a search result was found.
 */
gboolean
hex_search_info_get_found (HexSearchInfo *self)
{
	g_return_val_if_fail (HEX_IS_SEARCH_INFO (self), FALSE);

	return self->found;
}

/**
 * hex_search_info_get_found_offset:
 *
 * Gets the offset of a located search result, if applicable. If `:found` is
 * false, the result is undefined.
 *
 * Returns: offset of the located search result.
 */
gint64
hex_search_info_get_found_offset (HexSearchInfo *self)
{
	g_return_val_if_fail (HEX_IS_SEARCH_INFO (self), 0);

	return self->found_offset;
}

/**
 * hex_search_info_get_found_len:
 *
 * Gets the length in bytes of the search result, if applicable. If `:found` is
 * false, the result is undefined.
 *
 * Returns: length in bytes of the located search result.
 */
size_t
hex_search_info_get_found_len (HexSearchInfo *self)
{
	g_return_val_if_fail (HEX_IS_SEARCH_INFO (self), 0);

	return self->found_len;
}

void
_hex_search_info_set_pos (HexSearchInfo *self, gint64 pos)
{
	g_return_if_fail (HEX_IS_SEARCH_INFO (self));

	self->pos = pos;

	g_object_notify_by_pspec (G_OBJECT(self), properties[PROP_POS]);
}

/**
 * hex_search_info_get_pos:
 *
 * Gets the offset of the `:pos` iterator. This is not to be confused with the
 * `:found-offset`. In most cases you will not need to obtain the value of
 * `:pos` unless you are implementing a customized search object or widget.
 *
 * Returns: the position of the `:pos` iterator (as offset).
 */
gint64
hex_search_info_get_pos (HexSearchInfo *self)
{
	g_return_val_if_fail (HEX_IS_SEARCH_INFO (self), 0);

	return self->pos;
}

static void
hex_search_info_set_property (GObject *object,
		guint property_id,
		const GValue *value,
		GParamSpec *pspec)
{
	HexSearchInfo *self = HEX_SEARCH_INFO(object);

	switch (property_id)
	{
		case PROP_WHAT:
			hex_search_info_set_what (self, g_value_get_boxed (value));
			break;

		case PROP_START:
			hex_search_info_set_start (self, g_value_get_int64 (value));
			break;

		case PROP_FLAGS:
			hex_search_info_set_flags (self, g_value_get_flags (value));
			break;

		default:
			G_OBJECT_WARN_INVALID_PROPERTY_ID (object, property_id, pspec);
			break;
	}
}

static void
hex_search_info_get_property (GObject *object,
		guint property_id,
		GValue *value,
		GParamSpec *pspec)
{
	HexSearchInfo *self = HEX_SEARCH_INFO(object);

	switch (property_id)
	{
		case PROP_WHAT:
			g_value_set_boxed (value, hex_search_info_get_what (self));
			break;

		case PROP_START:
			g_value_set_int64 (value, hex_search_info_get_start (self));
			break;

		case PROP_FLAGS:
			g_value_set_flags (value, hex_search_info_get_flags (self));
			break;

		case PROP_POS:
			g_value_set_int64 (value, hex_search_info_get_pos (self));
			break;

		case PROP_FOUND:
			g_value_set_boolean (value, hex_search_info_get_found (self));
			break;

		case PROP_FOUND_OFFSET:
			g_value_set_int64 (value, hex_search_info_get_found_offset (self));
			break;

		case PROP_FOUND_LEN:
			g_value_set_ulong (value, hex_search_info_get_found_len (self));
			break;

		default:
			G_OBJECT_WARN_INVALID_PROPERTY_ID (object, property_id, pspec);
			break;
	}
}

static void
hex_search_info_init (HexSearchInfo *self)
{
}

static void
hex_search_info_dispose (GObject *object)
{
	HexSearchInfo *self = HEX_SEARCH_INFO(object);

	g_clear_pointer (&self->what, g_bytes_unref);

	/* Chain up */
	G_OBJECT_CLASS(hex_search_info_parent_class)->dispose (object);
}

static void
hex_search_info_finalize (GObject *object)
{
	HexSearchInfo *self = HEX_SEARCH_INFO(object);

	/* Chain up */
	G_OBJECT_CLASS(hex_search_info_parent_class)->finalize (object);
}

static void
hex_search_info_class_init (HexSearchInfoClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS(klass);
	GParamFlags default_flags = G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY;

	object_class->dispose =  hex_search_info_dispose;
	object_class->finalize = hex_search_info_finalize;
	object_class->set_property = hex_search_info_set_property;
	object_class->get_property = hex_search_info_get_property;

	/* PROPERTIES */

	/**
	 * HexSearchInfo:what:
	 *
	 * The raw bytes of search query (ie, 'what' is being searched for).
	 */
	properties[PROP_WHAT] = g_param_spec_boxed ("what", NULL, NULL,
			G_TYPE_BYTES,
			G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY | default_flags);

	/**
	 * HexSearchInfo:start:
	 *
	 * The requested start offset of the search query.
	 */
	properties[PROP_START] = g_param_spec_int64 ("start", NULL, NULL,
			0, INT64_MAX, 0,
			G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY | default_flags);

	/**
	 * HexSearchInfo:flags:
	 *
	 * The flags associated with the search query.
	 */
	properties[PROP_FLAGS] = g_param_spec_flags ("flags", NULL, NULL,
			HEX_TYPE_SEARCH_FLAGS,
			HEX_SEARCH_NONE,
			G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY | default_flags);

	/**
	 * HexSearchInfo:pos:
	 *
	 * Offset position of the iterator.
	 */
	properties[PROP_POS] = g_param_spec_int64 ("pos", NULL, NULL,
			0, INT64_MAX, 0,
			G_PARAM_READABLE | default_flags);

	/**
	 * HexSearchInfo:found:
	 *
	 * Whether a search result has been found.
	 */
	properties[PROP_FOUND] = g_param_spec_boolean ("found", NULL, NULL,
			FALSE,
			G_PARAM_READABLE | default_flags);

	/**
	 * HexSearchInfo:found-offset:
	 *
	 * The offset of a located search result.
	 */
	properties[PROP_FOUND_OFFSET] = g_param_spec_int64 ("found-offset", NULL, NULL,
			0, INT64_MAX, 0,
			G_PARAM_READABLE | default_flags);

	/**
	 * HexSearchInfo:found-len:
	 *
	 * The length in bytes of the search result.
	 */
	properties[PROP_FOUND_LEN] = g_param_spec_ulong ("found-len", NULL, NULL,
			0, SIZE_MAX, 0,
			G_PARAM_READABLE | default_flags);

	g_object_class_install_properties (object_class, N_PROPERTIES, properties);
}

/**
 * _hex_search_info_found:
 * @found_offset: offset where the search result was found
 * @found_len: length in bytes of the search result
 *
 * Broadcasts that a search result has been found at @found_offset of length
 * @found_len, while emitting the associated property notifications.
 */
void
_hex_search_info_found (HexSearchInfo *self, gint64 found_offset, size_t found_len)
{
	g_return_if_fail (HEX_IS_SEARCH_INFO (self));
	g_return_if_fail (found_offset >= 0);
	g_return_if_fail (found_len > 0);

	self->found = TRUE;
	self->found_offset = found_offset;
	self->found_len = found_len;

	g_object_notify_by_pspec (G_OBJECT(self), properties[PROP_FOUND]);
	g_object_notify_by_pspec (G_OBJECT(self), properties[PROP_FOUND_OFFSET]);
	g_object_notify_by_pspec (G_OBJECT(self), properties[PROP_FOUND_LEN]);
}
