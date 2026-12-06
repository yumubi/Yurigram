/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mcp/mcp_core_scan.h"

#include <range/v3/algorithm/find.hpp>
#include <range/v3/algorithm/reverse.hpp>

namespace Mcp {
namespace {

constexpr auto kScanPage = 100;

void Consider(
		std::vector<Entry> &examined,
		const Scanner::Request &request,
		const Entry &entry) {
	const auto date = entry.message.date;
	if ((!request.from || date >= request.from)
		&& (!request.till || date <= request.till)
		&& (!request.beforeId || entry.message.id < request.beforeId)) {
		examined.push_back(entry);
	}
}

} // namespace

bool Filter::passes(const Entry &entry) const {
	return (!senderPeerId || entry.senderPeerId == senderPeerId)
		&& (!topicId || entry.topicRootId == topicId);
}

bool InRange(const TimeRange &range, const Message &message) {
	return (!range.from || message.date >= range.from)
		&& (!range.till || message.date <= range.till);
}

struct Scanner::Walk {
	Request request;
	Fn<void(Result)> done;
	std::vector<Entry> above;
	std::vector<Entry> below;
	std::vector<Entry> examined;
	int64 offsetId = 0;
	int64 offsetDate = 0;
	int64 newestRawId = 0;
	int64 newestRawDate = 0;
	int64 oldestRawId = 0;
	int64 oldestRawDate = 0;
	int64 cacheFrom = 0;
	uint64 cacheVersion = 0;
	int fetched = 0;
	bool usedCache = false;
	bool reachedStart = false;
	bool passedFrom = false;
};

Scanner::Scanner(size_t cacheLimit) : _cacheLimit(cacheLimit) {
}

Scanner::~Scanner() = default;

void Scanner::scan(Request request, Fn<void(Result)> done) {
	const auto walk = std::make_shared<Walk>(Walk{
		.request = std::move(request),
		.done = std::move(done),
	});
	if (walk->request.beforeId > 0) {
		walk->offsetId = walk->request.beforeId;
	} else if (walk->request.till > 0) {
		walk->offsetDate = walk->request.till + 1;
	}
	step(walk);
}

void Scanner::step(const std::shared_ptr<Walk> &walk) {
	if (walk->request.stopped && walk->request.stopped()) {
		finish(walk, Fetched{ .error = u"已取消。"_q });
		return;
	}
	serveFromCache(walk);
	if (walk->reachedStart
		|| walk->passedFrom
		|| walk->fetched >= walk->request.budget) {
		finish(walk, Fetched());
		return;
	}
	walk->request.fetch(HistoryPage{
		.offsetId = walk->offsetId,
		.offsetDate = walk->offsetDate,
		.limit = kScanPage,
	}, [=, weak = base::make_weak(this)](Fetched fetched) {
		if (weak) {
			received(walk, std::move(fetched));
		}
	});
}

void Scanner::serveFromCache(const std::shared_ptr<Walk> &walk) {
	if (walk->usedCache || walk->offsetId <= 0) {
		return;
	}
	const auto i = _segments.find(walk->request.key);
	if (i == end(_segments)) {
		return;
	}
	auto &segment = i->second;
	// Starting right below the segment continues it.
	if (walk->offsetId < segment.oldestRawId
		|| walk->offsetId > segment.newestRawId + 1) {
		return;
	}
	walk->usedCache = true;
	walk->cacheFrom = walk->offsetId;
	walk->cacheVersion = segment.version;
	segment.lastUsed = ++_usage;
	for (const auto &entry : segment.entries) {
		if (entry.message.id < walk->offsetId) {
			Consider(walk->examined, walk->request, entry);
		}
	}
	walk->offsetId = segment.oldestRawId;
	walk->offsetDate = 0;
	walk->oldestRawId = segment.oldestRawId;
	walk->oldestRawDate = segment.oldestRawDate;
	if (segment.reachedStart) {
		walk->reachedStart = true;
	}
	if (walk->request.from && segment.oldestRawDate < walk->request.from) {
		walk->passedFrom = true;
	}
}

void Scanner::received(const std::shared_ptr<Walk> &walk, Fetched fetched) {
	if (!fetched.error.isEmpty()) {
		finish(walk, fetched);
		return;
	} else if (!fetched.received) {
		walk->reachedStart = true;
		step(walk);
		return;
	}
	walk->fetched += fetched.received;
	if (!walk->usedCache && !walk->newestRawId) {
		walk->newestRawId = fetched.newestRawId;
		walk->newestRawDate = fetched.newestRawDate;
	}
	walk->oldestRawId = fetched.oldestRawId;
	walk->oldestRawDate = fetched.oldestRawDate;
	auto &into = walk->usedCache ? walk->below : walk->above;
	for (auto &entry : fetched.entries) {
		Consider(walk->examined, walk->request, entry);
		into.push_back(std::move(entry));
	}
	walk->offsetId = fetched.oldestRawId;
	walk->offsetDate = 0;
	if (walk->request.from && fetched.oldestRawDate < walk->request.from) {
		walk->passedFrom = true;
	}
	step(walk);
}

void Scanner::finish(const std::shared_ptr<Walk> &walk, const Fetched &failed) {
	remember(walk);
	auto result = Result{
		.examined = std::move(walk->examined),
		.error = failed.error,
		.scannedUntilId = walk->oldestRawId,
		.scannedUntilDate = (walk->passedFrom
			? walk->request.from
			: walk->oldestRawDate),
		.floodWait = failed.floodWait,
		.complete = (walk->reachedStart || walk->passedFrom),
		.reachedStart = walk->reachedStart,
	};
	const auto done = std::move(walk->done);
	done(std::move(result));
}

void Scanner::remember(const std::shared_ptr<Walk> &walk) {
	const auto &key = walk->request.key;
	const auto i = _segments.find(key);
	if (walk->usedCache) {
		if (i == end(_segments) || i->second.version != walk->cacheVersion) {
			return;
		}
		auto &segment = i->second;
		auto merged = std::vector<Entry>();
		merged.reserve(segment.entries.size()
			+ walk->above.size()
			+ walk->below.size());
		if (walk->above.empty()) {
			merged = std::move(segment.entries);
		} else {
			for (auto &entry : segment.entries) {
				if (entry.message.id > walk->newestRawId) {
					merged.push_back(std::move(entry));
				}
			}
			for (auto &entry : walk->above) {
				merged.push_back(std::move(entry));
			}
			for (auto &entry : segment.entries) {
				if (entry.message.id < walk->cacheFrom) {
					merged.push_back(std::move(entry));
				}
			}
		}
		for (auto &entry : walk->below) {
			merged.push_back(std::move(entry));
		}
		segment.entries = std::move(merged);
		if (walk->newestRawId > segment.newestRawId) {
			segment.newestRawId = walk->newestRawId;
			segment.newestRawDate = walk->newestRawDate;
		}
		segment.oldestRawId = walk->oldestRawId;
		segment.oldestRawDate = walk->oldestRawDate;
		segment.reachedStart = walk->reachedStart;
		segment.version = segment.lastUsed = ++_usage;
	} else if (!walk->newestRawId) {
		return;
	} else if (i != end(_segments)
		&& i->second.entries.size() > walk->above.size()) {
		// Disjoint ranges: keep whichever covers more messages.
		return;
	} else {
		auto &segment = _segments[key];
		segment.entries = std::move(walk->above);
		segment.newestRawId = walk->newestRawId;
		segment.newestRawDate = walk->newestRawDate;
		segment.oldestRawId = walk->oldestRawId;
		segment.oldestRawDate = walk->oldestRawDate;
		segment.reachedStart = walk->reachedStart;
		segment.version = segment.lastUsed = ++_usage;
	}
	trim(key);
}

void Scanner::trim(const Key &keep) {
	auto total = size_t(0);
	for (const auto &[key, segment] : _segments) {
		total += segment.entries.size();
	}
	while (total > _cacheLimit) {
		auto victim = end(_segments);
		for (auto i = begin(_segments); i != end(_segments); ++i) {
			if (i->first != keep
				&& (victim == end(_segments)
					|| i->second.lastUsed < victim->second.lastUsed)) {
				victim = i;
			}
		}
		if (victim == end(_segments)) {
			break;
		}
		total -= victim->second.entries.size();
		_segments.erase(victim);
	}
	const auto i = _segments.find(keep);
	if (total <= _cacheLimit || i == end(_segments)) {
		return;
	}
	auto &segment = i->second;
	segment.entries.resize(_cacheLimit);
	segment.oldestRawId = segment.entries.back().message.id;
	segment.oldestRawDate = segment.entries.back().message.date;
	segment.reachedStart = false;
}

ToolResult SearchResult(
		ResultHeader header,
		const SearchQuery &query,
		const SearchHits &hits,
		const QTimeZone &zone) {
	const auto &scan = hits.scan;
	auto merged = std::map<int64, Message>();
	for (const auto &entry : hits.server) {
		if (!InRange(query.range, entry.message)
			|| (query.beforeId && entry.message.id >= query.beforeId)
			|| !query.filter.passes(entry)) {
			continue;
		}
		auto &message = merged[entry.message.id];
		if (!message.id) {
			message = entry.message;
		}
		message.hitServer = true;
	}
	for (const auto &entry : scan.examined) {
		if (!query.filter.passes(entry)
			|| !Matches(entry.message, query.terms)) {
			continue;
		}
		auto &message = merged[entry.message.id];
		if (!message.id) {
			message = entry.message;
		}
		message.hitScan = true;
	}
	// Older server hits come back on the page that scans down to them.
	const auto partial = !scan.complete && scan.scannedUntilId > 0;
	header.incomplete = !scan.complete && !scan.scannedUntilId;
	if (partial) {
		merged.erase(
			begin(merged),
			merged.lower_bound(scan.scannedUntilId));
	}
	if (merged.empty()
		&& !hits.serverError.isEmpty()
		&& !scan.error.isEmpty()) {
		return ErrorResult(scan.error);
	}
	header.scannedUntil = scan.scannedUntilDate;
	header.scanComplete = scan.complete;
	header.found = int(merged.size());
	header.serverHits = header.scanHits = 0;
	auto list = std::vector<Message>();
	list.reserve(merged.size());
	for (auto i = merged.rbegin(); i != merged.rend(); ++i) {
		header.serverHits += i->second.hitServer ? 1 : 0;
		header.scanHits += i->second.hitScan ? 1 : 0;
		list.push_back(std::move(i->second));
	}
	const auto truncated = (int(list.size()) > query.limit);
	if (truncated) {
		list.resize(query.limit);
	}
	ranges::reverse(list);
	if (truncated) {
		header.nextCursor = SerializeCursor({
			.kind = Cursor::Kind::Before,
			.id = list.front().id,
		});
		header.notes.push_back(
			u"命中超过 limit，本页是最新的 %1 条。"_q.arg(query.limit));
	} else if (partial) {
		header.nextCursor = SerializeCursor({
			.kind = Cursor::Kind::Before,
			.id = scan.scannedUntilId,
		});
	}
	if (!hits.serverError.isEmpty()) {
		header.notes.push_back(u"服务器搜索失败（%1），结果只来自本地扫描。"_q.arg(
			hits.serverError));
	} else if (hits.serverTotal >= 0) {
		header.notes.push_back(
			u"服务器估计共有 %1 条匹配。"_q.arg(hits.serverTotal));
	}
	if (scan.floodWait) {
		header.notes.push_back((partial
			? u"扫描中途被 Telegram 限流，需要等待 %1 秒；"
				"已返回扫描到的部分，等待后用 cursor 继续。"_q
			: u"扫描被 Telegram 限流，需要等待 %1 秒，还没扫描任何消息。"_q
		).arg(scan.floodWait));
	} else if (!scan.error.isEmpty()) {
		header.notes.push_back((partial
			? u"扫描中途出错（%1），已返回扫描到的部分。"_q
			: u"扫描出错（%1），还没扫描任何消息。"_q
		).arg(scan.error));
	}
	return TextResult(FormatResult(header, list, zone));
}

uint64 CallQueue::push(Start start) {
	const auto id = ++_lastId;
	_waiting.emplace_back(id, std::move(start));
	startNext();
	return id;
}

void CallQueue::done(uint64 id) {
	if (_running == id) {
		_running = 0;
		startNext();
		return;
	}
	const auto i = ranges::find(
		_waiting,
		id,
		&std::pair<uint64, Start>::first);
	if (i != end(_waiting)) {
		_waiting.erase(i);
	}
}

uint64 CallQueue::running() const {
	return _running;
}

int CallQueue::waiting() const {
	return int(_waiting.size());
}

void CallQueue::startNext() {
	if (_running || _waiting.empty()) {
		return;
	}
	auto [id, start] = std::move(_waiting.front());
	_waiting.pop_front();
	_running = id;
	start(id);
}

} // namespace Mcp
