/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mcp/mcp_server.h"

#include "core/version.h"
#include "mcp/mcp_core_protocol.h"
#include "mcp/mcp_settings.h"
#include "mcp/mcp_tools.h"

#include <QtNetwork/QHostAddress>
#include <QtNetwork/QTcpServer>
#include <QtNetwork/QTcpSocket>

namespace Mcp {
namespace {

constexpr auto kMaxBody = 1024 * 1024;

} // namespace

struct Server::Connection : base::has_weak_ptr {
	QPointer<QTcpSocket> socket;
	QByteArray buffer;
	uint64 callId = 0;
	bool busy = false;
	bool closing = false;
	bool closeAfterReply = false;
};

Server::Server()
: _tools(std::make_unique<Tools>()) {
	apply();
}

Server::~Server() {
	stop();
}

void Server::apply() {
	const auto settings = ReadSettings();
	_token = settings.token;
	if (!settings.enabled || settings.token.isEmpty()) {
		stop();
		_state = ServerState::Off;
	} else if (!_server || _port != settings.port) {
		start(settings.port);
	}
}

ServerState Server::state() const {
	return _state.current();
}

rpl::producer<ServerState> Server::stateValue() const {
	return _state.value();
}

void Server::start(int port) {
	stop();
	_port = port;
	_server = std::make_unique<QTcpServer>();
	if (!_server->listen(QHostAddress::LocalHost, quint16(port))) {
		LOG(("MCP Error: could not listen on port %1: %2"
			).arg(port
			).arg(_server->errorString()));
		_server = nullptr;
		_state = ServerState::PortBusy;
		return;
	}
	QObject::connect(
		_server.get(),
		&QTcpServer::newConnection,
		_server.get(),
		[=] { accept(); });
	_state = ServerState::Running;
}

void Server::stop() {
	for (const auto &connection : base::take(_connections)) {
		if (connection->busy) {
			_tools->cancel(connection->callId);
		}
		if (const auto socket = connection->socket.data()) {
			socket->disconnect();
			socket->abort();
			socket->deleteLater();
		}
	}
	_server = nullptr;
	_port = 0;
}

void Server::accept() {
	while (const auto socket = _server->nextPendingConnection()) {
		socket->setParent(nullptr);
		_connections.push_back(std::make_unique<Connection>());
		const auto connection = _connections.back().get();
		connection->socket = socket;
		QObject::connect(socket, &QTcpSocket::readyRead, socket, [=] {
			connection->buffer += socket->readAll();
			process(connection);
		});
		QObject::connect(socket, &QTcpSocket::disconnected, socket, [=] {
			remove(connection);
		});
	}
}

void Server::process(not_null<Connection*> connection) {
	while (!connection->busy && !connection->closing) {
		auto parsed = Http::ParseRequest(connection->buffer, kMaxBody);
		if (parsed.status == Http::ParseStatus::Incomplete) {
			return;
		} else if (parsed.status == Http::ParseStatus::Error) {
			connection->closeAfterReply = true;
			reply(
				connection,
				Http::ErrorResponse(parsed.errorStatus, u"Bad request."_q));
			return;
		}
		connection->buffer.remove(0, parsed.consumed);
		connection->closeAfterReply
			= (parsed.request.header("connection").toLower() == "close");
		handle(connection, parsed.request);
	}
}

void Server::handle(
		not_null<Connection*> connection,
		const Http::Request &request) {
	const auto access = Http::CheckAccess(request, _token);
	if (access != Http::Access::Allowed) {
		reply(connection, Http::AccessResponse(access));
		return;
	}
	auto incoming = HandleMessage(request.body, {
		.name = u"yurigram"_q,
		.version = QString::fromLatin1(AppVersionStr),
	});
	switch (incoming.kind) {
	case Incoming::Kind::Response:
		reply(connection, Http::JsonResponse(200, incoming.response));
		return;
	case Incoming::Kind::Accepted:
		reply(connection, { .status = 202 });
		return;
	case Incoming::Kind::ToolCall:
		break;
	}
	connection->busy = true;
	connection->callId = 0;
	const auto id = incoming.id;
	const auto replied = crl::guard(connection.get(), [=](ToolResult result) {
		connection->busy = false;
		connection->callId = 0;
		reply(connection, Http::JsonResponse(200, ToolResponse(id, result)));
		process(connection);
	});
	const auto callId = _tools->call(std::move(incoming.call), replied);
	// An answer given at once may already have started the next request.
	if (connection->busy && !connection->callId) {
		connection->callId = callId;
	}
}

void Server::reply(
		not_null<Connection*> connection,
		Http::Response response) {
	const auto socket = connection->socket.data();
	if (!socket) {
		return;
	}
	response.close = connection->closeAfterReply;
	socket->write(Http::SerializeResponse(response));
	if (response.close) {
		connection->closing = true;
		socket->disconnectFromHost();
	}
}

void Server::remove(not_null<Connection*> connection) {
	if (base::take(connection->busy)) {
		_tools->cancel(connection->callId);
	}
	if (const auto socket = connection->socket.data()) {
		socket->disconnect();
		socket->deleteLater();
	}
	connection->socket = nullptr;
	connection->closing = true;
	crl::on_main(this, [=] {
		const auto i = ranges::find(
			_connections,
			connection.get(),
			&std::unique_ptr<Connection>::get);
		if (i != end(_connections)) {
			_connections.erase(i);
		}
	});
}

} // namespace Mcp
