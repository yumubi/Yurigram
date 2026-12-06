/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mcp/mcp_core_args.h"
#include "mcp/mcp_core_http.h"
#include "mcp/mcp_core_protocol.h"
#include "mcp/mcp_core_scan.h"
#include "mcp/mcp_core_text.h"
#include "tests/test_named_checks.hpp"

#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>

namespace {

using Test::NamedChecks::Check;

[[nodiscard]] QTimeZone Beijing() {
	return QTimeZone(8 * 3600);
}

[[nodiscard]] QJsonObject Json(const char *text) {
	return QJsonDocument::fromJson(QByteArray(text)).object();
}

[[nodiscard]] QString Expect(
		const QString &what,
		const QString &got,
		const QString &expected) {
	return (got == expected)
		? QString()
		: (what + u": got '"_q + got + u"', expected '"_q + expected + u"'"_q);
}

[[nodiscard]] QString Expect(const QString &what, int64 got, int64 expected) {
	return Expect(what, QString::number(got), QString::number(expected));
}

QString CheckDateOnlyBounds() {
	const auto range = Mcp::ParseTimeRange(
		Json(R"({"from":"2026-12-01","to":"2026-12-01"})"),
		Beijing());
	return Test::NamedChecks::FirstFailure({
		Expect(u"error"_q, range.error, QString()),
		Expect(u"from"_q, range.range.from, 1796054400),
		Expect(u"till includes the whole day"_q, range.range.till, 1796140799),
	});
}

QString CheckExplicitOffsets() {
	const auto zone = Beijing();
	return Test::NamedChecks::FirstFailure({
		Expect(
			u"+08:00"_q,
			Mcp::ParseTimeBound(u"2026-12-01T10:00:00+08:00"_q, false, zone)
				.value_or(-1),
			1796090400),
		Expect(
			u"Z ignores zone"_q,
			Mcp::ParseTimeBound(u"2026-12-01T10:00:00Z"_q, false, zone)
				.value_or(-1),
			1796119200),
	});
}

QString CheckZoneFallback() {
	return Test::NamedChecks::FirstFailure({
		Expect(
			u"no offset uses +08:00 zone"_q,
			Mcp::ParseTimeBound(
				u"2026-12-01T10:00:00"_q,
				true,
				Beijing()).value_or(-1),
			1796090400),
		Expect(
			u"no offset uses UTC zone"_q,
			Mcp::ParseTimeBound(
				u"2026-12-01T10:00:00"_q,
				false,
				QTimeZone(QTimeZone::UTC)).value_or(-1),
			1796119200),
		Expect(
			u"space separator"_q,
			Mcp::ParseTimeBound(
				u"2026-12-01 10:30"_q,
				false,
				Beijing()).value_or(-1),
			1796092200),
	});
}

QString CheckBadTimes() {
	const auto zone = Beijing();
	const auto bad = [&](const char *text) {
		const auto range = Mcp::ParseTimeRange(Json(text), zone);
		return range.error.isEmpty()
			? (u"accepted "_q + QString::fromUtf8(text))
			: QString();
	};
	return Test::NamedChecks::FirstFailure({
		bad(R"({"from":"2026-13-01"})"),
		bad(R"({"from":"yesterday"})"),
		bad(R"({"to":"2026-12-01T25:00:00"})"),
		bad(R"({"from":20261201})"),
		bad(R"({"from":"2026-12-02","to":"2026-12-01"})"),
		Expect(
			u"absent bounds"_q,
			Mcp::ParseTimeRange(Json("{}"), zone).range.till,
			0),
	});
}

QString CheckLimit() {
	const auto limit = [](const char *text) {
		return Mcp::ParseLimit(Json(text), u"limit"_q, 100, 500);
	};
	return Test::NamedChecks::FirstFailure({
		Expect(u"default"_q, limit("{}"), 100),
		Expect(u"string ignored"_q, limit(R"({"limit":"7"})"), 100),
		Expect(u"kept"_q, limit(R"({"limit":42})"), 42),
		Expect(u"clamped to max"_q, limit(R"({"limit":5000})"), 500),
		Expect(u"zero raised to one"_q, limit(R"({"limit":0})"), 1),
	});
}

QString CheckPorts() {
	const auto port = [](const QString &value) {
		const auto result = Mcp::ParsePort(value);
		return result ? QString::number(*result) : u"none"_q;
	};
	return Test::NamedChecks::FirstFailure({
		Expect(u"default"_q, port(u"18765"_q), u"18765"_q),
		Expect(u"spaces"_q, port(u" 8080 "_q), u"8080"_q),
		Expect(u"lowest"_q, port(u"1024"_q), u"1024"_q),
		Expect(u"highest"_q, port(u"65535"_q), u"65535"_q),
		Expect(u"privileged"_q, port(u"80"_q), u"none"_q),
		Expect(u"too big"_q, port(u"65536"_q), u"none"_q),
		Expect(u"not a number"_q, port(u"80a"_q), u"none"_q),
		Expect(u"empty"_q, port(QString()), u"none"_q),
	});
}

QString CheckCursorRoundTrip() {
	const auto roundTrip = [](Mcp::Cursor cursor) {
		const auto text = Mcp::SerializeCursor(cursor);
		const auto parsed = Mcp::ParseCursor(text);
		if (!parsed) {
			return u"failed to parse "_q + text;
		} else if (parsed->kind != cursor.kind
			|| parsed->id != cursor.id
			|| parsed->peer != cursor.peer
			|| parsed->rate != cursor.rate) {
			return u"changed in round trip: "_q + text;
		}
		return QString();
	};
	using Kind = Mcp::Cursor::Kind;
	return Test::NamedChecks::FirstFailure({
		roundTrip({ .kind = Kind::Before, .id = 4567 }),
		roundTrip({ .kind = Kind::After, .id = 1 }),
		roundTrip({
			.kind = Kind::Global,
			.id = 99,
			.peer = -1001234567890,
			.rate = 1796054400,
		}),
		Expect(
			u"empty is none"_q,
			int(Mcp::ParseCursor(QString())->kind),
			int(Kind::None)),
	});
}

QString CheckCursorGarbage() {
	const auto garbage = [](const QString &text) {
		return Mcp::ParseCursor(text)
			? (u"accepted cursor "_q + text)
			: QString();
	};
	return Test::NamedChecks::FirstFailure({
		garbage(u"x.1"_q),
		garbage(u"b"_q),
		garbage(u"b.0"_q),
		garbage(u"b.12abc"_q),
		garbage(u"g.1.2"_q),
		garbage(u"a.1.2"_q),
	});
}


[[nodiscard]] Mcp::Message Reply() {
	return {
		.senderName = u"张三"_q,
		.senderUsername = u"zhangsan"_q,
		.text = u"我们后来换成了 deadpool，连接池按 worker 分开就好了"_q,
		.forwardFrom = u"Rust 周报"_q,
		.media = Mcp::MediaInfo{
			.kind = u"图片"_q,
			.name = u"benchmark.png"_q,
			.size = 319488,
		},
		.id = 4567,
		.date = 1794489000,
		.senderId = 123456,
		.replyToId = 4560,
		.hitServer = true,
		.hitScan = true,
	};
}

QString CheckMatching() {
	const auto message = Reply();
	const auto matches = [&](const QString &query) {
		return Mcp::Matches(message, Mcp::SplitQuery(query));
	};
	const auto expect = [&](const QString &query, bool expected) {
		return (matches(query) == expected)
			? QString()
			: (u"query '"_q + query + u"' expected "_q
				+ (expected ? u"match"_q : u"no match"_q));
	};
	auto mediaOnly = Mcp::Message{
		.media = Mcp::MediaInfo{ .kind = u"文件"_q, .name = u"benchmark.png"_q },
	};
	return Test::NamedChecks::FirstFailure({
		expect(u"连接池"_q, true),
		expect(u"按 worker"_q, true),
		expect(u"连接池 deadpool"_q, true),
		expect(u"连接池　DEADPOOL"_q, true),
		expect(u"连接池 mysql"_q, false),
		expect(u"线程池"_q, false),
		expect(u"   "_q, true),
		Mcp::Matches(mediaOnly, Mcp::SplitQuery(u"BENCHMARK"_q))
			? QString()
			: u"file name not matched"_q,
	});
}

QString CheckSizes() {
	return Test::NamedChecks::FirstFailure({
		Expect(u"bytes"_q, Mcp::FormatSize(900), u"900 B"_q),
		Expect(u"kilobytes"_q, Mcp::FormatSize(319488), u"312 KB"_q),
		Expect(u"megabytes"_q, Mcp::FormatSize(1258291), u"1.2 MB"_q),
		Expect(u"gigabytes"_q, Mcp::FormatSize(3221225472LL), u"3.0 GB"_q),
	});
}

QString CheckDownloadRefusal() {
	const auto media = [](int64 size, bool isProtected) {
		return Mcp::MediaInfo{
			.kind = u"视频"_q,
			.name = u"demo.mp4"_q,
			.size = size,
			.isProtected = isProtected,
		};
	};
	constexpr auto kLimit = int64(50) * 1024 * 1024;
	return Test::NamedChecks::FirstFailure({
		Expect(
			u"at the limit"_q,
			Mcp::DownloadRefusal(media(kLimit, false)),
			QString()),
		Expect(
			u"over the limit"_q,
			Mcp::DownloadRefusal(media(kLimit + 1, false)),
			u"文件 demo.mp4 有 50.0 MB，超过 50 MB 的下载上限。"_q),
		Expect(
			u"protected"_q,
			Mcp::DownloadRefusal(media(10, true)),
			u"这个聊天开启了「禁止保存内容」，不能下载。"_q),
	});
}

QString CheckMediaFileNames() {
	return Test::NamedChecks::FirstFailure({
		Expect(
			u"plain"_q,
			Mcp::MediaFileName(4567, u"benchmark.png"_q, u"png"_q),
			u"4567_benchmark.png"_q),
		Expect(
			u"directories dropped"_q,
			Mcp::MediaFileName(12, u"../../etc/passwd"_q, QString()),
			u"12_passwd"_q),
		Expect(
			u"reserved characters"_q,
			Mcp::MediaFileName(12, u"a\\b:c*?.txt"_q, QString()),
			u"12_b_c__.txt"_q),
		Expect(
			u"empty name uses suffix"_q,
			Mcp::MediaFileName(7, QString(), u"jpg"_q),
			u"7.jpg"_q),
		Expect(
			u"empty name without suffix"_q,
			Mcp::MediaFileName(7, QString(), QString()),
			u"7"_q),
		Expect(
			u"dots only"_q,
			Mcp::MediaFileName(7, u".."_q, u"bin"_q),
			u"7.bin"_q),
	});
}

QString CheckSettingsText() {
	return Test::NamedChecks::FirstFailure({
		Expect(
			u"claude command"_q,
			Mcp::ClaudeAddCommand(18765, "abc123"),
			u"claude mcp add --transport http yurigram "
				"http://127.0.0.1:18765/mcp "
				"--header \"Authorization: Bearer abc123\""_q),
		Expect(
			u"masked token"_q,
			Mcp::MaskToken("0123456789abcdef"),
			u"0123…cdef"_q),
		Expect(u"short token"_q, Mcp::MaskToken("abcdefgh"), u"••••"_q),
		Expect(u"no token"_q, Mcp::MaskToken(QByteArray()), QString()),
	});
}

QString CheckMediaLines() {
	return Test::NamedChecks::FirstFailure({
		Expect(
			u"protected hides path"_q,
			Mcp::FormatMedia({
				.kind = u"文件"_q,
				.name = u"spec.pdf"_q,
				.localPath = u"/tmp/spec.pdf"_q,
				.size = 1258291,
				.isProtected = true,
			}),
			u"[文件：spec.pdf，文件，1.2 MB，禁止保存，不能下载]"_q),
		Expect(
			u"downloaded photo"_q,
			Mcp::FormatMedia({
				.kind = u"图片"_q,
				.localPath = u"/Users/a/mcp-media/1/2.jpg"_q,
			}),
			u"[图片，已下载：/Users/a/mcp-media/1/2.jpg]"_q),
	});
}

QString CheckChatResult() {
	const auto header = Mcp::ResultHeader{
		.chat = Mcp::ChatInfo{
			.title = u"Rust 中文社区"_q,
			.kind = u"超级群"_q,
			.linkTemplate = u"https://t.me/c/1234567890/<消息 id>"_q,
			.id = -1001234567890,
		},
		.query = u"连接池"_q,
		.nextCursor = u"b.4560"_q,
		.range = { .from = 1793462400, .till = 1796054399 },
		.scannedUntil = 1793462400,
		.found = 2,
		.serverHits = 1,
		.scanHits = 2,
		.scanComplete = true,
	};
	const auto first = Mcp::Message{
		.senderName = u"李四"_q,
		.senderUsername = u"lisi"_q,
		.text = u"sqlx 的连接池在 tokio 多运行时下会出问题"_q,
		.id = 4560,
		.date = 1794488580,
		.senderId = 223344,
		.hitScan = true,
	};
	const auto expected = QString::fromUtf8(
R"(聊天：Rust 中文社区（超级群，id -1001234567890）
时间段：2026-11-01 00:00 ~ 2026-11-30 23:59（+08:00）
关键词：连接池  命中 2 条（服务器 1，扫描 2）
本地扫描：已扫描到 2026-11-01 00:00，时间段已全部扫描
还有更多，继续请传 cursor：b.4560
链接：https://t.me/c/1234567890/<消息 id>

#4560 2026-11-12 21:03 李四 (@lisi, id 223344) [命中：扫描]
sqlx 的连接池在 tokio 多运行时下会出问题

#4567 2026-11-12 21:10 张三 (@zhangsan, id 123456) 回复 #4560 转发自 Rust 周报 [命中：服务器、扫描]
我们后来换成了 deadpool，连接池按 worker 分开就好了
[文件：benchmark.png，图片，312 KB，未下载])");
	return Expect(
		u"result"_q,
		Mcp::FormatResult(header, { first, Reply() }, Beijing()),
		expected);
}

QString CheckGlobalEmptyResult() {
	const auto header = Mcp::ResultHeader{
		.scope = u"所有群组和频道"_q,
		.query = u"deadpool"_q,
		.notes = { u"只用了服务器搜索，中文关键词可能漏掉。"_q },
		.serverHits = 0,
	};
	const auto expected = QString::fromUtf8(
R"(范围：所有群组和频道
时间段：不限
关键词：deadpool  命中 0 条（服务器 0）
没有更多了
只用了服务器搜索，中文关键词可能漏掉。

（没有找到消息）)");
	return Expect(
		u"result"_q,
		Mcp::FormatResult(header, {}, Beijing()),
		expected);
}

QString CheckPartialScanAndNoQuery() {
	const auto header = Mcp::ResultHeader{
		.chat = Mcp::ChatInfo{
			.title = u"频道"_q,
			.kind = u"频道"_q,
			.username = u"news"_q,
			.id = -1009,
		},
		.range = { .till = 1796054399 },
		.scannedUntil = 1794488580,
		.found = 0,
		.scanHits = 0,
	};
	const auto expected = QString::fromUtf8(
R"(聊天：频道（频道，id -1009，@news）
时间段：最早 ~ 2026-11-30 23:59（+08:00）
关键词：无，按时间返回  共 0 条
本地扫描：已扫描到 2026-11-12 21:03，更早的消息还没扫描
没有更多了

（没有找到消息）)");
	return Expect(
		u"result"_q,
		Mcp::FormatResult(header, {}, Beijing()),
		expected);
}


[[nodiscard]] QByteArray PostRequest(
		const QByteArray &body,
		const QByteArray &extraHeaders = QByteArray()) {
	return "POST /mcp HTTP/1.1\r\n"
		"Host: 127.0.0.1:18765\r\n"
		"Content-Type: application/json\r\n"
		"content-LENGTH: " + QByteArray::number(body.size()) + "\r\n"
		+ extraHeaders
		+ "\r\n"
		+ body;
}

QString CheckHttpSplitPacket() {
	const auto full = PostRequest(R"({"jsonrpc":"2.0","id":1,"method":"ping"})");
	const auto half = Mcp::Http::ParseRequest(full.left(full.size() - 5), 1024);
	const auto done = Mcp::Http::ParseRequest(full, 1024);
	return Test::NamedChecks::FirstFailure({
		Expect(u"half status"_q, int(half.status), int(Mcp::Http::ParseStatus::Incomplete)),
		Expect(u"full status"_q, int(done.status), int(Mcp::Http::ParseStatus::Complete)),
		Expect(u"consumed"_q, done.consumed, full.size()),
		Expect(
			u"body"_q,
			QString::fromUtf8(done.request.body),
			u"{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"ping\"}"_q),
		Expect(
			u"header lookup"_q,
			QString::fromUtf8(done.request.header("content-type")),
			u"application/json"_q),
	});
}

QString CheckHttpPipelined() {
	const auto first = PostRequest("{}");
	const auto second = PostRequest("[1]");
	const auto both = first + second;
	const auto one = Mcp::Http::ParseRequest(both, 1024);
	const auto two = Mcp::Http::ParseRequest(both.mid(one.consumed), 1024);
	return Test::NamedChecks::FirstFailure({
		Expect(u"first consumed"_q, one.consumed, first.size()),
		Expect(u"first body"_q, QString::fromUtf8(one.request.body), u"{}"_q),
		Expect(u"second body"_q, QString::fromUtf8(two.request.body), u"[1]"_q),
	});
}

QString CheckHttpErrors() {
	const auto status = [](const QByteArray &raw) {
		const auto result = Mcp::Http::ParseRequest(raw, 1024 * 1024);
		return (result.status == Mcp::Http::ParseStatus::Error)
			? result.errorStatus
			: 0;
	};
	return Test::NamedChecks::FirstFailure({
		Expect(
			u"oversized body refused before it arrives"_q,
			status("POST /mcp HTTP/1.1\r\nContent-Length: 2000000\r\n\r\n"),
			413),
		Expect(
			u"POST without length"_q,
			status("POST /mcp HTTP/1.1\r\nHost: x\r\n\r\n{}"),
			411),
		Expect(
			u"chunked refused"_q,
			status("POST /mcp HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n"),
			411),
		Expect(u"bad request line"_q, status("HELLO\r\n\r\n"), 400),
		Expect(
			u"bad length"_q,
			status("POST /mcp HTTP/1.1\r\nContent-Length: -1\r\n\r\n"),
			400),
		Expect(
			u"header without colon"_q,
			status("POST /mcp HTTP/1.1\r\nbroken\r\n\r\n"),
			400),
		Expect(
			u"huge headers"_q,
			status(QByteArray(20000, 'a')),
			431),
	});
}

QString CheckHttpAccess() {
	using Access = Mcp::Http::Access;
	const auto token = QByteArray("s3cr3t-token");
	const auto access = [&](const QByteArray &raw) {
		const auto parsed = Mcp::Http::ParseRequest(raw, 1024);
		return int(Mcp::Http::CheckAccess(parsed.request, token));
	};
	const auto auth = QByteArray("Authorization: Bearer s3cr3t-token\r\n");
	return Test::NamedChecks::FirstFailure({
		Expect(u"no token"_q, access(PostRequest("{}")), int(Access::Unauthorized)),
		Expect(
			u"wrong token"_q,
			access(PostRequest("{}", "Authorization: Bearer s3cr3t-tokeN\r\n")),
			int(Access::Unauthorized)),
		Expect(
			u"token prefix"_q,
			access(PostRequest("{}", "Authorization: Bearer s3cr3t\r\n")),
			int(Access::Unauthorized)),
		Expect(
			u"basic scheme"_q,
			access(PostRequest("{}", "Authorization: Basic s3cr3t-token\r\n")),
			int(Access::Unauthorized)),
		Expect(u"allowed"_q, access(PostRequest("{}", auth)), int(Access::Allowed)),
		Expect(
			u"lowercase scheme"_q,
			access(PostRequest("{}", "authorization: bearer s3cr3t-token\r\n")),
			int(Access::Allowed)),
		Expect(
			u"localhost origin"_q,
			access(PostRequest("{}", auth + "Origin: http://localhost:3000\r\n")),
			int(Access::Allowed)),
		Expect(
			u"loopback origin"_q,
			access(PostRequest("{}", auth + "Origin: http://127.0.0.1\r\n")),
			int(Access::Allowed)),
		Expect(
			u"foreign origin with token"_q,
			access(PostRequest("{}", auth + "Origin: http://evil.com\r\n")),
			int(Access::Forbidden)),
		Expect(
			u"lookalike origin"_q,
			access(PostRequest("{}", auth + "Origin: http://localhost.evil.com\r\n")),
			int(Access::Forbidden)),
		Expect(
			u"null origin"_q,
			access(PostRequest("{}", auth + "Origin: null\r\n")),
			int(Access::Forbidden)),
		Expect(
			u"GET"_q,
			access("GET /mcp HTTP/1.1\r\n" + auth + "\r\n"),
			int(Access::MethodNotAllowed)),
		Expect(
			u"GET without token"_q,
			access("GET /mcp HTTP/1.1\r\n\r\n"),
			int(Access::Unauthorized)),
		Expect(
			u"other path"_q,
			access("POST /other HTTP/1.1\r\nContent-Length: 0\r\n" + auth + "\r\n"),
			int(Access::NotFound)),
		Expect(
			u"query string"_q,
			access("POST /mcp?x=1 HTTP/1.1\r\nContent-Length: 0\r\n" + auth + "\r\n"),
			int(Access::Allowed)),
	});
}

QString CheckHttpEmptyTokenNeverAllows() {
	const auto parsed = Mcp::Http::ParseRequest(
		PostRequest("{}", "Authorization: Bearer \r\n"),
		1024);
	// Built by hand: the parser trims the header, so this is the only way
	// to present an empty bearer value that matches an empty token.
	auto empty = Mcp::Http::Request{ .method = "POST", .path = "/mcp" };
	empty.headers.emplace_back("authorization", "Bearer ");
	return Test::NamedChecks::FirstFailure({
		Expect(
			u"parsed request"_q,
			int(Mcp::Http::CheckAccess(parsed.request, QByteArray())),
			int(Mcp::Http::Access::Unauthorized)),
		Expect(
			u"empty bearer value"_q,
			int(Mcp::Http::CheckAccess(empty, QByteArray())),
			int(Mcp::Http::Access::Unauthorized)),
	});
}

QString CheckHttpSerialize() {
	auto notAllowed = Mcp::Http::AccessResponse(
		Mcp::Http::Access::MethodNotAllowed);
	notAllowed.close = true;
	return Test::NamedChecks::FirstFailure({
		Expect(
			u"accepted"_q,
			QString::fromUtf8(Mcp::Http::SerializeResponse({ .status = 202 })),
			u"HTTP/1.1 202 Accepted\r\nContent-Length: 0\r\n\r\n"_q),
		Expect(
			u"json"_q,
			QString::fromUtf8(Mcp::Http::SerializeResponse(
				Mcp::Http::JsonResponse(200, "{}"))),
			u"HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n"
			"Content-Length: 2\r\n\r\n{}"_q),
		Expect(
			u"method not allowed"_q,
			QString::fromUtf8(Mcp::Http::SerializeResponse(notAllowed)),
			u"HTTP/1.1 405 Method Not Allowed\r\n"
			"Content-Type: application/json\r\n"
			"Content-Length: 26\r\n"
			"Allow: POST\r\n"
			"Connection: close\r\n\r\n"
			"{\"error\":\"Use POST /mcp.\"}"_q),
	});
}


[[nodiscard]] Mcp::Incoming Handle(const char *body) {
	return Mcp::HandleMessage(
		QByteArray(body),
		{ .name = u"yurigram"_q, .version = u"6.3.1"_q });
}

[[nodiscard]] QString ExpectJson(
		const QString &what,
		const QByteArray &got,
		const char *expected) {
	const auto left = QJsonDocument::fromJson(got);
	const auto right = QJsonDocument::fromJson(QByteArray(expected));
	return (!left.isNull() && left == right)
		? QString()
		: (what + u": got "_q + QString::fromUtf8(got));
}

[[nodiscard]] QString ExpectError(
		const QString &what,
		const char *body,
		int code) {
	const auto incoming = Handle(body);
	const auto error = QJsonDocument::fromJson(incoming.response)
		.object().value(u"error"_q).toObject();
	return (incoming.kind == Mcp::Incoming::Kind::Response
		&& error.value(u"code"_q).toInt() == code)
		? QString()
		: (what + u": got "_q + QString::fromUtf8(incoming.response));
}

QString CheckProtocolInitialize() {
	const auto known = Handle(R"({"jsonrpc":"2.0","id":1,"method":"initialize",)"
		R"("params":{"protocolVersion":"2025-06-18","capabilities":{},)"
		R"("clientInfo":{"name":"claude-code","version":"2"}}})");
	const auto unknown = Handle(R"({"jsonrpc":"2.0","id":2,"method":"initialize",)"
		R"("params":{"protocolVersion":"2099-01-01"}})");
	const auto result = QJsonDocument::fromJson(known.response)
		.object().value(u"result"_q).toObject();
	const auto fallback = QJsonDocument::fromJson(unknown.response)
		.object().value(u"result"_q).toObject();
	return Test::NamedChecks::FirstFailure({
		Expect(
			u"echoed version"_q,
			result.value(u"protocolVersion"_q).toString(),
			u"2025-06-18"_q),
		Expect(
			u"fallback version"_q,
			fallback.value(u"protocolVersion"_q).toString(),
			u"2025-11-25"_q),
		Expect(
			u"server name"_q,
			result.value(u"serverInfo"_q).toObject().value(u"name"_q).toString(),
			u"yurigram"_q),
		(result.value(u"capabilities"_q).toObject().contains(u"tools"_q)
			? QString()
			: u"tools capability missing"_q),
	});
}

QString CheckProtocolPingAndNotifications() {
	return Test::NamedChecks::FirstFailure({
		ExpectJson(
			u"ping"_q,
			Handle(R"({"jsonrpc":"2.0","id":7,"method":"ping"})").response,
			R"({"jsonrpc":"2.0","id":7,"result":{}})"),
		Expect(
			u"notification"_q,
			int(Handle(R"({"jsonrpc":"2.0","method":"notifications/initialized"})").kind),
			int(Mcp::Incoming::Kind::Accepted)),
		Expect(
			u"client response"_q,
			int(Handle(R"({"jsonrpc":"2.0","id":3,"result":{}})").kind),
			int(Mcp::Incoming::Kind::Accepted)),
	});
}

QString CheckProtocolErrors() {
	return Test::NamedChecks::FirstFailure({
		ExpectError(u"malformed"_q, "{not json", -32700),
		ExpectError(u"batch"_q, R"([{"jsonrpc":"2.0","id":1,"method":"ping"}])", -32600),
		ExpectError(u"no jsonrpc"_q, R"({"id":1,"method":"ping"})", -32600),
		ExpectError(u"object id"_q, R"({"jsonrpc":"2.0","id":{},"method":"ping"})", -32600),
		ExpectError(u"unknown method"_q, R"({"jsonrpc":"2.0","id":1,"method":"resources/list"})", -32601),
		ExpectError(
			u"unknown tool"_q,
			R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"send_message"}})",
			-32602),
		ExpectError(
			u"arguments not object"_q,
			R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"list_chats","arguments":[1]}})",
			-32602),
	});
}

