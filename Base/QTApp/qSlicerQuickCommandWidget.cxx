/*==============================================================================

  Program: 3D Slicer

  Copyright (c) Kitware Inc.

  See COPYRIGHT.txt
  or http://www.slicer.org/copyright/copyright.txt for details.

  Unless required by applicable law or agreed to in writing, software
  distributed under the License is distributed on an "AS IS" BASIS,
  WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
  See the License for the specific language governing permissions and
  limitations under the License.

==============================================================================*/

// Qt includes
#include <QAction>
#include <QApplication>
#include <QDebug>
#include <QEvent>
#include <QFocusEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QListWidgetItem>
#include <QMainWindow>
#include <QMenu>
#include <QMenuBar>
#include <QPointer>
#include <QSet>
#include <QShortcut>
#include <QTimer>
#include <QToolBar>
#include <QVBoxLayout>
#include <QWidgetAction>

// Slicer includes
#include "qSlicerModuleSelectorToolBar.h"
#include "qSlicerModulesMenu.h"
#include "qSlicerQuickCommandWidget.h"

namespace
{

//-----------------------------------------------------------------------------
QString stripMnemonics(const QString& text)
{
  QString result;
  result.reserve(text.size());
  for (int i = 0; i < text.size(); ++i)
  {
    const QChar c = text.at(i);
    if (c == QLatin1Char('&'))
    {
      if (i + 1 < text.size() && text.at(i + 1) == QLatin1Char('&'))
      {
        result.append(QLatin1Char('&'));
        ++i;
      }
      continue;
    }
    result.append(c);
  }
  return result;
}

//-----------------------------------------------------------------------------
QString actionLabel(QAction* action)
{
  QString t = stripMnemonics(action->text());
  if (t.isEmpty())
  {
    t = stripMnemonics(action->iconText());
  }
  if (t.isEmpty())
  {
    const QString tip = action->toolTip();
    t = tip.section(QLatin1Char('\n'), 0, 0);
  }
  if (t.isEmpty())
  {
    t = action->objectName();
  }
  return t;
}

//-----------------------------------------------------------------------------
/// Non-zero if \a query matches \a haystack as an ordered subsequence (fuzzy).
int fuzzyScore(const QString& query, const QString& haystack)
{
  if (query.isEmpty())
  {
    return 1;
  }
  const QString q = query.toLower();
  const QString h = haystack.toLower();
  int qi = 0;
  int score = 0;
  int run = 0;
  for (int hi = 0; hi < h.size() && qi < q.size(); ++hi)
  {
    if (h.at(hi) == q.at(qi))
    {
      score += 10 + run * 5;
      run++;
      qi++;
    }
    else
    {
      run = 0;
    }
  }
  if (qi < q.size())
  {
    return 0;
  }
  if (h.startsWith(q))
  {
    score += 50;
  }
  // Prefer shorter labels when scores tie
  score = score * 10000 - qMin(h.size(), 200);
  return score;
}

//-----------------------------------------------------------------------------
void collectMenuActions(QMenu* menu, const QString& prefix, QSet<QAction*>* seen, QList<QPair<QString, QAction*>>* out)
{
  if (!menu)
  {
    return;
  }
  const QList<QAction*> actions = menu->actions();
  for (QAction* action : actions)
  {
    if (action->isSeparator())
    {
      continue;
    }
    if (QMenu* sub = action->menu())
    {
      const QString subPrefix =
        prefix.isEmpty() ? stripMnemonics(action->text()) : prefix + QString::fromUtf8(" › ") + stripMnemonics(action->text());
      collectMenuActions(sub, subPrefix, seen, out);
      continue;
    }
    if (seen->contains(action))
    {
      continue;
    }
    const QString name = actionLabel(action);
    if (name.isEmpty())
    {
      continue;
    }
    seen->insert(action);
    const QString path = prefix.isEmpty() ? name : prefix + QString::fromUtf8(" › ") + name;
    out->append(qMakePair(path, action));
  }
}

//-----------------------------------------------------------------------------
void collectFromMenuBar(QMenuBar* menuBar, QSet<QAction*>* seen, QList<QPair<QString, QAction*>>* out)
{
  if (!menuBar)
  {
    return;
  }
  for (QAction* top : menuBar->actions())
  {
    QMenu* menu = top->menu();
    if (!menu)
    {
      continue;
    }
    const QString topTitle = stripMnemonics(top->text());
    collectMenuActions(menu, topTitle, seen, out);
  }
}

//-----------------------------------------------------------------------------
void collectFromToolBars(QMainWindow* mainWindow, QSet<QAction*>* seen, QList<QPair<QString, QAction*>>* out)
{
  if (!mainWindow)
  {
    return;
  }
  const QObjectList children = mainWindow->children();
  QList<QToolBar*> toolBars;
  for (QObject* child : children)
  {
    if (QToolBar* tb = qobject_cast<QToolBar*>(child))
    {
      toolBars.append(tb);
    }
  }
  std::sort(toolBars.begin(), toolBars.end(), [](QToolBar* a, QToolBar* b) {
    return QString::localeAwareCompare(a->windowTitle(), b->windowTitle()) < 0;
  });
  for (QToolBar* tb : toolBars)
  {
    const QString tbName = tb->windowTitle().isEmpty() ? tb->objectName() : tb->windowTitle();
    const QString tbPrefix = tbName.isEmpty() ? QString::fromUtf8("Toolbar") : tbName;
    for (QAction* action : tb->actions())
    {
      if (action->isSeparator())
      {
        continue;
      }
      if (qobject_cast<QWidgetAction*>(action))
      {
        continue;
      }
      if (QMenu* menu = action->menu())
      {
        const QString subPrefix = tbPrefix + QString::fromUtf8(" › ") + actionLabel(action);
        collectMenuActions(menu, subPrefix, seen, out);
        continue;
      }
      if (seen->contains(action))
      {
        continue;
      }
      const QString name = actionLabel(action);
      if (name.isEmpty())
      {
        continue;
      }
      seen->insert(action);
      out->append(qMakePair(tbPrefix + QString::fromUtf8(" › ") + name, action));
    }
  }

  // Module hierarchy lives in the module selector combobox menu, not the main menu bar.
  if (QToolBar* moduleTb = mainWindow->findChild<QToolBar*>(QStringLiteral("ModuleSelectorToolBar")))
  {
    if (auto* selectorTb = qobject_cast<qSlicerModuleSelectorToolBar*>(moduleTb))
    {
      if (qSlicerModulesMenu* modulesMenu = selectorTb->modulesMenu())
      {
        collectMenuActions(modulesMenu, QString::fromUtf8("Modules"), seen, out);
      }
    }
  }
}

} // end anonymous namespace

