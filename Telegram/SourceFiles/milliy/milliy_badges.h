/*
This file is part of Milliygram Desktop, a fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "data/data_peer_id.h"

namespace Milliy {

// Badges from https://milliygram.cyberhimoya.uz/api/v1/badges
// (the same list the Android app uses): official / verified channels get
// the verified check mark, scam entries and ZIRH spammers get SCAM.
enum class BadgeKind : uchar {
	None,
	Verified,
	Scam,
};

[[nodiscard]] BadgeKind BadgeFor(PeerId id);

// Loads the cached list from tdata and refreshes it from the server.
void StartBadges();

} // namespace Milliy