QString CheckProtocolToolsList() {
	const auto tools = QJsonDocument::fromJson(
		Handle(R"({"jsonrpc":"2.0","id":1,"method":"tools/list"})").response
	).object().value(u"result"_q).toObject().value(u"tools"_q).toArray();
	auto names = QStringList();
	auto required = QStringList();
	for (const auto &tool : tools) {
		const auto object = tool.toObject();
		names.push_back(object.value(u"name"_q).toString());
		auto fields = QStringList();
		const auto list = object.value(u"inputSchema"_q).toObject()
			.value(u"required"_q).toArray();
		for (const auto &field : list) {
			fields.push_back(field.toString());
		}
		required.push_back(names.back() + u"="_q + fields.join(u","_q));
	}
	return Test::NamedChecks::FirstFailure({
		Expect(
			u"names"_q,
			names.join(u" "_q),
			u"list_chats search_messages get_message_context "
			"search_global download_media"_q),
		Expect(
			u"required"_q,
			required.join(u" "_q),
			u"list_chats= search_messages=chat "
			"get_message_context=chat,message_id search_global=query "
			"download_media=chat,message_id"_q),
	});
}

QString CheckProtocolToolCall() {
	const auto incoming = Handle(R"({"jsonrpc":"2.0","id":"abc","method":"tools/call",)"
		R"("params":{"name":"search_messages","arguments":{"chat":"@rust","query":"连接池"}}})");
	const auto noArguments = Handle(R"({"jsonrpc":"2.0","id":5,"method":"tools/call",)"
		R"("params":{"name":"list_chats"}})");
	return Test::NamedChecks::FirstFailure({
		Expect(u"kind"_q, int(incoming.kind), int(Mcp::Incoming::Kind::ToolCall)),
		Expect(u"id"_q, incoming.id.toString(), u"abc"_q),
		Expect(u"name"_q, incoming.call.name, u"search_messages"_q),
		Expect(
			u"argument"_q,
			incoming.call.arguments.value(u"query"_q).toString(),
			u"连接池"_q),
		Expect(u"no arguments kind"_q, int(noArguments.kind), int(Mcp::Incoming::Kind::ToolCall)),
	});
}

