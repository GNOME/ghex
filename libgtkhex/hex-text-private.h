#pragma once

#include "hex-text.h"

typedef struct
{
	int line_height;
	int top_disp_line;
	int fine_translate_value;
} HexTextRenderData;

HexTextRenderData * hex_text_get_render_data (HexText *self);
