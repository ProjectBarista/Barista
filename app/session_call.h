#pragma once

#include "api/types.h"
#include <QString>
#include <QVariantList>

namespace barista
{
struct SessionCall
{
    QString method;
    QVariantList arguments;
};

// Keep the default path compatible with services that predate video options.
// Pairing always supplies a four-digit code, including randomly generated codes.
inline SessionCall MakeSessionCall(const QString& adapter, const QString& mode, const QString& country,
    bool periodicKeyframes, const QString& code = {}, bool experimentalTsf = false)
{
    const bool pair = !code.isEmpty();
    QVariantList args{adapter};
    if (pair) args << code;
    args << mode << country;
    if (experimentalTsf)
    {
        args << periodicKeyframes << true;
        return {pair ? "PairWithMediaOptions" : "StartSessionWithMediaOptions", args};
    }
    if (periodicKeyframes)
    {
        args << true;
        return {pair ? "PairWithOptions" : "StartSessionWithOptions", args};
    }
    return {pair ? "PairWithCountry" : "StartSessionWithCountry", args};
}

inline SessionCall MakeSessionCall(const api::StartSessionRequest& request, const QString& code = {})
{
    return MakeSessionCall(QString::fromStdString(request.interfaceName),
        QString::fromLatin1(api::SessionModeName(request.mode)),
        QString::fromStdString(request.regulatoryCountry), request.periodicKeyframes, code, request.experimentalTsf);
}

inline bool IsSessionStart(const QString& method)
{
    return method == "StartSessionWithCountry" || method == "PairWithCountry" ||
        method == "StartSessionWithOptions" || method == "PairWithOptions" ||
        method == "StartSessionWithMediaOptions" || method == "PairWithMediaOptions";
}
}