QString CheckProtocolToolResponse() {
	auto image = Mcp::TextResult(u"图片"_q);
	image.content.push_back({
		.data = QByteArray("abc"),
		.mimeType = u"image/jpeg"_q,
		.type = Mcp::ToolContent::Type::Image,
	});
	return Test::NamedChecks::FirstFailure({
		ExpectJson(
			u"text"_q,
			Mcp::ToolResponse(3, Mcp::TextResult(u"hi"_q)),
			R"({"jsonrpc":"2.0","id":3,"result":{"content":[{"type":"text","text":"hi"}],"isError":false}})"),
		ExpectJson(
			u"error"_q,
			Mcp::ToolResponse(u"x"_q, Mcp::ErrorResult(u"bad"_q)),
			R"({"jsonrpc":"2.0","id":"x","result":{"content":[{"type":"text","text":"bad"}],"isError":true}})"),
		ExpectJson(
			u"image"_q,
			Mcp::ToolResponse(4, image),
			R"({"jsonrpc":"2.0","id":4,"result":{"content":[{"type":"text","text":"图片"},{"type":"image","data":"YWJj","mimeType":"image/jpeg"}],"isError":false}})"),
	});
}


QString CheckPeerRefs() {
	using Type = Mcp::PeerRef::Type;
	const auto describe = [](Mcp::PeerRef ref) {
		return QString::number(int(ref.type)) + u":"_q + QString::number(ref.bare);
	};
	return Test::NamedChecks::FirstFailure({
		Expect(
			u"channel"_q,
			describe(Mcp::ParsePeerRef(-1001234567890)),
			QString::number(int(Type::Channel)) + u":1234567890"_q),
		Expect(
			u"basic group"_q,
			describe(Mcp::ParsePeerRef(-4567)),
			QString::number(int(Type::Chat)) + u":4567"_q),
		Expect(
			u"user"_q,
			describe(Mcp::ParsePeerRef(123456)),
			QString::number(int(Type::User)) + u":123456"_q),
		Expect(
			u"bare channel shift"_q,
			int(Mcp::ParsePeerRef(-1000000000000).type),
			int(Type::Invalid)),
		Expect(
			u"channel back"_q,
			Mcp::BotApiId({ .bare = 1234567890, .type = Type::Channel }),
			-1001234567890),
		Expect(
			u"chat back"_q,
			Mcp::BotApiId({ .bare = 4567, .type = Type::Chat }),
			-4567),
	});
}

