/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mcp/mcp_tools.h"

#include "apiwrap.h"
#include "base/call_delayed.h"
#include "core/application.h"
#include "data/data_chat.h"
#include "data/data_folder.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "dialogs/dialogs_indexed_list.h"
#include "dialogs/dialogs_main_list.h"
#include "dialogs/dialogs_row.h"
#include "history/history.h"
#include "history/history_item.h"
#include "main/main_account.h"
#include "main/main_session.h"
#include "mcp/mcp_history.h"
#include "mcp/mcp_media.h"
#include "settings.h"

#include <QtCore/QTimeZone>

namespace Mcp {
namespace {

constexpr auto kToolTimeout = 180 * crl::time(1000);
constexpr auto kScanBudget = 10000;
constexpr auto kPageLimit = 100;
constexpr auto kGlobalPages = 10;

using Done = Fn<void(ToolResult)>;

struct Target {
	not_null<Main::Session*> session;
	not_null<PeerData*> peer;
	not_null<Scanner*> scanner;
	QTimeZone zone;
	QString query;
	QStringList terms;
	TimeRange range;
	Filter filter;
	PeerData *sender = nullptr;
	int limit = 0;
	Done done;
	Fn<bool()> stopped;
};

struct SearchState {
	Target target;
	Fetched server;
	int64 beforeId = 0;
};

struct GlobalState {
	not_null<Main::Session*> session;
	not_null<Scanner*> scanner;
	QTimeZone zone;
	QString query;
	QString scope;
	TimeRange range;
	Cursor position;
	std::vector<Message> collected;
	QStringList notes;
	int limit = 0;
	int pages = 0;
	int total = -1;
	bool groupsOnly = false;
	bool broadcastsOnly = false;
	Done done;
	Fn<bool()> stopped;
};

struct BrowseState {
	Target target;
	std::vector<Message> collected;
	QStringList notes;
	int64 position = 0;
	int64 beforeId = 0;
	int fetched = 0;
	bool ascending = false;
};

[[nodiscard]] bool IsAbsent(const QJsonValue &value) {
	return value.isUndefined()
		|| value.isNull()
		|| (value.isString() && value.toString().trimmed().isEmpty());
}

[[nodiscard]] int64 ReadInteger(const QJsonValue &value) {
	return value.isDouble()
		? int64(value.toDouble())
		: value.toString().trimmed().toLongLong();
}

void ResolvePeer(
		not_null<Main::Session*> session,
		not_null<Scanner*> guard,
		const ChatArg &arg,
		Fn<void(PeerData*, QString)> done) {
	if (arg.username.isEmpty()) {
		done(session->data().peerLoaded(
			PeerIdFor(ParsePeerRef(arg.id))), QString());
		return;
	} else if (const auto peer = session->data().peerByUsername(
			arg.username)) {
		done(peer, QString());
		return;
	}
	session->api().request(MTPcontacts_ResolveUsername(
		MTP_flags(0),
		MTP_string(arg.username),
		MTP_string() // referer
	)).done(crl::guard(guard, [=](const MTPcontacts_ResolvedPeer &result) {
		const auto &data = result.data();
		session->data().processUsers(data.vusers());
		session->data().processChats(data.vchats());
		done(session->data().peerLoaded(peerFromMTP(data.vpeer())), QString());
	})).fail(crl::guard(guard, [=](const MTP::Error &error) {
		const auto missing = error.type().startsWith(u"USERNAME_"_q);
		done(nullptr, missing ? QString() : ErrorText(error));
	})).handleFloodErrors().send();
}

void WithChat(
		not_null<Main::Session*> session,
		not_null<Scanner*> guard,
		const QJsonValue &value,
		Done fail,
		Fn<void(not_null<PeerData*>)> ready) {
	const auto arg = ParseChatArg(value);
	if (!arg) {
		fail(ErrorResult(u"chat 参数无法识别。请传 list_chats 返回的 id"
			"（如 -1001234567890）或 @username。"_q));
		return;
	}
	const auto shown = arg->username.isEmpty()
		? QString::number(arg->id)
		: (u"@"_q + arg->username);
	if (arg->username.isEmpty()
		&& ParsePeerRef(arg->id).type == PeerRef::Type::User) {
		fail(ErrorResult(
			u"%1 是私聊，只能查询群组和频道。"_q.arg(shown)));
		return;
	}
	ResolvePeer(session, guard, *arg, [=](PeerData *peer, QString error) {
		if (!error.isEmpty()) {
			fail(ErrorResult(u"查找 %1 失败：%2"_q.arg(shown, error)));
		} else if (!peer) {
			fail(ErrorResult(
				u"没有找到聊天 %1。请先用 list_chats 查找。"_q.arg(shown)));
		} else if (!IsAllowedChat(peer)) {
			fail(ErrorResult(
				u"%1 是私聊或机器人，只能查询群组和频道。"_q.arg(shown)));
		} else {
			ready(peer);
		}
	});
}

void WithSender(
		not_null<Main::Session*> session,
		not_null<Scanner*> guard,
		const QJsonValue &value,
		Done fail,
		Fn<void(PeerData*, uint64)> ready) {
	if (IsAbsent(value)) {
		ready(nullptr, 0);
		return;
	}
	const auto arg = ParseChatArg(value);
	if (!arg) {
		fail(ErrorResult(
			u"sender 参数无法识别。请传用户 id 或 @username。"_q));
		return;
	} else if (arg->username.isEmpty()) {
		const auto id = PeerIdFor(ParsePeerRef(arg->id));
		ready(session->data().peerLoaded(id), id.value);
		return;
	}
	const auto username = arg->username;
	ResolvePeer(session, guard, *arg, [=](PeerData *peer, QString error) {
		if (!error.isEmpty()) {
			fail(ErrorResult(u"查找 @%1 失败：%2"_q.arg(username, error)));
		} else if (!peer) {
			fail(ErrorResult(u"没有找到发送者 @%1。"_q.arg(username)));
		} else {
			ready(peer, peer->id.value);
		}
	});
}

[[nodiscard]] ResultHeader HeaderFor(const Target &target) {
	return {
		.chat = DescribeChat(target.peer),
		.query = target.query,
		.range = target.range,
	};
}

void ListChats(
		not_null<Main::Session*> session,
		const QJsonObject &args,
		Done done) {
	auto query = args.value(u"query"_q).toString().trimmed();
	if (query.startsWith(QChar('@'))) {
		query = query.mid(1);
	}
	const auto limit = ParseLimit(
		args,
		u"limit"_q,
		kListChatsLimit,
		kListChatsMax);
	auto &owner = session->data();
	auto seen = base::flat_set<not_null<PeerData*>>();
	auto chats = std::vector<ChatInfo>();
	auto total = 0;
	const auto collect = [&](not_null<Dialogs::MainList*> list) {
		for (const auto &row : *list->indexed()) {
			const auto history = row->history();
			if (!history) {
				continue;
			}
			const auto peer = history->peer;
			if (!IsAllowedChat(peer) || !seen.emplace(peer).second) {
				continue;
			} else if (!query.isEmpty()
				&& !peer->name().contains(query, Qt::CaseInsensitive)
				&& !peer->username().contains(query, Qt::CaseInsensitive)) {
				continue;
			}
			++total;
			if (int(chats.size()) < limit) {
				chats.push_back(DescribeChat(peer));
			}
		}
	};
	collect(owner.chatsList());
	const auto archive = owner.folderLoaded(Data::Folder::kId);
	if (archive) {
		collect(archive->chatsList());
	}
	const auto complete = owner.chatsListLoaded()
		&& (!archive || owner.chatsListLoaded(archive));
	done(TextResult(FormatChatList(chats, total, complete)));
}

[[nodiscard]] QString MigratedNote(not_null<PeerData*> peer) {
	const auto legacy = peer->migrateFrom();
	return legacy
		? (u"这个超级群由普通群升级而来，升级前的消息在旧群里，"
			"可以用 chat=%1 再查。"_q.arg(BotApiId(RefFor(legacy->id))))
		: QString();
}

[[nodiscard]] Scanner::Fetch HistoryFetch(
		not_null<Main::Session*> session,
		not_null<PeerData*> peer) {
	return [=](HistoryPage page, FetchDone done) {
		RequestHistory(session, peer, page, std::move(done));
	};
}

void RunSearch(std::shared_ptr<SearchState> state) {
	const auto &target = state->target;
	const auto &range = target.range;
	RequestSearch(target.session, target.peer, SearchPage{
		.query = target.query,
		.from = target.sender,
		.topicId = target.filter.topicId,
		// Server bounds are exclusive; exact bounds are applied locally.
		.minDate = range.from ? (range.from - 1) : 0,
		.maxDate = range.till ? (range.till + 1) : 0,
		.offsetId = state->beforeId,
		.limit = std::min(target.limit, kPageLimit),
	}, crl::guard(target.scanner, [=](Fetched server) {
		if (state->target.stopped()) {
			return;
		} else if (server.floodWait) {
			state->target.done(ErrorResult(server.error));
			return;
		}
		state->server = std::move(server);
		const auto &current = state->target;
		current.scanner->scan({
			.key = { current.session->uniqueId(), current.peer->id.value },
			.fetch = HistoryFetch(current.session, current.peer),
			.stopped = current.stopped,
			.from = current.range.from,
			.till = current.range.till,
			.beforeId = state->beforeId,
			.budget = kScanBudget,
		}, [=](Scanner::Result scan) {
			const auto &target = state->target;
			const auto &server = state->server;
			auto header = HeaderFor(target);
			if (const auto note = MigratedNote(target.peer)
				; scan.reachedStart && !note.isEmpty()) {
				header.notes.push_back(note);
			}
			target.done(SearchResult(std::move(header), {
				.range = target.range,
				.filter = target.filter,
				.terms = target.terms,
				.beforeId = state->beforeId,
				.limit = target.limit,
			}, {
				.server = server.entries,
				.serverError = server.error,
				.serverTotal = server.total,
				.scan = std::move(scan),
			}, target.zone));
		});
	}));
}

void FinishBrowse(const std::shared_ptr<BrowseState> &state, Cursor next) {
	const auto &target = state->target;
	auto header = HeaderFor(target);
	auto list = std::move(state->collected);
	if (!state->ascending) {
		ranges::reverse(list);
	}
	header.found = int(list.size());
	header.nextCursor = SerializeCursor(next);
	header.notes = std::move(state->notes);
	state->target.done(TextResult(FormatResult(header, list, target.zone)));
}

void BrowseStep(std::shared_ptr<BrowseState> state);

void BrowseReceived(
		const std::shared_ptr<BrowseState> &state,
		Fetched fetched) {
	const auto &target = state->target;
	const auto ascending = state->ascending;
	const auto kind = ascending ? Cursor::Kind::After : Cursor::Kind::Before;
	const auto resume = Cursor{
		.kind = state->position ? kind : Cursor::Kind::None,
		.id = state->position,
	};
	if (!fetched.error.isEmpty()) {
		if (state->collected.empty()) {
			target.done(ErrorResult(fetched.error));
		} else {
			state->notes.push_back(fetched.error);
			FinishBrowse(state, resume);
		}
		return;
	} else if (!fetched.received) {
		if (const auto note = MigratedNote(target.peer)
			; !ascending && !note.isEmpty()) {
			state->notes.push_back(note);
		}
		FinishBrowse(state, Cursor());
		return;
	}
	auto &entries = fetched.entries;
	if (ascending) {
		ranges::reverse(entries);
	}
	auto ended = false;
	for (const auto &entry : entries) {
		const auto &message = entry.message;
		if (state->position
			&& (ascending
				? (message.id <= state->position)
				: (message.id >= state->position))) {
			continue;
		} else if (state->beforeId && message.id >= state->beforeId) {
			continue;
		} else if (ascending
			? (target.range.till && message.date > target.range.till)
			: (target.range.from && message.date < target.range.from)) {
			ended = true;
			break;
		} else if (!InRange(target.range, message)
			|| !target.filter.passes(entry)) {
			continue;
		}
		state->collected.push_back(message);
		if (int(state->collected.size()) >= target.limit) {
			FinishBrowse(state, { .kind = kind, .id = message.id });
			return;
		}
	}
	state->fetched += fetched.received;
	state->position = ascending ? fetched.newestRawId : fetched.oldestRawId;
	if (ended) {
		FinishBrowse(state, Cursor());
	} else if (state->fetched >= kScanBudget) {
		state->notes.push_back(u"单次最多检查 %1 条消息，已到上限；"
			"用 cursor 继续。"_q.arg(kScanBudget));
		FinishBrowse(state, { .kind = kind, .id = state->position });
	} else {
		BrowseStep(state);
	}
}

void BrowseStep(std::shared_ptr<BrowseState> state) {
	const auto &target = state->target;
	const auto &range = target.range;
	if (target.stopped()) {
		return;
	}
	auto page = HistoryPage{ .limit = kPageLimit };
	if (state->ascending) {
		page.addOffset = -kPageLimit;
		if (state->position) {
			page.offsetId = state->position + 1;
		} else {
			page.offsetDate = range.from;
		}
	} else if (state->position) {
		page.offsetId = state->position;
	} else if (range.till) {
		page.offsetDate = range.till + 1;
	}
	RequestHistory(
		target.session,
		target.peer,
		page,
		crl::guard(target.scanner, [=](Fetched fetched) {
			BrowseReceived(state, std::move(fetched));
		}));
}

void SearchMessages(
		not_null<Main::Session*> session,
		not_null<Scanner*> scanner,
		const QJsonObject &args,
		Done done,
		Fn<bool()> stopped) {
	const auto zone = QTimeZone::systemTimeZone();
	const auto parsed = ParseTimeRange(args, zone);
	if (!parsed.error.isEmpty()) {
		done(ErrorResult(parsed.error));
		return;
	}
	const auto cursor = ParseCursor(args.value(u"cursor"_q).toString());
	if (!cursor || cursor->kind == Cursor::Kind::Global) {
		done(ErrorResult(u"cursor 无效。请原样传上一次结果头部给出的 "
			"cursor。"_q));
		return;
	}
	const auto query = args.value(u"query"_q).toString().trimmed();
	const auto terms = SplitQuery(query);
	if (!terms.isEmpty() && cursor->kind == Cursor::Kind::After) {
		done(ErrorResult(u"这个 cursor 来自不带 query 的结果，"
			"不能用在关键词搜索里。"_q));
		return;
	}
	const auto limit = ParseLimit(args, u"limit"_q, kSearchLimit, kSearchMax);
	const auto topicId = IsAbsent(args.value(u"topic_id"_q))
		? int64(0)
		: ReadInteger(args.value(u"topic_id"_q));
	const auto senderValue = args.value(u"sender"_q);
	WithChat(session, scanner, args.value(u"chat"_q), done, [=](
			not_null<PeerData*> peer) {
		WithSender(session, scanner, senderValue, done, [=](
				PeerData *sender,
				uint64 senderPeerId) {
			auto target = Target{
				.session = session,
				.peer = peer,
				.scanner = scanner,
				.zone = zone,
				.query = terms.isEmpty() ? QString() : query,
				.terms = terms,
				.range = parsed.range,
				.filter = { .senderPeerId = senderPeerId, .topicId = topicId },
				.sender = sender,
				.limit = limit,
				.done = done,
				.stopped = stopped,
			};
			if (!terms.isEmpty()) {
				RunSearch(std::make_shared<SearchState>(SearchState{
					.target = std::move(target),
					.beforeId = cursor->id,
				}));
				return;
			}
			const auto ascending = (cursor->kind == Cursor::Kind::After)
				|| (cursor->kind == Cursor::Kind::None && parsed.range.from);
			auto state = std::make_shared<BrowseState>(BrowseState{
				.target = std::move(target),
				.position = cursor->id,
				.beforeId = (cursor->kind == Cursor::Kind::Before)
					? cursor->id
					: 0,
				.ascending = ascending,
			});
			if (!ascending && cursor->kind == Cursor::Kind::None) {
				state->notes.push_back(u"没给开始时间：返回时间段末尾最近的消息，"
					"更早的用 cursor 往前翻。"_q);
			}
			BrowseStep(std::move(state));
		});
	});
}

void GetMessageContext(
		not_null<Main::Session*> session,
		not_null<Scanner*> scanner,
		const QJsonObject &args,
		Done done) {
	const auto messageId = ReadInteger(args.value(u"message_id"_q));
	if (messageId <= 0) {
		done(ErrorResult(u"message_id 必须是正整数。"_q));
		return;
	}
	const auto before = ParseLimit(
		args,
		u"before"_q,
		kContextLimit,
		kContextMax);
	const auto after = ParseLimit(args, u"after"_q, kContextLimit, kContextMax);
	const auto zone = QTimeZone::systemTimeZone();
	WithChat(session, scanner, args.value(u"chat"_q), done, [=](
			not_null<PeerData*> peer) {
		RequestHistory(session, peer, HistoryPage{
			.offsetId = messageId + 1,
			.addOffset = -after,
			.limit = before + after + 1,
		}, crl::guard(scanner, [=](Fetched fetched) {
			if (!fetched.error.isEmpty()) {
				done(ErrorResult(fetched.error));
				return;
			}
			auto list = std::vector<Message>();
			auto found = false;
			for (auto &entry : fetched.entries) {
				found = found || (entry.message.id == messageId);
				list.push_back(std::move(entry.message));
			}
			ranges::sort(list, ranges::less(), &Message::id);
			auto header = ResultHeader{ .chat = DescribeChat(peer) };
			header.found = int(list.size());
			header.notes.push_back(found
				? u"消息 #%1 和它之前最多 %2 条、之后最多 %3 条。"_q
					.arg(messageId)
					.arg(before)
					.arg(after)
				: u"没有找到消息 #%1（可能已删除或是服务消息），"
					"下面是它附近的消息。"_q.arg(messageId));
			if (peer->isForum()) {
				header.notes.push_back(u"这是论坛：前后消息按 id 相邻，"
					"可能来自不同话题，看每条的「话题 #」。"_q);
			}
			done(TextResult(FormatResult(header, list, zone)));
		}));
	});
}

void FinishGlobal(const std::shared_ptr<GlobalState> &state, Cursor next) {
	auto list = std::move(state->collected);
	ranges::sort(list, [](const Message &a, const Message &b) {
		return (a.date != b.date) ? (a.date < b.date) : (a.id < b.id);
	});
	auto header = ResultHeader{
		.scope = state->scope,
		.query = state->query,
		.nextCursor = SerializeCursor(next),
		.notes = std::move(state->notes),
		.range = state->range,
		.found = int(list.size()),
		.serverHits = int(list.size()),
	};
	if (state->total >= 0) {
		header.notes.push_back(
			u"服务器估计共有 %1 条匹配。"_q.arg(state->total));
	}
	state->done(TextResult(FormatResult(header, list, state->zone)));
}

void GlobalStep(std::shared_ptr<GlobalState> state);

void GlobalReceived(
		const std::shared_ptr<GlobalState> &state,
		Fetched fetched) {
	if (!fetched.error.isEmpty()) {
		if (state->collected.empty()) {
			state->done(ErrorResult(fetched.error));
		} else {
			state->notes.push_back(fetched.error);
			FinishGlobal(state, state->position);
		}
		return;
	} else if (!state->pages) {
		state->total = fetched.total;
	}
	auto &owner = state->session->data();
	for (auto &entry : fetched.entries) {
		const auto peer = owner.peerLoaded(PeerId(entry.chatPeerId));
		if (!peer
			|| !IsAllowedChat(peer)
			|| !InRange(state->range, entry.message)) {
			continue;
		}
		entry.message.chatTitle = peer->name();
		state->collected.push_back(std::move(entry.message));
	}
	++state->pages;
	// Same rule as the dialogs search: an unchanged rate means the end.
	const auto finished = !fetched.received
		|| (fetched.total < 0)
		|| !fetched.nextRate
		|| (fetched.nextRate == state->position.rate);
	if (finished) {
		FinishGlobal(state, Cursor());
		return;
	}
	state->position = Cursor{
		.kind = Cursor::Kind::Global,
		.id = fetched.lastRawId,
		.peer = BotApiId(RefFor(PeerId(fetched.lastRawPeer))),
		.rate = fetched.nextRate,
	};
	if (int(state->collected.size()) >= state->limit) {
		FinishGlobal(state, state->position);
	} else if (state->pages >= kGlobalPages) {
		state->notes.push_back(u"单次最多请求 %1 页，已到上限；"
			"用 cursor 继续。"_q.arg(kGlobalPages));
		FinishGlobal(state, state->position);
	} else {
		GlobalStep(state);
	}
}

void GlobalStep(std::shared_ptr<GlobalState> state) {
	if (state->stopped()) {
		return;
	}
	const auto &position = state->position;
	const auto offsetPeer = position.peer
		? state->session->data().peerLoaded(
			PeerIdFor(ParsePeerRef(position.peer)))
		: nullptr;
	if (position.peer && !offsetPeer) {
		state->done(ErrorResult(u"cursor 指向的聊天不在本地，无法继续翻页；"
			"请不带 cursor 重新搜索。"_q));
		return;
	}
	const auto &range = state->range;
	const auto remaining = state->limit - int(state->collected.size());
	RequestGlobal(state->session, GlobalPage{
		.query = state->query,
		.offsetPeer = offsetPeer,
		.minDate = range.from ? (range.from - 1) : 0,
		.maxDate = range.till ? (range.till + 1) : 0,
		.offsetId = position.id,
		.offsetRate = position.rate,
		.limit = std::min(remaining, kPageLimit),
		.groupsOnly = state->groupsOnly,
		.broadcastsOnly = state->broadcastsOnly,
	}, crl::guard(state->scanner, [=](Fetched fetched) {
		GlobalReceived(state, std::move(fetched));
	}));
}

void SearchGlobal(
		not_null<Main::Session*> session,
		not_null<Scanner*> scanner,
		const QJsonObject &args,
		Done done,
		Fn<bool()> stopped) {
	const auto query = args.value(u"query"_q).toString().trimmed();
	if (query.isEmpty()) {
		done(ErrorResult(u"query 不能为空。"_q));
		return;
	}
	const auto zone = QTimeZone::systemTimeZone();
	const auto parsed = ParseTimeRange(args, zone);
	if (!parsed.error.isEmpty()) {
		done(ErrorResult(parsed.error));
		return;
	}
	const auto cursor = ParseCursor(args.value(u"cursor"_q).toString());
	if (!cursor
		|| (cursor->kind != Cursor::Kind::None
			&& cursor->kind != Cursor::Kind::Global)) {
		done(ErrorResult(u"cursor 无效。请原样传上一次 search_global "
			"结果头部给出的 cursor。"_q));
		return;
	}
	const auto type = IsAbsent(args.value(u"type"_q))
		? u"all"_q
		: args.value(u"type"_q).toString();
	const auto scope = (type == u"all"_q)
		? u"全部群组和频道"_q
		: (type == u"groups"_q)
		? u"群组"_q
		: (type == u"channels"_q)
		? u"频道"_q
		: QString();
	if (scope.isEmpty()) {
		done(ErrorResult(u"type 只能是 all、groups 或 channels。"_q));
		return;
	}
	GlobalStep(std::make_shared<GlobalState>(GlobalState{
		.session = session,
		.scanner = scanner,
		.zone = zone,
		.query = query,
		.scope = scope,
		.range = parsed.range,
		.position = *cursor,
		.notes = {
			u"只用了 Telegram 服务器搜索：中文关键词可能漏；"
				"指定聊天后可以用 search_messages 做本地扫描。"_q,
		},
		.limit = ParseLimit(args, u"limit"_q, kSearchLimit, kSearchMax),
		.groupsOnly = (type == u"groups"_q),
		.broadcastsOnly = (type == u"channels"_q),
		.done = std::move(done),
		.stopped = std::move(stopped),
	}));
}

void DownloadMediaTool(
		not_null<Main::Session*> session,
		not_null<Scanner*> scanner,
		const QJsonObject &args,
		Done done) {
	const auto messageId = ReadInteger(args.value(u"message_id"_q));
	if (messageId <= 0) {
		done(ErrorResult(u"message_id 必须是正整数。"_q));
		return;
	}
	WithChat(session, scanner, args.value(u"chat"_q), done, [=](
			not_null<PeerData*> peer) {
		const auto chatId = BotApiId(RefFor(peer->id));
		const auto withItem = [=](HistoryItem *item) {
			if (!item || item->isService()) {
				done(ErrorResult(u"没有找到消息 #%1。"_q.arg(messageId)));
				return;
			}
			const auto entry = ConvertItem(item);
			const auto &media = entry.message.media;
			if (!media) {
				done(ErrorResult(
					u"消息 #%1 里没有图片或文件。"_q.arg(messageId)));
				return;
			} else if (const auto refusal = DownloadRefusal(*media)
				; !refusal.isEmpty()) {
				done(ErrorResult(refusal));
				return;
			}
			const auto directory = cWorkingDir()
				+ u"mcp-media/"_q
				+ QString::number(chatId);
			DownloadMedia(item, *media, directory, done);
		};
		const auto id = FullMsgId(peer->id, MsgId(messageId));
		if (const auto item = session->data().message(id)) {
			withItem(item);
			return;
		}
		session->api().requestMessageData(
			peer,
			MsgId(messageId),
			crl::guard(scanner, [=] {
				withItem(session->data().message(id));
			}));
	});
}

} // namespace

struct Tools::Running {
	Done done;
	bool stopped = false;
};

Tools::Tools() : _scanner(std::make_unique<Scanner>()) {
}

Tools::~Tools() = default;

uint64 Tools::call(ToolCall call, Fn<void(ToolResult)> done) {
	return _queue.push([=](uint64 id) {
		start(id, call, done);
	});
}

void Tools::cancel(uint64 id) {
	if (const auto i = _calls.find(id); i != end(_calls)) {
		i->second->stopped = true;
		i->second->done = nullptr;
	}
	finish(id);
}

void Tools::finish(uint64 id) {
	_calls.remove(id);
	_queue.done(id);
}

void Tools::start(uint64 id, ToolCall call, Fn<void(ToolResult)> done) {
	const auto running = std::make_shared<Running>(Running{
		.done = std::move(done),
	});
	_calls.emplace(id, running);
	const auto answer = [=, weak = base::make_weak(this)](ToolResult result) {
		if (running->stopped) {
			return;
		}
		running->stopped = true;
		if (const auto callback = base::take(running->done)) {
			callback(std::move(result));
		}
		if (const auto strong = weak.get()) {
			strong->finish(id);
		}
	};
	const auto stopped = [=] {
		return running->stopped;
	};
	base::call_delayed(kToolTimeout, this, [=] {
		answer(ErrorResult(u"处理超过 %1 秒还没完成，已停止。"
			"可能是网络断开或时间段太大，请稍后再试。"_q.arg(
				kToolTimeout / 1000)));
	});
	if (Core::App().passcodeLocked()) {
		answer(ErrorResult(u"Yurigram 已锁定（本地密码），解锁后再试。"_q));
		return;
	} else if (const auto wait = FloodWaitLeft()) {
		answer(ErrorResult(
			u"Telegram 限流，需要等待 %1 秒后再试。"_q.arg(wait)));
		return;
	}
	const auto session = Core::App().activeAccount().maybeSession();
	if (!session) {
		answer(ErrorResult(u"Yurigram 没有登录。"_q));
		return;
	}
	const auto &args = call.arguments;
	const auto scanner = _scanner.get();
	if (call.name == u"list_chats"_q) {
		ListChats(session, args, answer);
	} else if (call.name == u"search_messages"_q) {
		SearchMessages(session, scanner, args, answer, stopped);
	} else if (call.name == u"get_message_context"_q) {
		GetMessageContext(session, scanner, args, answer);
	} else if (call.name == u"search_global"_q) {
		SearchGlobal(session, scanner, args, answer, stopped);
	} else if (call.name == u"download_media"_q) {
		DownloadMediaTool(session, scanner, args, answer);
	} else {
		answer(ErrorResult(u"未知工具：%1。"_q.arg(call.name)));
	}
}

} // namespace Mcp
