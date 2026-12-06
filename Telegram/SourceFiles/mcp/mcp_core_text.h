/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "mcp/mcp_core_args.h"

#include <QtCore/QStringList>

#include <vector>

namespace Mcp {

struct MediaInfo {
	QString kind;
	QString name;
	QString localPath;
	int64 size = 0;
	bool isProtected = false;
};

struct Message {
	QString chatTitle;
	QString senderName;
	QString senderUsername;
	QString text;
	QString forwardFrom;
	std::optional<MediaInfo> media;
	int64 chatId = 0;
	int64 id = 0;
	int64 date = 0;
	int64 senderId = 0;
	int64 replyToId = 0;
	int64 topicId = 0;
	bool hitServer : 1 = false;
	bool hitScan : 1 = false;
};

struct ChatInfo {
	QString title;
	QString kind;
	QString username;
	QString linkTemplate;
	int64 id = 0;
};

struct ResultHeader {
	std::optional<ChatInfo> chat;
	QString scope;
	QString query;
	QString nextCursor;
	QStringList notes;
	TimeRange range;
	int64 scannedUntil = 0;
	int found = 0;
	int serverHits = -1;
	int scanHits = -1;
	bool scanComplete = false;
	bool incomplete = false;
};

[[nodiscard]] QStringList SplitQuery(const QString &query);
[[nodiscard]] bool Matches(
	const Message &message,
	const QStringList &terms);

[[nodiscard]] QString FormatSize(int64 bytes);

[[nodiscard]] QString ClaudeAddCommand(int port, const QByteArray &token);
[[nodiscard]] QString MaskToken(const QByteArray &token);

// Empty when download_media may fetch the file.
[[nodiscard]] QString DownloadRefusal(const MediaInfo &media);
[[nodiscard]] QString MediaFileName(
	int64 messageId,
	const QString &name,
	const QString &suffix);
[[nodiscard]] QString FormatMedia(const MediaInfo &media);
[[nodiscard]] QString FormatMessage(
	const Message &message,
	const QTimeZone &zone);
[[nodiscard]] QString FormatHeader(
	const ResultHeader &header,
	const QTimeZone &zone);
[[nodiscard]] QString FormatChatList(
	const std::vector<ChatInfo> &chats,
	int total,
	bool listComplete);
[[nodiscard]] QString FormatResult(
	const ResultHeader &header,
	const std::vector<Message> &messages,
	const QTimeZone &zone);

} // namespace Mcp