QString CheckChatArgs() {
	const auto parse = [](const QJsonValue &value) {
		const auto parsed = Mcp::ParseChatArg(value);
		return !parsed
			? u"invalid"_q
			: !parsed->username.isEmpty()
			? (u"@"_q + parsed->username)
			: QString::number(parsed->id);
	};
	return Test::NamedChecks::FirstFailure({
		Expect(u"string id"_q, parse(u"-1001234567890"_q), u"-1001234567890"_q),
		Expect(u"number id"_q, parse(-1001234567890.), u"-1001234567890"_q),
		Expect(u"at username"_q, parse(u"@rust_zh"_q), u"@rust_zh"_q),
		Expect(u"bare username"_q, parse(u"rust_zh"_q), u"@rust_zh"_q),
		Expect(u"link"_q, parse(u"https://t.me/rust_zh"_q), u"@rust_zh"_q),
		Expect(u"zero"_q, parse(u"0"_q), u"invalid"_q),
		Expect(u"title is not a username"_q, parse(u"Rust 中文社区"_q), u"invalid"_q),
		Expect(u"object"_q, parse(QJsonObject()), u"invalid"_q),
	});
}

QString CheckLinkTemplates() {
	using Type = Mcp::PeerRef::Type;
	const auto channel = Mcp::PeerRef{ .bare = 1234567890, .type = Type::Channel };
	return Test::NamedChecks::FirstFailure({
		Expect(
			u"public"_q,
			Mcp::LinkTemplate(channel, u"rust_zh"_q),
			u"https://t.me/rust_zh/<消息 id>"_q),
		Expect(
			u"private"_q,
			Mcp::LinkTemplate(channel, QString()),
			u"https://t.me/c/1234567890/<消息 id>"_q),
		Expect(
			u"basic group has none"_q,
			Mcp::LinkTemplate({ .bare = 4567, .type = Type::Chat }, QString()),
			QString()),
	});
}

