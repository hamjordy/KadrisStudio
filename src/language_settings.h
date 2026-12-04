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


inline QString uiText(const QString &language, const QString &source)
{
    if (normalizeLanguage(language) != QStringLiteral("nl"))
        return source;

    if (source == QStringLiteral("&Settings")) return QStringLiteral("&Instellingen");
    if (source == QStringLiteral("Language")) return QStringLiteral("Taal");
    if (source == QStringLiteral("Follow Windows language")) return QStringLiteral("Windows-taal volgen");
    if (source == QStringLiteral("&Multicam")) return QStringLiteral("&Multicam");
    if (source == QStringLiteral("&Window")) return QStringLiteral("&Venster");
    if (source == QStringLiteral("&File")) return QStringLiteral("&Bestand");
    if (source == QStringLiteral("&Edit")) return QStringLiteral("&Bewerken");
    if (source == QStringLiteral("&Clip")) return QStringLiteral("&Clip");
    if (source == QStringLiteral("&View")) return QStringLiteral("&Beeld");
    if (source == QStringLiteral("Workspaces")) return QStringLiteral("Werkruimten");
    if (source == QStringLiteral("Saved Workspaces")) return QStringLiteral("Opgeslagen werkruimten");
    if (source == QStringLiteral("&Sequence")) return QStringLiteral("&Sequentie");
    if (source == QStringLiteral("&Media")) return QStringLiteral("&Media");
    if (source == QStringLiteral("Nederlands")) return QStringLiteral("Nederlands");
    if (source == QStringLiteral("English")) return QStringLiteral("Engels");
    return source;
}

} // namespace KadrisLanguage