//-----------------------------------------------------------------------------
class qSlicerQuickCommandWidgetPrivate
{
public:
  qSlicerQuickCommandWidget* const q_ptr;
  qSlicerQuickCommandWidgetPrivate(qSlicerQuickCommandWidget& object, QMainWindow* mainWindow);
  void buildUi();
  void updateListFilter();
  /// If \a rescanMenus is false, reuse cached \a AllEntries when valid (avoids heavy work on repeated focus).
  void showPopup(bool rescanMenus);
  void hidePopup();
  void triggerCurrentItem();
  void applyItem(QListWidgetItem* item);
  void refillAllEntries();
  void scheduleFocusOutHideCheck();
  bool focusStillInPalette() const;
  void repositionPopup();

  QPointer<QMainWindow> MainWindow;
  QLineEdit* LineEdit{ nullptr };
  QFrame* Popup{ nullptr };
  QListWidget* List{ nullptr };
  QTimer* FocusOutHideTimer{ nullptr };
  QList<QPair<QString, QAction*>> AllEntries;
  bool ActionCacheValid{ false };
  bool RefillingEntries{ false };
};

//-----------------------------------------------------------------------------
qSlicerQuickCommandWidgetPrivate::qSlicerQuickCommandWidgetPrivate(qSlicerQuickCommandWidget& object, QMainWindow* mainWindow)
  : q_ptr(&object)
  , MainWindow(mainWindow)
{
}

