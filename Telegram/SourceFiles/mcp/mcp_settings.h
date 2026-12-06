/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

namespace Mcp {

inline constexpr auto kDefaultPort = 18765;

struct Settings {
	QByteArray token;
	int port = kDefaultPort;
	bool enabled = false;

	friend inline bool operator==(
		const Settings &,
		const Settings &) = default;
};

[[nodiscard]] Settings ReadSettings();
void WriteSettings(const Settings &settings);
[[nodiscard]] QByteArray GenerateToken();

} // namespace Mcp
