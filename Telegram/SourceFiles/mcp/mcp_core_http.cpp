/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mcp/mcp_core_http.h"

#include "base/assertion.h"

#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QUrl>

namespace Mcp::Http {
namespace {

constexpr auto kMaxHeadersSize = 16 * 1024;
constexpr auto kEndpoint = "/mcp";

[[nodiscard]] ParseResult Failed(int status) {
	auto result = ParseResult();
	result.status = ParseStatus::Error;
	result.errorStatus = status;
	return result;
}

[[nodiscard]] QByteArray ReasonPhrase(int status) {
	switch (status) {
	case 200: return "OK";
	case 202: return "Accepted";
	case 400: return "Bad Request";
	case 401: return "Unauthorized";
	case 403: return "Forbidden";
	case 404: return "Not Found";
	case 405: return "Method Not Allowed";
	case 411: return "Length Required";
	case 413: return "Payload Too Large";
	case 431: return "Request Header Fields Too Large";
	case 503: return "Service Unavailable";
	}
	return "Internal Server Error";
}

[[nodiscard]] bool SameToken(const QByteArray &a, const QByteArray &b) {
	if (a.size() != b.size()) {
		return false;
	}
	auto difference = 0;
	for (auto i = 0; i != a.size(); ++i) {
		difference |= (a[i] ^ b[i]);
	}
	return !difference;
}

[[nodiscard]] bool LocalOrigin(const QByteArray &origin) {
	const auto url = QUrl(QString::fromLatin1(origin));
	const auto scheme = url.scheme();
	const auto host = url.host();
	return url.isValid()
		&& (scheme == u"http"_q || scheme == u"https"_q)
		&& (host == u"localhost"_q
			|| host == u"127.0.0.1"_q
			|| host == u"::1"_q);
}

} // namespace

QByteArray Request::header(const QByteArray &lowercase) const {
	for (const auto &[name, value] : headers) {
		if (name == lowercase) {
			return value;
		}
	}
	return QByteArray();
}

ParseResult ParseRequest(const QByteArray &buffer, int maxBody) {
	const auto headersEnd = buffer.indexOf("\r\n\r\n");
	if (headersEnd < 0) {
		return (buffer.size() > kMaxHeadersSize)
			? Failed(431)
			: ParseResult();
	}
	const auto lines = buffer.left(headersEnd).split('\n');
	const auto requestLine = lines[0].trimmed().split(' ');
	if (requestLine.size() != 3 || !requestLine[2].startsWith("HTTP/1.")) {
		return Failed(400);
	}
	auto request = Request{
		.method = requestLine[0],
		.path = requestLine[1].split('?')[0],
	};
	for (auto i = 1; i < lines.size(); ++i) {
		const auto line = lines[i].trimmed();
		const auto colon = line.indexOf(':');
		if (colon <= 0) {
			return Failed(400);
		}
		request.headers.emplace_back(
			line.left(colon).trimmed().toLower(),
			line.mid(colon + 1).trimmed());
	}
	if (!request.header("transfer-encoding").isEmpty()) {
		return Failed(411);
	}
	const auto lengthHeader = request.header("content-length");
	auto length = 0LL;
	if (lengthHeader.isEmpty()) {
		if (request.method == "POST") {
			return Failed(411);
		}
	} else {
		auto ok = false;
		length = lengthHeader.toLongLong(&ok);
		if (!ok || length < 0) {
			return Failed(400);
		} else if (length > maxBody) {
			return Failed(413);
		}
	}
	const auto bodyStart = headersEnd + 4;
	if (buffer.size() < bodyStart + length) {
		return ParseResult();
	}
	request.body = buffer.mid(bodyStart, length);
	auto result = ParseResult();
	result.request = std::move(request);
	result.consumed = int(bodyStart + length);
	result.status = ParseStatus::Complete;
	return result;
}

QByteArray SerializeResponse(const Response &response) {
	auto result = "HTTP/1.1 "
		+ QByteArray::number(response.status)
		+ ' '
		+ ReasonPhrase(response.status)
		+ "\r\n";
	if (!response.contentType.isEmpty()) {
		result += "Content-Type: " + response.contentType + "\r\n";
	}
	result += "Content-Length: "
		+ QByteArray::number(response.body.size())
		+ "\r\n";
	for (const auto &[name, value] : response.headers) {
		result += name + ": " + value + "\r\n";
	}
	if (response.close) {
		result += "Connection: close\r\n";
	}
	return result + "\r\n" + response.body;
}

Response JsonResponse(int status, const QByteArray &body) {
	return {
		.contentType = "application/json",
		.body = body,
		.status = status,
	};
}

Response ErrorResponse(int status, const QString &message) {
	const auto body = QJsonDocument(QJsonObject{
		{ u"error"_q, message },
	}).toJson(QJsonDocument::Compact);
	return JsonResponse(status, body);
}

Access CheckAccess(const Request &request, const QByteArray &token) {
	const auto origin = request.header("origin");
	if (!origin.isEmpty() && !LocalOrigin(origin)) {
		return Access::Forbidden;
	}
	const auto authorization = request.header("authorization");
	const auto space = authorization.indexOf(' ');
	const auto scheme = authorization.left(space).toLower();
	const auto given = authorization.mid(space + 1).trimmed();
	if (token.isEmpty()
		|| space <= 0
		|| scheme != "bearer"
		|| !SameToken(given, token)) {
		return Access::Unauthorized;
	} else if (request.path != kEndpoint) {
		return Access::NotFound;
	} else if (request.method != "POST") {
		return Access::MethodNotAllowed;
	}
	return Access::Allowed;
}

Response AccessResponse(Access access) {
	switch (access) {
	case Access::Allowed: break;
	case Access::Forbidden:
		return ErrorResponse(403, u"Origin not allowed."_q);
	case Access::Unauthorized:
		return ErrorResponse(401, u"Missing or invalid bearer token."_q);
	case Access::NotFound:
		return ErrorResponse(404, u"Use POST /mcp."_q);
	case Access::MethodNotAllowed: {
		auto result = ErrorResponse(405, u"Use POST /mcp."_q);
		result.headers.emplace_back("Allow", "POST");
		return result;
	}
	}
	Unexpected("Access in Mcp::Http::AccessResponse.");
}

} // namespace Mcp::Http
