/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mcp/mcp_core_text.h"

#include <QtCore/QRegularExpression>

#include <algorithm>

namespace Mcp {
namespace {

constexpr auto kMaxDownloadSize = int64(50) * 1024 * 1024;

[[nodiscard]] QString FormatRange(
		const TimeRange &range,
		const QTimeZone &zone) {
	if (!range.from && !range.till) {
		return u"时间段：不限"_q;
	}
	const auto from = range.from
		? FormatTime(range.from, zone)
		: u"最早"_q;
	const auto till = range.till
		? FormatTime(range.till, zone)
		: u"现在"_q;
	const auto offset = FormatOffset(
		range.from ? range.from : range.till,
		zone);
	return u"时间段：%1 ~ %2（%3）"_q.arg(from, till, offset);
}

[[nodiscard]] QString FormatHits(const ResultHeader &header) {
	if (header.query.isEmpty()) {
		return u"关键词：无，按时间返回  共 %1 条"_q.arg(header.found);
	}
	auto sources = QStringList();
	if (header.serverHits >= 0) {
		sources.push_back(u"服务器 %1"_q.arg(header.serverHits));
	}
	if (header.scanHits >= 0) {
		sources.push_back(u"扫描 %1"_q.arg(header.scanHits));
	}
	auto result = u"关键词：%1  命中 %2 条"_q.arg(
		header.query,
		QString::number(header.found));
	if (!sources.isEmpty()) {
		result += u"（%1）"_q.arg(sources.join(u"，"_q));
	}
	return result;
}

[[nodiscard]] QString FormatScan(
		const ResultHeader &header,
		const QTimeZone &zone) {
	if (!header.scannedUntil) {
		return header.incomplete
			? u"本地扫描：没有完成"_q
			: u"本地扫描：时间段内没有可扫描的消息"_q;
	}
	return u"本地扫描：已扫描到 %1，%2"_q.arg(
		FormatTime(header.scannedUntil, zone),
		(header.scanComplete
			? u"时间段已全部扫描"_q
			: u"更早的消息还没扫描"_q));
}

[[nodiscard]] QString FormatHitSources(const Message &message) {
	if (message.hitServer && message.hitScan) {
		return u" [命中：服务器、扫描]"_q;
	} else if (message.hitServer) {
		return u" [命中：服务器]"_q;
	} else if (message.hitScan) {
		return u" [命中：扫描]"_q;
	}
	return QString();
}

} // namespace

QStringList SplitQuery(const QString &query) {
	static const auto spaces = QRegularExpression(u"[\\s\\x{3000}]+"_q);
	return query.split(spaces, Qt::SkipEmptyParts);
}

bool Matches(const Message &message, const QStringList &terms) {
	for (const auto &term : terms) {
		if (!message.text.contains(term, Qt::CaseInsensitive)
			&& !(message.media
				&& message.media->name.contains(term, Qt::CaseInsensitive))) {
			return false;
		}
	}
	return true;
}

QString FormatSize(int64 bytes) {
	constexpr auto kKilo = int64(1024);
	constexpr auto kMega = kKilo * 1024;
	constexpr auto kGiga = kMega * 1024;
	if (bytes < kKilo) {
		return u"%1 B"_q.arg(bytes);
	} else if (bytes < kMega) {
		return u"%1 KB"_q.arg((bytes + kKilo / 2) / kKilo);
	} else if (bytes < kGiga) {
		return u"%1 MB"_q.arg(double(bytes) / kMega, 0, 'f', 1);
	}
	return u"%1 GB"_q.arg(double(bytes) / kGiga, 0, 'f', 1);
}

QString ClaudeAddCommand(int port, const QByteArray &token) {
	return u"claude mcp add --transport http yurigram "
		"http://127.0.0.1:%1/mcp "
		"--header \"Authorization: Bearer %2\""_q.arg(
			QString::number(port),
			QString::fromLatin1(token));
}

QString MaskToken(const QByteArray &token) {
	constexpr auto kShown = 4;
	if (token.isEmpty()) {
		return QString();
	} else if (token.size() <= 2 * kShown) {
		return u"••••"_q;
	}
	return QString::fromLatin1(token.left(kShown))
		+ QChar(0x2026)
		+ QString::fromLatin1(token.right(kShown));
}

QString DownloadRefusal(const MediaInfo &media) {
	if (media.isProtected) {
		return u"这个聊天开启了「禁止保存内容」，不能下载。"_q;
	} else if (media.size > kMaxDownloadSize) {
		return u"文件 %1 有 %2，超过 50 MB 的下载上限。"_q.arg(
			media.name.isEmpty() ? media.kind : media.name,
			FormatSize(media.size));
	}
	return QString();
}

QString MediaFileName(
		int64 messageId,
		const QString &name,
		const QString &suffix) {
	const auto slash = std::max(
		name.lastIndexOf(QChar('/')),
		name.lastIndexOf(QChar('\\')));
	auto base = name.mid(slash + 1);
	static const auto reserved = QRegularExpression(
		u"[:*?\"<>|\\x00-\\x1F]"_q);
	base.replace(reserved, u"_"_q);
	base = base.trimmed();
	const auto id = QString::number(messageId);
	if (base.isEmpty() || base == u"."_q || base == u".."_q) {
		return suffix.isEmpty() ? id : (id + QChar('.') + suffix);
	}
	return id + QChar('_') + base;
}

QString FormatMedia(const MediaInfo &media) {
	auto parts = QStringList();
	if (!media.name.isEmpty()) {
		parts.push_back(u"文件："_q + media.name);
	}
	parts.push_back(media.kind);
	if (media.size > 0) {
		parts.push_back(FormatSize(media.size));
	}
	parts.push_back(media.isProtected
		? u"禁止保存，不能下载"_q
		: !media.localPath.isEmpty()
		? (u"已下载："_q + media.localPath)
		: u"未下载"_q);
	return u"["_q + parts.join(u"，"_q) + u"]"_q;
}

QString FormatMessage(const Message &message, const QTimeZone &zone) {
	auto title = u"#%1 %2"_q.arg(
		QString::number(message.id),
		FormatTime(message.date, zone));
	if (!message.chatTitle.isEmpty()) {
		title += u" [%1，id %2]"_q.arg(
			message.chatTitle,
			QString::number(message.chatId));
	}
	if (message.topicId) {
		title += u" 话题 #%1"_q.arg(message.topicId);
	}
	if (!message.senderName.isEmpty()) {
		title += u" "_q + message.senderName + u" ("_q;
		if (!message.senderUsername.isEmpty()) {
			title += u"@"_q + message.senderUsername + u", "_q;
		}
		title += u"id %1)"_q.arg(message.senderId);
	}
	if (message.replyToId) {
		title += u" 回复 #%1"_q.arg(message.replyToId);
	}
	if (!message.forwardFrom.isEmpty()) {
		title += u" 转发自 "_q + message.forwardFrom;
	}
	title += FormatHitSources(message);

	auto lines = QStringList{ title };
	if (!message.text.isEmpty()) {
		lines.push_back(message.text);
	}
	if (message.media) {
		lines.push_back(FormatMedia(*message.media));
	}
	return lines.join(QChar('\n'));
}

QString FormatHeader(const ResultHeader &header, const QTimeZone &zone) {
	auto lines = QStringList();
	if (const auto chat = header.chat) {
		auto details = chat->kind + u"，id "_q + QString::number(chat->id);
		if (!chat->username.isEmpty()) {
			details += u"，@"_q + chat->username;
		}
		lines.push_back(u"聊天：%1（%2）"_q.arg(chat->title, details));
	} else {
		lines.push_back(u"范围："_q + header.scope);
	}
	lines.push_back(FormatRange(header.range, zone));
	lines.push_back(FormatHits(header));
	if (header.scanHits >= 0) {
		lines.push_back(FormatScan(header, zone));
	}
	lines.push_back(!header.nextCursor.isEmpty()
		? (u"还有更多，继续请传 cursor："_q + header.nextCursor)
		: header.incomplete
		? u"还没查完：稍后用同样的参数重试"_q
		: u"没有更多了"_q);
	if (header.chat && !header.chat->linkTemplate.isEmpty()) {
		lines.push_back(u"链接："_q + header.chat->linkTemplate);
	}
	lines.append(header.notes);
	return lines.join(QChar('\n'));
}

QString FormatChatList(
		const std::vector<ChatInfo> &chats,
		int total,
		bool listComplete) {
	auto lines = QStringList{
		u"找到 %1 个群组或频道，显示 %2 个。"_q.arg(total).arg(chats.size()),
	};
	if (!listComplete) {
		lines.push_back(u"聊天列表还没加载完，结果可能不全。"_q);
	}
	for (const auto &chat : chats) {
		auto line = u"id %1  %2  %3"_q.arg(
			QString::number(chat.id),
			chat.kind,
			chat.title);
		if (!chat.username.isEmpty()) {
			line += u"  @"_q + chat.username;
		}
		lines.push_back(line);
	}
	return lines.join(QChar('\n'));
}

QString FormatResult(
		const ResultHeader &header,
		const std::vector<Message> &messages,
		const QTimeZone &zone) {
	auto blocks = QStringList{ FormatHeader(header, zone) };
	if (messages.empty()) {
		blocks.push_back(u"（没有找到消息）"_q);
	}
	for (const auto &message : messages) {
		blocks.push_back(FormatMessage(message, zone));
	}
	return blocks.join(u"\n\n"_q);
}

} // namespace Mcp
