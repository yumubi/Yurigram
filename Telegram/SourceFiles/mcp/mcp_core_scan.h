/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/weak_ptr.h"
#include "mcp/mcp_core_protocol.h"
#include "mcp/mcp_core_text.h"

#include <deque>
#include <map>

namespace Mcp {

struct Entry {
	Message message;
	uint64 chatPeerId = 0;
	uint64 senderPeerId = 0;
	int64 topicRootId = 0;
};

struct Fetched {
	std::vector<Entry> entries;
	QString error;
	int64 newestRawId = 0;
	int64 newestRawDate = 0;
	int64 oldestRawId = 0;
	int64 oldestRawDate = 0;
	int64 lastRawId = 0;
	uint64 lastRawPeer = 0;
	int total = -1;
	int received = 0;
	int floodWait = 0;
	int32 nextRate = 0;
};

using FetchDone = Fn<void(Fetched)>;

struct HistoryPage {
	int64 offsetId = 0;
	int64 offsetDate = 0;
	int addOffset = 0;
	int limit = 100;
};

struct Filter {
	uint64 senderPeerId = 0;
	int64 topicId = 0;

	[[nodiscard]] bool passes(const Entry &entry) const;
};

[[nodiscard]] bool InRange(const TimeRange &range, const Message &message);

// Walks history newest to oldest and caches it for later walks.
class Scanner final : public base::has_weak_ptr {
public:
	using Key = std::pair<uint64, uint64>;
	using Fetch = Fn<void(HistoryPage, FetchDone)>;

	struct Request {
		Key key;
		Fetch fetch;
		// Checked before every page; the walk ends with what it has.
		Fn<bool()> stopped;
		int64 from = 0;
		int64 till = 0;
		int64 beforeId = 0;
		int budget = 0;
	};
	struct Result {
		std::vector<Entry> examined;
		QString error;
		int64 scannedUntilId = 0;
		int64 scannedUntilDate = 0;
		int floodWait = 0;
		bool complete = false;
		bool reachedStart = false;
	};

	explicit Scanner(size_t cacheLimit = 50000);
	~Scanner();

	void scan(Request request, Fn<void(Result)> done);

private:
	struct Segment {
		std::vector<Entry> entries;
		int64 newestRawId = 0;
		int64 newestRawDate = 0;
		int64 oldestRawId = 0;
		int64 oldestRawDate = 0;
		uint64 version = 0;
		uint64 lastUsed = 0;
		bool reachedStart = false;
	};
	struct Walk;

	void step(const std::shared_ptr<Walk> &walk);
	void serveFromCache(const std::shared_ptr<Walk> &walk);
	void received(const std::shared_ptr<Walk> &walk, Fetched fetched);
	void finish(const std::shared_ptr<Walk> &walk, const Fetched &failed);
	void remember(const std::shared_ptr<Walk> &walk);
	void trim(const Key &keep);

	const size_t _cacheLimit = 0;
	std::map<Key, Segment> _segments;
	uint64 _usage = 0;

};

struct SearchQuery {
	TimeRange range;
	Filter filter;
	QStringList terms;
	int64 beforeId = 0;
	int limit = 0;
};

struct SearchHits {
	std::vector<Entry> server;
	QString serverError;
	int serverTotal = -1;
	Scanner::Result scan;
};

// Merges one server search page with a local scan of the same range.
[[nodiscard]] ToolResult SearchResult(
	ResultHeader header,
	const SearchQuery &query,
	const SearchHits &hits,
	const QTimeZone &zone);

// Runs tool calls one at a time, in the order they came.
class CallQueue final {
public:
	using Start = Fn<void(uint64 id)>;

	// Returns the call's id; `start` runs when its turn comes.
	uint64 push(Start start);
	// The call answered or was dropped: forget it and start the next one.
	void done(uint64 id);

	[[nodiscard]] uint64 running() const;
	[[nodiscard]] int waiting() const;

private:
	void startNext();

	std::deque<std::pair<uint64, Start>> _waiting;
	uint64 _running = 0;
	uint64 _lastId = 0;

};

} // namespace Mcp
