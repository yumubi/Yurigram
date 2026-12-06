/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "mcp/mcp_core_protocol.h"
#include "mcp/mcp_core_text.h"

class HistoryItem;

namespace Mcp {

// Answers once, unless the session goes away first.
void DownloadMedia(
	not_null<HistoryItem*> item,
	const MediaInfo &info,
	const QString &directory,
	Fn<void(ToolResult)> done);

} // namespace Mcp
