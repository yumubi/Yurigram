/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/weak_ptr.h"
#include "mcp/mcp_core_http.h"

class QTcpServer;

namespace Mcp {

class Tools;

enum class ServerState : uchar {
	Off,
	Running,
	PortBusy,
};

class Server final : public base::has_weak_ptr {
public:
	Server();
	~Server();

	void apply();

	[[nodiscard]] ServerState state() const;
	[[nodiscard]] rpl::producer<ServerState> stateValue() const;

private:
	struct Connection;

	void start(int port);
	void stop();
	void accept();
	void process(not_null<Connection*> connection);
	void handle(
		not_null<Connection*> connection,
		const Http::Request &request);
	void reply(
		not_null<Connection*> connection,
		Http::Response response);
	void remove(not_null<Connection*> connection);

	const std::unique_ptr<Tools> _tools;
	std::unique_ptr<QTcpServer> _server;
	std::vector<std::unique_ptr<Connection>> _connections;
	QByteArray _token;
	int _port = 0;
	rpl::variable<ServerState> _state = ServerState::Off;

};

} // namespace Mcp
