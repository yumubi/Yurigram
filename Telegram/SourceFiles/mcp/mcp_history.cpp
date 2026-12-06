/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mcp/mcp_history.h"

#include "apiwrap.h"
#include "data/data_document.h"
#include "data/data_media_types.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "history/history.h"
#include "history/history_item.h"
#include "history/history_item_components.h"
#include "main/main_session.h"

#include <QtCore/QRegularExpression>

namespace Mcp {
namespace {

auto FloodUntil = crl::time(0);

[[nodiscard]] Fetched Failed(const MTP::Error &error) {
	static const auto flood = QRegularExpression(
		u"^FLOOD_(?:PREMIUM_)?WAIT_(\\d+)$"_q);
	auto result = Fetched();
	const auto match = flood.match(error.type());
	if (match.hasMatch()) {
		result.floodWait = match.captured(1).toInt();
		FloodUntil = std::max(
			FloodUntil,
			crl::now() + result.floodWait * crl::time(1000));
		result.error = u"Telegram 限流，需要等待 %1 秒后再试。"_q.arg(
			result.floodWait);
	} else {
		result.error = u"Telegram 返回错误：%1"_q.arg(error.type());
	}
	return result;
}

[[nodiscard]] Fetched Parse(
		not_null<Main::Session*> session,
		const MTPmessages_Messages &result) {
	auto &owner = session->data();
	auto fetched = Fetched();
	const auto process = [&](
			const MTPVector<MTPMessage> &messages,
			const MTPVector<MTPChat> &chats,
			const MTPVector<MTPUser> &users) {
		owner.processUsers(users);
		owner.processChats(chats);
		fetched.received = int(messages.v.size());
		for (const auto &message : messages.v) {
			const auto id = int64(IdFromMessage(message).bare);
			const auto date = int64(DateFromMessage(message));
			const auto peerId = PeerFromMessage(message);
			if (!fetched.newestRawId || id > fetched.newestRawId) {
				fetched.newestRawId = id;
				fetched.newestRawDate = date;
			}
			if (!fetched.oldestRawId || id < fetched.oldestRawId) {
				fetched.oldestRawId = id;
				fetched.oldestRawDate = date;
			}
			fetched.lastRawId = id;
			fetched.lastRawPeer = peerId.value;
			if (!date || !owner.peerLoaded(peerId)) {
				continue;
			}
			const auto item = owner.addNewMessage(
				message,
				MessageFlags(),
				NewMessageType::Existing);
			if (item && !item->isService()) {
				fetched.entries.push_back(ConvertItem(item));
			}
		}
	};
	result.match([&](const MTPDmessages_messages &data) {
		process(data.vmessages(), data.vchats(), data.vusers());
	}, [&](const MTPDmessages_messagesSlice &data) {
		process(data.vmessages(), data.vchats(), data.vusers());
		fetched.total = data.vcount().v;
		fetched.nextRate = data.vnext_rate().value_or_empty();
	}, [&](const MTPDmessages_channelMessages &data) {
		process(data.vmessages(), data.vchats(), data.vusers());
		fetched.total = data.vcount().v;
	}, [&](const MTPDmessages_messagesNotModified &data) {
		fetched.total = data.vcount().v;
	});
	return fetched;
}

[[nodiscard]] QString ChatKind(not_null<PeerData*> peer) {
	if (peer->isForum()) {
		return u"论坛"_q;
	} else if (peer->isGigagroup() || peer->isMegagroup()) {
		return u"超级群"_q;
	} else if (peer->isBroadcast()) {
		return u"频道"_q;
	}
	return u"群"_q;
}

[[nodiscard]] QString DocumentKind(not_null<DocumentData*> document) {
	if (document->sticker()) {
		return u"贴纸"_q;
	} else if (document->isVideoMessage()) {
		return u"视频消息"_q;
	} else if (document->isVoiceMessage()) {
		return u"语音"_q;
	} else if (document->isAnimation()) {
		return u"GIF"_q;
	} else if (document->isVideoFile()) {
		return u"视频"_q;
	} else if (document->isAudioFile()) {
		return u"音频"_q;
	} else if (document->isImage()) {
		return u"图片"_q;
	}
	return u"文件"_q;
}

[[nodiscard]] QString ForwardedFrom(not_null<HistoryItem*> item) {
	const auto forwarded = item->Get<HistoryMessageForwarded>();
	if (!forwarded) {
		return QString();
	} else if (forwarded->originalSender) {
		return forwarded->originalSender->name();
	} else if (forwarded->originalHiddenSenderInfo) {
		return forwarded->originalHiddenSenderInfo->name;
	}
	return QString();
}

} // namespace

void RequestHistory(
		not_null<Main::Session*> session,
		not_null<PeerData*> peer,
		HistoryPage page,
		FetchDone done) {
	session->api().request(MTPmessages_GetHistory(
		peer->input(),
		MTP_int(int32(page.offsetId)),
		MTP_int(int32(page.offsetDate)),
		MTP_int(page.addOffset),
		MTP_int(page.limit),
		MTP_int(0), // max_id
		MTP_int(0), // min_id
		MTP_long(0) // hash
	)).done([=](const MTPmessages_Messages &result) {
		done(Parse(session, result));
	}).fail([=](const MTP::Error &error) {
		done(Failed(error));
	}).handleFloodErrors().send();
}

void RequestSearch(
		not_null<Main::Session*> session,
		not_null<PeerData*> peer,
		SearchPage page,
		FetchDone done) {
	using Flag = MTPmessages_Search::Flag;
	const auto from = page.from;
	session->api().request(MTPmessages_Search(
		MTP_flags((from ? Flag::f_from_id : Flag())
			| (page.topicId ? Flag::f_top_msg_id : Flag())),
		peer->input(),
		MTP_string(page.query),
		(from ? from->input() : MTP_inputPeerEmpty()),
		MTP_inputPeerEmpty(), // saved_peer_id
		MTP_vector<MTPReaction>(), // saved_reaction
		MTP_int(int32(page.topicId)),
		MTP_inputMessagesFilterEmpty(),
		MTP_int(int32(page.minDate)),
		MTP_int(int32(page.maxDate)),
		MTP_int(int32(page.offsetId)),
		MTP_int(0), // add_offset
		MTP_int(page.limit),
		MTP_int(0), // max_id
		MTP_int(0), // min_id
		MTP_long(0) // hash
	)).done([=](const MTPmessages_Messages &result) {
		done(Parse(session, result));
	}).fail([=](const MTP::Error &error) {
		done(Failed(error));
	}).handleFloodErrors().send();
}

void RequestGlobal(
		not_null<Main::Session*> session,
		GlobalPage page,
		FetchDone done) {
	using Flag = MTPmessages_SearchGlobal::Flag;
	const auto offsetPeer = page.offsetPeer;
	session->api().request(MTPmessages_SearchGlobal(
		MTP_flags((page.groupsOnly ? Flag::f_groups_only : Flag())
			| (page.broadcastsOnly ? Flag::f_broadcasts_only : Flag())),
		MTP_int(0), // folder_id
		MTPInputChannel(), // community
		MTP_string(page.query),
		MTP_inputMessagesFilterEmpty(),
		MTP_int(int32(page.minDate)),
		MTP_int(int32(page.maxDate)),
		MTP_int(page.offsetRate),
		(offsetPeer ? offsetPeer->input() : MTP_inputPeerEmpty()),
		MTP_int(int32(page.offsetId)),
		MTP_int(page.limit)
	)).done([=](const MTPmessages_Messages &result) {
		done(Parse(session, result));
	}).fail([=](const MTP::Error &error) {
		done(Failed(error));
	}).handleFloodErrors().send();
}

QString ErrorText(const MTP::Error &error) {
	return Failed(error).error;
}

int FloodWaitLeft() {
	const auto left = FloodUntil - crl::now();
	return (left > 0) ? int((left + 999) / 1000) : 0;
}

PeerRef RefFor(PeerId id) {
	if (peerIsUser(id)) {
		return {
			.bare = int64(peerToUser(id).bare),
			.type = PeerRef::Type::User,
		};
	} else if (peerIsChat(id)) {
		return {
			.bare = int64(peerToChat(id).bare),
			.type = PeerRef::Type::Chat,
		};
	} else if (peerIsChannel(id)) {
		return {
			.bare = int64(peerToChannel(id).bare),
			.type = PeerRef::Type::Channel,
		};
	}
	return PeerRef();
}

PeerId PeerIdFor(PeerRef ref) {
	const auto bare = BareId(ref.bare);
	switch (ref.type) {
	case PeerRef::Type::Invalid: return PeerId();
	case PeerRef::Type::User: return peerFromUser(UserId(bare));
	case PeerRef::Type::Chat: return peerFromChat(ChatId(bare));
	case PeerRef::Type::Channel: return peerFromChannel(ChannelId(bare));
	}
	Unexpected("Type in Mcp::PeerIdFor.");
}

bool IsAllowedChat(not_null<PeerData*> peer) {
	return (peer->isChat() || peer->isChannel()) && !peer->isMonoforum();
}

ChatInfo DescribeChat(not_null<PeerData*> peer) {
	const auto ref = RefFor(peer->id);
	const auto username = peer->username();
	return {
		.title = peer->name(),
		.kind = ChatKind(peer),
		.username = username,
		.linkTemplate = LinkTemplate(ref, username),
		.id = BotApiId(ref),
	};
}

Entry ConvertItem(not_null<HistoryItem*> item) {
	const auto peer = item->history()->peer;
	const auto from = item->from();
	auto result = Entry();
	auto &message = result.message;
	message.chatId = BotApiId(RefFor(peer->id));
	message.id = int64(item->id.bare);
	message.date = int64(item->date());
	// Channel posts and anonymous admins are "sent" by the chat itself.
	if (from != peer) {
		message.senderName = from->name();
		message.senderUsername = from->username();
		message.senderId = BotApiId(RefFor(from->id));
	}
	message.text = item->originalText().text;
	message.replyToId = int64(item->replyToId().bare);
	message.forwardFrom = ForwardedFrom(item);
	if (const auto media = item->media(); media && !media->webpage()) {
		auto info = MediaInfo{
			.isProtected = item->forbidsSaving() || !peer->allowsForwarding(),
		};
		if (media->photo()) {
			info.kind = u"图片"_q;
		} else if (const auto document = media->document()) {
			info.kind = DocumentKind(document);
			info.name = document->filename();
			info.size = document->size;
			if (!info.isProtected) {
				info.localPath = document->filepath(true);
			}
		}
		if (!info.kind.isEmpty()) {
			message.media = std::move(info);
		} else if (const auto text = media->notificationText().text
			; !text.isEmpty()) {
			message.text += (message.text.isEmpty() ? u"["_q : u"\n["_q)
				+ text
				+ u"]"_q;
		}
	}
	result.chatPeerId = peer->id.value;
	result.senderPeerId = from->id.value;
	result.topicRootId = int64(item->topicRootId().bare);
	if (peer->isForum()) {
		message.topicId = result.topicRootId;
	}
	return result;
}

} // namespace Mcp
