/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mcp/mcp_media.h"

#include "base/call_delayed.h"
#include "data/data_document.h"
#include "data/data_file_origin.h"
#include "data/data_media_types.h"
#include "data/data_photo.h"
#include "data/data_photo_media.h"
#include "data/data_session.h"
#include "history/history.h"
#include "history/history_item.h"
#include "main/main_session.h"

#include <QtCore/QMimeDatabase>

namespace Mcp {
namespace {

constexpr auto kDownloadTimeout = 120 * crl::time(1000);
constexpr auto kInlineImageMax = int64(5) * 1024 * 1024;

using Done = Fn<void(ToolResult)>;

struct State {
	Done done;
	rpl::lifetime lifetime;
};

[[nodiscard]] bool InlineMime(const QString &mime) {
	return (mime == u"image/jpeg"_q)
		|| (mime == u"image/png"_q)
		|| (mime == u"image/gif"_q)
		|| (mime == u"image/webp"_q);
}

[[nodiscard]] ToolResult SavedResult(
		const QString &path,
		const QString &kind,
		const QString &mime) {
	const auto info = QFileInfo(path);
	auto result = TextResult(u"已下载：%1\n类型：%2，大小：%3"_q.arg(
		info.absoluteFilePath(),
		kind,
		FormatSize(info.size())));
	if (InlineMime(mime) && info.size() <= kInlineImageMax) {
		auto file = QFile(path);
		if (file.open(QIODevice::ReadOnly)) {
			result.content.push_back({
				.data = file.readAll(),
				.mimeType = mime,
				.type = ToolContent::Type::Image,
			});
		}
	}
	return result;
}

[[nodiscard]] Done Finisher(const std::shared_ptr<State> &state) {
	return [=](ToolResult result) {
		// Destroying the lifetime may drop the last other reference.
		const auto strong = state;
		if (const auto done = base::take(strong->done)) {
			strong->lifetime.destroy();
			done(std::move(result));
		}
	};
}

void DownloadDocument(
		not_null<HistoryItem*> item,
		not_null<DocumentData*> document,
		const QString &kind,
		const QString &directory,
		Done done) {
	const auto mime = document->mimeString();
	if (const auto existing = document->filepath(true); !existing.isEmpty()) {
		done(SavedResult(existing, kind, mime));
		return;
	}
	const auto suffix = QMimeDatabase().mimeTypeForName(
		mime).preferredSuffix();
	const auto path = QDir(directory).absoluteFilePath(MediaFileName(
		int64(item->id.bare),
		document->filename(),
		suffix));
	if (const auto info = QFileInfo(path)
		; info.exists() && info.size() == document->size) {
		done(SavedResult(path, kind, mime));
		return;
	} else if (!QDir().mkpath(directory)) {
		done(ErrorResult(u"无法创建目录 %1。"_q.arg(directory)));
		return;
	}
	const auto session = &item->history()->session();
	const auto state = std::make_shared<State>(State{
		.done = std::move(done),
	});
	const auto finish = Finisher(state);
	const auto check = [=] {
		if (document->loading()) {
			return;
		} else if (const auto saved = document->filepath(true)
			; !saved.isEmpty()) {
			finish(SavedResult(saved, kind, mime));
		} else if (document->status == FileDownloadFailed
			|| document->cancelled()) {
			finish(ErrorResult(u"下载失败。"_q));
		}
	};
	session->data().documentLoadProgress(
	) | rpl::filter([=](not_null<DocumentData*> updated) {
		return (updated == document);
	}) | rpl::on_next([=](not_null<DocumentData*>) {
		check();
	}, state->lifetime);
	base::call_delayed(kDownloadTimeout, session, [=] {
		if (!state->done) {
			return;
		}
		// Answer first, so the cancel event can't report a plain failure.
		const auto loading = document->loading();
		finish(ErrorResult(u"下载超过 %1 秒，已取消。"_q.arg(
			kDownloadTimeout / 1000)));
		if (loading) {
			document->cancel();
		}
	});
	document->save(Data::FileOriginMessage(item->fullId()), path);
	check();
}

void DownloadPhoto(
		not_null<HistoryItem*> item,
		not_null<PhotoData*> photo,
		const QString &kind,
		const QString &directory,
		Done done) {
	const auto mime = u"image/jpeg"_q;
	const auto path = QDir(directory).absoluteFilePath(MediaFileName(
		int64(item->id.bare),
		QString(),
		u"jpg"_q));
	if (QFileInfo::exists(path)) {
		done(SavedResult(path, kind, mime));
		return;
	} else if (!QDir().mkpath(directory)) {
		done(ErrorResult(u"无法创建目录 %1。"_q.arg(directory)));
		return;
	}
	const auto session = &item->history()->session();
	const auto media = photo->createMediaView();
	const auto state = std::make_shared<State>(State{
		.done = std::move(done),
	});
	const auto finish = Finisher(state);
	const auto check = [=] {
		if (!media->loaded()) {
			if (photo->failed(Data::PhotoSize::Large)) {
				finish(ErrorResult(u"下载失败。"_q));
			}
		} else if (!media->saveToFile(path)) {
			finish(ErrorResult(u"无法写入 %1。"_q.arg(path)));
		} else {
			finish(SavedResult(path, kind, mime));
		}
	};
	session->downloaderTaskFinished(
	) | rpl::on_next(check, state->lifetime);
	base::call_delayed(kDownloadTimeout, session, [=] {
		finish(ErrorResult(u"下载超过 %1 秒，已取消。"_q.arg(
			kDownloadTimeout / 1000)));
	});
	media->wanted(
		Data::PhotoSize::Large,
		Data::FileOriginMessage(item->fullId()));
	check();
}

} // namespace

void DownloadMedia(
		not_null<HistoryItem*> item,
		const MediaInfo &info,
		const QString &directory,
		Fn<void(ToolResult)> done) {
	const auto media = item->media();
	if (const auto photo = media ? media->photo() : nullptr) {
		DownloadPhoto(item, photo, info.kind, directory, std::move(done));
	} else if (const auto document = media ? media->document() : nullptr) {
		DownloadDocument(
			item,
			document,
			info.kind,
			directory,
			std::move(done));
	} else {
		done(ErrorResult(u"消息 #%1 里没有图片或文件。"_q.arg(item->id.bare)));
	}
}

} // namespace Mcp
