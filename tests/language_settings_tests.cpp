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
    return 0;
}
