/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mcp/mcp_settings.h"

#include "base/random.h"
#include "core/application.h"
#include "core/core_settings.h"

namespace Mcp {
namespace {

constexpr auto kEnabledKey = "mcp_server_enabled";
constexpr auto kPortKey = "mcp_server_port";
constexpr auto kTokenKey = "mcp_server_token";
constexpr auto kTokenBytes = 32;

} // namespace

Settings ReadSettings() {
	auto &settings = Core::App().settings();
	return {
		.token = settings.readPref<QByteArray>(kTokenKey),
		.port = settings.readPref<int>(kPortKey, kDefaultPort),
		.enabled = settings.readPref<bool>(kEnabledKey, false),
	};
}

void WriteSettings(const Settings &value) {
	auto &settings = Core::App().settings();
	settings.writePref<bool>(kEnabledKey, value.enabled);
	settings.writePref<int>(kPortKey, value.port);
	settings.writePref<QByteArray>(kTokenKey, value.token);
	Core::App().saveSettingsDelayed();
}

QByteArray GenerateToken() {
	auto random = bytes::vector(kTokenBytes);
	base::RandomFill(bytes::make_span(random));
	return QByteArray(
		reinterpret_cast<const char*>(random.data()),
		random.size()).toHex();
}

} // namespace Mcp
