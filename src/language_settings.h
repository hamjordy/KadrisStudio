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
    if (source == QStringLiteral("Zoom Timeline In")) return QStringLiteral("Tijdlijn inzoomen");
    if (source == QStringLiteral("Zoom Timeline Out")) return QStringLiteral("Tijdlijn uitzoomen");
    if (source == QStringLiteral("Reset Timeline Zoom")) return QStringLiteral("Tijdlijnzoom herstellen");
    if (source == QStringLiteral("Focus Timeline")) return QStringLiteral("Tijdlijn focussen");
    if (source == QStringLiteral("Editing")) return QStringLiteral("Montage");
    if (source == QStringLiteral("Effects")) return QStringLiteral("Effecten");
    if (source == QStringLiteral("Color")) return QStringLiteral("Kleur");
    if (source == QStringLiteral("Reset Panels")) return QStringLiteral("Panelen herstellen");
    if (source == QStringLiteral("Save Current Workspace...")) return QStringLiteral("Huidige werkruimte opslaan...");
    if (source == QStringLiteral("Export Saved Workspace...")) return QStringLiteral("Opgeslagen werkruimte exporteren...");
    if (source == QStringLiteral("Import Workspace...")) return QStringLiteral("Werkruimte importeren...");
    if (source == QStringLiteral("Rename Saved Workspace...")) return QStringLiteral("Opgeslagen werkruimte hernoemen...");
    if (source == QStringLiteral("Delete Saved Workspace...")) return QStringLiteral("Opgeslagen werkruimte verwijderen...");
    if (source == QStringLiteral("No saved workspaces")) return QStringLiteral("Geen opgeslagen werkruimten");
    if (source == QStringLiteral("Sequence Settings...")) return QStringLiteral("Sequentie-instellingen...");
    if (source == QStringLiteral("Previous Frame")) return QStringLiteral("Vorig frame");
    if (source == QStringLiteral("Next Frame")) return QStringLiteral("Volgend frame");
    if (source == QStringLiteral("J - Previous Frame")) return QStringLiteral("J - Vorig frame");
    if (source == QStringLiteral("K - Pause Timeline")) return QStringLiteral("K - Tijdlijn pauzeren");
    if (source == QStringLiteral("L - Play Timeline")) return QStringLiteral("L - Tijdlijn afspelen");
    if (source == QStringLiteral("Apply Cross Dissolve to Selected Clips")) return QStringLiteral("Crossfade toepassen op geselecteerde clips");
    if (source == QStringLiteral("Add Edit to All Tracks")) return QStringLiteral("Knip toevoegen aan alle tracks");
    if (source == QStringLiteral("Ripple Delete Selected Clip")) return QStringLiteral("Rimpelverwijdering geselecteerde clip");
    if (source == QStringLiteral("Create Multicam Source...")) return QStringLiteral("Multicam-bron maken...");
    if (source == QStringLiteral("Nest Selected Clips...")) return QStringLiteral("Geselecteerde clips nesten...");
    if (source == QStringLiteral("Rename Selected Nested Sequence...")) return QStringLiteral("Geselecteerde geneste sequentie hernoemen...");
    if (source == QStringLiteral("Split Selected Clip at Playhead")) return QStringLiteral("Geselecteerde clip splitsen bij afspeelkop");
    if (source == QStringLiteral("Delete Selected Clip")) return QStringLiteral("Geselecteerde clip verwijderen");
    if (source == QStringLiteral("Nudge Clip Left by One Frame")) return QStringLiteral("Clip één frame naar links verplaatsen");
    if (source == QStringLiteral("Nudge Clip Right by One Frame")) return QStringLiteral("Clip één frame naar rechts verplaatsen");
    if (source == QStringLiteral("Slip Selected Clip...")) return QStringLiteral("Clipinhoud verschuiven...");
    if (source == QStringLiteral("Slide Selected Clip...")) return QStringLiteral("Clip verplaatsen...");
    if (source == QStringLiteral("Rate Stretch Selected Clip...")) return QStringLiteral("Clipsnelheid en duur aanpassen...");
    if (source == QStringLiteral("Roll Edit Selected Cut...")) return QStringLiteral("Montagepunt verschuiven...");
    if (source == QStringLiteral("Trim In Point...")) return QStringLiteral("In-punt bijsnijden...");
    if (source == QStringLiteral("Trim Out Point...")) return QStringLiteral("Uit-punt bijsnijden...");
    if (source == QStringLiteral("Ripple Trim Selected Clip...")) return QStringLiteral("Clip rimpelbijsnijden...");
    if (source == QStringLiteral("PROGRAM MONITOR")) return QStringLiteral("PROGRAMMAVENSTER");
    if (source == QStringLiteral("No source loaded")) return QStringLiteral("Geen bron geladen");
    if (source == QStringLiteral("Source and timeline preview")) return QStringLiteral("Bron- en tijdlijnvoorbeeld");
    if (source == QStringLiteral("Source Play")) return QStringLiteral("Bron afspelen");
    if (source == QStringLiteral("Stop Source")) return QStringLiteral("Bron stoppen");
    if (source == QStringLiteral("Play Timeline")) return QStringLiteral("Tijdlijn afspelen");
    if (source == QStringLiteral("Stop Timeline")) return QStringLiteral("Tijdlijn stoppen");
    if (source == QStringLiteral("SEQUENCE")) return QStringLiteral("SEQUENTIE");
    if (source == QStringLiteral("TIMELINE POSITION")) return QStringLiteral("TIJDLIJNPOSITIE");
    if (source == QStringLiteral("ROOT SEQUENCE")) return QStringLiteral("HOOFDSEQUENTIE");
    if (source == QStringLiteral("← Parent Sequence")) return QStringLiteral("← Bovenliggende sequentie");
    if (source == QStringLiteral("Return to the sequence that contains this Nest (Shift+Enter)")) return QStringLiteral("Terug naar de sequentie die deze nest bevat (Shift+Enter)");
    if (source == QStringLiteral("EDITING:")) return QStringLiteral("BEWERKEN:");
    if (source == QStringLiteral("↥ Root Sequence")) return QStringLiteral("↥ Hoofdsequentie");
    if (source == QStringLiteral("Return to the root timeline, preserving every nested edit")) return QStringLiteral("Terug naar de hoofdtijdlijn met behoud van alle geneste bewerkingen");
    if (source == QStringLiteral("Media")) return QStringLiteral("Media");
    if (source == QStringLiteral("Import")) return QStringLiteral("Importeren");
    if (source == QStringLiteral("Add to timeline")) return QStringLiteral("Aan tijdlijn toevoegen");
    if (source == QStringLiteral("Search media by name, format, or path...")) return QStringLiteral("Media zoeken op naam, formaat of pad...");
    if (source == QStringLiteral("Filter the Media panel without removing items from the project.")) return QStringLiteral("Filter het Mediapaneel zonder items uit het project te verwijderen.");
    if (source == QStringLiteral("All media")) return QStringLiteral("Alle media");
    if (source == QStringLiteral("Video")) return QStringLiteral("Video");
    if (source == QStringLiteral("Audio")) return QStringLiteral("Audio");
    if (source == QStringLiteral("Images")) return QStringLiteral("Afbeeldingen");
    if (source == QStringLiteral("Favorites")) return QStringLiteral("Favorieten");
    if (source == QStringLiteral("Color labeled")) return QStringLiteral("Met kleurlabel");
    if (source == QStringLiteral("Missing media")) return QStringLiteral("Ontbrekende media");
    if (source == QStringLiteral("Filter by media type, favorites, color labels, or missing source files.")) return QStringLiteral("Filter op mediatype, favorieten, kleurlabels of ontbrekende bronbestanden.");
    if (source == QStringLiteral("Name (A–Z)")) return QStringLiteral("Naam (A–Z)");
    if (source == QStringLiteral("Type")) return QStringLiteral("Type");
    if (source == QStringLiteral("Date modified (newest)")) return QStringLiteral("Wijzigingsdatum (nieuwste)");
    if (source == QStringLiteral("Sort the Media Library.")) return QStringLiteral("Mediabibliotheek sorteren.");
    if (source == QStringLiteral("Add Folder…")) return QStringLiteral("Map toevoegen…");
    if (source == QStringLiteral("Recursively import supported media from a folder")) return QStringLiteral("Ondersteunde media uit een map en submappen importeren");
    if (source == QStringLiteral("Import Media Folder")) return QStringLiteral("Mediamap importeren");
    if (source == QStringLiteral("Name")) return QStringLiteral("Naam");
    if (source == QStringLiteral("Format")) return QStringLiteral("Formaat");
    if (source == QStringLiteral("Modified")) return QStringLiteral("Gewijzigd");
    if (source == QStringLiteral("Add to Favorites")) return QStringLiteral("Aan favorieten toevoegen");
    if (source == QStringLiteral("Remove from Favorites")) return QStringLiteral("Uit favorieten verwijderen");
    if (source == QStringLiteral("Set Color Label")) return QStringLiteral("Kleurlabel instellen");
    if (source == QStringLiteral("None")) return QStringLiteral("Geen");
    if (source == QStringLiteral("Red")) return QStringLiteral("Rood");
    if (source == QStringLiteral("Orange")) return QStringLiteral("Oranje");
    if (source == QStringLiteral("Yellow")) return QStringLiteral("Geel");
    if (source == QStringLiteral("Green")) return QStringLiteral("Groen");
    if (source == QStringLiteral("Blue")) return QStringLiteral("Blauw");
    if (source == QStringLiteral("Purple")) return QStringLiteral("Paars");
    if (source == QStringLiteral("Add to Timeline")) return QStringLiteral("Aan tijdlijn toevoegen");
    if (source == QStringLiteral("Open Containing Folder")) return QStringLiteral("Bovenliggende map openen");
    if (source == QStringLiteral("Copy File Path")) return QStringLiteral("Bestandspad kopiëren");
    if (source == QStringLiteral("Media Properties…")) return QStringLiteral("Media-eigenschappen…");
    if (source == QStringLiteral("Could not open the media folder")) return QStringLiteral("De mediamap kon niet worden geopend");
    if (source == QStringLiteral("Media file path copied")) return QStringLiteral("Bestandspad gekopieerd");
    if (source == QStringLiteral("Available")) return QStringLiteral("Beschikbaar");
    if (source == QStringLiteral("Favorite")) return QStringLiteral("Favoriet");
    if (source == QStringLiteral("Color label")) return QStringLiteral("Kleurlabel");
    if (source == QStringLiteral("Location")) return QStringLiteral("Locatie");
    if (source == QStringLiteral("File size")) return QStringLiteral("Bestandsgrootte");
    if (source == QStringLiteral("Rename Folder Display Name…")) return QStringLiteral("Mapweergavenaam wijzigen…");
    if (source == QStringLiteral("Yes")) return QStringLiteral("Ja");
    if (source == QStringLiteral("No")) return QStringLiteral("Nee");
    if (source == QStringLiteral("Unavailable")) return QStringLiteral("Niet beschikbaar");
    if (source == QStringLiteral("Timeline")) return QStringLiteral("Tijdlijn");
    if (source == QStringLiteral("Inspector")) return QStringLiteral("Inspector");
    return source;
}

} // namespace KadrisLanguage
