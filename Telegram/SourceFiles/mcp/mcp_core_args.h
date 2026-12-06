/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/basic_types.h"

#include <QtCore/QJsonObject>
#include <QtCore/QString>
#include <QtCore/QTimeZone>

#include <optional>

namespace Mcp {

struct TimeRange {
	int64 from = 0;
	int64 till = 0;
};

struct TimeRangeResult {
	TimeRange range;
	QString error;
};

struct PeerRef {
	enum class Type : uchar {
		Invalid,
		User,
		Chat,
		Channel,
	};
	int64 bare = 0;
	Type type = Type::Invalid;
};

struct ChatArg {
	QString username;
	int64 id = 0;
};

struct Cursor {
	enum class Kind : uchar {
		None,
		Before,
		After,
		Global,
	};
	Kind kind = Kind::None;
	int64 id = 0;
	int64 peer = 0;
	int32 rate = 0;
};

// Unix seconds; 0 when the bound is absent.
[[nodiscard]] std::optional<int64> ParseTimeBound(
	const QString &value,
	bool endOfDay,
	const QTimeZone &zone);

[[nodiscard]] TimeRangeResult ParseTimeRange(
	const QJsonObject &args,
	const QTimeZone &zone);

[[nodiscard]] int ParseLimit(
	const QJsonObject &args,
	const QString &key,
	int fallback,
	int max);

// Unprivileged TCP ports only.
[[nodiscard]] std::optional<int> ParsePort(const QString &value);

[[nodiscard]] PeerRef ParsePeerRef(int64 botApiId);
[[nodiscard]] int64 BotApiId(PeerRef ref);
[[nodiscard]] std::optional<ChatArg> ParseChatArg(const QJsonValue &value);
[[nodiscard]] QString LinkTemplate(PeerRef ref, const QString &username);

[[nodiscard]] QString SerializeCursor(const Cursor &cursor);
[[nodiscard]] std::optional<Cursor> ParseCursor(const QString &value);

[[nodiscard]] QString FormatTime(int64 unixtime, const QTimeZone &zone);
[[nodiscard]] QString FormatOffset(int64 unixtime, const QTimeZone &zone);

} // namespace Mcp
