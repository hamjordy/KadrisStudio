#include "mainwindow.h"
#include <QApplication>
#include <QSettings>
#include "language_settings.h"
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QFile>
#include <QFont>
#include <QFontDatabase>
#include <QDir>
#include <QIcon>
#include <QImage>
#include <QLinearGradient>
#include <QLayout>
#include <QRegion>
#include <QPainter>
#include <QPixmap>
#include <QSplashScreen>
#include <QTextStream>
#include <QTimer>

namespace {
QPixmap createStartupSplash()
{
    QPixmap splash(760, 420);
    splash.fill(QColor("#0d1118"));

    QPainter painter(&splash);
    painter.setRenderHint(QPainter::Antialiasing, true);

    QLinearGradient background(0, 0, 760, 420);
    background.setColorAt(0.0, QColor("#111923"));
    background.setColorAt(0.62, QColor("#171326"));
    background.setColorAt(1.0, QColor("#0b1017"));
    painter.fillRect(splash.rect(), background);

    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(132, 83, 190, 32));
    painter.drawEllipse(510, -170, 420, 420);
    painter.setBrush(QColor(132, 83, 190, 18));
    painter.drawEllipse(565, -115, 310, 310);
    painter.fillRect(0, 0, 7, 420, QColor("#9865d4"));

    const QPixmap logo = QIcon(":/assets/kadris-studio.svg").pixmap(104, 104);
    painter.drawPixmap(66, 94, logo);

    QFont brandFont("Noto Sans", 30, QFont::Bold);
    painter.setFont(brandFont);
    painter.setPen(QColor("#f3edf9"));
    painter.drawText(QRect(190, 108, 500, 48), Qt::AlignLeft | Qt::AlignVCenter,
        "KadrisStudio");

    QFont taglineFont("Noto Sans", 11);
    painter.setFont(taglineFont);
    painter.setPen(QColor("#b7a9c8"));
    painter.drawText(QRect(193, 162, 500, 30), Qt::AlignLeft | Qt::AlignVCenter,
        "VIDEO  •  SOUND  •  STORY");

