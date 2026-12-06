/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/flat_map.h"
#include "base/weak_ptr.h"
#include "mcp/mcp_core_protocol.h"
#include "mcp/mcp_core_scan.h"

namespace Mcp {

class Tools final : public base::has_weak_ptr {
public:
	Tools();
	~Tools();

	// Calls run one at a time; `done` is called at most once.
	uint64 call(ToolCall call, Fn<void(ToolResult)> done);
	// Drops a waiting call, or stops a running one without answering.
	void cancel(uint64 id);

private:
	struct Running;

	void start(uint64 id, ToolCall call, Fn<void(ToolResult)> done);
	void finish(uint64 id);

	const std::unique_ptr<Scanner> _scanner;
	CallQueue _queue;
	base::flat_map<uint64, std::shared_ptr<Running>> _calls;

};

} // namespace Mcp
