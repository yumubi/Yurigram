/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/weak_ptr.h"
#include "data/data_peer_id.h"
#include "mcp/mcp_core_scan.h"

class HistoryItem;
class PeerData;

namespace MTP {
class Error;
} // namespace MTP

namespace Main {
class Session;
} // namespace Main

namespace Mcp {

struct SearchPage {
	QString query;
	PeerData *from = nullptr;
	int64 topicId = 0;
	int64 minDate = 0;
	int64 maxDate = 0;
	int64 offsetId = 0;
	int limit = 100;
};

struct GlobalPage {
	QString query;
	PeerData *offsetPeer = nullptr;
	int64 minDate = 0;
	int64 maxDate = 0;
	int64 offsetId = 0;
	int32 offsetRate = 0;
	int limit = 100;
	bool groupsOnly = false;
	bool broadcastsOnly = false;
};

void RequestHistory(
	not_null<Main::Session*> session,
	not_null<PeerData*> peer,
	HistoryPage page,
	FetchDone done);
void RequestSearch(
	not_null<Main::Session*> session,
	not_null<PeerData*> peer,
	SearchPage page,
	FetchDone done);
void RequestGlobal(
	not_null<Main::Session*> session,
	GlobalPage page,
	FetchDone done);

[[nodiscard]] QString ErrorText(const MTP::Error &error);
// Seconds until the last FLOOD_WAIT Telegram asked for has passed.
[[nodiscard]] int FloodWaitLeft();

[[nodiscard]] PeerRef RefFor(PeerId id);
[[nodiscard]] PeerId PeerIdFor(PeerRef ref);
[[nodiscard]] bool IsAllowedChat(not_null<PeerData*> peer);
[[nodiscard]] ChatInfo DescribeChat(not_null<PeerData*> peer);
[[nodiscard]] Entry ConvertItem(not_null<HistoryItem*> item);

} // namespace Mcp