//-----------------------------------------------------------------------------
void qSlicerQuickCommandWidgetPrivate::buildUi()
{
  qSlicerQuickCommandWidget* const q = this->q_ptr;
  auto* layout = new QHBoxLayout(q);
  layout->setContentsMargins(6, 0, 8, 0);
  layout->setSpacing(4);

  this->LineEdit = new QLineEdit(q);
  this->LineEdit->setClearButtonEnabled(true);
  this->LineEdit->setPlaceholderText(qSlicerQuickCommandWidget::tr("Search menus and commands…"));
  this->LineEdit->setMinimumWidth(180);
  this->LineEdit->setMaximumWidth(320);
  this->LineEdit->setToolTip(
    qSlicerQuickCommandWidget::tr("Find any menu or toolbar command. Press Ctrl+K to focus from anywhere."));
  layout->addWidget(this->LineEdit);

  // Qt::Popup closes when any other widget gets focus (QApplication closes "active" popups). Our line edit
  // lives outside the popup window, so refocusing it — or typing — fights that and clears the list panel.
  // Qt::Tool is a normal top-level window without popup focus-dismiss semantics; we hide via Escape / focus-out.
  QWidget* const popupParent = this->MainWindow.data() ? static_cast<QWidget*>(this->MainWindow.data()) : q;
  this->Popup = new QFrame(popupParent, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus);
  this->Popup->setObjectName("QuickCommandPopup");
  this->Popup->setFocusPolicy(Qt::NoFocus);
  this->Popup->setAttribute(Qt::WA_ShowWithoutActivating, true);
  auto* popupLayout = new QVBoxLayout(this->Popup);
  popupLayout->setContentsMargins(2, 2, 2, 2);
  this->List = new QListWidget(this->Popup);
  this->List->setFocusPolicy(Qt::NoFocus);
  this->List->setUniformItemSizes(true);
  this->List->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  this->List->setMinimumHeight(120);
  this->List->setMaximumHeight(360);
  popupLayout->addWidget(this->List);

  QObject::connect(this->LineEdit, &QLineEdit::textChanged, q, [this]() {
    if (!this->LineEdit || !this->Popup)
    {
      return;
    }
    this->updateListFilter();
    this->repositionPopup();
    if (!this->Popup->isVisible())
    {
      this->Popup->show();
      this->Popup->raise();
    }
  });
  QObject::connect(this->LineEdit, &QLineEdit::returnPressed, q, [this]() {
    this->updateListFilter();
    this->triggerCurrentItem();
  });
  QObject::connect(this->List, &QListWidget::itemActivated, q, [this](QListWidgetItem* item) { this->applyItem(item); });
  QObject::connect(this->List, &QListWidget::itemClicked, q, [this](QListWidgetItem* item) { this->applyItem(item); });

  this->FocusOutHideTimer = new QTimer(q);
  this->FocusOutHideTimer->setSingleShot(true);
  this->FocusOutHideTimer->setInterval(50);
  QObject::connect(this->FocusOutHideTimer, &QTimer::timeout, q, [this]() {
    if (!this->Popup || !this->Popup->isVisible())
    {
      return;
    }
    if (this->focusStillInPalette())
    {
      return;
    }
    this->hidePopup();
  });

  this->LineEdit->installEventFilter(q);
  this->List->installEventFilter(q);
  this->Popup->installEventFilter(q);
}

//-----------------------------------------------------------------------------
void qSlicerQuickCommandWidgetPrivate::updateListFilter()
{
  if (!this->List)
  {
    return;
  }
  this->List->clear();
  const QString query = this->LineEdit ? this->LineEdit->text() : QString();

  struct Scored
  {
    int score;
    QString path;
    QAction* action;
  };
  QList<Scored> scored;
  scored.reserve(this->AllEntries.size());
  if (query.isEmpty())
  {
    for (const auto& entry : this->AllEntries)
    {
      scored.append({ 1, entry.first, entry.second });
    }
    std::sort(scored.begin(), scored.end(), [](const Scored& a, const Scored& b) {
      return QString::localeAwareCompare(a.path, b.path) < 0;
    });
  }
  else
  {
    for (const auto& entry : this->AllEntries)
    {
      const int s = fuzzyScore(query, entry.first);
      if (s <= 0)
      {
        continue;
      }
      scored.append({ s, entry.first, entry.second });
    }
    std::sort(scored.begin(), scored.end(), [](const Scored& a, const Scored& b) { return a.score > b.score; });
  }

  const int maxRows = query.isEmpty() ? 500 : 150;
  int count = 0;
  for (const Scored& row : scored)
  {
    if (count++ >= maxRows)
    {
      break;
    }
    QAction* action = row.action;
    QString text = row.path;
    const QKeySequence shortcut = action->shortcut();
    if (!shortcut.isEmpty())
    {
      text += QStringLiteral("  (") + shortcut.toString(QKeySequence::NativeText) + QLatin1Char(')');
    }
    auto* item = new QListWidgetItem(text);
    item->setData(Qt::UserRole, QVariant::fromValue<QObject*>(action));
    item->setIcon(action->icon());
    const bool usable = action->isEnabled() && action->isVisible();
    if (!usable)
    {
      item->setFlags(item->flags() & ~Qt::ItemIsEnabled);
    }
    this->List->addItem(item);
  }
  if (this->List->count() > 0)
  {
    this->List->setCurrentRow(0);
  }
}

