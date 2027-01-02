#include "subtitles.h"

#include <cassert>

int main()
{
    const auto basic = KadrisSubtitles::parseSrt(
        "1\n00:00:01,000 --> 00:00:02,500\nHello world\n");
    assert(basic.size() == 1);
    assert(basic[0].startMs == 1000);
    assert(basic[0].endMs == 2500);
    assert(basic[0].text == "Hello world");
    assert(KadrisSubtitles::cueIndexAt(basic, 1000) == 0);
    assert(KadrisSubtitles::cueIndexAt(basic, 2500) == -1);

    const auto bom = KadrisSubtitles::parseSrt(
        QString(QChar(0xFEFF)) + "00:00:00,000 --> 00:00:01,000\nBOM text");
    assert(bom.size() == 1);
    assert(bom[0].text == "BOM text");

    const auto invalid = KadrisSubtitles::parseSrt(
        "00:60:00,000 --> 00:60:01,000\nBad minutes\n\n"
        "00:00:60,000 --> 00:01:01,000\nBad seconds\n\n"
        "999999999999999999999999:00:00,000 --> 999999999999999999999999:00:01,000\nOverflow\n");
    assert(invalid.isEmpty());

    const auto overlap = KadrisSubtitles::parseSrt(
        "00:00:00,000 --> 00:00:03,000\nFirst\n\n"
        "00:00:02,000 --> 00:00:04,000\nSecond\n");
    assert(overlap.size() == 2);
    assert(overlap[0].endMs == 2000);
    assert(overlap[1].startMs == 2000);
    assert(KadrisSubtitles::cueIndexAt(overlap, 2500) == 1);

    const auto encode = KadrisSubtitles::encodeArguments(
        "captions.ffconcat", 30000, 1001, 2500, "captions.mov");
    assert(!encode.isEmpty());
    assert(encode.contains("fps=30000/1001,format=argb"));
    assert(encode.contains("2.500"));
    assert(KadrisSubtitles::encodeArguments({}, 30, 1, 1000, "captions.mov").isEmpty());
    assert(KadrisSubtitles::encodeArguments("captions.ffconcat", 0, 1, 1000, "captions.mov").isEmpty());
    assert(KadrisSubtitles::encodeArguments("captions.ffconcat", 30, 0, 1000, "captions.mov").isEmpty());
    assert(KadrisSubtitles::encodeArguments("captions.ffconcat", 30, 1, 0, "captions.mov").isEmpty());
    assert(KadrisSubtitles::encodeArguments("captions.ffconcat", 30, 1, 1000, {}).isEmpty());

    return 0;
}
