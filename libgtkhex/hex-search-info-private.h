// vim: linebreak breakindent breakindentopt=shift\:4

#pragma once

#include "hex-search-info.h"

/*
 * @found: whether the string was found
 * @start: start offset of the payload, in bytes
 * @what: data to search within the `HexDocument`
 * @flags: [flags@Hex.SearchFlags] search flags (Since: 4.2)
 * @offset: offset of the found string
 * @found_len: length of the found string (may be different from the search
 *   string when dealing with regular expressions, for example) (Since: 4.2)
 * @found_msg: message intended to be displayed by the client if the string
 *   is found
 * @not_found_msg: message intended to be displayed by the client if the string
 *   is not found
 *
 */

struct _HexSearchInfo
{
	GObject parent_instance;

	/* in */
	GBytes *what;
	gint64 start;
	HexSearchFlags flags;
	char *found_msg;
	char *not_found_msg;

	/* out */
	gboolean found;
	gint64 found_offset;
	size_t found_len;

	/* iterator */
	_Atomic gint64 pos;
};

void _hex_search_info_found (HexSearchInfo *self, gint64 found_offset, size_t found_len);
void _hex_search_info_set_pos (HexSearchInfo *self, gint64 pos);
