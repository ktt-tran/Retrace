#pragma once
#include <QString>
#include <QUuid>
#include <QDateTime>

namespace veritas {
inline QString newId() { return QUuid::createUuid().toString(QUuid::WithoutBraces); }
inline QString nowIso() { return QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs); }
} // namespace veritas
