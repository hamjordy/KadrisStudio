#include "language_settings.h"

#include <cassert>

int main()
{
    using KadrisLanguage::normalizeLanguage;
    using KadrisLanguage::resolveLanguage;

    assert(normalizeLanguage(QStringLiteral("nl_NL")) == QStringLiteral("nl"));
    assert(normalizeLanguage(QStringLiteral("nl-NL")) == QStringLiteral("nl"));
    assert(normalizeLanguage(QStringLiteral("NL")) == QStringLiteral("nl"));
    assert(normalizeLanguage(QStringLiteral("en_US")) == QStringLiteral("en"));
    assert(normalizeLanguage(QStringLiteral("de_DE")) == QStringLiteral("en"));

    assert(resolveLanguage(QStringLiteral("en"), QStringLiteral("nl_NL")) == QStringLiteral("en"));
    assert(resolveLanguage(QStringLiteral("nl"), QStringLiteral("en_US")) == QStringLiteral("nl"));
    assert(resolveLanguage(QString(), QStringLiteral("nl_NL")) == QStringLiteral("nl"));
    assert(resolveLanguage(QString(), QStringLiteral("en_US")) == QStringLiteral("en"));
    assert(resolveLanguage(QString(), QStringLiteral("de_DE")) == QStringLiteral("en"));
    assert(resolveLanguage(QStringLiteral("auto"), QStringLiteral("nl_NL")) == QStringLiteral("nl"));
    assert(resolveLanguage(QStringLiteral("auto"), QStringLiteral("en_US")) == QStringLiteral("en"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("&New Project")) == QStringLiteral("&Nieuw project"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("Export Video...")) == QStringLiteral("Video exporteren..."));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("Undo")) == QStringLiteral("Ongedaan maken"));
    assert(KadrisLanguage::uiText(QStringLiteral("en"), QStringLiteral("&New Project")) == QStringLiteral("&New Project"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("Unknown action")) == QStringLiteral("Unknown action"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("Zoom Timeline In")) == QStringLiteral("Tijdlijn inzoomen"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("Sequence Settings...")) == QStringLiteral("Sequentie-instellingen..."));
    assert(KadrisLanguage::uiText(QStringLiteral("en"), QStringLiteral("Nest Selected Clips...")) == QStringLiteral("Nest Selected Clips..."));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("Import")) == QStringLiteral("Importeren"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("Play Timeline")) == QStringLiteral("Tijdlijn afspelen"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("All media")) == QStringLiteral("Alle media"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("TRACKS")) == QStringLiteral("SPOREN"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("Marker %1")).arg(3) == QStringLiteral("Markering 3"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("Nested Sequence %1")).arg(2) == QStringLiteral("Geneste sequentie 2"));
    assert(KadrisLanguage::uiText(QStringLiteral("en"), QStringLiteral("Import")) == QStringLiteral("Import"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("SOURCE INFORMATION")) == QStringLiteral("BRONINFORMATIE"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("EFFECTS BROWSER")) == QStringLiteral("EFFECTENBROWSER"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("KEYFRAME INTERPOLATION")) == QStringLiteral("KEYFRAME-INTERPOLATIE"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("Warm Cinematic")) == QStringLiteral("Warm filmisch"));
    assert(KadrisLanguage::uiText(QStringLiteral("en"), QStringLiteral("Opacity: 100%")) == QStringLiteral("Opacity: 100%"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("Split at playhead")) == QStringLiteral("Splitsen bij afspeelkop"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("Timeline Markers")) == QStringLiteral("Tijdlijnmarkeringen"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("RESET PEAKS")) == QStringLiteral("PIEKEN RESETTEN"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("Zoom timeline in")) == QStringLiteral("Tijdlijn inzoomen"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("Master output muted")) == QStringLiteral("Masteruitgang gedempt"));
    assert(KadrisLanguage::uiText(QStringLiteral("en"), QStringLiteral("Timeline Markers")) == QStringLiteral("Timeline Markers"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("Export Settings")) == QStringLiteral("Exportinstellingen"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("Clear finished")) == QStringLiteral("Afgeronde wissen"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("Cancel pending exports")) == QStringLiteral("Exportopdrachten annuleren"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("Cancel selected")) == QStringLiteral("Selectie annuleren"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("Retry selected")) == QStringLiteral("Selectie opnieuw proberen"));
    assert(KadrisLanguage::uiText(QStringLiteral("en"), QStringLiteral("Retry selected")) == QStringLiteral("Retry selected"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("Retry unavailable")) == QStringLiteral("Opnieuw proberen niet mogelijk"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("This export cannot be retried because another queued or running export uses the same destination. Choose a different destination.")) == QStringLiteral("Deze export kan niet opnieuw worden geprobeerd omdat een andere export in de wachtrij staat of wordt uitgevoerd met dezelfde bestemming. Kies een andere bestemming."));
    assert(KadrisLanguage::uiText(QStringLiteral("en"), QStringLiteral("Retry unavailable")) == QStringLiteral("Retry unavailable"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("Cancel selected export")) == QStringLiteral("Geselecteerde export annuleren"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("Cancel this pending export?\n%1")).arg(QStringLiteral("video.mp4")) == QStringLiteral("Deze openstaande export annuleren?\nvideo.mp4"));
    assert(KadrisLanguage::uiText(QStringLiteral("en"), QStringLiteral("Cancel selected")) == QStringLiteral("Cancel selected"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("Cancel all %1 pending export(s)?")).arg(3) == QStringLiteral("Alle 3 openstaande exportopdrachten annuleren?"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("Cancel the export that is currently rendering?")) == QStringLiteral("De export die momenteel wordt gerenderd annuleren?"));
    assert(KadrisLanguage::uiText(QStringLiteral("en"), QStringLiteral("Cancel the export that is currently rendering?")) == QStringLiteral("Cancel the export that is currently rendering?"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("Destination already queued")) == QStringLiteral("Bestemming staat al in de wachtrij"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("An export to this destination is already queued or running. Choose a different file.")) == QStringLiteral("Er staat al een export naar deze bestemming in de wachtrij of deze wordt uitgevoerd. Kies een ander bestand."));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("Queue Export Settings")) == QStringLiteral("Instellingen exportwachtrij"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("Resolution:")) == QStringLiteral("Resolutie:"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("Cancel Export")) == QStringLiteral("Export annuleren"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("Export Complete")) == QStringLiteral("Export voltooid"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("MP4 export started")) == QStringLiteral("MP4-export gestart"));
    assert(KadrisLanguage::uiText(QStringLiteral("en"), QStringLiteral("Export Settings")) == QStringLiteral("Export Settings"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("Import Media")) == QStringLiteral("Media importeren"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("Imported %1 media item(s)")).arg(4) == QStringLiteral("4 media-item(s) geïmporteerd"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("Relink Media")) == QStringLiteral("Media opnieuw koppelen"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("Collect Project Media")) == QStringLiteral("Projectmedia verzamelen"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("Media Health Report")) == QStringLiteral("Media-statusrapport"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("Media health: %1 available, %2 missing, %3 unavailable, %4 relinked this session, %5 bytes total.")).arg(2).arg(1).arg(1).arg(1).arg(4096) == QStringLiteral("Mediastatus: 2 beschikbaar, 1 ontbrekend, 1 niet beschikbaar, 1 opnieuw gekoppeld deze sessie, totaal 4096 bytes."));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("Unavailable media entries")) == QStringLiteral("Niet-beschikbare media-items"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("Copy Report")) == QStringLiteral("Rapport kopiëren"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("Save Report...")) == QStringLiteral("Rapport opslaan..."));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("Report files (*.txt *.csv);;Text files (*.txt);;CSV files (*.csv)")) == QStringLiteral("Rapportbestanden (*.txt *.csv);;Tekstbestanden (*.txt);;CSV-bestanden (*.csv)"));
    assert(KadrisLanguage::uiText(QStringLiteral("en"), QStringLiteral("Copy Report")) == QStringLiteral("Copy Report"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("Missing media files")) == QStringLiteral("Ontbrekende mediabestanden"));
    assert(KadrisLanguage::uiText(QStringLiteral("en"), QStringLiteral("Media Health Report")) == QStringLiteral("Media Health Report"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("Autosave failed — the original project is unchanged")) == QStringLiteral("Automatisch opslaan mislukt — het oorspronkelijke project is ongewijzigd"));
    assert(KadrisLanguage::uiText(QStringLiteral("en"), QStringLiteral("Collect Project Media")) == QStringLiteral("Collect Project Media"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("Relink All Missing Media...")) == QStringLiteral("Alle ontbrekende media opnieuw koppelen..."));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("No missing media files were found")) == QStringLiteral("Er zijn geen ontbrekende mediabestanden gevonden"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("Automatically relinked %1 missing media file(s); %2 ambiguous match(es) skipped. Save the project to keep changes.")).arg(3).arg(1) == QStringLiteral("3 ontbrekende mediabestand(en) automatisch opnieuw gekoppeld; 1 onduidelijke overeenkomst(en) overgeslagen. Sla het project op om wijzigingen te bewaren."));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("Status")) == QStringLiteral("Status"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("File name")) == QStringLiteral("Bestandsnaam"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("Path")) == QStringLiteral("Pad"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("Size (bytes)")) == QStringLiteral("Grootte (bytes)"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("Last modified")) == QStringLiteral("Laatst gewijzigd"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("Missing")) == QStringLiteral("Ontbreekt"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("Unavailable")) == QStringLiteral("Niet beschikbaar"));
    assert(KadrisLanguage::uiText(QStringLiteral("nl"), QStringLiteral("Available")) == QStringLiteral("Beschikbaar"));
    return 0;
}
