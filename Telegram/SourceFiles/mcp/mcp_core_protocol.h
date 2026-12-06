/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/basic_types.h"

#include <QtCore/QJsonArray>
#include <QtCore/QJsonObject>
#include <QtCore/QJsonValue>
#include <QtCore/QString>

#include <vector>

namespace Mcp {

inline constexpr auto kListChatsLimit = 20;
inline constexpr auto kListChatsMax = 100;
inline constexpr auto kSearchLimit = 100;
inline constexpr auto kSearchMax = 500;
inline constexpr auto kContextLimit = 10;
inline constexpr auto kContextMax = 50;

struct ToolContent {
	enum class Type : uchar {
		Text,
		Image,
	};
	QString text;
	QByteArray data;
	QString mimeType;
	Type type = Type::Text;
};

struct ToolResult {
	std::vector<ToolContent> content;
	bool isError = false;
};

[[nodiscard]] ToolResult TextResult(const QString &text);
[[nodiscard]] ToolResult ErrorResult(const QString &text);

struct ToolCall {
	QString name;
	QJsonObject arguments;
};

struct ServerInfo {
	QString name;
	QString version;
};

struct Incoming {
	enum class Kind : uchar {
		Response,
		Accepted,
		ToolCall,
	};
	QByteArray response;
	QJsonValue id;
	ToolCall call;
	Kind kind = Kind::Response;
};

[[nodiscard]] Incoming HandleMessage(
	const QByteArray &body,
	const ServerInfo &info);
[[nodiscard]] QByteArray ToolResponse(
	const QJsonValue &id,
	const ToolResult &result);
[[nodiscard]] QJsonArray ToolDefinitions();

} // namespace Mcp
