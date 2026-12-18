#pragma once

#include <QList>
#include <QString>
#include <QStringList>

namespace je {

/// 一個步驟：說明（未翻譯的原文）與完成它的動作的預設快捷鍵（PortableText）。
/// One step: its instruction (untranslated source text) and the default shortcut of the action that
/// completes it, in PortableText.
struct LessonStep {
    const char* text;
    const char* shortcut;
};

/// PyCharm 的 Features Trainer：一課有練習用的範例檔與幾個要實際操作的步驟。
/// PyCharm's Features Trainer: a lesson has a practice file and a few steps to perform for real.
struct Lesson {
    const char* id;
    const char* title;
    const char* sample;
    QList<LessonStep> steps;
};

QList<Lesson> builtInLessons();

/// 已完成的課程記在設定裡；未知的 ID 會被略過 / Completed lessons live in settings; unknown IDs are dropped.
QStringList knownLessonIds(const QStringList& ids);

}  // namespace je