QString CheckChatList() {
	const auto chats = std::vector<Mcp::ChatInfo>{
		{ .title = u"Rust 中文社区"_q, .kind = u"超级群"_q, .username = u"rust_zh"_q, .id = -1001234567890 },
		{ .title = u"同事群"_q, .kind = u"群"_q, .id = -4567 },
	};
	return Expect(
		u"list"_q,
		Mcp::FormatChatList(chats, 5, false),
		QString::fromUtf8(R"(找到 5 个群组或频道，显示 2 个。
聊天列表还没加载完，结果可能不全。
id -1001234567890  超级群  Rust 中文社区  @rust_zh
id -4567  群  同事群)"));
}

struct FakeChat {
	int64 newest = 1000;
	int fetches = 0;

	[[nodiscard]] static int64 DateOf(int64 id) {
		return 1796000000 + id * 60;
	}

	void fetch(const Mcp::HistoryPage &page, const Mcp::FetchDone &done) {
		++fetches;
		auto result = Mcp::Fetched();
		auto id = newest;
		if (page.offsetId > 0) {
			id = std::min(id, page.offsetId - 1);
		} else if (page.offsetDate > 0) {
			while (id > 0 && DateOf(id) >= page.offsetDate) {
				--id;
			}
		}
		for (; id > 0 && result.received < page.limit; --id) {
			auto entry = Mcp::Entry();
			entry.message.id = id;
			entry.message.date = DateOf(id);
			entry.message.text = u"消息 %1"_q.arg(id);
			if (!result.newestRawId) {
				result.newestRawId = id;
				result.newestRawDate = DateOf(id);
			}
			result.oldestRawId = id;
			result.oldestRawDate = DateOf(id);
			result.entries.push_back(std::move(entry));
			++result.received;
		}
		done(std::move(result));
	}
};

[[nodiscard]] Mcp::Scanner::Result Scan(
		Mcp::Scanner &scanner,
		const std::shared_ptr<FakeChat> &chat,
		Mcp::Scanner::Request request) {
	request.key = { 1, 2 };
	request.fetch = [=](Mcp::HistoryPage page, Mcp::FetchDone done) {
		chat->fetch(page, done);
	};
	auto result = std::optional<Mcp::Scanner::Result>();
	scanner.scan(std::move(request), [&](Mcp::Scanner::Result value) {
		result = std::move(value);
	});
	return result.value_or(Mcp::Scanner::Result{ .error = u"no answer"_q });
}

QString CheckScanResumeKeepsCache() {
	auto scanner = Mcp::Scanner();
	const auto chat = std::make_shared<FakeChat>();
	const auto first = Scan(scanner, chat, { .budget = 300 });
	const auto second = Scan(scanner, chat, {
		.beforeId = first.scannedUntilId,
		.budget = 300,
	});
	chat->fetches = 0;
	const auto whole = Scan(scanner, chat, {
		.from = FakeChat::DateOf(second.scannedUntilId),
		.budget = 10000,
	});
	return Test::NamedChecks::FirstFailure({
		Expect(u"first stops at"_q, first.scannedUntilId, 701),
		Expect(u"second stops at"_q, second.scannedUntilId, 401),
		Expect(u"examined"_q, int64(whole.examined.size()), 600),
		Expect(u"pages fetched again"_q, chat->fetches, 2),
		Expect(u"complete"_q, whole.complete ? 1 : 0, 1),
	});
}

QString CheckScanStops() {
	auto scanner = Mcp::Scanner();
	const auto chat = std::make_shared<FakeChat>();
	const auto result = Scan(scanner, chat, {
		.stopped = [=] { return chat->fetches > 0; },
		.budget = 10000,
	});
	return Test::NamedChecks::FirstFailure({
		Expect(u"pages"_q, chat->fetches, 1),
		Expect(u"error"_q, result.error, u"已取消。"_q),
		Expect(u"scanned until"_q, result.scannedUntilId, 901),
	});
}

QString CheckEarlyScanFailure() {
	const auto result = Mcp::SearchResult(Mcp::ResultHeader{
		.chat = Mcp::ChatInfo{
			.title = u"Rust 中文社区"_q,
			.kind = u"超级群"_q,
			.id = -1001234567890,
		},
		.query = u"连接池"_q,
	}, {
		.terms = { u"连接池"_q },
		.limit = 100,
	}, {
		.serverTotal = 0,
		.scan = {
			.error = u"Telegram 限流，需要等待 30 秒后再试。"_q,
			.floodWait = 30,
		},
	}, Beijing());
	const auto expected = QString::fromUtf8(
R"(聊天：Rust 中文社区（超级群，id -1001234567890）
时间段：不限
关键词：连接池  命中 0 条（服务器 0，扫描 0）
本地扫描：没有完成
还没查完：稍后用同样的参数重试
服务器估计共有 0 条匹配。
扫描被 Telegram 限流，需要等待 30 秒，还没扫描任何消息。

（没有找到消息）)");
	return Expect(
		u"result"_q,
		result.content.empty() ? QString() : result.content.front().text,
		expected);
}

QString CheckForumTopic() {
	const auto message = Mcp::Message{
		.senderName = u"李四"_q,
		.text = u"新版本发了"_q,
		.id = 12,
		.date = 1794488580,
		.senderId = 223344,
		.topicId = 5,
	};
	return Expect(
		u"message"_q,
		Mcp::FormatMessage(message, Beijing()),
		QString::fromUtf8("#12 2026-11-12 21:03 话题 #5 李四 (id 223344)\n"
			"新版本发了"));
}

QString CheckCallQueue() {
	auto queue = Mcp::CallQueue();
	auto started = QStringList();
	const auto job = [&](const QString &name) {
		return [&, name](uint64) { started.push_back(name); };
	};
	const auto a = queue.push(job(u"a"_q));
	const auto b = queue.push(job(u"b"_q));
	const auto c = queue.push(job(u"c"_q));
	const auto first = started.join(QChar(','));
	queue.done(c);
	queue.done(a);
	const auto second = started.join(QChar(','));
	queue.push([&](uint64 id) {
		started.push_back(u"d"_q);
		queue.done(id);
	});
	const auto e = queue.push(job(u"e"_q));
	queue.done(b);
	return Test::NamedChecks::FirstFailure({
		Expect(u"one at a time"_q, first, u"a"_q),
		Expect(u"dropped while waiting"_q, second, u"a,b"_q),
		Expect(u"answered at once"_q, started.join(QChar(',')), u"a,b,d,e"_q),
		Expect(u"running"_q, int64(queue.running()), int64(e)),
		Expect(u"waiting"_q, queue.waiting(), 0),
	});
}

} // namespace

