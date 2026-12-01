/*
This file is part of Milliygram Desktop, a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "milliy/milliy_badges.h"

#include "core/application.h"
#include "data/data_channel.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "settings.h"

#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QJsonParseError>
#include <QtCore/QTimer>
#include <QtCore/QUrl>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>

#include <optional>
#include <unordered_map>

namespace Milliy {
namespace {

constexpr auto kRefreshTimeout = 10 * 60 * 1000;
constexpr auto kChannelShift = int64(-1000000000000LL);

// Keys are Bot API style ids: user > 0, chat = -id, channel = -100<id>.
std::unordered_map<int64, BadgeKind> Badges;
QByteArray LoadedBody;
bool Started = false;

[[nodiscard]] QString CachePath() {
	return cWorkingDir() + u"tdata/milliy_badges.json"_q;
}

[[nodiscard]] int64 BotApiId(PeerId id) {
	if (peerIsUser(id)) {
		return int64(peerToUser(id).bare);
	} else if (peerIsChannel(id)) {
		return kChannelShift - int64(peerToChannel(id).bare);
	} else if (peerIsChat(id)) {
		return -int64(peerToChat(id).bare);
	}
	return 0;
}

[[nodiscard]] PeerId FromBotApiId(int64 id) {
	if (id > 0) {
		return peerFromUser(UserId(BareId(id)));
	} else if (id < kChannelShift) {
		return peerFromChannel(ChannelId(BareId(kChannelShift - id)));
	} else if (id < 0) {
		return peerFromChat(ChatId(BareId(-id)));
	}
	return PeerId();
}

[[nodiscard]] std::optional<std::unordered_map<int64, BadgeKind>> Parse(
		const QByteArray &body) {
	auto error = QJsonParseError();
	const auto document = QJsonDocument::fromJson(body, &error);
	if (error.error != QJsonParseError::NoError || !document.isObject()) {
		return std::nullopt;
	}
	const auto root = document.object();
	const auto items = root.value(u"items"_q);
	if (!items.isArray()) {
		return std::nullopt;
	}
	auto result = std::unordered_map<int64, BadgeKind>();
	for (const auto &value : root.value(u"zs"_q).toArray()) {
		const auto id = int64(value.toDouble());
		if (id) {
			result[id] = BadgeKind::Scam;
		}
	}
	for (const auto &value : items.toArray()) {
		const auto item = value.toObject();
		const auto id = int64(item.value(u"id"_q).toDouble());
		if (!id) {
			continue;
		}
		result[id] = (item.value(u"t"_q).toString() == u"s"_q)
			? BadgeKind::Scam
			: BadgeKind::Verified;
	}
	return result;
}

void Reapply(const std::unordered_map<int64, BadgeKind> &was) {
	if (!Core::IsAppLaunched()) {
		return;
	}
	auto ids = std::vector<int64>();
	ids.reserve(was.size() + Badges.size());
	for (const auto &[id, kind] : was) {
		ids.push_back(id);
	}
	for (const auto &[id, kind] : Badges) {
		ids.push_back(id);
	}
	for (const auto &[index, account] : Core::App().domain().accounts()) {
		const auto session = account->maybeSession();
		if (!session) {
			continue;
		}
		for (const auto id : ids) {
			const auto peerId = FromBotApiId(id);
			const auto peer = peerId
				? session->data().peerLoaded(peerId)
				: nullptr;
			if (!peer) {
				continue;
			}
			const auto old = was.find(id);
			const auto oldKind = (old != end(was))
				? old->second
				: BadgeKind::None;
			if (const auto user = peer->asUser()) {
				auto flags = user->flags();
				if (oldKind == BadgeKind::Verified) {
					flags &= ~UserDataFlag::Verified;
				} else if (oldKind == BadgeKind::Scam) {
					flags &= ~UserDataFlag::Scam;
				}
				user->setFlags(flags);
			} else if (const auto channel = peer->asChannel()) {
				auto flags = channel->flags();
				if (oldKind == BadgeKind::Verified) {
					flags &= ~ChannelDataFlag::Verified;
				} else if (oldKind == BadgeKind::Scam) {
					flags &= ~ChannelDataFlag::Scam;
				}
				channel->setFlags(flags);
			}
		}
	}
}

void Apply(const QByteArray &body, bool save) {
	if (body == LoadedBody) {
		return;
	}
	auto parsed = Parse(body);
	if (!parsed) {
		return;
	}
	auto was = std::move(Badges);
	Badges = std::move(*parsed);
	LoadedBody = body;
	if (save) {
		QFile file(CachePath());
		if (file.open(QIODevice::WriteOnly)) {
			file.write(body);
		}
	}
	Reapply(was);
}

void Refresh() {
	static const auto manager = new QNetworkAccessManager();
	auto request = QNetworkRequest(
		QUrl(u"https://milliygram.cyberhimoya.uz/api/v1/badges"_q));
	request.setHeader(
		QNetworkRequest::UserAgentHeader,
		u"Milliygram Desktop"_q);
	const auto reply = manager->get(request);
	QObject::connect(reply, &QNetworkReply::finished, reply, [=] {
		if (reply->error() == QNetworkReply::NoError) {
			Apply(reply->readAll(), true);
		}
		reply->deleteLater();
		QTimer::singleShot(kRefreshTimeout, [] { Refresh(); });
	});
}

} // namespace

BadgeKind BadgeFor(PeerId id) {
	if (Badges.empty()) {
		return BadgeKind::None;
	}
	const auto i = Badges.find(BotApiId(id));
	return (i != end(Badges)) ? i->second : BadgeKind::None;
}

void StartBadges() {
	if (Started) {
		return;
	}
	Started = true;
	QFile file(CachePath());
	if (file.open(QIODevice::ReadOnly)) {
		Apply(file.readAll(), false);
	}
	QTimer::singleShot(3000, [] { Refresh(); });
}

} // namespace Milliy
