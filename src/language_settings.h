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
    if (source == QStringLiteral("&New Project")) return QStringLiteral("&Nieuw project");
    if (source == QStringLiteral("&Open Project...")) return QStringLiteral("&Project openen...");
    if (source == QStringLiteral("Welcome Screen...")) return QStringLiteral("Welkomstscherm...");
    if (source == QStringLiteral("&Save Project")) return QStringLiteral("Project op&slaan");
    if (source == QStringLiteral("Save Project &As...")) return QStringLiteral("Project opslaan &als...");
    if (source == QStringLiteral("Recovery Center...")) return QStringLiteral("Herstelcentrum...");
    if (source == QStringLiteral("Export Video...")) return QStringLiteral("Video exporteren...");
    if (source == QStringLiteral("E&xit")) return QStringLiteral("A&fsluiten");
    if (source == QStringLiteral("Switch to Camera %1")) return QStringLiteral("Schakel naar camera %1");
    if (source == QStringLiteral("Analyze Synchronization...")) return QStringLiteral("Synchronisatie analyseren...");
    if (source == QStringLiteral("Align Angles by First Clip...")) return QStringLiteral("Camerahoeken uitlijnen op eerste clip...");
    if (source == QStringLiteral("Synchronize by Audio...")) return QStringLiteral("Synchroniseren op audio...");
    if (source == QStringLiteral("Last Audio Sync Report...")) return QStringLiteral("Laatste audio-synchronisatierapport...");
    if (source == QStringLiteral("Reset Workspace Layout")) return QStringLiteral("Werkruimte-indeling herstellen");
    if (source == QStringLiteral("Undo")) return QStringLiteral("Ongedaan maken");
    if (source == QStringLiteral("Redo")) return QStringLiteral("Opnieuw uitvoeren");
    if (source == QStringLiteral("Timeline Snapping")) return QStringLiteral("Tijdlijn magnetisch uitlijnen");
    if (source == QStringLiteral("Use camera angle %1 for active multicamera sources")) return QStringLiteral("Gebruik camerahoek %1 voor actieve multicamerabronnen");
    if (source == QStringLiteral("Compare the start positions of clips in the selected multicam source")) return QStringLiteral("Vergelijk de startposities van clips in de geselecteerde multicambron");
    if (source == QStringLiteral("Shift camera angles so their earliest clips share the same start position")) return QStringLiteral("Verschuif camerahoeken zodat hun eerste clips dezelfde startpositie hebben");
    if (source == QStringLiteral("Analyze audio from the first clip on each camera angle and align the waveforms")) return QStringLiteral("Analyseer audio van de eerste clip per camerahoek en lijn de golfvormen uit");
    if (source == QStringLiteral("Show the adjustments and confidence values from the last successful audio sync")) return QStringLiteral("Toon aanpassingen en betrouwbaarheidswaarden van de laatste geslaagde audiosynchronisatie");
    if (source == QStringLiteral("Restore the default Media, Monitor, Inspector and Timeline panel layout")) return QStringLiteral("Herstel de standaardindeling van Media-, Monitor-, Inspector- en tijdlijnpanelen");
    return source;
}

} // namespace KadrisLanguage
