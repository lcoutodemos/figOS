#pragma once
#include "fig_app_icon.h"

/// Returns the figOS premultiplied RGBA artwork for Meet reaction index 0..8:
/// 0:💖 1:👍 2:🎉 3:👏 4:😂 5:😮 6:😢 7:🤔 8:👎
const fig_app_icon_t *meet_emoji_icon(int index);
