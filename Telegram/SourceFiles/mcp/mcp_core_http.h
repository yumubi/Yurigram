/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/basic_types.h"

#include <QtCore/QByteArray>

#include <utility>
#include <vector>

namespace Mcp::Http {

using Headers = std::vector<std::pair<QByteArray, QByteArray>>;

struct Request {
	QByteArray method;
	QByteArray path;
	Headers headers;
	QByteArray body;

	[[nodiscard]] QByteArray header(const QByteArray &lowercase) const;
};

enum class ParseStatus : uchar {
	Incomplete,
	Complete,
	Error,
};

struct ParseResult {
	Request request;
	int consumed = 0;
	int errorStatus = 0;
	ParseStatus status = ParseStatus::Incomplete;
};

[[nodiscard]] ParseResult ParseRequest(
	const QByteArray &buffer,
	int maxBody);

struct Response {
	QByteArray contentType;
	QByteArray body;
	Headers headers;
	int status = 200;
	bool close = false;
};

[[nodiscard]] QByteArray SerializeResponse(const Response &response);
[[nodiscard]] Response JsonResponse(int status, const QByteArray &body);
[[nodiscard]] Response ErrorResponse(int status, const QString &message);

enum class Access : uchar {
	Allowed,
	Forbidden,
	Unauthorized,
	NotFound,
	MethodNotAllowed,
};

[[nodiscard]] Access CheckAccess(
	const Request &request,
	const QByteArray &token);
[[nodiscard]] Response AccessResponse(Access access);

} // namespace Mcp::Http
