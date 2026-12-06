/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mcp/mcp_core_protocol.h"

#include <QtCore/QJsonDocument>

#include <array>

namespace Mcp {
namespace {

constexpr auto kParseError = -32700;
constexpr auto kInvalidRequest = -32600;
constexpr auto kMethodNotFound = -32601;
constexpr auto kInvalidParams = -32602;

const auto kProtocolVersions = std::array{
	"2025-11-25",
	"2025-06-18",
	"2025-03-26",
};

[[nodiscard]] QString Instructions() {
	return u"只读访问当前 Yurigram 账号里的群组和频道（私聊不可见）。"
		"先用 list_chats 找到聊天 id，再用 search_messages 按时间段和关键词搜索；"
		"Telegram 服务器搜索对中文分词差，search_messages 会在指定聊天里额外做本地扫描，"
		"search_global 只能用服务器搜索。命中后用 get_message_context 看上下文，"
		"用 download_media 查看图片和文件。结果头部会说明扫描覆盖到哪天、是否还有更多。"_q;
}

[[nodiscard]] QByteArray Serialize(const QJsonObject &object) {
	return QJsonDocument(object).toJson(QJsonDocument::Compact);
}

[[nodiscard]] Incoming Respond(const QJsonValue &id, const QJsonObject &result) {
	return {
		.response = Serialize({
			{ u"jsonrpc"_q, u"2.0"_q },
			{ u"id"_q, id },
			{ u"result"_q, result },
		}),
	};
}

[[nodiscard]] Incoming Fail(
		const QJsonValue &id,
		int code,
		const QString &message) {
	return {
		.response = Serialize({
			{ u"jsonrpc"_q, u"2.0"_q },
			{ u"id"_q, id },
			{ u"error"_q, QJsonObject{
				{ u"code"_q, code },
				{ u"message"_q, message },
			} },
		}),
	};
}

[[nodiscard]] QJsonObject Property(
		const QString &type,
		const QString &description) {
	return {
		{ u"type"_q, type },
		{ u"description"_q, description },
	};
}

[[nodiscard]] QJsonObject IntegerProperty(
		const QString &description,
		int fallback,
		int max) {
	auto result = Property(u"integer"_q, description);
	result.insert(u"minimum"_q, 1);
	result.insert(u"maximum"_q, max);
	result.insert(u"default"_q, fallback);
	return result;
}

[[nodiscard]] QJsonObject Tool(
		const QString &name,
		const QString &description,
		const QJsonObject &properties,
		const QStringList &required) {
	return {
		{ u"name"_q, name },
		{ u"description"_q, description },
		{ u"inputSchema"_q, QJsonObject{
			{ u"type"_q, u"object"_q },
			{ u"properties"_q, properties },
			{ u"required"_q, QJsonArray::fromStringList(required) },
		} },
		{ u"annotations"_q, QJsonObject{
			{ u"readOnlyHint"_q, true },
			{ u"openWorldHint"_q, true },
		} },
	};
}

[[nodiscard]] QJsonObject ChatProperty() {
	return Property(
		u"string"_q,
		u"群组或频道：list_chats 返回的 id（如 -1001234567890），或 @username。"_q);
}

[[nodiscard]] QJsonObject TimeProperty(const QString &which) {
	return Property(
		u"string"_q,
		which + u"。YYYY-MM-DD 或 ISO 8601 日期时间；不带时区按本机时区；"
			"只写日期的结束时间包含当天。"_q);
}

[[nodiscard]] QString ChooseVersion(const QJsonObject &params) {
	const auto requested = params.value(u"protocolVersion"_q).toString();
	for (const auto version : kProtocolVersions) {
		if (requested == QString::fromLatin1(version)) {
			return requested;
		}
	}
	return QString::fromLatin1(kProtocolVersions.front());
}

[[nodiscard]] bool KnownTool(const QString &name) {
	for (const auto &tool : ToolDefinitions()) {
		if (tool.toObject().value(u"name"_q).toString() == name) {
			return true;
		}
	}
	return false;
}

} // namespace

ToolResult TextResult(const QString &text) {
	return { .content = { ToolContent{ .text = text } } };
}

ToolResult ErrorResult(const QString &text) {
	return {
		.content = { ToolContent{ .text = text } },
		.isError = true,
	};
}

QJsonArray ToolDefinitions() {
	return {
		Tool(
			u"list_chats"_q,
			u"在已加载的聊天列表里按名称或 @username 查找群组和频道，"
				"返回 id、类型、标题。私聊不会出现。"_q,
			{
				{ u"query"_q, Property(
					u"string"_q,
					u"名称或 @username 的片段；留空列出全部。"_q) },
				{ u"limit"_q, IntegerProperty(
					u"最多返回多少个。"_q,
					kListChatsLimit,
					kListChatsMax) },
			},
			{}),
		Tool(
			u"search_messages"_q,
			u"在一个群组或频道里按时间段检索消息。带 query 时同时用服务器搜索"
				"和本地子串扫描（中文可靠），多个词用空格分开且须全部出现；"
				"不带 query 时按时间正序返回时间段内的全部消息。"_q,
			{
				{ u"chat"_q, ChatProperty() },
				{ u"query"_q, Property(u"string"_q, u"关键词，可选。"_q) },
				{ u"from"_q, TimeProperty(u"开始时间，可选"_q) },
				{ u"to"_q, TimeProperty(u"结束时间，可选"_q) },
				{ u"sender"_q, Property(
					u"string"_q,
					u"只看某个发送者：用户 id 或 @username，可选。"_q) },
				{ u"topic_id"_q, Property(
					u"integer"_q,
					u"论坛话题 id，可选。"_q) },
				{ u"limit"_q, IntegerProperty(
					u"最多返回多少条。"_q,
					kSearchLimit,
					kSearchMax) },
				{ u"cursor"_q, Property(
					u"string"_q,
					u"上一次结果头部给出的 cursor，用来继续翻页或继续扫描。"_q) },
			},
			{ u"chat"_q }),
		Tool(
			u"get_message_context"_q,
			u"返回某条消息和它前后的消息，按时间正序。"_q,
			{
				{ u"chat"_q, ChatProperty() },
				{ u"message_id"_q, Property(u"integer"_q, u"消息 id。"_q) },
				{ u"before"_q, IntegerProperty(
					u"之前多少条。"_q,
					kContextLimit,
					kContextMax) },
				{ u"after"_q, IntegerProperty(
					u"之后多少条。"_q,
					kContextLimit,
					kContextMax) },
			},
			{ u"chat"_q, u"message_id"_q }),
		Tool(
			u"search_global"_q,
			u"跨所有群组和频道按关键词搜索，只用 Telegram 服务器搜索："
				"中文关键词可能漏，找不到时请指定聊天用 search_messages。"_q,
			{
				{ u"query"_q, Property(u"string"_q, u"关键词。"_q) },
				{ u"from"_q, TimeProperty(u"开始时间，可选"_q) },
				{ u"to"_q, TimeProperty(u"结束时间，可选"_q) },
				{ u"type"_q, QJsonObject{
					{ u"type"_q, u"string"_q },
					{ u"enum"_q, QJsonArray{
						u"all"_q,
						u"groups"_q,
						u"channels"_q,
					} },
					{ u"default"_q, u"all"_q },
					{ u"description"_q, u"搜索范围。"_q },
				} },
				{ u"limit"_q, IntegerProperty(
					u"最多返回多少条。"_q,
					kSearchLimit,
					kSearchMax) },
				{ u"cursor"_q, Property(
					u"string"_q,
					u"上一次结果头部给出的 cursor。"_q) },
			},
			{ u"query"_q }),
		Tool(
			u"download_media"_q,
			u"把消息里的图片或文件下载到本机并返回绝对路径；图片同时直接返回。"
				"单个文件上限 50 MB；开了「禁止保存内容」的聊天不能下载。"_q,
			{
				{ u"chat"_q, ChatProperty() },
				{ u"message_id"_q, Property(u"integer"_q, u"消息 id。"_q) },
			},
			{ u"chat"_q, u"message_id"_q }),
	};
}

Incoming HandleMessage(const QByteArray &body, const ServerInfo &info) {
	auto error = QJsonParseError();
	const auto document = QJsonDocument::fromJson(body, &error);
	if (error.error != QJsonParseError::NoError) {
		return Fail(QJsonValue(), kParseError, u"Parse error."_q);
	} else if (document.isArray()) {
		return Fail(QJsonValue(), kInvalidRequest, u"Batches are not supported."_q);
	} else if (!document.isObject()) {
		return Fail(QJsonValue(), kInvalidRequest, u"Invalid request."_q);
	}
	const auto message = document.object();
	const auto id = message.value(u"id"_q);
	const auto method = message.value(u"method"_q);
	if (message.value(u"jsonrpc"_q).toString() != u"2.0"_q) {
		return Fail(id, kInvalidRequest, u"Invalid request."_q);
	} else if (method.isUndefined()
		&& (message.contains(u"result"_q) || message.contains(u"error"_q))) {
		return { .kind = Incoming::Kind::Accepted };
	} else if (!method.isString()) {
		return Fail(id, kInvalidRequest, u"Invalid request."_q);
	} else if (id.isUndefined()) {
		return { .kind = Incoming::Kind::Accepted };
	} else if (!id.isString() && !id.isDouble()) {
		return Fail(QJsonValue(), kInvalidRequest, u"Invalid id."_q);
	}
	const auto name = method.toString();
	const auto params = message.value(u"params"_q).toObject();
	if (name == u"initialize"_q) {
		return Respond(id, {
			{ u"protocolVersion"_q, ChooseVersion(params) },
			{ u"capabilities"_q, QJsonObject{
				{ u"tools"_q, QJsonObject{ { u"listChanged"_q, false } } },
			} },
			{ u"serverInfo"_q, QJsonObject{
				{ u"name"_q, info.name },
				{ u"version"_q, info.version },
			} },
			{ u"instructions"_q, Instructions() },
		});
	} else if (name == u"ping"_q) {
		return Respond(id, {});
	} else if (name == u"tools/list"_q) {
		return Respond(id, { { u"tools"_q, ToolDefinitions() } });
	} else if (name != u"tools/call"_q) {
		return Fail(id, kMethodNotFound, u"Method not found: "_q + name);
	}
	const auto tool = params.value(u"name"_q).toString();
	const auto arguments = params.value(u"arguments"_q);
	if (!KnownTool(tool)) {
		return Fail(id, kInvalidParams, u"Unknown tool: "_q + tool);
	} else if (!arguments.isUndefined()
		&& !arguments.isNull()
		&& !arguments.isObject()) {
		return Fail(id, kInvalidParams, u"Arguments must be an object."_q);
	}
	return {
		.id = id,
		.call = { .name = tool, .arguments = arguments.toObject() },
		.kind = Incoming::Kind::ToolCall,
	};
}

QByteArray ToolResponse(const QJsonValue &id, const ToolResult &result) {
	auto content = QJsonArray();
	for (const auto &item : result.content) {
		if (item.type == ToolContent::Type::Image) {
			content.push_back(QJsonObject{
				{ u"type"_q, u"image"_q },
				{ u"data"_q, QString::fromLatin1(item.data.toBase64()) },
				{ u"mimeType"_q, item.mimeType },
			});
		} else {
			content.push_back(QJsonObject{
				{ u"type"_q, u"text"_q },
				{ u"text"_q, item.text },
			});
		}
	}
	return Serialize({
		{ u"jsonrpc"_q, u"2.0"_q },
		{ u"id"_q, id },
		{ u"result"_q, QJsonObject{
			{ u"content"_q, content },
			{ u"isError"_q, result.isError },
		} },
	});
}

} // namespace Mcp
