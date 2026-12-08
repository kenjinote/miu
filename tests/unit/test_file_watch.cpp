#include "miu_test_harness.h"
#include "MiuFileWatch.h"

int main() {
    MiuFileWatch watch;
    MiuFileWatch::Ticket first, second;
    MiuFileWatch::Result result;
    int notifications = 0;
    auto notify = [&] { ++notifications; };

    CHECK(watch.begin(L"first.txt", 10, first), "start first request");
    CHECK(!watch.begin(L"first.txt", 10, second), "avoid concurrent duplicate requests");
    watch.invalidate(); // File changed or was saved while the old request was running.
    CHECK(watch.begin(L"second.txt", 20, second), "new file does not wait for stale request");
    CHECK(!watch.complete(first, true, 11, notify), "ignore completion for previous file");
    CHECK(notifications == 0, "stale request does not notify the UI");
    CHECK(watch.complete(second, true, 21, notify), "accept completion for current file");
    CHECK(!watch.begin(L"second.txt", 20, first), "wait for pending result to be consumed");
    CHECK(watch.take(result) && result.ticket.path == L"second.txt" && result.ticket.baseline == 20 && result.observed == 21,
          "deliver the correct path and timestamps");
    CHECK(notifications == 1, "notify once");
    CHECK(watch.begin(L"second.txt", 21, first), "start a request before saving");
    watch.invalidate(); // Saving or reopening the same path changes its generation.
    CHECK(watch.begin(L"second.txt", 21, second), "same path can be checked after save");
    CHECK(!watch.complete(first, true, 22, notify), "ignore pre-save result even when the path and time match");
    CHECK(watch.complete(second, true, 23, notify), "accept the post-save request");
    watch.invalidate();
    CHECK(!watch.take(result), "discard an already completed result on file change");
    CHECK(watch.begin(L"second.txt", 21, first), "start next request after result");
    CHECK(!watch.complete(second, true, 22, notify), "ignore duplicate old request in the same generation");
    watch.cancel(first);
    CHECK(watch.begin(L"second.txt", 21, second), "retry after thread creation failure");
    watch.shutdown();
    CHECK(!watch.complete(second, true, 22, notify), "ignore completion after window shutdown");
    CHECK(!watch.take(result) && !watch.begin(L"third.txt", 0, first), "no work or results after shutdown");
    return miu_test::finish();
}
