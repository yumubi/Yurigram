/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mcp/mcp_core_args.h"

#include "base/assertion.h"

#include <QtCore/QDateTime>
#include <QtCore/QJsonValue>
#include <QtCore/QRegularExpression>

#include <algorithm>

namespace Mcp {
namespace {

constexpr auto kChannelShift = int64(1000000000000);

[[nodiscard]] QString BadTimeError(const QString &value) {
	return u"无法识别的时间：%1。请用 YYYY-MM-DD，"
		"或 ISO 8601 日期时间，例如 2026-12-01T10:00:00+08:00。"_q.arg(value);
}

[[nodiscard]] std::optional<int64> ParseNumber(const QString &value) {
	auto ok = false;
	const auto result = value.toLongLong(&ok);
	return ok ? std::make_optional(int64(result)) : std::nullopt;
}

} // namespace

std::optional<int64> ParseTimeBound(
		const QString &value,
		bool endOfDay,
		const QTimeZone &zone) {
	const auto trimmed = value.trimmed();
	if (trimmed.isEmpty()) {
		return int64(0);
	}
	static const auto dateOnly = QRegularExpression(
		u"^\\d{4}-\\d{2}-\\d{2}$"_q);
	if (dateOnly.match(trimmed).hasMatch()) {
		const auto date = QDate::fromString(trimmed, Qt::ISODate);
		if (!date.isValid()) {
			return std::nullopt;
		}
		const auto time = endOfDay ? QTime(23, 59, 59) : QTime(0, 0);
		return int64(QDateTime(date, time, zone).toSecsSinceEpoch());
	}
	auto normalized = trimmed;
	if (normalized.size() > 10 && normalized[10] == QChar(' ')) {
		normalized[10] = QChar('T');
	}
	const auto separator = normalized.indexOf(QChar('T'));
	if (separator != 10) {
		return std::nullopt;
	}
	static const auto offset = QRegularExpression(
		u"(Z|[+-]\\d{2}:?\\d{2})$"_q);
	const auto hasOffset = offset.match(normalized.mid(11)).hasMatch();
	const auto parsed = QDateTime::fromString(normalized, Qt::ISODate);
	if (!parsed.isValid()) {
		return std::nullopt;
	} else if (hasOffset) {
		return int64(parsed.toSecsSinceEpoch());
	}
	const auto local = QDateTime(parsed.date(), parsed.time(), zone);
	return local.isValid()
		? std::make_optional(int64(local.toSecsSinceEpoch()))
		: std::nullopt;
}

TimeRangeResult ParseTimeRange(
		const QJsonObject &args,
		const QTimeZone &zone) {
	auto result = TimeRangeResult();
	const auto read = [&](const QString &key, bool endOfDay) -> int64 {
		const auto value = args.value(key);
		if (value.isUndefined() || value.isNull()) {
			return 0;
		} else if (!value.isString()) {
			result.error = BadTimeError(key);
			return 0;
		}
		const auto parsed = ParseTimeBound(value.toString(), endOfDay, zone);
		if (!parsed) {
			result.error = BadTimeError(value.toString());
			return 0;
		}
		return *parsed;
	};
	result.range.from = read(u"from"_q, false);
	if (!result.error.isEmpty()) {
		return result;
	}
	result.range.till = read(u"to"_q, true);
	if (!result.error.isEmpty()) {
		return result;
	} else if (result.range.from
		&& result.range.till
		&& result.range.from > result.range.till) {
		result.error = u"开始时间晚于结束时间。"_q;
	}
	return result;
}

int ParseLimit(
		const QJsonObject &args,
		const QString &key,
		int fallback,
		int max) {
	const auto value = args.value(key);
	if (!value.isDouble()) {
		return fallback;
	}
	return std::clamp(int(value.toDouble()), 1, max);
}

std::optional<int> ParsePort(const QString &value) {
	auto ok = false;
	const auto port = value.trimmed().toInt(&ok);
	return (ok && port >= 1024 && port <= 65535)
		? std::make_optional(port)
		: std::nullopt;
}

PeerRef ParsePeerRef(int64 botApiId) {
	if (botApiId > 0) {
		return { .bare = botApiId, .type = PeerRef::Type::User };
	} else if (botApiId <= -kChannelShift) {
		const auto bare = -botApiId - kChannelShift;
		return bare
			? PeerRef{ .bare = bare, .type = PeerRef::Type::Channel }
			: PeerRef();
	} else if (botApiId < 0) {
		return { .bare = -botApiId, .type = PeerRef::Type::Chat };
	}
	return PeerRef();
}

int64 BotApiId(PeerRef ref) {
	switch (ref.type) {
	case PeerRef::Type::Invalid: return 0;
	case PeerRef::Type::User: return ref.bare;
	case PeerRef::Type::Chat: return -ref.bare;
	case PeerRef::Type::Channel: return -kChannelShift - ref.bare;
	}
	Unexpected("Type in Mcp::BotApiId.");
}

std::optional<ChatArg> ParseChatArg(const QJsonValue &value) {
	if (value.isDouble()) {
		const auto id = int64(value.toDouble());
		return id
			? std::make_optional(ChatArg{ .id = id })
			: std::nullopt;
	} else if (!value.isString()) {
		return std::nullopt;
	}
	auto text = value.toString().trimmed();
	static const auto number = QRegularExpression(u"^-?\\d+$"_q);
	if (number.match(text).hasMatch()) {
		const auto id = ParseNumber(text);
		return (id && *id)
			? std::make_optional(ChatArg{ .id = *id })
			: std::nullopt;
	}
	static const auto link = QRegularExpression(
		u"^(?:https?://)?(?:t|telegram)\\.me/"_q);
	text.remove(link);
	if (text.startsWith(QChar('@'))) {
		text = text.mid(1);
	}
	static const auto username = QRegularExpression(
		u"^[A-Za-z][A-Za-z0-9_]{2,31}$"_q);
	return username.match(text).hasMatch()
		? std::make_optional(ChatArg{ .username = text })
		: std::nullopt;
}

QString LinkTemplate(PeerRef ref, const QString &username) {
	constexpr auto kPlaceholder = "<消息 id>";
	if (ref.type != PeerRef::Type::Channel) {
		return QString();
	} else if (!username.isEmpty()) {
		return u"https://t.me/%1/"_q.arg(username)
			+ QString::fromUtf8(kPlaceholder);
	}
	return u"https://t.me/c/%1/"_q.arg(ref.bare)
		+ QString::fromUtf8(kPlaceholder);
}

QString SerializeCursor(const Cursor &cursor) {
	switch (cursor.kind) {
	case Cursor::Kind::None: return QString();
	case Cursor::Kind::Before: return u"b.%1"_q.arg(cursor.id);
	case Cursor::Kind::After: return u"a.%1"_q.arg(cursor.id);
	case Cursor::Kind::Global:
		return u"g.%1.%2.%3"_q.arg(cursor.rate).arg(cursor.peer).arg(
			cursor.id);
	}
	Unexpected("Kind in Mcp::SerializeCursor.");
}

std::optional<Cursor> ParseCursor(const QString &value) {
	const auto trimmed = value.trimmed();
	if (trimmed.isEmpty()) {
		return Cursor();
	}
	const auto parts = trimmed.split(QChar('.'));
	auto numbers = std::vector<int64>();
	for (auto i = 1; i < parts.size(); ++i) {
		const auto number = ParseNumber(parts[i]);
		if (!number) {
			return std::nullopt;
		}
		numbers.push_back(*number);
	}
	const auto kind = parts[0];
	if ((kind == u"b"_q || kind == u"a"_q)
		&& numbers.size() == 1
		&& numbers[0] > 0) {
		return Cursor{
			.kind = (kind == u"b"_q)
				? Cursor::Kind::Before
				: Cursor::Kind::After,
			.id = numbers[0],
		};
	} else if (kind == u"g"_q
		&& numbers.size() == 3
		&& numbers[2] >= 0) {
		return Cursor{
			.kind = Cursor::Kind::Global,
			.id = numbers[2],
			.peer = numbers[1],
			.rate = int32(numbers[0]),
		};
	}
	return std::nullopt;
}

QString FormatTime(int64 unixtime, const QTimeZone &zone) {
	return QDateTime::fromSecsSinceEpoch(unixtime, zone).toString(
		u"yyyy-MM-dd HH:mm"_q);
}

QString FormatOffset(int64 unixtime, const QTimeZone &zone) {
	const auto seconds = QDateTime::fromSecsSinceEpoch(
		unixtime,
		zone).offsetFromUtc();
	const auto minutes = std::abs(seconds) / 60;
	return u"%1%2:%3"_q
		.arg(seconds < 0 ? QChar('-') : QChar('+'))
		.arg(minutes / 60, 2, 10, QChar('0'))
		.arg(minutes % 60, 2, 10, QChar('0'));
}

} // namespace Mcp
