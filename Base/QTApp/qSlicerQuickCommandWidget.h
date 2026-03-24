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

#ifndef __qSlicerQuickCommandWidget_h
#define __qSlicerQuickCommandWidget_h

// Qt includes
#include <QScopedPointer>
#include <QWidget>

// Slicer includes
#include "qSlicerBaseQTAppExport.h"

class QMainWindow;
class qSlicerQuickCommandWidgetPrivate;

/// Search field in the menu bar corner that lists menu and toolbar commands with fuzzy filtering.
class Q_SLICER_BASE_QTAPP_EXPORT qSlicerQuickCommandWidget : public QWidget
{
  Q_OBJECT

public:
  explicit qSlicerQuickCommandWidget(QMainWindow* mainWindow);
  ~qSlicerQuickCommandWidget() override;

public slots:
  /// Re-scan menus and toolbars (also runs automatically when the palette opens).
  void refreshActions();

  /// Focus search and show the command list.
  void openPalette();

protected:
  bool eventFilter(QObject* watched, QEvent* event) override;

private:
  Q_DECLARE_PRIVATE(qSlicerQuickCommandWidget);
  Q_DISABLE_COPY(qSlicerQuickCommandWidget);
  QScopedPointer<qSlicerQuickCommandWidgetPrivate> d_ptr;
};

#endif
