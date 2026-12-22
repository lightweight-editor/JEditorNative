#include "ui/EditorSplit.h"

#include "core/LspTypes.h"
#include "ui/CodeEditor.h"
#include "ui/Icons.h"

#include <QApplication>
#include <QSplitter>
#include <QTabWidget>

namespace je {

EditorSplitGroups::EditorSplitGroups(QTabWidget* mainTabs, ViewSetup setup, QWidget* parent)
    : QObject(parent), mainTabs_(mainTabs), setup_(std::move(setup)), splitter_(new QSplitter(parent)) {
    splitter_->setChildrenCollapsible(false);
    splitter_->addWidget(mainTabs_);
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget*, QWidget* now) { onFocusChanged(now); });
}

void EditorSplitGroups::ensureGroup() {
    if (group_ != nullptr) {
        return;
    }
    group_ = new QTabWidget(splitter_);
    group_->setTabsClosable(true);
    group_->setMovable(true);
    group_->setDocumentMode(true);
    splitter_->addWidget(group_);
    connect(group_, &QTabWidget::tabCloseRequested, this, &EditorSplitGroups::closeView);
    connect(group_, &QTabWidget::currentChanged, this, &EditorSplitGroups::activeChanged);
}

void EditorSplitGroups::onFocusChanged(QWidget* now) {
    if (now == nullptr || group_ == nullptr) {
        return;
    }
    // 焦點落在哪個群組，之後的動作就作用在那個群組的編輯器上
    // Whichever group holds the focus is the one later actions work on.
    bool secondary = secondaryActive_;
    if (group_->isAncestorOf(now)) {
        secondary = true;
    } else if (mainTabs_->isAncestorOf(now)) {
        secondary = false;
    }
    if (secondary != secondaryActive_) {
        secondaryActive_ = secondary;
        emit activeChanged();
    }
}

CodeEditor* EditorSplitGroups::openView(CodeEditor* primary, Qt::Orientation orientation) {
    if (primary == nullptr) {
        return nullptr;
    }
    if (primary->isSecondaryView()) {
        primary = primary->primaryEditor();
    }
    ensureGroup();
    splitter_->setOrientation(orientation);
    for (int i = 0; i < group_->count(); ++i) {
        auto* view = qobject_cast<CodeEditor*>(group_->widget(i));
        if (view != nullptr && view->primaryEditor() == primary) {
            group_->setCurrentIndex(i);
            view->setFocus();
            return view;
        }
    }
    auto* view = new CodeEditor(primary, group_);
    setup_(view);
    // 新檢視從主要編輯器的游標位置開始 / A new view starts at the primary's caret.
    view->setTextCursor(primary->textCursor());
    const int index = group_->addTab(view, fileIcon(primary->displayName()), primary->displayName());
    group_->setTabToolTip(index, primary->filePath());
    connect(view->document(), &QTextDocument::modificationChanged, view, [this, view] { updateTitle(view); });
    connect(primary, &CodeEditor::pathChanged, view, [this, view] { updateTitle(view); });
    group_->setCurrentIndex(index);
    group_->show();
    view->setFocus();
    view->centerCursor();
    secondaryActive_ = true;
    emit activeChanged();
    return view;
}

void EditorSplitGroups::updateTitle(CodeEditor* view) {
    const int index = group_ != nullptr ? group_->indexOf(view) : -1;
    if (index >= 0) {
        group_->setTabText(index, view->displayName() + (view->document()->isModified() ? QStringLiteral(" *") : QString()));
        group_->setTabIcon(index, fileIcon(view->displayName()));
        group_->setTabToolTip(index, view->filePath());
    }
}

CodeEditor* EditorSplitGroups::activeView() const {
    if (!secondaryActive_ || group_ == nullptr || group_->isHidden()) {
        return nullptr;
    }
    return qobject_cast<CodeEditor*>(group_->currentWidget());
}

bool EditorSplitGroups::isSplit() const {
    return group_ != nullptr && group_->count() > 0;
}

void EditorSplitGroups::closeView(int index) {
    QWidget* view = group_->widget(index);
    group_->removeTab(index);
    delete view;
    if (group_->count() == 0) {
        group_->hide();
        secondaryActive_ = false;
        emit activeChanged();
    }
}

bool EditorSplitGroups::closeActiveView() {
    if (activeView() == nullptr) {
        return false;
    }
    closeView(group_->currentIndex());
    return true;
}

void EditorSplitGroups::closeAllViews() {
    while (group_ != nullptr && group_->count() > 0) {
        closeView(0);
    }
}

QStringList EditorSplitGroups::viewPaths() const {
    QStringList paths;
    for (int i = 0; group_ != nullptr && i < group_->count(); ++i) {
        if (auto* view = qobject_cast<CodeEditor*>(group_->widget(i)); view != nullptr && !view->filePath().isEmpty()) {
            paths.append(view->filePath());
        }
    }
    return paths;
}

Qt::Orientation EditorSplitGroups::orientation() const {
    return splitter_->orientation();
}

}  // namespace je
