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

    if (source == QStringLiteral("TRACKS")) return QStringLiteral("SPOREN");
    if (source == QStringLiteral("VIDEO 1")) return QStringLiteral("VIDEO 1");
    if (source == QStringLiteral("VIDEO 2")) return QStringLiteral("VIDEO 2");
    if (source == QStringLiteral("VIDEO 3")) return QStringLiteral("VIDEO 3");
    if (source == QStringLiteral("AUDIO 1")) return QStringLiteral("AUDIO 1");
    if (source == QStringLiteral("AUDIO 2")) return QStringLiteral("AUDIO 2");
    if (source == QStringLiteral("Marker %1")) return QStringLiteral("Markering %1");
    if (source == QStringLiteral("NEST")) return QStringLiteral("NEST");
    if (source == QStringLiteral("clips")) return QStringLiteral("clips");
    if (source == QStringLiteral("SNAP")) return QStringLiteral("SNAP");
    if (source == QStringLiteral("DROP")) return QStringLiteral("PLAATSEN");
    if (source == QStringLiteral("Multicam Source")) return QStringLiteral("Multicam-bron");
    if (source == QStringLiteral("Multicam: %1")) return QStringLiteral("Multicam: %1");
    if (source == QStringLiteral("Nested Sequence %1")) return QStringLiteral("Geneste sequentie %1");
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
    if (source == QStringLiteral("SOURCE INFORMATION")) return QStringLiteral("BRONINFORMATIE");
    if (source == QStringLiteral("Select a media item to load it in the source monitor.")) return QStringLiteral("Selecteer media om deze in het bronvenster te laden.");
    if (source == QStringLiteral("COLOR CORRECTION")) return QStringLiteral("KLEURCORRECTIE");
    if (source == QStringLiteral("Brightness")) return QStringLiteral("Helderheid");
    if (source == QStringLiteral("Contrast")) return QStringLiteral("Contrast");
    if (source == QStringLiteral("Saturation")) return QStringLiteral("Verzadiging");
    if (source == QStringLiteral("Adjust %1 for the program monitor (%2 to %3).")) return QStringLiteral("Pas %1 aan voor het programmavenster (%2 tot %3).");
    if (source == QStringLiteral("COLOR WHEELS — WARM / COOL")) return QStringLiteral("KLEURWIELEN — WARM / KOEL");
    if (source == QStringLiteral("Shadows")) return QStringLiteral("Schaduwen");
    if (source == QStringLiteral("Midtones")) return QStringLiteral("Middentonen");
    if (source == QStringLiteral("Highlights")) return QStringLiteral("Lichte delen");
    if (source == QStringLiteral("Warm or cool the %1 tonal range.")) return QStringLiteral("Maak het toonbereik %1 warmer of koeler.");
    if (source == QStringLiteral("RGB TONE CURVES")) return QStringLiteral("RGB-TOONCURVEN");
    if (source == QStringLiteral("CREATIVE LOOK PRESETS")) return QStringLiteral("CREATIEVE LOOK-PRESETS");
    if (source == QStringLiteral("Custom")) return QStringLiteral("Aangepast");
    if (source == QStringLiteral("Warm Cinematic")) return QStringLiteral("Warm filmisch");
    if (source == QStringLiteral("Cool Cinematic")) return QStringLiteral("Koel filmisch");
    if (source == QStringLiteral("High Contrast")) return QStringLiteral("Hoog contrast");
    if (source == QStringLiteral("Monochrome")) return QStringLiteral("Monochroom");
    if (source == QStringLiteral("Apply a starting color look. Fine-tune any control afterwards.")) return QStringLiteral("Pas een basis-kleurstijl toe. Verfijn daarna de instellingen.");
    if (source == QStringLiteral("EFFECTS BROWSER")) return QStringLiteral("EFFECTENBROWSER");
    if (source == QStringLiteral("Search effects...")) return QStringLiteral("Effecten zoeken...");
    if (source == QStringLiteral("BLUR  -  Soft focus")) return QStringLiteral("VERVAGEN  -  Zachte focus");
    if (source == QStringLiteral("SHARPEN  -  Detail enhancement")) return QStringLiteral("VERSCHERPEN  -  Detailverbetering");
    if (source == QStringLiteral("VIGNETTE  -  Darken image edges")) return QStringLiteral("VIGNET  -  Beeldranden donkerder maken");
    if (source == QStringLiteral("APPLIED TO SELECTED CLIP")) return QStringLiteral("TOEGEPAST OP GESELECTEERDE CLIP");
    if (source == QStringLiteral("Toggle an effect on or off for the selected clip.")) return QStringLiteral("Schakel een effect in of uit voor de geselecteerde clip.");
    if (source == QStringLiteral("Blur")) return QStringLiteral("Vervagen");
    if (source == QStringLiteral("Sharpen")) return QStringLiteral("Verscherpen");
    if (source == QStringLiteral("Vignette")) return QStringLiteral("Vignet");
    if (source == QStringLiteral("Add Effect to Selected Clip")) return QStringLiteral("Effect toevoegen aan geselecteerde clip");
    if (source == QStringLiteral("Reset Image Effects")) return QStringLiteral("Beeldeffecten herstellen");
    if (source == QStringLiteral("Copy Effects from Selected Clip")) return QStringLiteral("Effecten van geselecteerde clip kopiëren");
    if (source == QStringLiteral("Paste Effects to Selected Clip")) return QStringLiteral("Effecten op geselecteerde clip plakken");
    if (source == QStringLiteral("Apply Effect Preset")) return QStringLiteral("Effectpreset toepassen");
    if (source == QStringLiteral("Save Current as Preset")) return QStringLiteral("Huidige instellingen als preset opslaan");
    if (source == QStringLiteral("Delete Saved Preset")) return QStringLiteral("Opgeslagen preset verwijderen");
    if (source == QStringLiteral("Reset Color Correction")) return QStringLiteral("Kleurcorrectie herstellen");
    if (source == QStringLiteral("ANIMATION — BRIGHTNESS")) return QStringLiteral("ANIMATIE — HELDERHEID");
    if (source == QStringLiteral("Brightness keyframes: 0")) return QStringLiteral("Helderheidskeyframes: 0");
    if (source == QStringLiteral("Add / Update Keyframe")) return QStringLiteral("Keyframe toevoegen / bijwerken");
    if (source == QStringLiteral("Remove Nearest Keyframe")) return QStringLiteral("Dichtstbijzijnde keyframe verwijderen");
    if (source == QStringLiteral("Store the current brightness at the timeline playhead")) return QStringLiteral("Sla de huidige helderheid op bij de afspeelkop");
    if (source == QStringLiteral("Remove the nearest brightness keyframe to the playhead")) return QStringLiteral("Verwijder het dichtstbijzijnde helderheidskeyframe bij de afspeelkop");
    if (source == QStringLiteral("ANIMATION — CONTRAST")) return QStringLiteral("ANIMATIE — CONTRAST");
    if (source == QStringLiteral("Contrast keyframes: 0")) return QStringLiteral("Contrastkeyframes: 0");
    if (source == QStringLiteral("Add / Update Contrast Keyframe")) return QStringLiteral("Contrastkeyframe toevoegen / bijwerken");
    if (source == QStringLiteral("Remove Nearest Contrast Keyframe")) return QStringLiteral("Dichtstbijzijnde contrastkeyframe verwijderen");
    if (source == QStringLiteral("TRANSFORM")) return QStringLiteral("TRANSFORMEREN");
    if (source == QStringLiteral("Scale (%)")) return QStringLiteral("Schaal (%)");
    if (source == QStringLiteral("Position X")) return QStringLiteral("Positie X");
    if (source == QStringLiteral("Position Y")) return QStringLiteral("Positie Y");
    if (source == QStringLiteral("PLAYBACK SPEED")) return QStringLiteral("AFSPEELSNELHEID");
    if (source == QStringLiteral("Speed: 100%")) return QStringLiteral("Snelheid: 100%");
    if (source == QStringLiteral("Set clip playback speed from 25% to 400%. The source range stays unchanged.")) return QStringLiteral("Stel de clipsnelheid in van 25% tot 400%. Het bronbereik blijft ongewijzigd.");
    if (source == QStringLiteral("CLIP TIMING")) return QStringLiteral("CLIPTIMING");
    if (source == QStringLiteral("Timeline Position")) return QStringLiteral("Tijdlijnpositie");
    if (source == QStringLiteral("Source In")) return QStringLiteral("Bron-in");
    if (source == QStringLiteral("Source Out")) return QStringLiteral("Bron-uit");
    if (source == QStringLiteral("Set the clip start position on the sequence timeline.")) return QStringLiteral("Stel de startpositie van de clip op de sequentietijdlijn in.");
    if (source == QStringLiteral("Set the source media in-point. The current source out-point is preserved.")) return QStringLiteral("Stel het bron-inpunt in. Het huidige bron-uitpunt blijft behouden.");
    if (source == QStringLiteral("Set the source media out-point. The current source in-point is preserved.")) return QStringLiteral("Stel het bron-uitpunt in. Het huidige bron-inpunt blijft behouden.");
    if (source == QStringLiteral("Source Out must be later than Source In")) return QStringLiteral("Bron-uit moet later zijn dan Bron-in");
    if (source == QStringLiteral("Clip timing was not changed: check track lock and source media bounds")) return QStringLiteral("Cliptiming is niet gewijzigd: controleer trackvergrendeling en bronmediabereik");
    if (source == QStringLiteral("OPACITY")) return QStringLiteral("DEKKING");
    if (source == QStringLiteral("Opacity: 100%")) return QStringLiteral("Dekking: 100%");
    if (source == QStringLiteral("BLEND MODE")) return QStringLiteral("OVERVLOEIMODUS");
    if (source == QStringLiteral("Normal")) return QStringLiteral("Normaal");
    if (source == QStringLiteral("Multiply")) return QStringLiteral("Vermenigvuldigen");
    if (source == QStringLiteral("Screen")) return QStringLiteral("Bleken");
    if (source == QStringLiteral("Overlay")) return QStringLiteral("Bedekken");
    if (source == QStringLiteral("KEYFRAME INTERPOLATION")) return QStringLiteral("KEYFRAME-INTERPOLATIE");
    if (source == QStringLiteral("Ease In")) return QStringLiteral("Langzaam starten");
    if (source == QStringLiteral("Ease Out")) return QStringLiteral("Langzaam eindigen");
    if (source == QStringLiteral("Ease In-Out")) return QStringLiteral("Langzaam starten en eindigen");
    if (source == QStringLiteral("Bezier")) return QStringLiteral("Bézier");
    if (source == QStringLiteral("Choose how animated clip properties move between keyframes.")) return QStringLiteral("Kies hoe geanimeerde clipeigenschappen tussen keyframes verlopen.");
    if (source == QStringLiteral("BEZIER CONTROL POINTS")) return QStringLiteral("BÉZIER-CONTROLEPUNTEN");
    if (source == QStringLiteral("Control 1 X")) return QStringLiteral("Controlepunt 1 X");
    if (source == QStringLiteral("Control 1 Y")) return QStringLiteral("Controlepunt 1 Y");
    if (source == QStringLiteral("Control 2 X")) return QStringLiteral("Controlepunt 2 X");
    if (source == QStringLiteral("Control 2 Y")) return QStringLiteral("Controlepunt 2 Y");
    if (source == QStringLiteral("Adjust the cubic Bezier curve control point. X is normalized 0–1; Y allows overshoot.")) return QStringLiteral("Pas het controlepunt van de kubische Bézier-curve aan. X loopt van 0–1; Y mag buiten het bereik vallen.");
    if (source == QStringLiteral("Split at playhead")) return QStringLiteral("Splitsen bij afspeelkop");
    if (source == QStringLiteral("Delete clip")) return QStringLiteral("Clip verwijderen");
    if (source == QStringLiteral("Drag to move  •  trim edges  •  click to seek")) return QStringLiteral("Sleep om te verplaatsen  •  randen om bij te snijden  •  klik om te zoeken");
    if (source == QStringLiteral("ZOOM")) return QStringLiteral("ZOOM");
    if (source == QStringLiteral("Timeline Markers")) return QStringLiteral("Tijdlijnmarkeringen");
    if (source == QStringLiteral("Remove Marker")) return QStringLiteral("Markering verwijderen");
    if (source == QStringLiteral("MASTER")) return QStringLiteral("MASTER");
    if (source == QStringLiteral("RESET PEAKS")) return QStringLiteral("PIEKEN RESETTEN");
    if (source == QStringLiteral("Master level: -60 dB to 0 dB")) return QStringLiteral("Masterniveau: -60 dB tot 0 dB");
    if (source == QStringLiteral("Mute the complete master output")) return QStringLiteral("Demp de volledige masteruitgang");
    if (source == QStringLiteral("Clear Peak Hold and clipping warnings on all audio tracks")) return QStringLiteral("Wis piekvasthouding en clippingwaarschuwingen op alle audiosporen");
    if (source == QStringLiteral("Master output muted")) return QStringLiteral("Masteruitgang gedempt");
    if (source == QStringLiteral("Master output unmuted")) return QStringLiteral("Masteruitgang niet gedempt");
    if (source == QStringLiteral("All audio peak meters reset")) return QStringLiteral("Alle audiopiekmeters gereset");
    if (source == QStringLiteral("Zoom timeline out")) return QStringLiteral("Tijdlijn uitzoomen");
    if (source == QStringLiteral("Reset timeline zoom")) return QStringLiteral("Tijdlijnzoom herstellen");
    if (source == QStringLiteral("Zoom timeline in")) return QStringLiteral("Tijdlijn inzoomen");
    if (source == QStringLiteral("Drag a clip to move it, drag either edge to trim, or click the ruler to position the playhead.")) return QStringLiteral("Sleep een clip om deze te verplaatsen, sleep een rand om bij te snijden of klik op de liniaal om de afspeelkop te plaatsen.");
    if (source == QStringLiteral("Double-click a marker to move the playhead to it; right-click to remove it")) return QStringLiteral("Dubbelklik op een markering om de afspeelkop ernaartoe te verplaatsen; klik met rechts om deze te verwijderen");
    if (source == QStringLiteral("Timeline marker removed")) return QStringLiteral("Tijdlijnmarkering verwijderd");
    if (source == QStringLiteral("Place the playhead inside the selected clip to split it")) return QStringLiteral("Plaats de afspeelkop in de geselecteerde clip om deze te splitsen");
    if (source == QStringLiteral("Clip split at playhead")) return QStringLiteral("Clip gesplitst bij afspeelkop");
    if (source == QStringLiteral("Select a timeline clip first")) return QStringLiteral("Selecteer eerst een clip op de tijdlijn");
    if (source == QStringLiteral("Timeline clip deleted")) return QStringLiteral("Tijdlijnclip verwijderd");
    if (source == QStringLiteral("Multicam preview switched to Camera %1")) return QStringLiteral("Multicam-voorbeeld gewisseld naar camera %1");
    return source;
}

} // namespace KadrisLanguage