//-----------------------------------------------------------------------------
void qSlicerQuickCommandWidgetPrivate::refillAllEntries()
{
  if (this->RefillingEntries)
  {
    qDebug("[QuickCommand] refillAllEntries skipped (reentrant)");
    return;
  }
  this->RefillingEntries = true;
  QMainWindow* mw = this->MainWindow.data();
  if (!mw)
  {
    this->AllEntries.clear();
    this->ActionCacheValid = false;
    this->RefillingEntries = false;
    return;
  }
  QSet<QAction*> seen;
  this->AllEntries.clear();
  collectFromMenuBar(mw->menuBar(), &seen, &this->AllEntries);
  collectFromToolBars(mw, &seen, &this->AllEntries);
  this->ActionCacheValid = true;
  this->RefillingEntries = false;
}

//-----------------------------------------------------------------------------
bool qSlicerQuickCommandWidgetPrivate::focusStillInPalette() const
{
  QWidget* fw = QApplication::focusWidget();
  if (!fw)
  {
    // Transient null while Qt moves focus between line edit and popup (common on macOS).
    if (this->LineEdit && this->LineEdit->hasFocus())
    {
      return true;
    }
    if (this->List && this->List->hasFocus())
    {
      return true;
    }
    if (this->Popup && this->Popup->isVisible() && QApplication::activePopupWidget() == this->Popup)
    {
      return true;
    }
    return false;
  }
  if (fw == this->LineEdit || fw == this->List || fw == this->Popup)
  {
    return true;
  }
  if (this->Popup && this->Popup->isAncestorOf(fw))
  {
    return true;
  }
  return false;
}

//-----------------------------------------------------------------------------
void qSlicerQuickCommandWidgetPrivate::scheduleFocusOutHideCheck()
{
  if (!this->FocusOutHideTimer)
  {
    return;
  }
  this->FocusOutHideTimer->stop();
  this->FocusOutHideTimer->start();
}

//-----------------------------------------------------------------------------
void qSlicerQuickCommandWidgetPrivate::repositionPopup()
{
  if (!this->Popup || !this->LineEdit || !this->List)
  {
    return;
  }
  const int w = qMax(this->LineEdit->width(), 420);
  this->List->setFixedWidth(w);
  this->Popup->adjustSize();
  const QPoint global = this->LineEdit->mapToGlobal(QPoint(0, this->LineEdit->height()));
  this->Popup->move(global);
}

//-----------------------------------------------------------------------------
void qSlicerQuickCommandWidgetPrivate::showPopup(bool rescanMenus)
{
  if (rescanMenus || !this->ActionCacheValid || this->AllEntries.isEmpty())
  {
    this->refillAllEntries();
  }
  this->updateListFilter();
  if (!this->Popup || !this->LineEdit)
  {
    return;
  }
  this->repositionPopup();
  this->Popup->show();
  this->Popup->raise();
}

//-----------------------------------------------------------------------------
void qSlicerQuickCommandWidgetPrivate::hidePopup()
{
  if (this->FocusOutHideTimer)
  {
    this->FocusOutHideTimer->stop();
  }
  if (this->Popup)
  {
    this->Popup->hide();
  }
}

//-----------------------------------------------------------------------------
void qSlicerQuickCommandWidgetPrivate::applyItem(QListWidgetItem* item)
{
  if (!item)
  {
    return;
  }
  auto* action = qobject_cast<QAction*>(item->data(Qt::UserRole).value<QObject*>());
  this->hidePopup();
  if (!action || !action->isEnabled())
  {
    return;
  }
  action->trigger();
  if (this->LineEdit)
  {
    this->LineEdit->clear();
  }
}

