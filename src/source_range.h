#pragma once

#include <QtGlobal>

// In/out marks on a source clip. -1 means "not marked".
struct SourceRange {
    qint64 inMs = -1;
    qint64 outMs = -1;

    bool isMarked() const { return inMs >= 0 || outMs >= 0; }
    void markIn(qint64 positionMs)
    {
        inMs = qMax(qint64(0), positionMs);
        if (outMs >= 0 && outMs <= inMs) outMs = -1;
    }
    void markOut(qint64 positionMs)
    {
        outMs = qMax(qint64(0), positionMs);
        if (inMs >= 0 && inMs >= outMs) inMs = -1;
    }
    qint64 startMs() const { return qMax(qint64(0), inMs); }
    // Length of the marked part; 0 when it cannot be determined.
    qint64 lengthMs(qint64 sourceDurationMs) const
    {
        const qint64 end = outMs >= 0 ? qMin(outMs, sourceDurationMs) : sourceDurationMs;
        return qMax(qint64(0), end - startMs());
    }
};
