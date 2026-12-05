#pragma once

#include <QByteArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtEndian>

namespace p1::algorithms::resident {
constexpr int protocolVersion = 1;
constexpr quint32 maxPayload = 64 * 1024;
constexpr quint64 maxWorkerAddressSpace = 2ull * 1024 * 1024 * 1024;
constexpr auto revision = "19ef34e1f57ff2f2484231aa0d01dfffea986ec1";

inline QByteArray frame(const QJsonObject& object) {
    const auto payload = QJsonDocument(object).toJson(QJsonDocument::Compact);
    if (payload.isEmpty() || payload.size() > maxPayload) return {};
    QByteArray bytes(4, '\0');
    qToBigEndian<quint32>(payload.size(), bytes.data());
    bytes += payload;
    return bytes;
}

inline quint32 payloadSize(const QByteArray& header) {
    return qFromBigEndian<quint32>(header.constData());
}

inline QJsonObject decode(const QByteArray& payload) {
    return QJsonDocument::fromJson(payload).object();
}

inline bool envelopeMatches(const QJsonObject& message, const QString& generation,
                            const QString& request, const QString& kind) {
    return message.value("v").toInt() == protocolVersion &&
        message.value("generation").toString() == generation &&
        message.value("id").toString() == request && message.value("kind").toString() == kind;
}
}
