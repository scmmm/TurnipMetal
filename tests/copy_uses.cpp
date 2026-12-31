// SPDX-License-Identifier: BSD-2-Clause-Patent
// When copied render-pass attachments need a refresh before the pass and a write-back after it.
#include "../driver/CopyUses.h"

#include <cstdio>
#include <stdint.h>

namespace {

struct FakeTexture {
    uint64_t image;
    int refreshes = 0;
    int writeBacks = 0;
};

int failures;
void expect(const char *what, bool right) {
    if (right) return;
    failures++;
    fprintf(stderr, "%s: no\n", what);
}

void run(const CopyUses<FakeTexture *, uint64_t> &uses) {
    uses.forEachRefresh([](FakeTexture *t) { t->refreshes++; });
    uses.forEachWriteBack([](FakeTexture *t) { t->writeBacks++; });
}

void clearAndDontCareSkipWholeRefresh() {
    FakeTexture clearTarget{1}, dontCareTarget{2}, discardedTarget{3};
    CopyUses<FakeTexture *, uint64_t> uses;
    uses.add(&clearTarget, clearTarget.image, true, attachmentNeedsCopyRefresh(false, true, true));
    uses.add(&dontCareTarget, dontCareTarget.image, true, attachmentNeedsCopyRefresh(false, true, true));
    uses.add(&discardedTarget, discardedTarget.image, false, attachmentNeedsCopyRefresh(false, false, true));
    run(uses);
    expect("clear+store whole skips refresh", clearTarget.refreshes == 0 && clearTarget.writeBacks == 1);
    expect("dontcare+store whole skips refresh", dontCareTarget.refreshes == 0 && dontCareTarget.writeBacks == 1);
    expect("clear+dontcare skips both", discardedTarget.refreshes == 0 && discardedTarget.writeBacks == 0);
}

void loadAndSubAreaKeepRefresh() {
    FakeTexture loaded{1}, subAreaClear{2}, subAreaDiscarded{3};
    CopyUses<FakeTexture *, uint64_t> uses;
    uses.add(&loaded, loaded.image, true, attachmentNeedsCopyRefresh(true, true, true));
    uses.add(&subAreaClear, subAreaClear.image, true, attachmentNeedsCopyRefresh(false, true, false));
    uses.add(&subAreaDiscarded, subAreaDiscarded.image, false, attachmentNeedsCopyRefresh(false, false, false));
    run(uses);
    expect("load refreshes and writes back", loaded.refreshes == 1 && loaded.writeBacks == 1);
    expect("sub-area store keeps refresh for whole-image write-back", subAreaClear.refreshes == 1 && subAreaClear.writeBacks == 1);
    expect("sub-area without store skips both", subAreaDiscarded.refreshes == 0 && subAreaDiscarded.writeBacks == 0);
}

void resolveTargetOnlyRefreshesOnSubArea() {
    FakeTexture wholeResolve{1}, subAreaResolve{2}, unusedResolve{3};
    CopyUses<FakeTexture *, uint64_t> uses;
    uses.add(&wholeResolve, wholeResolve.image, true, resolveNeedsCopyRefresh(true, true));
    uses.add(&subAreaResolve, subAreaResolve.image, true, resolveNeedsCopyRefresh(true, false));
    uses.add(&unusedResolve, unusedResolve.image, false, resolveNeedsCopyRefresh(false, false));
    run(uses);
    expect("whole resolve skips refresh", wholeResolve.refreshes == 0 && wholeResolve.writeBacks == 1);
    expect("sub-area resolve keeps refresh", subAreaResolve.refreshes == 1 && subAreaResolve.writeBacks == 1);
    expect("inactive resolve skips both", unusedResolve.refreshes == 0 && unusedResolve.writeBacks == 0);
}

void aliasViewsMergeReadAndWrite() {
    FakeTexture firstView{42}, secondView{42};
    CopyUses<FakeTexture *, uint64_t> uses;
    expect("first view is new", uses.add(&firstView, firstView.image, true, false));
    expect("second view merges on same image", !uses.add(&secondView, secondView.image, false, true));
    run(uses);
    expect("merged entry runs refresh and write-back once", firstView.refreshes == 1 && firstView.writeBacks == 1);
    expect("duplicate view is not called separately", secondView.refreshes == 0 && secondView.writeBacks == 0);

    FakeTexture readFirst{99}, writeSecond{99};
    CopyUses<FakeTexture *, uint64_t> reverse;
    expect("reverse first view is new", reverse.add(&readFirst, readFirst.image, false, true));
    expect("reverse second view merges write", !reverse.add(&writeSecond, writeSecond.image, true, false));
    run(reverse);
    expect("reverse order merges refresh and write-back", readFirst.refreshes == 1 && readFirst.writeBacks == 1);

    FakeTexture neitherFirst{77}, readLater{77};
    CopyUses<FakeTexture *, uint64_t> lateRead;
    expect("no-op first view is new", lateRead.add(&neitherFirst, neitherFirst.image, false, false));
    expect("later read view flips read flag", !lateRead.add(&readLater, readLater.image, false, true));
    run(lateRead);
    expect("no-op followed by read refreshes once", neitherFirst.refreshes == 1 && neitherFirst.writeBacks == 0);
}

void defaultAddStillRefreshes() {
    FakeTexture sampled{7};
    CopyUses<FakeTexture *, uint64_t> uses;
    uses.add(&sampled, sampled.image, false);
    run(uses);
    expect("default add keeps refresh for shader/blit callers", sampled.refreshes == 1 && sampled.writeBacks == 0);
}

}  // namespace

int main() {
    clearAndDontCareSkipWholeRefresh();
    loadAndSubAreaKeepRefresh();
    resolveTargetOnlyRefreshesOnSubArea();
    aliasViewsMergeReadAndWrite();
    defaultAddStillRefreshes();
    return failures != 0;
}