//-----------------------------------------------------------------------------
void qSlicerQuickCommandWidgetPrivate::triggerCurrentItem()
{
  if (!this->List)
  {
    return;
  }
  QListWidgetItem* item = this->List->currentItem();
  if (!item && this->List->count() == 1)
  {
    item = this->List->item(0);
  }
  this->applyItem(item);
}

//-----------------------------------------------------------------------------
// qSlicerQuickCommandWidget

//-----------------------------------------------------------------------------
qSlicerQuickCommandWidget::qSlicerQuickCommandWidget(QMainWindow* mainWindow)
  : d_ptr(new qSlicerQuickCommandWidgetPrivate(*this, mainWindow))
{
  Q_D(qSlicerQuickCommandWidget);
  d->buildUi();

  auto* shortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_K), mainWindow);
  shortcut->setContext(Qt::ApplicationShortcut);
  QObject::connect(shortcut, &QShortcut::activated, this, &qSlicerQuickCommandWidget::openPalette);
}

//-----------------------------------------------------------------------------
qSlicerQuickCommandWidget::~qSlicerQuickCommandWidget() = default;

//-----------------------------------------------------------------------------
void qSlicerQuickCommandWidget::refreshActions()
{
  Q_D(qSlicerQuickCommandWidget);
  d->ActionCacheValid = false;
  d->refillAllEntries();
  if (d->Popup && d->Popup->isVisible())
  {
    d->updateListFilter();
  }
}

//-----------------------------------------------------------------------------
void qSlicerQuickCommandWidget::openPalette()
{
  Q_D(qSlicerQuickCommandWidget);
  if (d->LineEdit)
  {
    d->LineEdit->setFocus(Qt::ShortcutFocusReason);
    d->LineEdit->selectAll();
  }
  d->showPopup(true);
}

//-----------------------------------------------------------------------------
bool qSlicerQuickCommandWidget::eventFilter(QObject* watched, QEvent* event)
{
  Q_D(qSlicerQuickCommandWidget);
  const QEvent::Type type = event->type();
  if (watched == d->LineEdit && type == QEvent::FocusIn)
  {
    if (d->Popup && d->Popup->isVisible())
    {
      return QWidget::eventFilter(watched, event);
    }
    auto* const focusEvent = static_cast<QFocusEvent*>(event);
    // Do not treat window activation as "user opened the palette": on launch or when the main
    // window is raised, Qt may focus this field with ActiveWindowFocusReason only.
    if (focusEvent->reason() == Qt::ActiveWindowFocusReason)
    {
      return QWidget::eventFilter(watched, event);
    }
    d->showPopup(false);
  }
  if (watched == d->LineEdit && type == QEvent::FocusOut)
  {
    d->scheduleFocusOutHideCheck();
  }
  if (watched == d->LineEdit && type == QEvent::KeyPress)
  {
    auto* keyEvent = static_cast<QKeyEvent*>(event);
    if (d->Popup && d->Popup->isVisible())
    {
      switch (keyEvent->key())
      {
        case Qt::Key_Down:
          if (d->List && d->List->currentRow() < d->List->count() - 1)
          {
            d->List->setCurrentRow(d->List->currentRow() + 1);
          }
          else if (d->List && d->List->count() > 0 && d->List->currentRow() < 0)
          {
            d->List->setCurrentRow(0);
          }
          return true;
        case Qt::Key_Up:
          if (d->List && d->List->currentRow() > 0)
          {
            d->List->setCurrentRow(d->List->currentRow() - 1);
          }
          return true;
        case Qt::Key_Escape:
          d->hidePopup();
          if (d->LineEdit)
          {
            d->LineEdit->clearFocus();
          }
          return true;
        default:
          break;
      }
    }
  }
  if (watched == d->List && type == QEvent::KeyPress)
  {
    auto* keyEvent = static_cast<QKeyEvent*>(event);
    if (keyEvent->key() == Qt::Key_Escape)
    {
      d->hidePopup();
      if (d->LineEdit)
      {
        d->LineEdit->clearFocus();
      }
      return true;
    }
  }
  if (watched == d->Popup && type == QEvent::KeyPress)
  {
    auto* keyEvent = static_cast<QKeyEvent*>(event);
    if (keyEvent->key() == Qt::Key_Escape)
    {
      d->hidePopup();
      if (d->LineEdit)
      {
        d->LineEdit->clearFocus();
      }
      return true;
    }
  }
  return QWidget::eventFilter(watched, event);
}