int main(int argc, char *argv[]) {
	return Test::NamedChecks::Run({
		{ "args: date-only bounds", CheckDateOnlyBounds },
		{ "args: explicit offsets", CheckExplicitOffsets },
		{ "args: zone fallback", CheckZoneFallback },
		{ "args: bad times", CheckBadTimes },
		{ "args: limit", CheckLimit },
		{ "args: ports", CheckPorts },
		{ "args: cursor round trip", CheckCursorRoundTrip },
		{ "args: cursor garbage", CheckCursorGarbage },
		{ "args: peer refs", CheckPeerRefs },
		{ "args: chat arguments", CheckChatArgs },
		{ "args: link templates", CheckLinkTemplates },
		{ "text: chat list", CheckChatList },
		{ "text: matching", CheckMatching },
		{ "text: sizes", CheckSizes },
		{ "text: media lines", CheckMediaLines },
		{ "text: download refusal", CheckDownloadRefusal },
		{ "text: media file names", CheckMediaFileNames },
		{ "text: settings", CheckSettingsText },
		{ "text: chat result", CheckChatResult },
		{ "text: global empty result", CheckGlobalEmptyResult },
		{ "text: partial scan without query", CheckPartialScanAndNoQuery },
		{ "http: split packet", CheckHttpSplitPacket },
		{ "http: pipelined", CheckHttpPipelined },
		{ "http: errors", CheckHttpErrors },
		{ "http: access", CheckHttpAccess },
		{ "http: empty token", CheckHttpEmptyTokenNeverAllows },
		{ "http: serialize", CheckHttpSerialize },
		{ "protocol: initialize", CheckProtocolInitialize },
		{ "protocol: ping and notifications", CheckProtocolPingAndNotifications },
		{ "protocol: errors", CheckProtocolErrors },
		{ "protocol: tools list", CheckProtocolToolsList },
		{ "protocol: tool call", CheckProtocolToolCall },
		{ "protocol: tool response", CheckProtocolToolResponse },
		{ "scan: resume keeps the cache", CheckScanResumeKeepsCache },
		{ "scan: stops when asked", CheckScanStops },
		{ "scan: early failure is not the end", CheckEarlyScanFailure },
		{ "text: forum topic", CheckForumTopic },
		{ "queue: one call at a time", CheckCallQueue },
	});
}