    painter.setPen(QColor("#d4c9e2"));
    painter.setFont(QFont("Noto Sans", 10));
    painter.drawText(QRect(68, 294, 620, 28), Qt::AlignLeft | Qt::AlignVCenter,
        "Preparing your creative workspace…");

    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor("#2a2535"));
    painter.drawRoundedRect(QRect(68, 338, 624, 5), 2, 2);
    painter.setBrush(QColor("#a77be8"));
    painter.drawRoundedRect(QRect(68, 338, 180, 5), 2, 2);

    painter.setPen(QColor("#82909d"));
    painter.setFont(QFont("Noto Sans", 9));
    painter.drawText(QRect(68, 365, 624, 22), Qt::AlignLeft | Qt::AlignVCenter,
        "VERSION 0.1.0 BETA");
    painter.drawText(QRect(68, 365, 624, 22), Qt::AlignRight | Qt::AlignVCenter,
        "KADRIS STUDIO");
    return splash;
}
}

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QCommandLineParser parser;
    parser.addHelpOption();
    QCommandLineOption skipWelcomeOption("skip-welcome",
        "Open the editor directly (used for automated UI screenshots).");
    parser.addOption(skipWelcomeOption);
    QCommandLineOption demoTimelineOption("demo-timeline",
        "Load a sample timeline with a nested sequence (used for automated screenshots).");
    parser.addOption(demoTimelineOption);
    QCommandLineOption captureOption("capture-screenshot", "Render the editor to a PNG at the requested widget size.", "path");
    parser.addOption(captureOption);
    QCommandLineOption captureSizeOption("capture-size", "Widget size for automated screenshots (WIDTHxHEIGHT).", "size", "1920x1080");
    parser.addOption(captureSizeOption);
    parser.process(app);
    QCoreApplication::setOrganizationName("Kadris Studio");
    QCoreApplication::setApplicationName("Kadris Studio");
    QCoreApplication::setApplicationVersion("0.1.0");
    QSettings languageSettings;
    const QString language = KadrisLanguage::resolveLanguage(
        languageSettings.value("Preferences/Language", QStringLiteral("auto")).toString(),
        KadrisLanguage::systemLanguage());
    app.setProperty("kadrisLanguage", language);

    app.setStyle("Fusion");

    // Ship a predictable UI font with the portable build. This avoids
    // missing-glyph boxes on clean Windows installs and Qt offscreen tests.
    const QString bundledFontPath = QDir(QCoreApplication::applicationDirPath())
        .filePath("fonts/NotoSans.ttf");
    const int bundledFontId = QFontDatabase::addApplicationFont(bundledFontPath);
    if (bundledFontId >= 0) {
        const QStringList families = QFontDatabase::applicationFontFamilies(bundledFontId);
        if (!families.isEmpty()) {
            QFont uiFont(families.constFirst(), 9);
            app.setFont(uiFont);
            qInfo("Loaded bundled UI font: %s", qPrintable(families.constFirst()));
        }
    } else {
        qWarning("Bundled Noto Sans font could not be loaded from: %s",
            qPrintable(bundledFontPath));
        if (parser.isSet(captureOption)) {
            qCritical("Refusing to create a visual-test screenshot without the bundled UI font.");
            return 4;
        }
    }

    app.setWindowIcon(QIcon(":/assets/kadris-studio.svg"));

    QFile theme(":/resources/kadris.qss");
    if (theme.open(QIODevice::ReadOnly | QIODevice::Text)) {
        QTextStream stream(&theme);
        app.setStyleSheet(stream.readAll());
    }

    QSplashScreen splash(createStartupSplash());
    splash.show();
    splash.showMessage("Loading KadrisStudio…", Qt::AlignBottom | Qt::AlignHCenter,
        QColor("#c6a5f5"));
    app.processEvents();

    MainWindow window;
    window.show();
    splash.finish(&window);
    if (parser.isSet(demoTimelineOption))
        window.loadScreenshotDemo();

    if (!parser.isSet(skipWelcomeOption))
        QTimer::singleShot(350, &window, &MainWindow::showWelcomeScreen);

    if (parser.isSet(captureOption)) {
        const QString outputPath = parser.value(captureOption);
        const QStringList sizeParts = parser.value(captureSizeOption).split('x');
        bool widthOk = false;
        bool heightOk = false;
        const int captureWidth = sizeParts.value(0).toInt(&widthOk);
        const int captureHeight = sizeParts.value(1).toInt(&heightOk);
        if (!widthOk || !heightOk || captureWidth < 640 || captureHeight < 480) {
            qCritical("Invalid screenshot size. Use WIDTHxHEIGHT, at least 640x480.");
            return 5;
        }
        QTimer::singleShot(1800, &window, [&app, &window, outputPath, captureWidth, captureHeight]() {
            window.setMinimumSize(captureWidth, captureHeight);
            window.resize(captureWidth, captureHeight);
            window.show();
            window.ensurePolished();
            if (window.layout())
                window.layout()->activate();
            app.processEvents();
            window.repaint();

            // The screenshot job runs with Qt's offscreen platform plugin so
            // hosted-runner desktop limits cannot silently clamp the editor.
            const QSize actualSize = window.size();
            if (actualSize.width() != captureWidth || actualSize.height() != captureHeight) {
                qCritical("Screenshot layout sizing failed: Qt window is %dx%d.",
                    actualSize.width(), actualSize.height());
                app.exit(3);
                return;
            }

            QImage image(window.size(), QImage::Format_ARGB32_Premultiplied);
            image.fill(QColor("#0d1118"));
            QPainter painter(&image);
            window.render(&painter, QPoint(), QRegion(), QWidget::DrawWindowBackground | QWidget::DrawChildren);
            painter.end();
            if (!image.save(outputPath, "PNG")) {
                qCritical("Could not save editor screenshot.");
                app.exit(2);
                return;
            }
            qInfo("Rendered the complete Qt editor widget at %dx%d.",
                image.width(), image.height());
            app.exit(0);
        });
    }
    return app.exec();
}
