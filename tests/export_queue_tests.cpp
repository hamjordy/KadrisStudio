#include "export_queue.h"

#include <cassert>
#include <QTemporaryDir>

int main()
{
    ExportQueue queue;
    assert(queue.enqueue("Full HD", "full-hd.mp4", QJsonObject{
        {"width", 1920}, {"height", 1080}, {"qualityCrf", 23},
        {"encodingPreset", "medium"}, {"audioBitrateKbps", 192},
        {"audioSampleRateHz", 48000}}) == 0);
    assert(queue.enqueue("4K", "4k.mp4", QJsonObject{
        {"width", 3840}, {"height", 2160}, {"qualityCrf", 18},
        {"encodingPreset", "slow"}, {"audioBitrateKbps", 320},
        {"audioSampleRateHz", 48000}}) == 1);
    assert(queue.enqueue("Web", "web.mp4") == 2);
    assert(queue.enqueue("Invalid", "") == -1);
    QTemporaryDir outputDirectory;
    assert(outputDirectory.isValid());
    assert(queue.enqueue("Folder is not an output file", outputDirectory.path()) == -1);
    // Do not allow two queued jobs to silently overwrite the same Windows destination.
    assert(queue.enqueue("Duplicate", "FULL-HD.mp4") == -1);
    assert(queue.enqueue("Same normalized path", "./full-hd.mp4") == -1);

    const int first = queue.startNext();
    assert(first == 0);
    assert(queue.hasRunningJob());
    assert(queue.startNext() == -1);
    assert(queue.finish(first, true));
    assert(!queue.hasRunningJob());
    // Reusing a destination after its earlier job completed is intentional and safe.
    assert(queue.enqueue("Re-export Full HD", "FULL-HD.mp4") == 3);

    const int second = queue.startNext();
    assert(second == 1);
    assert(queue.finish(second, false, "Encoder error"));
    assert(queue.jobs().at(second).error == "Encoder error");
    assert(queue.retryFailed() == 1);
    assert(queue.jobs().at(second).status == ExportQueue::Status::Queued);
    // A failed job is pending again after retry and still reserves its destination.
    assert(queue.enqueue("Duplicate retry destination", "4K.mp4") == -1);

    // Interrupted running jobs are restored as queued, never left permanently running.
    assert(queue.startNext() == 1);
    const QJsonArray saved = queue.toJson();
    ExportQueue restored;
    QString error;
    assert(restored.restore(saved, &error));
    assert(error.isEmpty());
    assert(!restored.hasRunningJob());
    assert(restored.jobs().at(1).status == ExportQueue::Status::Queued);
    assert(restored.jobs().at(1).attempts == 2);
    assert(restored.jobs().at(1).settings.value("width").toInt() == 3840);
    assert(restored.jobs().at(1).settings.value("qualityCrf").toInt() == 18);
    assert(restored.jobs().at(1).settings.value("encodingPreset").toString() == "slow");
    assert(restored.jobs().at(1).settings.value("audioBitrateKbps").toInt() == 320);

    const int third = restored.startNext();
    assert(third == 1);
    assert(restored.finish(third, true));
    assert(restored.startNext() == 2);
    assert(restored.cancelPending() == 1); // Only the remaining queued re-export is cancelled.
    assert(restored.finish(2, false, "Disk full", true));
    assert(restored.jobs().at(2).status == ExportQueue::Status::Cancelled);
    assert(restored.jobs().at(2).error.isEmpty());
    assert(restored.retryFailed() == 0);
    assert(restored.cancelPending() == 0);

    // A single failed export can be retried without changing other failed jobs.
    ExportQueue individualRetry;
    assert(individualRetry.enqueue("Failed one", "failed-one.mp4") == 0);
    assert(individualRetry.enqueue("Failed two", "failed-two.mp4") == 1);
    assert(individualRetry.startNext() == 0);
    assert(individualRetry.finish(0, false, "Encoder error"));
    assert(individualRetry.startNext() == 1);
    assert(individualRetry.finish(1, false, "Disk full"));
    assert(!individualRetry.retryFailed(-1));
    assert(!individualRetry.retryFailed(2));
    assert(individualRetry.retryFailed(1));
    assert(!individualRetry.retryFailed(1));
    assert(individualRetry.jobs().at(0).status == ExportQueue::Status::Failed);
    assert(individualRetry.jobs().at(0).error == QStringLiteral("Encoder error"));
    assert(individualRetry.jobs().at(1).status == ExportQueue::Status::Queued);
    assert(individualRetry.jobs().at(1).error.isEmpty());

    // A destination can become a directory after a failed export. Retrying
    // must not queue a job that can no longer produce a file at that path.
    const QString changedToDirectory = outputDirectory.filePath("changed-to-directory");
    ExportQueue directoryRetry;
    assert(directoryRetry.enqueue("Directory later", changedToDirectory) == 0);
    assert(directoryRetry.startNext() == 0);
    assert(directoryRetry.finish(0, false, "Encoder error"));
    assert(QDir().mkpath(changedToDirectory));
    assert(!directoryRetry.retryFailed(0));
    assert(directoryRetry.retryFailed() == 0);
    assert(directoryRetry.jobs().first().status == ExportQueue::Status::Failed);

    // Retrying must not reserve a destination already used by another pending job.
    ExportQueue retryCollision;
    assert(retryCollision.enqueue("Original", "shared.mp4") == 0);
    assert(retryCollision.startNext() == 0);
    assert(retryCollision.finish(0, false, "Encoder error"));
    assert(retryCollision.enqueue("Replacement", "SHARED.mp4") == 1);
    assert(!retryCollision.retryFailed(0));
    assert(retryCollision.jobs().at(0).status == ExportQueue::Status::Failed);
    assert(retryCollision.jobs().at(0).error == QStringLiteral("Encoder error"));
    assert(retryCollision.jobs().at(1).status == ExportQueue::Status::Queued);

    // Bulk retry keeps only one failed job per destination and preserves existing reservations.
    ExportQueue bulkRetryCollision;
    assert(bulkRetryCollision.enqueue("First failed", "same.mp4") == 0);
    assert(bulkRetryCollision.startNext() == 0);
    assert(bulkRetryCollision.finish(0, false, "First error"));
    assert(bulkRetryCollision.enqueue("Second failed", "SAME.mp4") == 1);
    assert(bulkRetryCollision.startNext() == 1);
    assert(bulkRetryCollision.finish(1, false, "Second error"));
    assert(bulkRetryCollision.enqueue("Already pending", "reserved.mp4") == 2);
    assert(bulkRetryCollision.enqueue("Third failed", "RESERVED.mp4") == -1);
    assert(bulkRetryCollision.retryFailed() == 1);
    assert(bulkRetryCollision.jobs().at(0).status == ExportQueue::Status::Queued);
    assert(bulkRetryCollision.jobs().at(1).status == ExportQueue::Status::Failed);
    assert(bulkRetryCollision.jobs().at(1).error == QStringLiteral("Second error"));

    // A single queued export can be cancelled without removing or shifting queue entries.
    ExportQueue individualCancel;
    assert(individualCancel.enqueue("First", "first.mp4") == 0);
    assert(individualCancel.enqueue("Second", "second.mp4") == 1);
    assert(individualCancel.enqueue("Third", "third.mp4") == 2);
    assert(!individualCancel.cancelPending(-1));
    assert(!individualCancel.cancelPending(3));
    assert(individualCancel.cancelPending(1));
    assert(!individualCancel.cancelPending(1));
    assert(individualCancel.jobs().size() == 3);
    assert(individualCancel.jobs().at(0).status == ExportQueue::Status::Queued);
    assert(individualCancel.jobs().at(1).status == ExportQueue::Status::Cancelled);
    assert(individualCancel.jobs().at(2).status == ExportQueue::Status::Queued);
    const int firstAfterCancel = individualCancel.startNext();
    assert(firstAfterCancel == 0);
    assert(individualCancel.finish(firstAfterCancel, true));
    assert(individualCancel.startNext() == 2);
    assert(individualCancel.finish(2, true));
    assert(restored.count(ExportQueue::Status::Succeeded) == 2);
    assert(restored.count(ExportQueue::Status::Cancelled) == 2);

    // Cleanup must not shift the active job index while a render is running.
    assert(restored.enqueue("Keep queued", "keep-queued.mp4") == 4);
    assert(restored.enqueue("Cleanup test", "cleanup.mp4") == 5);
    const int activeForCleanup = restored.startNext();
    assert(activeForCleanup == 4);
    assert(restored.clearFinished() == 0);
    assert(restored.jobs().size() == 6);
    assert(restored.finish(activeForCleanup, true));
    assert(restored.clearFinished() == 5);
    assert(restored.jobs().size() == 1);
    assert(restored.jobs().first().status == ExportQueue::Status::Queued);

    // Cancelling a restored pending item must not retain an unrelated old error.
    ExportQueue staleErrorQueue;
    const QJsonObject staleErrorJob{
        {"id", "stale-error"}, {"label", "Stale error"}, {"outputPath", "stale.mp4"},
        {"status", "queued"}, {"error", "Previous encoder failure"}
    };
    assert(staleErrorQueue.restore(QJsonArray{staleErrorJob}, &error));
    assert(staleErrorQueue.jobs().first().error.isEmpty());
    assert(staleErrorQueue.cancelPending() == 1);
    assert(staleErrorQueue.jobs().first().status == ExportQueue::Status::Cancelled);
    assert(staleErrorQueue.jobs().first().error.isEmpty());

    // Restoring a persisted job must reject a directory destination without
    // replacing the queue that is already active in memory.
    const QJsonObject directoryEntry{
        {"id", "directory-output"}, {"label", "Invalid directory"},
        {"outputPath", outputDirectory.path()}, {"status", "queued"}
    };
    ExportQueue guardedDirectoryRestore;
    assert(guardedDirectoryRestore.enqueue("Keep existing", "keep-existing.mp4") == 0);
    assert(!guardedDirectoryRestore.restore(QJsonArray{directoryEntry}, &error));
    assert(!error.isEmpty());
    assert(guardedDirectoryRestore.jobs().size() == 1);
    assert(guardedDirectoryRestore.jobs().first().outputPath == QStringLiteral("keep-existing.mp4"));

    ExportQueue invalid;
    assert(!invalid.restore(QJsonArray{QJsonObject{{"id", "duplicate"}}}, &error));
    assert(!error.isEmpty());

    // A hand-edited or legacy queue file must not bypass duplicate destination protection.
    const QJsonObject pendingOne{
        {"id", "pending-one"}, {"label", "One"}, {"outputPath", "renders/final.mp4"},
        {"status", "queued"}
    };
    const QJsonObject pendingDuplicate{
        {"id", "pending-two"}, {"label", "Two"}, {"outputPath", "RENDERS\\\\FINAL.mp4"},
        {"status", "running"}
    };
    ExportQueue guardedRestore;
    assert(guardedRestore.enqueue("Existing", "existing.mp4") == 0);
    assert(!guardedRestore.restore(QJsonArray{pendingOne, pendingDuplicate}, &error));
    assert(!error.isEmpty());
    assert(guardedRestore.jobs().size() == 1);
    // Duplicate destinations are acceptable once the earlier job is terminal.
    QJsonObject completedDuplicate = pendingDuplicate;
    completedDuplicate.insert("status", "succeeded");
    assert(guardedRestore.restore(QJsonArray{pendingOne, completedDuplicate}, &error));
    assert(guardedRestore.jobs().size() == 2);

    const QJsonObject validEntry{
        {"id", "valid"}, {"label", "Valid"}, {"outputPath", "valid.mp4"},
        {"settings", QJsonObject{}}, {"status", "queued"}, {"attempts", 0},
        {"error", ""}
    };
    const QList<QJsonObject> malformedEntries{
        QJsonObject{{"id", "fractional"}, {"outputPath", "x.mp4"},
                    {"attempts", 1.5}},
        QJsonObject{{"id", "string-attempts"}, {"outputPath", "x.mp4"},
                    {"attempts", "2"}},
        QJsonObject{{"id", "array-settings"}, {"outputPath", "x.mp4"},
                    {"settings", QJsonArray{}}},
        QJsonObject{{"id", "numeric-status"}, {"outputPath", "x.mp4"},
                    {"status", 7}},
        QJsonObject{{"id", "numeric-error"}, {"outputPath", "x.mp4"},
                    {"error", 7}}
    };
    for (const QJsonObject &malformed : malformedEntries) {
        ExportQueue guarded;
        assert(guarded.enqueue("Keep", "keep.mp4") == 0);
        assert(!guarded.restore(QJsonArray{validEntry, malformed}, &error));
        assert(!error.isEmpty());
        assert(guarded.jobs().size() == 1);
        assert(guarded.jobs().first().outputPath == QStringLiteral("keep.mp4"));
    }
    return 0;
}
