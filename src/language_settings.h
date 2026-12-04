#pragma once

#include <QString>
#include <QLocale>

namespace KadrisLanguage {

inline QString normalizeLanguage(const QString &language)
{
    const QString value = language.trimmed().toLower();
    if (value == QStringLiteral("nl") || value.startsWith(QStringLiteral("nl_"))
        || value.startsWith(QStringLiteral("nl-")))
        return QStringLiteral("nl");
    return QStringLiteral("en");
}

inline QString resolveLanguage(const QString &savedPreference, const QString &systemLocale)
{
    if (!savedPreference.trimmed().isEmpty()
        && savedPreference.trimmed().compare(QStringLiteral("auto"), Qt::CaseInsensitive) != 0)
        return normalizeLanguage(savedPreference);
    return normalizeLanguage(systemLocale);
}

inline QString systemLanguage()
{
    return normalizeLanguage(QLocale::system().name());
}

} // namespace KadrisLanguage
