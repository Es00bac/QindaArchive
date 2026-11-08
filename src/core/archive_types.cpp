// SPDX-License-Identifier: LGPL-3.0-or-later
#include "archive_types.h"

namespace qa {

QString statusName(Status s)
{
    switch (s) {
    case Status::Ok: return QStringLiteral("ok");
    case Status::Cancelled: return QStringLiteral("cancelled");
    case Status::PasswordRequired: return QStringLiteral("password-required");
    case Status::WrongPassword: return QStringLiteral("wrong-password");
    case Status::Unsupported: return QStringLiteral("unsupported");
    case Status::ToolMissing: return QStringLiteral("tool-missing");
    case Status::NotFound: return QStringLiteral("not-found");
    case Status::Corrupt: return QStringLiteral("corrupt");
    case Status::Failed: return QStringLiteral("failed");
    }
    return QStringLiteral("unknown");
}

} // namespace qa
